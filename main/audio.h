#pragma once
#include "esp_timer.h"
// 语音合成期间复用模型响应缓冲区，判断是否能实时播放。
typedef struct {
    int count;
    int64_t first,read_us,usb_us,worst;
    const esp_partition_t *part;
    size_t pending,erased;
    bool live;
} audio_state;
static void audio_push(audio_state *a,const void *src,int n){
    int64_t t=esp_timer_get_time();
    if(!stop_speech())push('A',src,n);
    a->usb_us+=esp_timer_get_time()-t;
}
static void ram_send(audio_state *a){
    for(int i=0;i<a->count;i+=2048)
        audio_push(a,resp+i,a->count-i>2048?2048:a->count-i);
    a->count=0;
}
static bool flush_audio(audio_state *a){
    ram_send(a);
    for(int pos=0;pos<a->pending;pos+=2048){
        if(stop_speech())return false;
        int n=a->pending-pos>2048?2048:a->pending-pos;
        if(esp_partition_read(a->part,pos,buf,n)!=ESP_OK)return false;
        audio_push(a,buf,n);
    }
    a->pending=0;
    return true;
}
static bool feed_audio(audio_state *a,int n){
    if(a->live){audio_push(a,buf,n);return true;}
    if(!a->first)a->first=esp_timer_get_time();
    if(!a->part && a->count+n<=sizeof resp){
        memcpy(resp+a->count,buf,n);
        a->count+=n;
        if(a->count==sizeof resp){
            int64_t span=esp_timer_get_time()-a->first;
            if(span<330000 && a->worst<160000){
                a->live=true;
                msg('M',"LIVE");
                ram_send(a);
            }else{
                a->part=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x40,"capture");
                if(!a->part)return false;
                msg('M',"CACHE");
            }
        }
        return true;
    }
    if(!a->part)return false;
    if(a->pending+n>a->part->size){
        // 刷新缓存会复用 buf，先保留刚收到的数据。
        static uint8_t hold[2048];
        memcpy(hold,buf,n);
        if(!flush_audio(a))return false;
        memcpy(buf,hold,n);
        a->erased=0;
    }
    if(a->pending+n>a->erased){
        if(esp_partition_erase_range(a->part,a->erased,4096)!=ESP_OK)return false;
        a->erased+=4096;
    }
    if(esp_partition_write(a->part,a->pending,buf,n)!=ESP_OK)return false;
    a->pending+=n;
    return true;
}
