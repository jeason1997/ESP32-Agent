#pragma once
#include "nvs.h"
#include "display.h"

// 单会话环形日志。只写一个键，断电后从有效记录的最大序号恢复。
#define RETAIN 32
#define CONTEXT 6
typedef struct {uint32_t seq;char user[1024],answer[2048];} record_t;
typedef struct {uint16_t w,h;char code[SCRIPT_MAX+1];} program_t;
static nvs_handle_t db;
static uint32_t head;
static bool testing;
static int screen_w=240,screen_h=240;

static bool valid_size(int w,int h){
    return w>0&&h>0&&w<=AXIS_MAX&&h<=AXIS_MAX;
}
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
    if(nvs_get_blob(db,key,r,&len)!=ESP_OK||len!=sizeof(*r))return false;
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
static void send_program(const program_t *p){
    push('S',p,4+strlen(p->code));
}
// 隔离恢复记录的局部变量，避免内联后挤占 Opus 编码的调用栈。
static __attribute__((noinline)) void restore(void){
    record_t r;
    for(uint32_t i=head>RETAIN?head-RETAIN:0;i<head;i++){
        if(lookup(i+1,&r)&&r.seq==i+1){msg('u',r.user);msg('a',r.answer);}
    }
    program_t *p=(program_t*)resp;
    if(load_program(p))send_program(p);
    push('E',NULL,0);
}
static char *context(void){
    cJSON *arr=cJSON_CreateArray();
    if(!arr)return NULL;
    record_t r;
    for(uint32_t i=head>CONTEXT?head-CONTEXT:0;i<head;i++){
        if(!lookup(i+1,&r)||r.seq!=i+1)continue;
        for(int j=0;j<2;j++){
            cJSON *m=cJSON_CreateObject();
            if(!m||!cJSON_AddItemToArray(arr,m)){cJSON_Delete(m);goto fail;}
            if(!cJSON_AddStringToObject(m,"role",j?"assistant":"user")||
               !cJSON_AddStringToObject(m,"content",j?r.answer:r.user))goto fail;
        }
    }
    char *out=cJSON_PrintUnformatted(arr);
    bool empty=!cJSON_GetArraySize(arr);
    cJSON_Delete(arr);
    if(out){
        size_t len=strlen(out);
        if(empty)out[0]=0;
        else{out[len-1]=',';memmove(out,out+1,len);}
    }
    return out;
fail:
    cJSON_Delete(arr);return NULL;
}
