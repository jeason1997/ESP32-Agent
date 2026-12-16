#pragma once
#include "esp_transport_ssl.h"
#include "esp_transport_ws.h"
#include "opus.h"
#include "esp_heap_caps.h"

static esp_transport_handle_t voice_tls;
static bool ticket;
static bool ws_text(esp_transport_handle_t ws,char *s){
    int n=strlen(s);
    return esp_transport_ws_send_raw(ws,WS_TRANSPORT_OPCODES_TEXT|WS_TRANSPORT_OPCODES_FIN,s,n,5000)==n;
}
static void metric(const char *stage,int64_t start,int bytes){
    char message[112];
    snprintf(message,sizeof message,"STAT %s %lld %d %u %u",stage,(esp_timer_get_time()-start)/1000,bytes,
        (unsigned)esp_get_free_heap_size(),(unsigned)uxTaskGetStackHighWaterMark(NULL));
    msg('M',message);
}
// 板端解码后输出 PCM，后续可将 USB 输出换为 I2S。
static bool opus_play(const char *quoted){
    int64_t begin=esp_timer_get_time();
    int decoder_bytes=opus_decoder_get_size(1);
    metric("opus",begin,decoder_bytes);
    if(decoder_bytes>sizeof resp)return false;
    if(!voice_tls){
        voice_tls=esp_transport_ssl_init();
        if(!voice_tls)return false;
        esp_transport_ssl_crt_bundle_attach(voice_tls,esp_crt_bundle_attach);
    }
    if(ticket)esp_transport_ssl_session_ticket_operation(voice_tls,ESP_TRANSPORT_SESSION_TICKET_USE);
    esp_transport_handle_t ws=esp_transport_ws_init(voice_tls);
    if(!ws)return false;
    char path[96];
    snprintf(path,sizeof path,"/v1/tools/tts?format=opus&voice_id=%s",voice_id());
    esp_transport_ws_config_t cfg={.ws_path=path,.auth=auth};
    char *event=NULL;
    int count=0,compressed=0;
    int64_t cpu=0;
    bool ok=false;
    if(esp_transport_ws_set_config(ws,&cfg)!=ESP_OK)goto finish;
    if(esp_transport_connect(ws,"api.deepseek.com",443,7000)<0){
        metric("wsfail",begin,esp_transport_ws_get_upgrade_request_status(ws));
        goto finish;
    }
    if(stop_speech())goto finish;
    ticket=esp_transport_ssl_session_ticket_operation(voice_tls,ESP_TRANSPORT_SESSION_TICKET_SAVE)==ESP_OK;
    metric("wss",begin,ticket);
    if(asprintf(&event,"{\"event\":\"text\",\"text\":%s}",quoted)<0)goto finish;
    char end[]="{\"event\":\"finish_text\"}";
    if(!ws_text(ws,event)||!ws_text(ws,end))goto finish;
    free(event);event=NULL;
    OpusDecoder *decoder=(OpusDecoder*)resp;
    if(opus_decoder_init(decoder,24000,1)!=OPUS_OK)goto finish;
    int16_t pcm[2880];
    int64_t last=esp_timer_get_time();
    while(esp_timer_get_time()-last<12000000){
        if(stop_speech())break;
        int ready=esp_transport_poll_read(ws,150);
        if(ready<0)break;
        if(!ready)continue;
        int n=esp_transport_read(ws,(char*)buf,sizeof buf-1,5000);
        if(n<0)break;
        if(!n)continue;
        last=esp_timer_get_time();
        int len=esp_transport_ws_get_read_payload_len(ws);
        if(len>sizeof buf-1||!esp_transport_ws_get_fin_flag(ws))break;
        while(n<len){
            int more=esp_transport_read(ws,(char*)buf+n,len-n,5000);
            if(more<=0)goto finish;
            n+=more;
        }
        int type=esp_transport_ws_get_read_opcode(ws);
        if(type==WS_TRANSPORT_OPCODES_TEXT){
            buf[n]=0;
            cJSON *json=cJSON_Parse((char*)buf);
            char *code=cJSON_GetStringValue(cJSON_GetObjectItem(json,"code"));
            ok=code&&!strcmp(code,"success")&&count;
            cJSON_Delete(json);
            break;
        }
        if(type!=WS_TRANSPORT_OPCODES_BINARY)break;
        int64_t t=esp_timer_get_time();
        int frames=opus_decode(decoder,buf,n,pcm,2880,0);
        cpu+=esp_timer_get_time()-t;
        if(frames<=0){metric("decode_error",begin,frames);break;}
        if(!count)metric("first",begin,n);
        count+=frames;
        compressed+=n;
        push('A',pcm,frames*2);
    }
finish:
    free(event);
    esp_transport_close(ws);
    esp_transport_destroy(ws);
    if(stop_speech())return true;
    metric("wire",begin,compressed);
    if(count){
        char line[90];
        snprintf(line,sizeof line,"OPUS %d %d %lld",count,compressed,cpu/1000);
        msg('M',line);
        if(!ok)msg('!',"Opus stream incomplete");
        return true;
    }
    return false;
}
