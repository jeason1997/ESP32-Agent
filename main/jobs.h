#pragma once
#include <stdatomic.h>
#include "freertos/semphr.h"

// 独立任务执行 Lua。主任务负责接收串口和网页指令，收到停止帧后由工作任务自行清理。
static atomic_bool cancel_job;
bool script_cancelled(void){return atomic_load(&cancel_job);}
#include "io_task.h"
typedef struct {
    const char *code;
    int w,h;
    frame_sink sink;
    char *out;
    size_t cap;
    bool ok,test_job;
    io_control ctl;
    int64_t start;
    uint32_t turn,step,token;
    char title[73];
    SemaphoreHandle_t done;
} lua_job;
// TLS 长连接可能占据最后一段连续堆，在任务需要内存时主动归还。
static void reserve_lua_ram(void){
    if(session&&last_http&&(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)<24576||
       esp_get_free_heap_size()<55000)){
        esp_http_client_close(session);
        last_http=0;
    }
}
static void worker(void *arg){
    lua_job *j=arg;
    j->ok=j->sink?lua_display(j->code,j->w,j->h,resp,sizeof resp,j->sink,j->out,j->cap)
                 :run_io(j->code,j->out,j->cap,&j->ctl);
    xSemaphoreGive(j->done);
    vTaskDelete(NULL);
}
static bool launch(const char *code,int w,int h,frame_sink sink,char *out,size_t cap,bool notify){
    atomic_store(&cancel_job,false);
    reserve_lua_ram();
    lua_job job={.code=code,.w=w,.h=h,.sink=sink,.out=out,.cap=cap,.done=xSemaphoreCreateBinary(),.ctl={.diagnostic=true,.id=UINT32_MAX}};
    if(notify)msg('M',"JOB");
    if(!job.done||xTaskCreate(worker,"lua",sink?16384:10240,&job,1,NULL)!=pdPASS){
        snprintf(out,cap,"Lua task RAM");
    }else{
        frame stop;
        int used=0;
        while(!xSemaphoreTake(job.done,1)){
            if(web_active){
                if(web_stop('x')){atomic_store(&cancel_job,true);atomic_store(&job.ctl.cancel,true);}
                continue;
            }
            int n=usb_serial_jtag_read_bytes((uint8_t*)&stop+used,sizeof stop-used,0);
            if(n>0)used+=n;
            if(used==sizeof stop){
                if(!memcmp(stop.magic,"C3",2)&&stop.op=='x'&&!stop.len&&!stop.crc)
                    {atomic_store(&cancel_job,true);atomic_store(&job.ctl.cancel,true);}
                used=0;
            }
        }
    }
    if(job.done)vSemaphoreDelete(job.done);
    if(script_cancelled()){
        snprintf(out,cap,"脚本已停止");
        job.ok=false;
    }
    if(notify)msg('M',script_cancelled()?"CANCEL":"DONE");
    return job.ok;
}
static bool draw_job(const program_t *p,frame_sink sink,char *out,size_t cap){
    return launch(p->code,p->w,p->h,sink,out,cap,true);
}
// 外设任务完全拥有源码和返回值，不引用聊天请求、串口帧、Lua 存档或主任务栈。
// 短查询可直接返回读数；长任务仅返回编号。后台任务不直接向客户端发送消息。
#define JOB_COUNT 3
#define IO_STACK_BYTES 10240
static lua_job *tasks[JOB_COUNT];
static uint32_t next_id,started_id;
static char last_result[2][320];
static void free_job(lua_job *j){
    if(j->done)vSemaphoreDelete(j->done);
    free((void*)j->code);free(j->out);free(j);
}
static void reap_jobs(void){
    for(int i=0;i<JOB_COUNT;i++){
        lua_job *j=tasks[i];
        if(!j||!xSemaphoreTake(j->done,0))continue;
        snprintf(last_result[j->test_job],sizeof last_result[0],"#%u %s %.235s",(unsigned)j->ctl.id,
            atomic_load(&j->ctl.cancel)?"已停止":j->ok?"执行完成":"执行失败",atomic_load(&j->ctl.cancel)?"":j->out);
        tasks[i]=NULL;
        free_job(j);
    }
}
// 任务名只由调度线程读写。手动命名按源码校验值缓存，限制 NVS 占用。
typedef struct {uint32_t crc;char title[73];} job_label;
static bool job_name(lua_job *j,const char *name,bool save){
    job_label item={.crc=esp_crc32_le(0,(const uint8_t*)j->code,strlen(j->code))};
    char key[12];
    snprintf(key,sizeof key,"label%u",(unsigned)(item.crc%32));
    if(!name||!*name){
        size_t len=sizeof item;
        uint32_t crc=item.crc;
        if(nvs_get_blob(db,key,&item,&len)==ESP_OK&&len==sizeof item&&item.crc==crc)
            memcpy(j->title,item.title,sizeof j->title);
        else snprintf(j->title,sizeof j->title,"外设任务 #%u",(unsigned)j->ctl.id);
        return true;
    }
    for(const unsigned char *p=(const unsigned char*)name;*p;p++)if(*p<32)return false;
    clip(item.title,sizeof item.title,name);
    if(save&&(nvs_set_blob(db,key,&item,sizeof item)!=ESP_OK||nvs_commit(db)!=ESP_OK))return false;
    memcpy(j->title,item.title,sizeof j->title);
    return true;
}
static void job_status(char *out,size_t cap,bool rows){
    reap_jobs();
    size_t pos=0;
    for(int i=0;i<JOB_COUNT&&pos<cap;i++)if(tasks[i]&&tasks[i]->test_job==testing){
        lua_job *j=tasks[i];
        unsigned mask=atomic_load(&j->ctl.pins);
        char pins[96]="";
        for(int p=0;p<22;p++)if(mask&(1u<<p)){
            size_t n=strlen(pins);
            snprintf(pins+n,sizeof pins-n,"%s%d",n?",":"",p);
        }
        const char *status=atomic_load(&j->ctl.cancel)?"停止中":atomic_load(&j->ctl.parked)?"已暂停":
            atomic_load(&j->ctl.paused)?"暂停中":"运行中";
        unsigned lua=atomic_load(&j->ctl.lua_bytes);
        unsigned total=IO_STACK_BYTES+sizeof(*j)+strlen(j->code)+1+j->cap+lua;
        if(rows){
            pos+=snprintf(out+pos,cap-pos,"%u\t%s\t%s\t%lld\t%s\t%u.%u\t%u\t%u\t%u\t%u\t%u\n",
                (unsigned)j->ctl.id,j->title,status,(esp_timer_get_time()-j->start)/1000000,pins,
                (unsigned)j->turn,(unsigned)j->step,total,IO_STACK_BYTES,lua,atomic_load(&j->ctl.lua_peak),(unsigned)j->token);
            continue;
        }
        pos+=snprintf(out+pos,cap-pos,"#%u %s · %s · 已运行 %lld 秒 · GPIO %s · 代码 #%u.%u · RAM约%u B（含栈预留%u B、Lua堆%u B，堆峰值%u B）\n",
            (unsigned)j->ctl.id,status,j->title,(esp_timer_get_time()-j->start)/1000000,
            *pins?pins:"-", (unsigned)j->turn,(unsigned)j->step,total,IO_STACK_BYTES,lua,atomic_load(&j->ctl.lua_peak));
    }
    if(rows){snprintf(out+pos,cap-pos,"!%s",last_result[testing]);return;}
    if(pos<cap)snprintf(out+pos,cap-pos,"%s%s%s",pos?"":"无运行任务",*last_result[testing]?" 最近结果 ":"",last_result[testing]);
}
static int cancel_tasks(uint32_t id){
    reap_jobs();
    int count=0;
    for(int i=0;i<JOB_COUNT;i++){
        lua_job *j=tasks[i];
        if(j&&j->test_job==testing&&(!id||id==j->ctl.id)){
            atomic_store(&j->ctl.cancel,true);
            count++;
        }
    }
    // 等待短暂的驱动清理，不强删持锁的任务。
    for(int n=0;count&&n<30;n++){
        reap_jobs();
        bool pending=false;
        for(int i=0;i<JOB_COUNT;i++)if(tasks[i]&&atomic_load(&tasks[i]->ctl.cancel))pending=true;
        if(!pending)break;
        vTaskDelay(1);
    }
    return count;
}
static bool manage_jobs(char op,uint32_t id,char *out,size_t cap){
    reap_jobs();
    if(op=='l'){job_status(out,cap,false);return true;}
    if(op=='s'){
        int count=cancel_tasks(id);
        snprintf(out,cap,"已请求停止 %d 个任务",count);
        return count>0;
    }
    if(op=='p'||op=='r'){
        for(int i=0;i<JOB_COUNT;i++)if(tasks[i]&&tasks[i]->test_job==testing&&tasks[i]->ctl.id==id){
            atomic_store(&tasks[i]->ctl.paused,op=='p');
            snprintf(out,cap,"任务 #%u 已请求%s",(unsigned)id,op=='p'?"暂停":"继续");
            return true;
        }
    }
    snprintf(out,cap,"任务不存在或指令无效");return false;
}
static lua_job *find_task(uint32_t token){
    reap_jobs();
    for(int i=0;i<JOB_COUNT;i++){
        lua_job *j=tasks[i];
        if(j&&j->test_job==testing&&j->token==token)return j;
    }
    return NULL;
}
static bool task_list(int n){
    if(n){
        if(n<=4||n>76||memchr(buf+4,0,n-4))return false;
        uint32_t id;memcpy(&id,buf,4);
        lua_job *j=NULL;
        for(int i=0;i<JOB_COUNT;i++)if(tasks[i]&&tasks[i]->test_job==testing&&tasks[i]->ctl.id==id)j=tasks[i];
        if(!j||!job_name(j,(char*)buf+4,true))return false;
    }
    job_status(resp,sizeof resp,true);
    msg('t',resp);return true;
}
static bool io_job(const char *code,const char *name,bool manual,char *out,size_t cap){
    started_id=0;
    reap_jobs();
    int slot=0;
    while(slot<JOB_COUNT&&tasks[slot])slot++;
    if(slot>=JOB_COUNT){snprintf(out,cap,"后台任务已满，请先停止一个任务");return false;}
    reserve_lua_ram();
    lua_job *j=calloc(1,sizeof *j);
    if(!j){snprintf(out,cap,"Lua RAM");return false;}
    j->code=strdup(code);
    j->cap=2304;
    j->out=calloc(1,j->cap);
    j->start=esp_timer_get_time();
    j->test_job=testing;
    j->turn=head+1;j->step=attempts+1;
    j->ctl.id=++next_id;j->token=esp_random()|1u;
    if(j->code&&!job_name(j,name,manual)){free_job(j);snprintf(out,cap,"任务名称无效或保存失败");return false;}
    atomic_init(&j->ctl.cancel,false);
    atomic_init(&j->ctl.paused,false);
    atomic_init(&j->ctl.parked,false);
    atomic_init(&j->ctl.pins,0);
    atomic_init(&j->ctl.lua_bytes,0);
    atomic_init(&j->ctl.lua_peak,0);
    j->done=xSemaphoreCreateBinary();
    if(!j->code||!j->out||!j->done||xTaskCreate(worker,"lua-io",IO_STACK_BYTES,j,1,NULL)!=pdPASS){
        free_job(j);snprintf(out,cap,"Lua task RAM");return false;
    }
    if(xSemaphoreTake(j->done,pdMS_TO_TICKS(60))){
        bool ok=j->ok;
        snprintf(out,cap,"%s",j->out);
        free_job(j);
        return ok;
    }
    tasks[slot]=j;
    started_id=j->ctl.id;
    snprintf(out,cap,"后台 Lua #%u 已启动 · %s",(unsigned)started_id,j->title);
    return true;
}
