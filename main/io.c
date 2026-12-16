#include "board.h"
#include "lua.h"
#include "lauxlib.h"
#include "esp_timer.h"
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

// 仅主任务调用。持久输出显式释放，事务结束时清理临时总线。
typedef struct {
    size_t ram;
    int64_t deadline;
    int calls,operations;
    unsigned pins;
} session_t;
static int channels[4]={-1,-1,-1,-1};
static unsigned outputs;
// 低频输出共用毫秒定时器，避免 LEDC 分频范围限制；其余频率由硬件产生。
static esp_timer_handle_t slow_clock;
static struct {int pin,hz,high,phase;} slow[4];
static portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
static void tick(void *unused){
    portENTER_CRITICAL(&lock);
    for(int i=0;i<4;i++)if(slow[i].hz){
        slow[i].phase=(slow[i].phase+slow[i].hz)%1000;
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
    if(!n){free(p);s->ram=used;return NULL;}
    void *q=realloc(p,n);
    if(q)s->ram=used+n;
    return q;
}
static void check_time(lua_State *L,lua_Debug *ar){
    session_t *s=state(L);
    if(++s->calls>1024||esp_timer_get_time()>s->deadline)luaL_error(L,"IO budget exceeded");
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
    if(bus)state(L)->pins|=mask;
    return p;
}
static esp_err_t release(int p){
    int i=channel(p);
    if(i>=0){
        portENTER_CRITICAL(&lock);
        bool soft=slow[i].hz!=0;
        slow[i].hz=0;
        bool any=slow[0].hz||slow[1].hz||slow[2].hz||slow[3].hz;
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
static int digital(lua_State *L){
    int op=lua_tointeger(L,lua_upvalueindex(1)),p=pin(L,1,op==1,false);
    int value=op==1?arg(L,2,0,1):0;
    if(op==2)return result(L,release(p));
    if(op==3){
        int pull=arg(L,2,-1,1);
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
        if(!slow[channel(p)].hz)return luaL_error(L,"PWM active");
    }
    else if(!(outputs&(1u<<p))){
        esp_err_t e=gpio_set_direction(p,GPIO_MODE_INPUT);
        if(e)return result(L,e);
    }
    lua_pushinteger(L,gpio_get_level(p));return 1;
}
static int pwm(lua_State *L){
    int p=pin(L,1,true,false),hz=arg(L,2,1,40000),duty=arg(L,3,0,1000);
    int i=channel(p);
    if(i<0)i=channel(-1);
    if(i<0)return luaL_error(L,"PWM channels full");
    esp_err_t e=release(p);
    if(hz<10){
        esp_timer_create_args_t cfg={.callback=tick,.name="wave"};
        if(!e&&!slow_clock)e=esp_timer_create(&cfg,&slow_clock);
        if(!e)e=gpio_set_direction(p,GPIO_MODE_INPUT_OUTPUT);
        if(!e&&!esp_timer_is_active(slow_clock))e=esp_timer_start_periodic(slow_clock,1000);
        if(!e){
            channels[i]=p;
            portENTER_CRITICAL(&lock);
            slow[i].pin=p;slow[i].high=duty;slow[i].phase=0;slow[i].hz=hz;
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
    if(!e)channels[i]=p;
    return result(L,e);
}
static int delay_ms(lua_State *L){
    int ms=arg(L,1,1,5000);
    if(esp_timer_get_time()+ms*1000>state(L)->deadline)return luaL_error(L,"delay limit");
    vTaskDelay(pdMS_TO_TICKS(ms)+1);return 0;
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
static int dispatch(lua_State *L){
    check_time(L,NULL);
    session_t *s=state(L);
    s->pins=0;
    int op=lua_tointeger(L,lua_upvalueindex(1)),n;
    if(op!=5)s->operations++;
    switch(op){
        case 4:return pwm(L);
        case 5:return delay_ms(L);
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
static int setup(lua_State *L){
    const char *names[]={"read","write","release","input","pwm","delay","adc","i2c","spi","uart","i2s"};
    for(int i=0;i<sizeof names/sizeof names[0];i++){
        lua_pushinteger(L,i);lua_pushcclosure(L,dispatch,1);lua_setglobal(L,names[i]);
    }
    return 0;
}
bool run_io(const char *code,char *out,size_t cap){
    session_t s={.deadline=esp_timer_get_time()+8000000};
    lua_State *L=lua_newstate(alloc_io,&s);
    if(!L){snprintf(out,cap,"RAM");return false;}
    lua_pushcfunction(L,setup);
    int rc=lua_pcall(L,0,0,0);
    lua_sethook(L,check_time,LUA_MASKCOUNT,500);
    if(!rc)rc=luaL_loadbufferx(L,code,strlen(code),"=io","t");
    if(!rc)rc=lua_pcall(L,0,1,0);
    if(rc)snprintf(out,cap,"IO error: %.150s",lua_type(L,-1)==LUA_TSTRING?lua_tostring(L,-1):"RAM");
    else if(!s.operations){snprintf(out,cap,"IO error: no device operation");rc=LUA_ERRRUN;}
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
    detach(&s);
    lua_close(L);
    return !rc;
}
