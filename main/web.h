#pragma once
#include <stdatomic.h>
#include "mbedtls/sha1.h"
#include "esp_random.h"
#include "lwip/tcp.h"
#include <strings.h>
extern const uint8_t page_start[] asm("_binary_index_html_gz_start");
extern const uint8_t page_end[] asm("_binary_index_html_gz_end");
static int listener=-1;
static _Atomic int peer=-1;
static bool web_active,from_ap,idle_poll;
static _Atomic bool authorized;
static esp_ip4_addr_t local_ip;
static char access_code[13],ssid_ap[24];
static int64_t last_io;
static int bind_port(int type,int port){
    int s=socket(AF_INET,type,0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    int yes=1;
    if(s<0)return -1;
    setsockopt(s,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    if(bind(s,(void*)&addr,sizeof addr)||(type==SOCK_STREAM&&listen(s,3))){
        close(s);return -1;
    }
    fcntl(s,F_SETFL,O_NONBLOCK);
    return s;
}
static bool ready(int s){
    if(s<0)return false;
    fd_set f;FD_ZERO(&f);FD_SET(s,&f);
    struct timeval now={0};
    return select(s+1,&f,NULL,NULL,&now)>0;
}
static bool transmit(int s,const void *v,int n){
    const uint8_t *p=v;
    while(n>0){
        // 缩短弱信号下单次重传的数据段，避免整页和历史记录同时堵塞。
        int k=send(s,p,n>720?720:n,0);
        if(k<=0)return false;
        p+=k;n-=k;
    }
    return true;
}
static int disconnect_web(void){
    int s=atomic_exchange(&peer,-1);
    if(s>=0)close(s);
    authorized=false;
    return 0;
}
static void web_push(char op,const void *data,int n){
    if(peer<0)return;
    int size=n+1;
    uint8_t h[]={0x82,126,size>>8,size,op};
    int off=size<126?2:0;
    if(off)h[2]=0x82;
    // 将帧头和常见短消息、240 像素扫描行合并发送。
    if(n<=1024){
        uint8_t packet[1029];
        memcpy(packet,h+off,5-off);
        if(n)memcpy(packet+5-off,data,n);
        if(!transmit(peer,packet,n+5-off))disconnect_web();
    }else if(size>=65536||!transmit(peer,h+off,5-off)||!transmit(peer,data,n))disconnect_web();
}
static bool exact(uint8_t *p,int n){
    while(n){
        int r=recv(peer,p,n,0);
        if(r<=0)return false;
        p+=r;n-=r;
    }
    return true;
}
// 浏览器每个二进制消息只承载一个命令。中止帧使用独立缓冲。
static int read_ws(uint8_t *dst,int limit){
    uint8_t h[8],mask[4];
    if(peer<0||!exact(h,2)||!(h[1]&128))return disconnect_web();
    int n=h[1]&127;
    if(h[0]==0x88){
        uint8_t tail[129];
        if(n>125||!exact(tail,n+4))return disconnect_web();
        transmit(peer,"\x88\x00",2);
        return disconnect_web();
    }
    if(n==126){
        if(!exact(h+2,2))return disconnect_web();
        n=h[2]*256+h[3];
    }else if(n==127)return disconnect_web();
    if(h[0]!=0x82||n<1||n>limit+1||!exact(mask,4)||!exact(h+4,1)||!exact(dst,n-1))
        return disconnect_web();
    for(int i=0;i<n-1;i++)dst[i]^=mask[(i+1)%4];
    dst[n-1]=0;
    last_io=esp_timer_get_time();
    return ((h[4]^mask[0])<<16)|(n-1);
}
static int web_receive(uint8_t *p){return read_ws(p,2048);}
static bool web_stop(char op){
    uint8_t tmp[1];
    if(peer<0)return true;
    if(!ready(peer))return false;
    int f=read_ws(tmp,0);
    return !f||f==(op<<16);
}
static bool http_field(const char *req,const char *key,char *value,size_t capacity){
    size_t len=strlen(key);
    const char *p=req;
    while((p=strstr(p,"\r\n"))){
        p+=2;
        if(strncasecmp(p,key,len)||p[len]!=':')continue;
        p+=len+1;
        while(*p==' ')p++;
        const char *end=strstr(p,"\r\n");
        if(!end||end-p>=capacity)return false;
        memcpy(value,p,end-p);value[end-p]=0;
        return true;
    }
    return false;
}
static void serve_page(void){
    struct sockaddr_in address;
    socklen_t len=sizeof address;
    int s=accept(listener,(void*)&address,&len);
    if(s<0)return;
    struct timeval tv={1,0};
    fcntl(s,F_SETFL,0);
    int low_latency=1;
    setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&low_latency,sizeof low_latency);
    setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
    tv.tv_sec=8;
    setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
    if(getsockname(s,(void*)&address,&len))goto done;
    bool ap=address.sin_addr.s_addr==inet_addr("192.168.4.1")&&local_ip.addr!=address.sin_addr.s_addr;
    char req[3072],host[80],ip[20],origin[100],key[80],out[512];
    inet_ntoa_r(address.sin_addr,ip,sizeof ip);
    int used=0;
    while(used<sizeof req-1){
        int k=recv(s,req+used,sizeof req-1-used,0);
        if(k<=0)goto done;
        used+=k;req[used]=0;
        if(strstr(req,"\r\n\r\n"))break;
    }
    if(strncmp(req,"GET ",4)||!http_field(req,"Host",host,sizeof host))goto done;
    bool valid=!strcmp(ip,host)||!strcmp(host,"127.0.0.1:8765");
    if(valid&&!strncmp(req,"GET /ws ",8)){
        snprintf(out,sizeof out,"http://%s",host);
        if(peer>=0||!http_field(req,"Origin",origin,sizeof origin)||strcmp(origin,out)||
            !http_field(req,"Sec-WebSocket-Key",key,sizeof key)||strlen(key)!=24){
            const char *deny="HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n";
            transmit(s,deny,strlen(deny));goto done;
        }
        strcat(key,"258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
        unsigned char digest[20],encoded_key[32];size_t count;
        if(mbedtls_sha1((uint8_t*)key,strlen(key),digest)||
           mbedtls_base64_encode(encoded_key,sizeof encoded_key,&count,digest,sizeof digest))goto done;
        snprintf(out,sizeof out,"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n",encoded_key);
        if(!transmit(s,out,strlen(out)))goto done;
        tv.tv_sec=8;
        setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof tv);
        setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof tv);
        int one=1;setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&one,sizeof one);
        peer=s;from_ap=ap;authorized=false;last_io=esp_timer_get_time();return;
    }
    if(valid&&((!ap&&(!strncmp(req,"GET / ",6)||!strncmp(req,"GET /?",6)))||
               (ap&&!strncmp(req,"GET /setup ",11)))){
        snprintf(out,sizeof out,"HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Encoding: gzip\r\nContent-Length: %d\r\nX-Frame-Options: DENY\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",(int)(page_end-page_start));
        if(transmit(s,out,strlen(out)))transmit(s,page_start,page_end-page_start);
    }else{
        const char *r=ap?"HTTP/1.1 302 Found\r\nLocation: http://192.168.4.1/setup\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n":"HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n";
        transmit(s,r,strlen(r));
    }
done:
    close(s);
}
