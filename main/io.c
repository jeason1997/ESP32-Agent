#include "board.h"
#include "lua.h"
#include "lauxlib.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "io_task.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

// 只在访问驱动时加锁，Lua 运算和等待不占用外设锁。
static SemaphoreHandle_t driver_lock;
static io_control *owners[22];
bool init_io(void){
    driver_lock=xSemaphoreCreateMutex();
    return driver_lock!=NULL;
}
typedef struct {
    size_t ram;
    io_control *control;
    bool locked;
    unsigned calls,operations;
    unsigned pins;
    // 仅约束同一脚本对同一引脚的后续写操作，读数和其他引脚仍可并行。
    int64_t ramp_until[22];
} session_t;
// 用单调时钟计算循环相位。Lua 返回后定时器继续更新硬件占空比。
static esp_timer_handle_t ramp_clock;
static SemaphoreHandle_t ramp_lock;
static struct {int64_t start;int period,lo,hi;} ramps[4];
static int resolution[4],frequency[4];
static void update_ramps(void *unused){
    if(!xSemaphoreTake(ramp_lock,0))return;
    int64_t now=esp_timer_get_time();
    for(int i=0;i<4;i++){
        int period=ramps[i].period;
        if(!period)continue;
        int phase=((now-ramps[i].start)/1000)%period;
        int t=phase*2;
        if(t>period)t=2*period-t;
        // 平滑两端的转折，范围为 0..1000。
        int x=t*1000/period;
        int curve=(x*x/1000)*(3000-2*x)/1000;
        int level=ramps[i].lo+(ramps[i].hi-ramps[i].lo)*curve/1000;
        ledc_set_duty(LEDC_LOW_SPEED_MODE,i,(level*1024+500)/1000);
        ledc_update_duty(LEDC_LOW_SPEED_MODE,i);
    }
    xSemaphoreGive(ramp_lock);
}
static void cancel_ramp(int i){
    if(!ramp_lock)return;
    xSemaphoreTake(ramp_lock,portMAX_DELAY);
    ramps[i].period=0;
    bool any=ramps[0].period||ramps[1].period||ramps[2].period||ramps[3].period;
    xSemaphoreGive(ramp_lock);
    if(!any&&ramp_clock&&esp_timer_is_active(ramp_clock))esp_timer_stop(ramp_clock);
}
static int channels[4]={-1,-1,-1,-1};
static unsigned outputs;
// 低频输出共用毫秒定时器，避免 LEDC 分频范围限制；其余频率由硬件产生。
static esp_timer_handle_t slow_clock;
static struct {int pin,increment,high,phase,period;} slow[4];
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static void tick(void *unused){
    portENTER_CRITICAL(&lock);
    for(int i=0;i<4;i++)if(slow[i].increment){
        slow[i].phase=(slow[i].phase+slow[i].increment)%slow[i].period;
        gpio_set_level(slow[i].pin,slow[i].phase<slow[i].high);
    }
    portEXIT_CRITICAL(&lock);
}
static session_t *state(lua_State *L){
    void *p;
    lua_getallocf(L,&p);
    return p;
}
static void *alloc_io(void *ctx,void *p,size_t old,size_t n){
    session_t *s=ctx;
    size_t used=s->ram-(p?old:0);
    if(n>16384-used)return NULL;
    if(!n){free(p);s->ram=used;atomic_store(&s->control->lua_bytes,used);return NULL;}
    void *q=realloc(p,n);
    if(q){
        s->ram=used+n;
        atomic_store(&s->control->lua_bytes,s->ram);
        if(s->ram>atomic_load(&s->control->lua_peak))atomic_store(&s->control->lua_peak,s->ram);
    }
    return q;
}
// 仅在不持有外设锁时暂停，继续后保留原来的程序计数器与剩余等待时间。
static int64_t checkpoint(lua_State *L){
    io_control *c=state(L)->control;
    int64_t elapsed=0;
    if(atomic_load(&c->paused)){
        int64_t start=esp_timer_get_time();
        atomic_store(&c->parked,true);
        while(atomic_load(&c->paused)&&!atomic_load(&c->cancel))vTaskDelay(1);
        atomic_store(&c->parked,false);
        elapsed=esp_timer_get_time()-start;
    }
    if(atomic_load(&c->cancel))luaL_error(L,"cancelled");
    return elapsed;
}
static void check_time(lua_State *L,lua_Debug *ar){
    session_t *s=state(L);
    checkpoint(L);
    // 无 delay 的循环也要主动让出 CPU。仅内部同步诊断命令有调用次数限制。
    if(++s->calls%32==0)vTaskDelay(1);
    if(s->control->diagnostic&&s->calls>1024)luaL_error(L,"diagnostic limit");
}
static int arg(lua_State *L,int i,int min,int max){
    lua_Integer n=luaL_checkinteger(L,i);
    if(n<min||n>max)luaL_argerror(L,i,"out of range");
    return n;
}
static int channel(int p){
    for(int i=0;i<4;i++)if(channels[i]==p)return i;
    return -1;
}
static int pin(lua_State *L,int i,bool out,bool bus){
    int p=arg(L,i,0,21);
    unsigned mask=1u<<p;
    if(!(BOARD_MASK&mask)||(out&&(BOARD_INPUT_ONLY&mask)))luaL_error(L,"reserved pin %d",p);
    if(bus&&((state(L)->pins&mask)||(outputs&mask)||channel(p)>=0))
        luaL_error(L,"pin %d busy or duplicated; release first",p);
    atomic_fetch_or(&state(L)->control->pins,mask);
    if(bus)state(L)->pins|=mask;
    return p;
}
static esp_err_t release(int p){
    int i=channel(p);
    if(i>=0){
        cancel_ramp(i);
        portENTER_CRITICAL(&lock);
        bool soft=slow[i].increment!=0;
        slow[i].increment=0;
        bool any=slow[0].increment||slow[1].increment||slow[2].increment||slow[3].increment;
        portEXIT_CRITICAL(&lock);
        if(soft&&!any)esp_timer_stop(slow_clock);
        esp_err_t e=soft?ESP_OK:ledc_stop(LEDC_LOW_SPEED_MODE,i,0);
        if(e)return e;
        channels[i]=-1;
    }
    outputs&=~(1u<<p);
    gpio_config_t c={.pin_bit_mask=1ULL<<p,.mode=GPIO_MODE_INPUT};
    return gpio_config(&c);
}
static int result(lua_State *L,esp_err_t e){
    if(e)return luaL_error(L,"%s",esp_err_to_name(e));
    lua_pushboolean(L,1);return 1;
}
static void claim(lua_State *L,int p){
    io_control *c=state(L)->control;
    if(owners[p]&&owners[p]!=c){
        if(owners[p]->id>c->id)luaL_error(L,"pin busy");
        atomic_store(&owners[p]->cancel,true);
    }
    owners[p]=c;
}
static int digital(lua_State *L){
    int op=lua_tointeger(L,lua_upvalueindex(1)),p=pin(L,1,op==1,false);
    int value=op==1?arg(L,2,0,1):0;
    if(op==1||op==2)claim(L,p);
    if(op==2)return result(L,release(p));
    if(op==3){
        int pull=arg(L,2,-1,1);
        claim(L,p);
        esp_err_t e=release(p);
        if(!e)e=gpio_set_pull_mode(p,pull==1?GPIO_PULLUP_ONLY:pull==-1?GPIO_PULLDOWN_ONLY:GPIO_FLOATING);
        if(e)return result(L,e);
    }else if(op==1){
        esp_err_t e=ESP_OK;
        if(!(outputs&(1u<<p)))e=release(p);
        if(!e)e=gpio_set_level(p,value);
        if(!e)e=gpio_set_direction(p,GPIO_MODE_INPUT_OUTPUT);
        if(e)return result(L,e);
        outputs|=1u<<p;
    }else if(channel(p)>=0){
        if(!slow[channel(p)].increment)return luaL_error(L,"PWM active");
    }
    else if(!(outputs&(1u<<p))){
        esp_err_t e=gpio_set_direction(p,GPIO_MODE_INPUT);
        if(e)return result(L,e);
    }
    lua_pushinteger(L,gpio_get_level(p));return 1;
}
static int waveform(lua_State *L,bool pulse){
    int p=pin(L,1,true,false);
    int hz=pulse?1:arg(L,2,1,40000);
    int duty=pulse?arg(L,2,1,60000):arg(L,3,0,1000);
    int period=pulse?duty+arg(L,3,1,60000):1000;
    int i=channel(p);
    if(i<0)i=channel(-1);
    if(i<0)return luaL_error(L,"PWM channels full");
    claim(L,p);
    // 调整同频 PWM 只更新占空比，不重复拆建定时器。
    if(hz>=10&&channels[i]==p&&frequency[i]==hz&&!slow[i].increment&&!ramps[i].period){
        int level=(duty*(1<<resolution[i])+500)/1000;
        esp_err_t rc=ledc_set_duty(LEDC_LOW_SPEED_MODE,i,level);
        if(!rc)rc=ledc_update_duty(LEDC_LOW_SPEED_MODE,i);
        return result(L,rc);
    }
    esp_err_t e=release(p);
    if(hz<10){
        esp_timer_create_args_t cfg={.callback=tick,.name="wave"};
        if(!e&&!slow_clock)e=esp_timer_create(&cfg,&slow_clock);
        if(!e)e=gpio_set_level(p,duty>0);
        if(!e)e=gpio_set_direction(p,GPIO_MODE_INPUT_OUTPUT);
        if(!e&&!esp_timer_is_active(slow_clock))e=esp_timer_start_periodic(slow_clock,1000);
        if(!e){
            channels[i]=p;
            portENTER_CRITICAL(&lock);
            slow[i].period=period;
            slow[i].pin=p;slow[i].high=duty;slow[i].phase=0;slow[i].increment=hz;
            portEXIT_CRITICAL(&lock);
        }
        return result(L,e);
    }
    int bits=hz<100?14:10;
    ledc_timer_config_t t={.speed_mode=LEDC_LOW_SPEED_MODE,.timer_num=i,
        .duty_resolution=bits,.freq_hz=hz,.clk_cfg=LEDC_AUTO_CLK};
    ledc_channel_config_t c={.gpio_num=p,.speed_mode=LEDC_LOW_SPEED_MODE,
        .channel=i,.timer_sel=i,.duty=(duty*(1<<bits)+500)/1000};
    if(!e)e=ledc_timer_config(&t);
    if(!e)e=ledc_channel_config(&c);
    if(!e){channels[i]=p;resolution[i]=bits;frequency[i]=hz;}
    return result(L,e);
}
static int ramp(lua_State *L){
    int p=pin(L,1,true,false),period=arg(L,2,100,120000);
    int lo=lua_isnoneornil(L,3)?0:arg(L,3,0,1000);
    int hi=lua_isnoneornil(L,4)?1000:arg(L,4,0,1000);
    if(lo>=hi)return luaL_error(L,"ramp needs min < max");
    if(!ramp_lock)ramp_lock=xSemaphoreCreateMutex();
    if(!ramp_lock)return luaL_error(L,"ramp RAM");
    if(!ramp_clock){
        esp_timer_create_args_t cfg={.callback=update_ramps,.name="ramp",.skip_unhandled_events=true};
        esp_err_t e=esp_timer_create(&cfg,&ramp_clock);
        if(e)return result(L,e);
    }
    // 从此前输出电平出发，完成一次往返，避免低电平点亮的灯在暗处突然跳亮。
    if((outputs&(1u<<p))&&gpio_get_level(p)){
        int swap=hi;hi=lo;lo=swap;
    }
    lua_settop(L,1);
    lua_pushinteger(L,2000);lua_pushinteger(L,lo);
    waveform(L,false);
    int i=channel(p);
    xSemaphoreTake(ramp_lock,portMAX_DELAY);
    ramps[i].start=esp_timer_get_time();
    state(L)->ramp_until[p]=ramps[i].start+(int64_t)period*1000;
    ramps[i].period=period;ramps[i].lo=lo;ramps[i].hi=hi;
    xSemaphoreGive(ramp_lock);
    if(!esp_timer_is_active(ramp_clock)){
        esp_err_t e=esp_timer_start_periodic(ramp_clock,10000);
        if(e){release(p);return result(L,e);}
    }
    return 1;
}
static int duty_read(lua_State *L){
    int i=channel(pin(L,1,false,false));
    if(i<0||slow[i].increment)return luaL_error(L,"hardware PWM inactive");
    unsigned scale=1u<<resolution[i];
    unsigned raw=ledc_get_duty(LEDC_LOW_SPEED_MODE,i);
    lua_pushinteger(L,(raw*1000+scale/2)/scale);
    return 1;
}
static void wait_until(lua_State *L,int64_t end,bool freeze){
    for(;;){
        int64_t paused=checkpoint(L);
        if(freeze)end+=paused;
        int64_t left=end-esp_timer_get_time();
        if(left<=0)break;
        TickType_t n=pdMS_TO_TICKS(left>20000?20:left/1000);
        vTaskDelay(n?n:1);
    }
}
static int delay_ms(lua_State *L){
    int ms=arg(L,1,1,state(L)->control->diagnostic?5000:86400000);
    wait_until(L,esp_timer_get_time()+(int64_t)ms*1000,true);
    return 0;
}
static int adc(lua_State *L){
    int p=pin(L,1,false,true),raw=0;
    if(p>4)return luaL_error(L,"ADC1 GPIO0..4");
    adc_oneshot_unit_handle_t unit=NULL;
    adc_oneshot_unit_init_cfg_t cfg={.unit_id=ADC_UNIT_1};
    adc_oneshot_chan_cfg_t ch={.atten=ADC_ATTEN_DB_12,.bitwidth=ADC_BITWIDTH_12};
    esp_err_t e=adc_oneshot_new_unit(&cfg,&unit);
    if(!e)e=adc_oneshot_config_channel(unit,p,&ch);
    if(!e)e=adc_oneshot_read(unit,p,&raw);
    if(unit)adc_oneshot_del_unit(unit);
    if(e)return result(L,e);
    lua_pushinteger(L,raw);return 1;
}
#define PACKET 512
static int bytes(lua_State *L,int i,uint8_t *data){
    luaL_checktype(L,i,LUA_TTABLE);
    size_t n=lua_rawlen(L,i);
    if(n>PACKET)luaL_error(L,"packet too large");
    for(int k=0;k<n;k++){
        lua_rawgeti(L,i,k+1);data[k]=arg(L,-1,0,255);lua_pop(L,1);
    }
    return n;
}
static int reply(lua_State *L,esp_err_t e,uint8_t *data,int n){
    if(e)return result(L,e);
    lua_createtable(L,n,0);
    for(int i=0;i<n;i++){lua_pushinteger(L,data[i]);lua_rawseti(L,-2,i+1);}
    return 1;
}
static int i2c(lua_State *L){
    int sda=pin(L,1,true,true),scl=pin(L,2,true,true);
    bool scan=lua_gettop(L)==2;
    uint8_t tx[PACKET],rx[PACKET];
    int addr=scan?0:arg(L,3,8,119),n=scan?0:bytes(L,4,tx),r=scan?0:arg(L,5,0,PACKET);
    int hz=lua_isnoneornil(L,6)?100000:arg(L,6,10000,400000);
    if(!scan&&!n&&!r)return luaL_error(L,"empty transfer");
    i2c_master_bus_config_t cfg={.i2c_port=0,.sda_io_num=sda,.scl_io_num=scl,
        .clk_source=I2C_CLK_SRC_DEFAULT,.glitch_ignore_cnt=7,.flags.enable_internal_pullup=1};
    i2c_master_bus_handle_t bus=NULL;
    i2c_master_dev_handle_t dev=NULL;
    esp_err_t e=i2c_new_master_bus(&cfg,&bus);
    if(!e&&scan){
        for(int a=8;a<=119;a++){
            if(atomic_load(&state(L)->control->cancel)){e=ESP_ERR_INVALID_STATE;break;}
            esp_err_t status=i2c_master_probe(bus,a,30);
            // 旧 IDF 连续 NACK 时偶尔会读取上次事务的结束状态。
            // 等待总线空闲，并对有响应的地址再次确认。
            esp_rom_delay_us(150);
            if(!status){
                status=i2c_master_probe(bus,a,30);
                esp_rom_delay_us(150);
            }
            if(!status)rx[r++]=a;
            else if(status!=ESP_ERR_NOT_FOUND){e=status;break;}
        }
    }else if(!e){
        i2c_device_config_t d={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=addr,.scl_speed_hz=hz};
        e=i2c_master_bus_add_device(bus,&d,&dev);
        if(!e)e=n&&r?i2c_master_transmit_receive(dev,tx,n,rx,r,100):
            n?i2c_master_transmit(dev,tx,n,100):i2c_master_receive(dev,rx,r,100);
    }
    if(dev)i2c_master_bus_rm_device(dev);
    if(bus)i2c_del_master_bus(bus);
    return reply(L,e,rx,r);
}

static int spi(lua_State *L){
    int clk=pin(L,1,true,true),mosi=pin(L,2,true,true),miso=pin(L,3,false,true),cs=pin(L,4,true,true);
    int hz=arg(L,5,10000,10000000),mode=arg(L,6,0,3);
    uint8_t tx[PACKET],rx[PACKET];
    int n=bytes(L,7,tx);
    if(!n||n>64)return luaL_error(L,"SPI 1..64 bytes");
    spi_bus_config_t cfg={.mosi_io_num=mosi,.miso_io_num=miso,.sclk_io_num=clk,
        .quadwp_io_num=-1,.quadhd_io_num=-1};
    spi_device_interface_config_t d={.mode=mode,.clock_speed_hz=hz,.spics_io_num=cs,.queue_size=1};
    spi_device_handle_t dev=NULL;
    esp_err_t e=spi_bus_initialize(SPI2_HOST,&cfg,SPI_DMA_DISABLED);
    if(e)return result(L,e);
    e=spi_bus_add_device(SPI2_HOST,&d,&dev);
    spi_transaction_t t={.length=n*8,.tx_buffer=tx,.rx_buffer=rx};
    if(!e)e=spi_device_transmit(dev,&t);
    if(dev)spi_bus_remove_device(dev);
    spi_bus_free(SPI2_HOST);
    return reply(L,e,rx,n);
}
static int uart(lua_State *L){
    int tx=pin(L,1,true,true),rx=pin(L,2,false,true),baud=arg(L,3,1200,1000000);
    uint8_t data[PACKET];
    int n=bytes(L,4,data),r=arg(L,5,0,PACKET);
    if(n*10>baud/2)return luaL_error(L,"TX exceeds 500 ms");
    uart_config_t cfg={.baud_rate=baud,.data_bits=UART_DATA_8_BITS,.parity=UART_PARITY_DISABLE,
        .stop_bits=UART_STOP_BITS_1,.source_clk=UART_SCLK_DEFAULT};
    esp_err_t e=uart_driver_install(UART_NUM_1,1024,0,0,NULL,0);
    if(e)return result(L,e);
    e=uart_param_config(UART_NUM_1,&cfg);
    if(!e)e=uart_set_pin(UART_NUM_1,tx,rx,-1,-1);
    if(!e&&n&&uart_write_bytes(UART_NUM_1,data,n)!=n)e=ESP_FAIL;
    if(!e&&n)e=uart_wait_tx_done(UART_NUM_1,pdMS_TO_TICKS(600));
    if(!e&&r){
        r=uart_read_bytes(UART_NUM_1,data,r,pdMS_TO_TICKS(200));
        if(r<0)e=ESP_FAIL;
    }
    uart_driver_delete(UART_NUM_1);
    return reply(L,e,data,r);
}
static int i2s(lua_State *L){
    bool write=lua_istable(L,5);
    int bck=pin(L,1,true,true),ws=pin(L,2,true,true),data=pin(L,3,write,true),rate=arg(L,4,8000,48000);
    uint8_t block[PACKET];
    int n=write?bytes(L,5,block):arg(L,5,4,PACKET);
    if(!n||n%4)return luaL_error(L,"stereo 16-bit frames required");
    i2s_chan_config_t cfg=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    cfg.dma_desc_num=2;cfg.dma_frame_num=128;
    i2s_std_config_t fmt={
        .clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(rate),
        .slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO),
        .gpio_cfg={.mclk=-1,.bclk=bck,.ws=ws,.dout=write?data:-1,.din=write?-1:data}};
    i2s_chan_handle_t ch=NULL;
    esp_err_t e=i2s_new_channel(&cfg,write?&ch:NULL,write?NULL:&ch);
    if(!e)e=i2s_channel_init_std_mode(ch,&fmt);
    size_t done=0;
    if(!e&&write)e=i2s_channel_preload_data(ch,block,n,&done);
    if(!e)e=i2s_channel_enable(ch);
    if(!e){
        if(write)vTaskDelay(pdMS_TO_TICKS(1000*n/(4*rate)+5)+1);
        else e=i2s_channel_read(ch,block,n,&done,200);
        i2s_channel_disable(ch);
    }
    if(ch)i2s_del_channel(ch);
    if(!e&&done!=n)e=ESP_ERR_INVALID_SIZE;
    return reply(L,e,block,write?0:done);
}
static void detach(session_t *s){
    for(int i=0;i<=21;i++)if(s->pins&(1u<<i))release(i);
    s->pins=0;
}
static int access_driver(lua_State *L){
    session_t *s=state(L);
    s->pins=0;
    int op=lua_tointeger(L,lua_upvalueindex(1)),n;
    s->operations=1;
    switch(op){
        case 4:case 11:return waveform(L,op==11);
        case 12:return ramp(L);
        case 13:return duty_read(L);
        case 6:n=adc(L);break;
        case 7:n=i2c(L);break;
        case 8:n=spi(L);break;
        case 9:n=uart(L);break;
        case 10:n=i2s(L);break;
        default:return digital(L);
    }
    detach(s);
    return n;
}
static int dispatch(lua_State *L){
    check_time(L,NULL);
    int op=lua_tointeger(L,lua_upvalueindex(1));
    if(op==5)return delay_ms(L);
    session_t *s=state(L);
    // 已经显式 delay 的时间计入首周期。等待前不占用驱动锁，可随时暂停或取消。
    if(op==1||op==2||op==3||op==4||op==11||op==12){
        int p=arg(L,1,0,21);
        if(s->ramp_until[p]){
            wait_until(L,s->ramp_until[p],false);
            s->ramp_until[p]=0;
        }
    }
    xSemaphoreTake(driver_lock,portMAX_DELAY);
    s->locked=true;
    if(atomic_load(&s->control->cancel))return luaL_error(L,"cancelled");
    int n=access_driver(L);
    s->locked=false;
    xSemaphoreGive(driver_lock);
    return n;
}
static int setup(lua_State *L){
    const char *names[]={"read","write","release","input","pwm","delay","adc","i2c","spi","uart","i2s","pulse","ramp","duty"};
    for(int i=0;i<sizeof names/sizeof names[0];i++){
        lua_pushinteger(L,i);lua_pushcclosure(L,dispatch,1);lua_setglobal(L,names[i]);
    }
    return 0;
}
int stop_waves(void){
    if(!driver_lock)return 0;
    xSemaphoreTake(driver_lock,portMAX_DELAY);
    int count=0;
    for(int i=0;i<4;i++)if(channels[i]>=0&&release(channels[i])==ESP_OK)count++;
    xSemaphoreGive(driver_lock);
    return count;
}
// 只编译新代码，语法错误时保留原任务。
bool check_io(const char *code,char *out,size_t cap){
    io_control control={0};
    session_t s={.control=&control};
    lua_State *L=lua_newstate(alloc_io,&s);
    if(!L){snprintf(out,cap,"Lua RAM");return false;}
    int rc=luaL_loadbufferx(L,code,strlen(code),"=io","t");
    if(rc)snprintf(out,cap,"%.150s",lua_type(L,-1)==LUA_TSTRING?lua_tostring(L,-1):"Lua RAM");
    lua_close(L);
    return !rc;
}
bool run_io(const char *code,char *out,size_t cap,io_control *control){
    if(!driver_lock){snprintf(out,cap,"driver RAM");return false;}
    session_t s={.control=control};
    lua_State *L=lua_newstate(alloc_io,&s);
    if(!L){snprintf(out,cap,"RAM");return false;}
    lua_pushcfunction(L,setup);
    int rc=lua_pcall(L,0,0,0);
    lua_sethook(L,check_time,LUA_MASKCOUNT,500);
    if(!rc)rc=luaL_loadbufferx(L,code,strlen(code),"=io","t");
    if(!rc)rc=lua_pcall(L,0,1,0);
    if(rc)snprintf(out,cap,"IO error: %.150s",lua_type(L,-1)==LUA_TSTRING?lua_tostring(L,-1):"RAM");
    else if(!s.operations&&lua_isnil(L,-1)){snprintf(out,cap,"IO error: no device operation");rc=LUA_ERRRUN;}
    else if(lua_istable(L,-1)){
        size_t n=lua_rawlen(L,-1),pos=0;
        out[pos++]='[';
        for(size_t i=1;i<=n&&pos+32<cap;i++){
            lua_rawgeti(L,-1,i);
            pos+=snprintf(out+pos,cap-pos,"%s%lld",i==1?"":",",(long long)lua_tointeger(L,-1));
            lua_pop(L,1);
        }
        strcpy(out+pos,"]");
    }else if(lua_isinteger(L,-1))snprintf(out,cap,"%lld",(long long)lua_tointeger(L,-1));
    else if(lua_isnumber(L,-1))snprintf(out,cap,"%g",lua_tonumber(L,-1));
    else snprintf(out,cap,"OK");
    // luaL_error 可直接跳回 pcall，错误路径仍要释放总线与互斥锁。
    if(!s.locked)xSemaphoreTake(driver_lock,portMAX_DELAY);
    detach(&s);
    for(int p=0;p<=21;p++)if(owners[p]==control){
        if(rc||atomic_load(&control->cancel))release(p);
        owners[p]=NULL;
    }
    xSemaphoreGive(driver_lock);
    lua_close(L);
    return !rc;
}
