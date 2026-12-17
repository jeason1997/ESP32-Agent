#pragma once
#include "esp_partition.h"
#include "esp_random.h"
#include "opus.h"
#include "webrtc/common_audio/vad/include/webrtc_vad.h"
#include "ogg/ogg.h"

// 麦克风每次交付 30 ms，板端合成 60 ms 编码帧。留一帧给编码延迟。
#define MIC_BLOCK 480
#define MIC_FRAME 960
#define MIC_LIMIT 3998
#define MIC_PACKET 216
static const esp_partition_t *store;
static int recorded,erased;
// 单录音任务复用固定工作区，给 Opus 的瞬时栈分配留出余量。
static int16_t pcm[MIC_FRAME];
static unsigned char compressed[MIC_PACKET];
static void clear_recording(void){
    if(store&&erased)esp_partition_erase_range(store,0,erased);
    memset(resp,0,sizeof resp);
    recorded=erased=0;
}
// 前 24 KiB 暂存在 HTTP 缓冲区，长录音只为溢出的页分配 Flash 扇区。
static bool append_audio(const unsigned char *p,int n){
    if(recorded<sizeof resp){
        int room=sizeof resp-recorded;
        int take=n<room?n:room;
        memcpy(resp+recorded,p,take);
        recorded+=take;p+=take;n-=take;
    }
    if(!n)return true;
    int offset=recorded-sizeof resp;
    if(!store||offset+n>store->size)return false;
    int top=(offset+n+4095)&~4095;
    if(top>erased){
        if(esp_partition_erase_range(store,erased,top-erased)!=ESP_OK)return false;
        erased=top;
    }
    if(esp_partition_write(store,offset,p,n)!=ESP_OK)return false;
    recorded+=n;
    return true;
}
static bool send_recording(esp_http_client_handle_t c){
    for(int pos=0;pos<recorded;pos+=2048){
        int n=recorded-pos>2048?2048:recorded-pos;
        const char *src;
        if(pos<sizeof resp)src=resp+pos;
        else{
            if(esp_partition_read(store,pos-sizeof resp,buf,n)!=ESP_OK)return false;
            src=(char*)buf;
        }
        while(n>0){
            int k=esp_http_client_write(c,src,n);
            if(k<=0)return false;
            src+=k;n-=k;
        }
    }
    return recorded>0;
}
static bool packet_in(ogg_stream_state *os,unsigned char *p,int n,int seq,int64_t granule,bool final){
    ogg_packet packet={.packet=p,.bytes=n,.packetno=seq,.granulepos=granule,.b_o_s=seq==0,.e_o_s=final};
    if(ogg_stream_packetin(os,&packet))return false;
    ogg_page page;
    while((seq<2||final)?ogg_stream_flush(os,&page):ogg_stream_pageout(os,&page)){
        if(!append_audio(page.header,page.header_len)||!append_audio(page.body,page.body_len))return false;
    }
    return true;
}
// 约 1.5 秒滑动窗口的低分位作为底噪基准；孤立按键和 VAD 拖尾不能续录。
typedef struct {
    uint16_t energy[50];
    unsigned recent;
    int count,index;
} speech_gate;
static bool confirmed_speech(speech_gate *gate,const int16_t *part,int vad){
    int total=0,mean=0;
    for(int i=0;i<MIC_BLOCK;i++)mean+=part[i];
    mean/=MIC_BLOCK;
    for(int i=0;i<MIC_BLOCK;i++)total+=abs((int)part[i]-mean);
    int level=total/MIC_BLOCK;
    gate->energy[gate->index]=level;
    gate->index=(gate->index+1)%50;
    if(gate->count<50)gate->count++;
    // 直接统计比当前帧低至少约 3 dB 的帧数，避免排序和动态分配。
    int lower=0;
    for(int i=0;i<gate->count;i++)
        if(gate->energy[i]*14+80<level*10)lower++;
    bool candidate=vad&&level>12&&lower>=1+gate->count/7;
    gate->recent=((gate->recent<<1)|candidate)&31;
    return __builtin_popcount(gate->recent)>=3;
}
// 1 默认、2 手动、3 短停顿、4 长停顿。每个输入块为 30 毫秒。
static bool encode_mic(OpusEncoder *encoder,ogg_stream_state *os,int mode,VadInst *vad){
    int quiet=mode==3?40:mode==4?90:60;
    bool automatic=mode!=2;
    opus_int32 delay=0;
    if(opus_encoder_init(encoder,16000,1,OPUS_APPLICATION_AUDIO)!=OPUS_OK||
       opus_encoder_ctl(encoder,OPUS_SET_COMPLEXITY(0))||
       opus_encoder_ctl(encoder,OPUS_SET_BITRATE(16000))||
       opus_encoder_ctl(encoder,OPUS_SET_VBR(1))||
       opus_encoder_ctl(encoder,OPUS_SET_DTX(1))||
       opus_encoder_ctl(encoder,OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE))||
       opus_encoder_ctl(encoder,OPUS_GET_LOOKAHEAD(&delay)))return false;
    // Ogg Opus 的预跳过和页位置使用 48 kHz 时间基。
    unsigned char head[19]={'O','p','u','s','H','e','a','d',1,1,delay*3,(delay*3)>>8,0x80,0x3e};
    unsigned char tags[23]={'O','p','u','s','T','a','g','s',7,0,0,0,'E','S','P','3','2','C','3'};
    if(!packet_in(os,head,sizeof head,0,0,false)||!packet_in(os,tags,sizeof tags,1,0,false))return false;
    speech_gate gate={0};
    int blocks=0,silence=0,frames=0;
    bool started=false;
    bool end=false;
    int64_t cpu=0,worst=0;
    while(true){
        memset(pcm,0,sizeof pcm);
        for(int j=0;j<2&&!end;j++){
            push('U',NULL,0);
            int f=receive();
            if(f==('U'<<16)){end=true;break;}
            if(f!=(('U'<<16)|(MIC_BLOCK*2)))return false;
            int16_t *part=pcm+j*MIC_BLOCK;
            memcpy(part,buf,MIC_BLOCK*2);
            end=++blocks>=MIC_LIMIT;
            if(automatic){
                int speech=WebRtcVad_Process(vad,16000,part,MIC_BLOCK);
                if(speech<0)return false;
                if(confirmed_speech(&gate,part,speech)){
                    started=true;
                    silence=0;
                }else{
                    if(started&&++silence>=quiet)end=true;
                }
                if(!started&&blocks>=267){msg('M',"NO_SPEECH");return false;}
            }
        }
        if(!blocks||(end&&automatic&&!started))return false;
        int64_t start=esp_timer_get_time();
        int n=opus_encode(encoder,pcm,MIC_FRAME,compressed,sizeof compressed);
        int64_t cost=esp_timer_get_time()-start;
        cpu+=cost;
        if(cost>worst)worst=cost;
        if(n<=0)return false;
        int total=blocks*MIC_BLOCK+delay;
        bool final=end&&(frames+1)*MIC_FRAME>=total;
        int pos=final?total:(frames+1)*MIC_FRAME;
        if(!packet_in(os,compressed,n,frames+2,pos*3,final))return false;
        frames++;
        if(final)break;
        if(!(frames%16))vTaskDelay(1);
    }
    char info[144];
    snprintf(info,sizeof info,"MIC %d %d %d %lld %lld %u",blocks*30,recorded,erased,cpu/1000,worst,
             (unsigned)uxTaskGetStackHighWaterMark(NULL));
    msg('M',info);
    return true;
}
static bool capture(int mode){
    store=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x40,"capture");
    recorded=erased=0;
    int bytes=opus_encoder_get_size(1);
    OpusEncoder *encoder=malloc(bytes);
    ogg_stream_state os;
    if(!encoder||ogg_stream_init(&os,(int)esp_random())){
        free(encoder);
        msg('M',"MIC_RAM");
        return false;
    }
    VadInst *vad=NULL;
    bool ok=mode==2||(!WebRtcVad_Create(&vad)&&!WebRtcVad_Init(vad)&&!WebRtcVad_set_mode(vad,1));
    if(ok)ok=encode_mic(encoder,&os,mode,vad);
    if(vad)WebRtcVad_Free(vad);
    memset(pcm,0,sizeof pcm);
    memset(compressed,0,sizeof compressed);
    ogg_stream_clear(&os);
    free(encoder);
    return ok;
}
#ifdef AGENT_DIAGNOSTICS
// 仅隔离测试会话可回读本次测试音频，用于无网络的封装和性能测试。
static void test_capture(int mode){
    if(capture(mode)){
        for(int i=0;i<recorded;i+=2048){
            int n=recorded-i>2048?2048:recorded-i;
            if(i<sizeof resp)push('p',resp+i,n);
            else if(esp_partition_read(store,i-sizeof resp,buf,n)==ESP_OK)push('p',buf,n);
            else{msg('!',"flash read");break;}
        }
        push('E',NULL,0);
    }else msg('!',"capture failed");
    clear_recording();
}
#endif
