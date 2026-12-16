#include "driver/usb_serial_jtag.h"
#include "esp_crc.h"
#include "esp_timer.h"
#include "hal/usb_serial_jtag_ll.h"
#include <string.h>
#include "esp_log.h"
#include "wifi.h"
static unsigned char buf[2049];
static int read_all(void *v,int n){
    unsigned char *p=v;
    while(n){
        int k=usb_serial_jtag_read_bytes(p,n,pdMS_TO_TICKS(2000));
        if(k<=0)return 0;
        p+=k;n-=k;
    }
    return 1;
}
// 每帧以 USB 短包结束，发送期间关闭发送空中断。
static bool ready_to_send(void){
    int64_t t=esp_timer_get_time();
    while(!usb_serial_jtag_ll_txfifo_writable()){
        int64_t elapsed=esp_timer_get_time()-t;
        if(elapsed>1500000)return false;
        if(elapsed>1500)vTaskDelay(1);
    }
    return true;
}
static void send_all(const void *v,int n){
    const unsigned char *p=v;
    while(n>0){
        if(!ready_to_send())return;
        int k=usb_serial_jtag_ll_write_txfifo(p,n>64?64:n);
        if(!k)return;
        p+=k;n-=k;
        usb_serial_jtag_ll_txfifo_flush();
        if(!n&&k==64&&ready_to_send())usb_serial_jtag_ll_txfifo_flush();
    }
}
typedef struct __attribute__((packed)){char magic[2];char op;uint16_t len;uint32_t crc;} frame;

#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "mbedtls/base64.h"
#include "cJSON.h"
#include <sys/time.h>
static char auth[192],encoded[1025];
static char resp[24576] __attribute__((aligned(8)));
static void push(char op,const void *data,int n){
    frame h={{'C','3'},op,n,esp_crc32_le(0,data,n)};
    send_all(&h,sizeof h);
    send_all(data,n);
}
static void msg(char op,const char *s){push(op,s,strlen(s));}
static int receive(void){
    frame h;
    if(!read_all(&h,1)||h.magic[0]!='C'||!read_all(h.magic+1,1)||h.magic[1]!='3')return 0;
    if(!read_all(&h.op,sizeof h-2)||h.len>2048||!read_all(buf,h.len))return 0;
    buf[h.len]=0;
    if(esp_crc32_le(0,buf,h.len)!=h.crc)return 0;
    return (h.op<<16)|h.len;
}
#include <math.h>


// 朗读期间串口只接收固定长度的停止帧，独立存放，不能覆盖音频缓冲。
static bool stopped;
static bool stop_speech(void){
    if(stopped)return true;
    frame h;
    int n=usb_serial_jtag_read_bytes(&h,sizeof h,0);
    if(n>0&&(n==sizeof h||read_all((uint8_t*)&h+n,sizeof h-n))&&
       h.magic[0]=='C'&&h.magic[1]=='3'&&h.op=='X'&&!h.len&&!h.crc)stopped=true;
    return stopped;
}
#include "mic.h"
#include "audio.h"
#include "history.h"
#include "device.h"
#include "speech.h"
static bool write_http(esp_http_client_handle_t c,const char *s){
    int left=strlen(s);
    while(left){
        int n=esp_http_client_write(c,s,left);
        if(n<=0)return false;
        left-=n;s+=n;
    }
    return true;
}
static esp_http_client_handle_t session;
static int64_t last_http;
static bool request(bool audio,const char *a,int photo,const char *tail){
    int64_t started=esp_timer_get_time();
    bool asr=photo==-1;
    esp_http_client_config_t conf={
        .url=asr?"https://api.deepseek.com/v1/tools/asr":audio?"https://api.deepseek.com/v1/tools/tts":"https://api.deepseek.com/chat/completions",
        .method=HTTP_METHOD_POST,.crt_bundle_attach=esp_crt_bundle_attach,
        .timeout_ms=audio?6000:60000,.buffer_size=2048,.buffer_size_tx=1024,
        .disable_auto_redirect=true,.save_client_session=true,.keep_alive_enable=true
    };
    esp_http_client_handle_t c=session;
    bool cold=!c||!last_http||started-last_http>30000000;
    if(c){
        if(cold)esp_http_client_close(c);
        esp_http_client_set_timeout_ms(c,conf.timeout_ms);
        esp_http_client_set_url(c,conf.url);
        esp_http_client_set_method(c,HTTP_METHOD_POST);
    }else c=esp_http_client_init(&conf);
    if(!c){msg('!',"HTTP init");return false;}
    esp_http_client_set_header(c,"Authorization",auth);
    esp_http_client_set_header(c,"Content-Type",asr?"multipart/form-data; boundary=c3mic29":"application/json");
    const char *err="TLS / WiFi";
    char detail[100];
    int used=0;
    audio_state sound={0};
    if(cold)msg('M',"TLS");
    esp_err_t rc=esp_http_client_open(c,strlen(a)+strlen(tail)+(asr?recorded:4*((photo+2)/3)));
    if(audio&&stop_speech())goto done;
    if(rc!=ESP_OK&&!cold){
        esp_http_client_close(c);
        rc=esp_http_client_open(c,strlen(a)+strlen(tail)+(asr?recorded:4*((photo+2)/3)));
    }
    if(rc!=ESP_OK){
        int tls=0,flags=0;
        esp_err_t code=esp_http_client_get_and_clear_last_tls_error(c,&tls,&flags);
        snprintf(detail,sizeof detail,"TLS %x / %x / %x / %x",rc,code,tls,flags);
        err=detail;goto done;
    }
    wifi_ap_record_t ap={0};
    esp_wifi_sta_get_ap_info(&ap);
    metric(cold?"connect":"reuse",started,ap.rssi);
    err="HTTP upload";
    if(!write_http(c,a))goto done;
    if(asr&&!send_recording(c))goto done;
    int batch=0;
    while(photo>0){
        push('I',NULL,0);
        int f=receive(),n=f&65535;
        if((f>>16)!='I'||n!=(photo>768?768:photo)){err="JPEG USB";goto done;}
        size_t len;
        if(mbedtls_base64_encode((unsigned char*)encoded,sizeof encoded,&len,buf,n))goto done;
        encoded[len]=0;
        memcpy(resp+batch,encoded,len);
        batch+=len;photo-=n;
        if(batch==4096||!photo){
            resp[batch]=0;
            if(!write_http(c,resp))goto done;
            batch=0;
        }
    }
    if(!write_http(c,tail))goto done;
    msg('M',"HTTP");
    esp_http_client_fetch_headers(c);
    int status=esp_http_client_get_status_code(c);
    if(status!=200){
        snprintf(detail,sizeof detail,"%s HTTP %d",asr?"ASR":audio?"TTS":"Flash",status);
        err=detail;goto done;
    }
    msg('M',"DATA");
    while(!esp_http_client_is_complete_data_received(c)){
        if(audio&&stop_speech())goto done;
        int64_t start=esp_timer_get_time();
        int n=esp_http_client_read(c,(char*)buf,2048);
        int64_t dt=esp_timer_get_time()-start;
        sound.read_us+=dt;
        if(used && dt>sound.worst)sound.worst=dt;
        if(n<=0){
            if(esp_http_client_is_complete_data_received(c))break;
            err="HTTP incomplete";goto done;
        }
        if(audio){
            if(!feed_audio(&sound,n)){err="audio cache";goto done;}
        }
        else{
            if(used+n>=sizeof resp){err="Flash response too long";goto done;}
            memcpy(resp+used,buf,n);
        }
        used+=n;
    }
    if(audio){
        if(!flush_audio(&sound)){err="audio read";goto done;}
        snprintf(detail,sizeof detail,"PCM %d %lld %lld %lld",used,sound.read_us/1000,sound.usb_us/1000,sound.worst/1000);
        msg('M',detail);
    }else resp[used]=0;
    err=used?NULL:"empty response";
done:
    if(sound.part&&sound.erased)esp_partition_erase_range(sound.part,0,sound.erased);
    esp_http_client_delete_header(c,"Authorization");
    if(err)esp_http_client_close(c);
    session=c;
    last_http=err?0:esp_timer_get_time();
    if(err&&!(audio&&stopped))msg('!',err);
    return !err;
}
static char *quote(const char *s){
    cJSON *obj=cJSON_CreateString(s);
    char *q=cJSON_PrintUnformatted(obj);
    cJSON_Delete(obj);
    return q;
}
#include "program.h"
bool run_io(const char *code,char *out,size_t cap);
#include "tools.h"
static void listen_and_ask(char mode,int photo){
    if(session){esp_http_client_close(session);last_http=0;}
    bool ok=capture(buf[4]);
    if(ok){
        msg('M',"ASR");
        ok=request(false,"--c3mic29\r\nContent-Disposition: form-data; name=\"file\"; filename=\"in.ogg\"\r\nContent-Type: audio/ogg\r\n\r\n",-1,"\r\n--c3mic29--\r\n");
    }else msg('!',"未收到有效录音，请在录音就绪后说话");
    cJSON *root=ok?cJSON_Parse(resp):NULL;
    clear_recording();
    if(!ok)return;
    char *text=cJSON_GetStringValue(cJSON_GetObjectItem(root,"text"));
    if(text&&*text){msg('V',text);ask(mode,photo,text);}
    else msg('!',"ASR empty");
    cJSON_Delete(root);
}

void app_main(void){
    usb_serial_jtag_driver_config_t cfg={.tx_buffer_size=256,.rx_buffer_size=4096};
    ESP_ERROR_CHECK(usb_serial_jtag_driver_install(&cfg));
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK & ~USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);
    esp_log_level_set("*",ESP_LOG_NONE);
    bool storage=nvs_flash_init_partition("dialog")==ESP_OK;

    if(storage)start_device();
    for(;;){
        int f=receive(),n=f&65535;
        char op=f>>16;
        if(!op)continue;
        if(op=='X')continue;
        if(op=='Z'&&db&&pending_reply&&!n){
            stopped=false;
            if(authorize())speak_reply(pending_reply);
            else msg('!',"语音服务未就绪");
            memset(auth,0,sizeof auth);
            free(pending_reply);pending_reply=NULL;
            push('E',NULL,0);
            continue;
        }
        free(pending_reply);pending_reply=NULL;
        if(op=='H'){
            memset(auth,0,sizeof auth);
            if(storage&&open_dialog(n==4&&!memcmp(buf,"test",4)))msg('H',"C3-9");
            else msg('!',"dialog storage unavailable");
            continue;
        }
        if(!db){msg('!',"hello required");continue;}
        if(op=='T'&&testing&&n){
            bool ok=run_io((char*)buf,resp,sizeof resp);
            msg(ok?'T':'!',resp);continue;
        }
        if(op=='B'&&testing&&n<=1){test_capture(n?buf[0]:2);continue;}
        if(op=='J'){restore();continue;}
        if(op=='L'||op=='Y'){offline_program(op=='Y',n);continue;}
        if(op=='N'){if(reset_dialog())msg('N',"OK");else msg('!',"clear failed");continue;}
        if(op=='G'){
            uint16_t dims[2];
            memcpy(dims,buf,sizeof dims);
            if(n!=4||!valid_size(dims[0],dims[1])){msg('!',"screen dimensions");continue;}
            screen_w=dims[0];screen_h=dims[1];
            push('G',dims,4);continue;
        }
        if(op=='C'){
            bool ok=provision(n);
            memset(buf,0,sizeof buf);
            if(ok)msg('C',"OK");else msg('!',"配置无效或存储失败");
        }else if(op=='W'&&!n){
            network_ready();
        }else if(op=='O'){
            char status[384];
            describe_device(status,sizeof status);
            msg('O',status);
        }else if(op=='V'){
            if(n&&(!set_voice((char*)buf))){msg('!',"无效音色");continue;}
            msg('V',voice_id());
        }else if((op=='Q'||op=='D')&&n>4){
            if(!authorize()){msg('!',"请检查设备配置及校时状态");continue;}
            uint32_t len;memcpy(&len,buf,4);
            if(len<=4*1024*1024){
                if(n==5&&buf[4]>=1&&buf[4]<=4)listen_and_ask(op,len);
                else ask(op,len,(char*)buf+4);
            }else msg('!',"invalid image size");

            memset(auth,0,sizeof auth);
        }else msg('!',"不支持的命令");
    }
}
