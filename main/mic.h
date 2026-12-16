#include "esp_partition.h"
static const esp_partition_t *store;
static int samples,recorded;
static bool send_recording(esp_http_client_handle_t c){
    uint32_t wav[11]={0x46464952,36+samples,0x45564157,0x20746d66,16,65537,16000,32000,0x100002,0x61746164,samples};
    if(esp_http_client_write(c,(char*)wav,44)!=44)return false;
    for(int pos=0;pos<samples;pos+=4096){
        int n=samples-pos>4096?4096:samples-pos;
        if(esp_partition_read(store,pos,resp,n)!=ESP_OK||esp_http_client_write(c,resp,n)!=n)return false;
    }
    return true;
}
static bool capture(void){
    recorded=0;
    store=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x40,"capture");
    if(!store||esp_partition_erase_range(store,0,store->size)!=ESP_OK)return false;
    int active=0,silence=0;
    samples=0;
    while(samples<480000){
        push('U',NULL,0);
        int f=receive();
        if(f==('U'<<16))break;
        if(f!=(('U'<<16)|960))return false;
        if(esp_partition_write(store,samples,buf,960)!=ESP_OK)return false;
        samples+=960;recorded=samples;
        int sum=0;
        for(int i=0;i<960;i+=2)sum+=abs((int16_t)(buf[i]|buf[i+1]<<8));
        if(sum>480*350){active++;silence=0;}else silence++;
        if(active>=4&&silence>=26)break;
        if(active<4&&samples>=160000)return false;
    }
    // 裁掉多余静音，保留末尾约 180 毫秒。
    if(silence>6)samples-=(silence-6)*960;
    return active>=4;
}
