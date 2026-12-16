#pragma once
#include "esp_netif_sntp.h"
#include "driver/temperature_sensor.h"
#include "esp_flash.h"
#include <time.h>

static nvs_handle_t settings;
static bool clock_started;
static volatile bool synced;
static void clock_update(struct timeval *tv){
    synced=tv->tv_sec>1704067200;
}
static void on_address(void *arg,esp_event_base_t base,int32_t id,void *event){
    if(clock_started)return;
    esp_sntp_config_t cfg=ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(3,
        ESP_SNTP_SERVER_LIST("ntp.aliyun.com","ntp.tencent.com","cn.pool.ntp.org"));
    cfg.sync_cb=clock_update;
    clock_started=esp_netif_sntp_init(&cfg)==ESP_OK;
}
static void start_device(void){
    setenv("TZ","CST-8",1);
    tzset();
    if(nvs_open_from_partition("dialog","connection",NVS_READWRITE,&settings)!=ESP_OK)return;
    wifi_start();
    esp_event_handler_register(IP_EVENT,IP_EVENT_STA_GOT_IP,on_address,NULL);
    unsigned char network[97];
    size_t n=sizeof network;
    if(nvs_get_blob(settings,"wifi",network,&n)==ESP_OK)join_ap(network,n);
}
// 只有用户主动设置时才写入。串口没有读回密码或密钥的命令。
static bool provision(int len){
    if(!settings||len<4)return false;
    int ssid=buf[0],pwd=buf[1],key=len-2-ssid-pwd;
    if(!ssid||ssid>32||pwd>63||key<5||key>175||memchr(buf+2,0,len-2))return false;
    char *token=(char*)buf+2+ssid+pwd;
    for(int i=0;i<key;i++)if(token[i]<'!'||token[i]>'~')return false;
    buf[1]=ssid;
    int n=1+ssid+pwd;
    if(nvs_set_blob(settings,"wifi",buf+1,n)!=ESP_OK||
       nvs_set_str(settings,"api",token)!=ESP_OK||nvs_commit(settings)!=ESP_OK)return false;
    return join_ap(buf+1,n)=='w';
}
static bool network_ready(void){
    unsigned char network[97];
    size_t n=sizeof network;
    if(!settings||nvs_get_blob(settings,"wifi",network,&n)!=ESP_OK){
        msg('!',"请先在连接设置中写入设备配置");return false;
    }
    wifi_ap_record_t ap;
    esp_netif_ip_info_t ip={0};
    for(int i=0;i<220;i++){
        if(esp_wifi_sta_get_ap_info(&ap)==ESP_OK&&esp_netif_get_ip_info(sta,&ip)==ESP_OK&&ip.ip.addr)break;
        if(i==0&&esp_wifi_sta_get_ap_info(&ap)!=ESP_OK)esp_wifi_connect();
        // 已关联但迟迟没有租约时，重新关联以重启 DHCP。
        if(i==105){
            esp_wifi_disconnect();
            vTaskDelay(pdMS_TO_TICKS(250));
            esp_wifi_connect();
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if(!ip.ip.addr){msg('!',"WiFi DHCP");return false;}
    for(int i=0;i<200&&!synced;i++)vTaskDelay(pdMS_TO_TICKS(100));
    if(!synced){msg('!',"设备尚未完成 SNTP 校时，请检查网络 UDP 123");return false;}
    char addr[24];snprintf(addr,sizeof addr,IPSTR,IP2STR(&ip.ip));
    msg('W',addr);return true;
}
static bool authorize(void){
    if(!settings||!synced)return false;
    size_t n=sizeof auth-7;
    memcpy(auth,"Bearer ",7);
    return nvs_get_str(settings,"api",auth+7,&n)==ESP_OK;
}
static const char *voice_id(void){
    uint8_t id=0;
    return nvs_get_u8(db,"voice",&id)==ESP_OK&&id?"tide":"stella";
}
static bool set_voice(const char *v){
    if(!v||(strcmp(v,"tide")&&strcmp(v,"stella")))return false;
    return nvs_set_u8(db,"voice",!strcmp(v,"tide"))==ESP_OK&&nvs_commit(db)==ESP_OK;
}
bool device_temperature(float *c){
    static temperature_sensor_handle_t sensor;
    if(!sensor){
        temperature_sensor_config_t cfg=TEMPERATURE_SENSOR_CONFIG_DEFAULT(10,80);
        if(temperature_sensor_install(&cfg,&sensor)!=ESP_OK)return false;
    }
    if(temperature_sensor_enable(sensor)!=ESP_OK)return false;
    bool ok=temperature_sensor_get_celsius(sensor,c)==ESP_OK;
    temperature_sensor_disable(sensor);
    return ok;
}
bool device_time(struct tm *now){
    time_t t=time(NULL);
    return synced&&localtime_r(&t,now)!=NULL;
}
static void describe_device(char *out,size_t len){
    char stamp[64]="未同步",temp[24]="不可用",signal[48]="未连接";
    struct tm now;
    if(device_time(&now)){
        strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M:%S %a UTC+8",&now);
    }
    float c;
    if(device_temperature(&c))snprintf(temp,sizeof temp,"%.1f C",c);
    wifi_ap_record_t ap;
    esp_netif_ip_info_t ip={0};
    if(sta&&esp_wifi_sta_get_ap_info(&ap)==ESP_OK&&esp_netif_get_ip_info(sta,&ip)==ESP_OK&&ip.ip.addr)
        snprintf(signal,sizeof signal,IPSTR" %d dBm",IP2STR(&ip.ip),ap.rssi);
    uint32_t flash=0;
    esp_flash_get_size(NULL,&flash);
    snprintf(out,len,"ESP32-C3 · %s · 芯片温度 %s（非室温） · WiFi %s · 空闲堆 %u B · 开机 %lld s · CPU %d MHz · Flash %u MiB · 音色 %s",
        stamp,temp,signal,(unsigned)esp_get_free_heap_size(),esp_timer_get_time()/1000000,
        CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,(unsigned)(flash>>20),voice_id());
}
