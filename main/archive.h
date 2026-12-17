#pragma once
#include "esp_partition.h"
#include "esp_random.h"

// 每轮最多两次执行（含绘图修正），测试与日常会话分区隔离。
// 链接只传元数据；随机标识避免清空、换板或循环覆盖后误用旧链接。
#define STEPS 2
#define SLOT_BYTES 12288
typedef struct {
    uint32_t turn,id;
    uint16_t w,h,len;
    uint8_t step,ok;
} script_ref;
_Static_assert(sizeof(script_ref)==16,"script reference size");
_Static_assert(SCRIPT_MAX+4<=SLOT_BYTES,"script slot");
static script_ref pending[STEPS];
static int attempts;
static const esp_partition_t *scripts;
static void begin_steps(void){
    attempts=0;
    memset(pending,0,sizeof pending);
}
static size_t offset_of(const script_ref *r){
    return ((testing?RETAIN:0)+r->turn%RETAIN)*STEPS*SLOT_BYTES+r->step*SLOT_BYTES;
}
static void index_key(char key[12],uint32_t turn){
    snprintf(key,12,"code%u",(unsigned)(turn%RETAIN));
}
static void refs_for(uint32_t turn,script_ref refs[STEPS]){
    char key[12];index_key(key,turn);
    size_t n=sizeof(script_ref)*STEPS;
    if(nvs_get_blob(db,key,refs,&n)!=ESP_OK||n!=sizeof(script_ref)*STEPS)
        memset(refs,0,sizeof(script_ref)*STEPS);
}
static void archive_step(const char *code,int w,int h,bool ok){
    if(attempts>=STEPS){msg('M',"SAVE_ERROR");return;}
    script_ref r={head+1,esp_random()|1u,w,h,strlen(code),attempts++,ok};
    uint32_t crc=esp_crc32_le(0,(const uint8_t*)code,r.len);
    size_t at=offset_of(&r);
    size_t erase=(r.len+4+4095)&~4095;
    if(!scripts||esp_partition_erase_range(scripts,at,erase)!=ESP_OK||
       esp_partition_write(scripts,at+4,code,r.len)!=ESP_OK||
       esp_partition_write(scripts,at,&crc,4)!=ESP_OK){
        msg('M',"SAVE_ERROR");return;
    }
    char key[12];index_key(key,r.turn);
    pending[r.step]=r;
    if(nvs_set_blob(db,key,pending,sizeof pending)!=ESP_OK||nvs_commit(db)!=ESP_OK){
        msg('M',"SAVE_ERROR");return;
    }
    push('k',&r,sizeof r);
}
static bool read_step(script_ref *r,int n){
    if(n!=sizeof(*r)||!scripts)return false;
    memcpy(r,buf,sizeof(*r));
    if(!r->turn||r->turn>head||head-r->turn>=RETAIN||r->step>=STEPS||!r->id||
       !r->len||r->len>SCRIPT_MAX||(!r->w?(r->h||r->len>2048):!valid_size(r->w,r->h)))return false;
    script_ref refs[STEPS];refs_for(r->turn,refs);
    if(memcmp(r,&refs[r->step],sizeof(*r)))return false;
    uint32_t crc;
    size_t at=offset_of(r);
    return esp_partition_read(scripts,at,&crc,4)==ESP_OK&&
        esp_partition_read(scripts,at+4,resp,r->len)==ESP_OK&&
        esp_crc32_le(0,(uint8_t*)resp,r->len)==crc;
}
