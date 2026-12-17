#pragma once
#include "nvs.h"
#include "display.h"

// 单会话环形日志。只写一个键，断电后从有效记录的最大序号恢复。
#define RETAIN 32
#define CONTEXT 6
// 只持久化每轮最终工具的摘要。脚本正文仍由 Flash 存档管理。
typedef struct {char name[24],args[96],output[160];uint8_t ok,summary;} receipt_t;
static receipt_t receipt;
typedef struct {uint32_t seq;char user[1024],answer[2048];receipt_t tool;} record_t;
typedef struct {uint16_t w,h;char code[SCRIPT_MAX+1];} program_t;
static nvs_handle_t db;
static uint32_t head;
static bool testing;
static int screen_w=240,screen_h=240;

static bool valid_size(int w,int h){
    return w>0&&h>0&&w<=AXIS_MAX&&h<=AXIS_MAX;
}
#include "archive.h"
static void clip(char *dst,size_t size,const char *src){
    size_t n=strlen(src);
    if(n>=size){
        n=size-4;
        while(n&&((unsigned char)src[n]&0xc0)==0x80)n--;
        memcpy(dst,src,n);memcpy(dst+n,"...",4);
    }else memcpy(dst,src,n+1);
}
static bool lookup(uint32_t seq,record_t *r){
    char key[12];
    snprintf(key,sizeof key,"t%u",(unsigned)(seq%RETAIN));
    size_t len=sizeof(*r);
    if(nvs_get_blob(db,key,r,&len)!=ESP_OK)return false;
    if(len==offsetof(record_t,tool))memset(&r->tool,0,sizeof r->tool);
    else if(len!=sizeof(*r)||r->tool.name[23]||r->tool.args[95]||r->tool.output[159])return false;
    return r->seq&&r->seq%RETAIN==seq%RETAIN&&
           !r->user[sizeof r->user-1]&&!r->answer[sizeof r->answer-1];
}
static bool open_dialog(bool test){
    if(db&&testing==test)return true;
    if(db)nvs_close(db);
    db=0;head=0;
    testing=test;
    if(nvs_open_from_partition("dialog",test?"test":"default",NVS_READWRITE,&db)!=ESP_OK)return false;
    record_t r;
    for(unsigned i=0;i<RETAIN;i++)if(lookup(i,&r)&&r.seq>head)head=r.seq;
    return true;
}
static bool reset_dialog(void){
    if(!db||nvs_erase_all(db)!=ESP_OK||nvs_commit(db)!=ESP_OK)return false;
    head=0;return true;
}
static void remember(const char *q,const char *answer){
    record_t r={.seq=head+1};
    if(*q)r.tool=receipt;
    clip(r.user,sizeof r.user,q);
    clip(r.answer,sizeof r.answer,answer);
    char key[12];
    snprintf(key,sizeof key,"t%u",(unsigned)(r.seq%RETAIN));
    if(nvs_set_blob(db,key,&r,sizeof r)==ESP_OK&&nvs_commit(db)==ESP_OK)head=r.seq;
    else msg('M',"SAVE_ERROR");
}
static bool load_program(program_t *p){
    size_t n=sizeof(*p);
    memset(p,0,sizeof(*p));
    return db&&nvs_get_blob(db,"last_lua",p,&n)==ESP_OK&&(n==sizeof(*p)||n==4102)&&
           memchr(p->code,0,n-4)&&
           valid_size(p->w,p->h)&&!p->code[SCRIPT_MAX]&&p->code[0];
}
// 隔离恢复记录的局部变量，避免内联后挤占 Opus 编码的调用栈。
static __attribute__((noinline)) void restore(bool paged,uint32_t cursor){
    record_t r;
    // 以轮次为游标。新消息只改变环形存储下界，不会移动已读页的边界。
    uint32_t end=cursor&&cursor<head?cursor:head;
    uint32_t low=head>RETAIN?head-RETAIN:0;
    uint32_t start=paged&&end>6&&end-6>low?end-6:low;
    for(uint32_t i=start;i<end;i++){
        if(!lookup(i+1,&r)||r.seq!=i+1)continue;
        if(*r.user)msg('u',r.user);
        script_ref refs[STEPS];refs_for(r.seq,refs);
        for(int j=0;j<STEPS;j++)if(refs[j].turn==r.seq&&refs[j].id)
            push('k',&refs[j],sizeof(script_ref));
        msg(*r.user?'a':'m',r.answer);
    }
    uint32_t older=start>low?start:0;
    push('E',&older,paged?4:0);
}
#define DRAW_OK "已绘制并显示在屏幕上。"
static bool legacy_receipt(const char *text){
    if(!text)return false;
    static const char *prefix[]={"[历史绘图","[历史外设","[历史记录：","绘图执行失败","绘图失败，屏幕未更新","本轮未收到新画面",DRAW_OK};
    for(int i=0;i<sizeof prefix/sizeof prefix[0];i++)
        if(!strncmp(text,prefix[i],strlen(prefix[i])))return true;
    return false;
}
static cJSON *history_message(cJSON *arr,const char *role,const char *content){
    cJSON *m=cJSON_CreateObject();
    if(!m||!cJSON_AddItemToArray(arr,m)){cJSON_Delete(m);return NULL;}
    if(!cJSON_AddStringToObject(m,"role",role)||
       (content&&!cJSON_AddStringToObject(m,"content",content)))return NULL;
    return m;
}
// 将存档投影为配对的调用与结果。ID 在本地会话中唯一，不重放代码。
static bool history_tool(cJSON *arr,record_t *r){
    receipt_t *t=&r->tool;
    char id[32];snprintf(id,sizeof id,"call_%u",(unsigned)r->seq);
    cJSON *m=history_message(arr,"assistant",NULL);
    if(!m||!cJSON_AddNullToObject(m,"content"))return false;
    cJSON *calls=cJSON_AddArrayToObject(m,"tool_calls"),*call=cJSON_CreateObject();
    if(!calls||!call||!cJSON_AddItemToArray(calls,call)){cJSON_Delete(call);return false;}
    cJSON *fn=cJSON_AddObjectToObject(call,"function");
    if(!fn||!cJSON_AddStringToObject(call,"id",id)||!cJSON_AddStringToObject(call,"type","function")||
       !cJSON_AddStringToObject(fn,"name",t->name)||!cJSON_AddStringToObject(fn,"arguments",*t->args?t->args:"{}"))return false;
    char output[192];
    snprintf(output,sizeof output,"%s %s",t->ok?"OK":"ERROR",t->output);
    m=history_message(arr,"tool",output);
    if(!m||!cJSON_AddStringToObject(m,"tool_call_id",id))return false;
    return !t->summary||history_message(arr,"assistant",r->answer);
}
static char *context(void){
    cJSON *arr=cJSON_CreateArray();
    if(!arr)return NULL;
    record_t r;
    uint32_t turns[CONTEXT];
    int count=0;
    for(uint32_t i=head;i&&head-i<RETAIN&&count<CONTEXT;i--)
        if(lookup(i,&r)&&r.seq==i&&*r.user)turns[count++]=i;
    while(count){
        if(!lookup(turns[--count],&r))continue;
        receipt_t *t=&r.tool;
        // 旧固件没有工具字段，按步骤索引恢复执行事实，不能凭回复推测执行成功。
        if(!*t->name){
            script_ref refs[STEPS];refs_for(r.seq,refs);
            for(int k=0;k<STEPS;k++){
                script_ref *a=&refs[k];
                if(a->turn!=r.seq||!a->id)continue;
                strcpy(t->name,a->w?"run_lua":"run_io");
                t->ok=a->ok;
                if(a->w)snprintf(t->output,sizeof t->output,"image #%u.%u %ux%u",(unsigned)r.seq,a->step,a->w,a->h);
                else clip(t->output,sizeof t->output,r.answer);
            }
            if(!*t->name&&legacy_receipt(r.answer))continue;
        }
        if(!history_message(arr,"user",r.user))goto fail;
        if(*t->name){if(!history_tool(arr,&r))goto fail;}
        else if(!history_message(arr,"assistant",r.answer))goto fail;
    }
    // 直接写入静态工作区，避免 cJSON 扩容期间同时持有两份历史。
    bool printed=cJSON_PrintPreallocated(arr,resp,sizeof resp,false);
    bool empty=!cJSON_GetArraySize(arr);
    cJSON_Delete(arr);
    char *out=printed?strdup(resp):NULL;
    if(out){
        size_t len=strlen(out);
        if(empty)out[0]=0;
        else{out[len-1]=',';memmove(out,out+1,len);}
    }
    return out;
fail:
    cJSON_Delete(arr);return NULL;
}
