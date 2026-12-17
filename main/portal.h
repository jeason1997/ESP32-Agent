#pragma once
static esp_netif_t *hotspot;
static int dns_fd=-1;
static int64_t retry_at,open_at,close_at,check_at,trial_end;
static uint8_t trial[274];
static int trial_len;
static char result_ip[32]="等待配置";
static bool online(void){
    esp_netif_ip_info_t info;
    wifi_ap_record_t rec;
    local_ip.addr=0;
    if(esp_wifi_sta_get_ap_info(&rec)==ESP_OK&&esp_netif_get_ip_info(sta,&info)==ESP_OK)
        local_ip=info.ip;
    return local_ip.addr!=0;
}
static void enable_portal(void){
    close_at=esp_timer_get_time()+180000000;
    if(dns_fd>=0||!settings||!*access_code)return;
    if(!hotspot)hotspot=esp_netif_create_default_wifi_ap();
    if(!hotspot)return;
    strcpy(result_ip,"等待配置");
    wifi_config_t ap={0};
    strcpy((char*)ap.ap.ssid,ssid_ap);
    strcpy((char*)ap.ap.password,access_code);
    ap.ap.max_connection=3;
    ap.ap.authmode=WIFI_AUTH_WPA2_PSK;
    if(esp_wifi_set_mode(WIFI_MODE_APSTA)!=ESP_OK||esp_wifi_set_config(WIFI_IF_AP,&ap)!=ESP_OK){
        esp_wifi_set_mode(WIFI_MODE_STA);return;
    }
    for(int i=0;i<20&&!esp_netif_is_netif_up(hotspot);i++)vTaskDelay(pdMS_TO_TICKS(25));
    esp_netif_dhcps_stop(hotspot);
    esp_netif_dns_info_t dns={0};
    dns.ip.u_addr.ip4.addr=inet_addr("192.168.4.1");
    dns.ip.type=ESP_IPADDR_TYPE_V4;
    uint8_t offer=2;
    esp_netif_dhcps_option(hotspot,ESP_NETIF_OP_SET,ESP_NETIF_DOMAIN_NAME_SERVER,&offer,sizeof offer);
    esp_netif_set_dns_info(hotspot,ESP_NETIF_DNS_MAIN,&dns);
    esp_netif_dhcps_start(hotspot);
    dns_fd=bind_port(SOCK_DGRAM,53);
    if(dns_fd<0)esp_wifi_set_mode(WIFI_MODE_STA);
}
// 只应答配网网段的单问题查询，忽略压缩指针和附加记录。
static void answer_dns(void){
    uint8_t q[528];
    struct sockaddr_in src;socklen_t len=sizeof src;
    int n=recvfrom(dns_fd,q,512,0,(void*)&src,&len);
    if(n<17||(ntohl(src.sin_addr.s_addr)>>8)!=0xc0a804||q[2]&128||q[4]||q[5]!=1)return;
    int i=12;
    while(i<n&&q[i]){if(q[i]>63)return;i+=1+q[i];}
    if(i+5>n)return;
    bool a=q[i+1]==0&&q[i+2]==1;
    q[2]=0x81;q[3]=0x80;memset(q+6,0,6);q[7]=a;
    uint8_t ans[]={192,12,0,1,0,1,0,0,0,0,0,4,192,168,4,1};
    i+=5;
    if(a){memcpy(q+i,ans,sizeof ans);i+=sizeof ans;}
    sendto(dns_fd,q,i,0,(void*)&src,len);
}
static bool portal_ready(void){
    esp_netif_dhcp_status_t status;
    esp_netif_ip_info_t addr;
    wifi_config_t conf;
    return hotspot&&dns_fd>=0&&listener>=0&&esp_netif_is_netif_up(hotspot)&&
        esp_netif_get_ip_info(hotspot,&addr)==ESP_OK&&addr.ip.addr==inet_addr("192.168.4.1")&&
        esp_netif_dhcps_get_status(hotspot,&status)==ESP_OK&&status==ESP_NETIF_DHCP_STARTED&&
        esp_wifi_get_config(WIFI_IF_AP,&conf)==ESP_OK&&conf.ap.authmode==WIFI_AUTH_WPA2_PSK&&
        !strcmp((char*)conf.ap.ssid,ssid_ap);
}
static void portal_start(void){
    size_t n=sizeof access_code;
    if(nvs_get_str(settings,"web_pass",access_code,&n)!=ESP_OK){
        uint8_t randbytes[6];esp_fill_random(randbytes,6);
        for(int i=0;i<6;i++)snprintf(access_code+2*i,3,"%02x",randbytes[i]);
        if(nvs_set_str(settings,"web_pass",access_code)!=ESP_OK||nvs_commit(settings)!=ESP_OK){
            access_code[0]=0;return;
        }
    }
    uint8_t mac[6];esp_wifi_get_mac(WIFI_IF_STA,mac);
    snprintf(ssid_ap,sizeof ssid_ap,"ESP32-%02X%02X%02X",mac[3],mac[4],mac[5]);
    listener=bind_port(SOCK_STREAM,80);
    n=0;
    open_at=esp_timer_get_time()+15000000;
    retry_at=open_at;
    if(nvs_get_blob(settings,"wifi",NULL,&n)!=ESP_OK||nvs_get_str(settings,"api",NULL,&n)!=ESP_OK)
        enable_portal();
}
static bool stage_config(int n){
    if(trial_len||dns_fd<0)return false;
    if(n<3||n>sizeof trial||!buf[0]||buf[0]>32||buf[1]>63||(buf[1]&&buf[1]<8)||memchr(buf+2,0,n-2))return false;
    int key=n-2-buf[0]-buf[1];
    size_t size=0;
    if(key<5||key>175){
        if(key||nvs_get_str(settings,"api",NULL,&size)!=ESP_OK)return false;
    }
    for(int i=n-key;i<n;i++)if(buf[i]<'!'||buf[i]>'~')return false;
    memcpy(trial,buf,n);
    trial_len=n;
    trial[1]=trial[0];
    trial[0]=n-key-1;
    trial_end=esp_timer_get_time()+25000000;
    strcpy(result_ip,"正在连接");
    memset(trial+n,0,sizeof trial-n);
    esp_wifi_disconnect();
    return join_ap(trial+1,trial[0])=='w';
}
static void poll_network(void){
    int64_t now=esp_timer_get_time();
    if(now<check_at||!settings||!*access_code)return;
    if(listener<0)listener=bind_port(SOCK_STREAM,80);
    check_at=now+400000;
    bool connected=online();
    if(trial_len&&(connected||now>=trial_end)){
        int n=trial[0];
        if(connected&&nvs_set_blob(settings,"wifi",trial+1,n)==ESP_OK&&
           (trial_len==1+n||nvs_set_str(settings,"api",(char*)trial+1+n)==ESP_OK)&&nvs_commit(settings)==ESP_OK){
            snprintf(result_ip,sizeof result_ip,IPSTR,IP2STR(&local_ip));
            close_at=now+45000000;
        }else{
            strcpy(result_ip,"连接失败，请重试");
            size_t old=97;
            if(nvs_get_blob(settings,"wifi",trial,&old)==ESP_OK)join_ap(trial,old);
        }
        memset(trial,0,sizeof trial);trial_len=0;
    }
    if(connected){
        open_at=now+15000000;retry_at=now+3000000;
        if(dns_fd>=0&&now>close_at){
            close(dns_fd);dns_fd=-1;
            esp_wifi_set_mode(WIFI_MODE_STA);
        }
    }else{
        if(now>open_at&&dns_fd<0){enable_portal();close_at=now+45000000;}
        if(now>retry_at){esp_wifi_connect();retry_at=now+12000000;}
    }
}
static int next_command(void){
    poll_network();
    if(ready(dns_fd))answer_dns();
    if(ready(peer)){
        web_active=true;
        return web_receive(buf);
    }
    if(peer>=0&&esp_timer_get_time()-last_io>15000000)disconnect_web();
    if(peer<0&&ready(listener))serve_page();
    if(peer>=0){vTaskDelay(1);return 0;}
    idle_poll=true;
    int f=receive();
    idle_poll=false;
    return f;
}
