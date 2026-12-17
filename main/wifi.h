#include "esp_wifi.h"
#include "esp_event.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"

static esp_netif_t *sta;
static void wifi_start(void){
    if(sta)return;
    ESP_ERROR_CHECK(nvs_flash_init());
    esp_netif_init();
    esp_event_loop_create_default();
    sta=esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg=WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_start();
    esp_wifi_set_bandwidth(WIFI_IF_STA,WIFI_BW_HT20);
    esp_wifi_set_ps(WIFI_PS_NONE);
}
static char join_ap(unsigned char *data,int n){
    if(n<2||!data[0]||data[0]>32||n-1-data[0]>63||n<=data[0])return '!';
    wifi_start();
    wifi_config_t cfg={0};
    // 同名热点较多时比较所有信道，避免锁在先扫描到的弱信号上。
    cfg.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method=WIFI_CONNECT_AP_BY_SIGNAL;
    memcpy(cfg.sta.ssid,data+1,data[0]);
    memcpy(cfg.sta.password,data+1+data[0],n-1-data[0]);
    wifi_config_t old={0};
    wifi_ap_record_t ap;
    esp_wifi_get_config(WIFI_IF_STA,&old);
    if(!memcmp(old.sta.ssid,cfg.sta.ssid,32)&&!memcmp(old.sta.password,cfg.sta.password,64)&&esp_wifi_sta_get_ap_info(&ap)==ESP_OK)return 'w';
    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA,&cfg);
    esp_wifi_connect();
    return 'w';
}
