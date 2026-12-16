#pragma once
#include "schema.h"
#define CHAT_HEAD "{\"model\":\"deepseek-flash\",\"thinking\":{\"type\":\"disabled\"},"
#define RULES "你是DeepSeek。结合历史简短中文回复，没接入实时天气。用户要图、动画或修改上图必须调用run_lua，不能以文字代替。仅问原理、代码时不执行。明确尺寸优先，默认用当前屏幕，修改时沿用上图尺寸。背景与主体要有对比。不能访问文件、网络、时间或硬件。设备实时状态用get_device_status。"
static cJSON *assistant_message(cJSON *root){
    cJSON *choice=cJSON_GetArrayItem(cJSON_GetObjectItem(root,"choices"),0);
    return cJSON_GetObjectItem(choice,"message");
}
static const char *field(cJSON *obj,const char *key){
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj,key));
}
static bool execute_tool(const char *name,const char *raw,char *result,size_t cap,bool *image){
    snprintf(result,cap,"Invalid function or arguments");
    if(!raw||strlen(raw)>6500||strstr(raw,"\\u0000"))return false;
    cJSON *args=cJSON_ParseWithOpts(raw,NULL,true);
    bool ok=false;
    if(!cJSON_IsObject(args))goto done;
    if(!strcmp(name,"get_device_status")&&!cJSON_GetArraySize(args)){
        wifi_ap_record_t ap={0};
        if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK)goto done;
        snprintf(result,cap,"ESP32-C3: RSSI %d dBm, free heap %u bytes, uptime %lld seconds",
            ap.rssi,(unsigned)esp_get_free_heap_size(),esp_timer_get_time()/1000000);
        msg('M',"DEVICE");
        ok=true;
    }else if(!strcmp(name,"run_lua")){
        cJSON *w=cJSON_GetObjectItemCaseSensitive(args,"width"),*h=cJSON_GetObjectItemCaseSensitive(args,"height");
        const char *code=field(args,"code");
        snprintf(result,cap,"Expected width,height (1..1024), code (1..4096 UTF-8 bytes)");
        if(!cJSON_IsNumber(w)||!cJSON_IsNumber(h)||w->valuedouble!=w->valueint||h->valuedouble!=h->valueint||
           !valid_size(w->valueint,h->valueint)||!code||!*code||strlen(code)>SCRIPT_MAX||cJSON_GetArraySize(args)!=3)goto done;
        program_t *p=calloc(1,sizeof(*p));
        if(!p){snprintf(result,cap,"RAM");goto done;}
        p->w=w->valueint;p->h=h->valueint;
        strcpy(p->code,code);
        cJSON_Delete(args);args=NULL;
        msg('M',"LUA");
        ok=run_program(p,true,result,cap);
        *image=ok;
        free(p);
    }
done:
    cJSON_Delete(args);
    return ok;
}
static char *chat(const char *past,const char *q,int photo,char mode,bool *image){
    bool forced=mode=='D';
    char *body=NULL;
    asprintf(&body,CHAT_HEAD "\"max_tokens\":2400,\"tools\":%s,\"tool_choice\":\"%s\","
        "\"messages\":[{\"role\":\"system\",\"content\":\"" RULES "当前屏幕%d×%d。%s\"},%s{\"role\":\"user\",\"content\":%s%s%s",
        forced?ART_TOOLS:TOOLS,forced?"required":"auto",screen_w,screen_h,forced?"这次必须绘图。":"",
        past,q&&photo?"[{\"type\":\"text\",\"text\":":"",q,
        photo?"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,":"}]}");
    for(int step=0;step<3&&body;step++){
        bool ok=request(false,body,step?0:photo,(!step&&photo)?"\"}}]}]}":"");
        free(body);body=NULL;
        if(!ok)return NULL;
        cJSON *root=cJSON_Parse(resp),*m=assistant_message(root);
        cJSON *calls=cJSON_GetObjectItem(m,"tool_calls");
        if(!cJSON_GetArraySize(calls)){
            const char *text=field(m,"content");
            char *reply=text&&*text?strdup(text):NULL;
            cJSON_Delete(root);
            return reply;
        }
        cJSON *call=cJSON_GetArrayItem(calls,0),*fn=cJSON_GetObjectItem(call,"function");
        const char *id=field(call,"id"),*name=field(fn,"name"),*type=field(call,"type");
        if(step==2||!cJSON_IsArray(calls)||cJSON_GetArraySize(calls)!=1||!id||!*id||strlen(id)>160||
           !type||strcmp(type,"function")||!name||((forced||step)&&strcmp(name,"run_lua"))){
            cJSON_Delete(root);return NULL;
        }
        char result[192];
        bool executed=execute_tool(name,field(fn,"arguments"),result,sizeof result,image);
        bool repair=!executed&&!step&&!strcmp(name,"run_lua");
        if(repair)msg('M',"REPAIR");
        // 仅允许一次携带真实错误信息的重试。成功后不再开放工具。
        char *encoded=cJSON_PrintUnformatted(calls),*qid=quote(id),*output=quote(result);
        cJSON_Delete(root);
        if(encoded&&qid&&output)asprintf(&body,CHAT_HEAD "\"max_tokens\":%d,%s"
            "\"messages\":[{\"role\":\"system\",\"content\":\"%s\"},"
            "%s{\"role\":\"user\",\"content\":%s},{\"role\":\"assistant\",\"content\":null,\"tool_calls\":%s},"
            "{\"role\":\"tool\",\"tool_call_id\":%s,\"content\":%s}]}",
            repair?2200:160,repair?"\"tools\":" ART_TOOLS ",\"tool_choice\":\"required\",":"",
            repair?"根据报错修正Lua代码后重新调用，简化图形，严格遵守接口。":
            "只根据工具实际结果简短中文回答，失败如实说明，若成功出图简述内容、尺寸和颜色，不要贴代码。",
            past,q,encoded,qid,output);
        free(encoded);free(qid);free(output);
        if(!body)return strdup(result);
    }
    free(body);return NULL;
}
static void ask(char mode,int photo,const char *text){
    char question[1024];
    clip(question,sizeof question,text);
    char *past=context(),*q=quote(text);
    bool image=false;
    char *answer=past&&q?chat(past,q,photo,mode,&image):NULL;
    free(q);free(past);
    if(!answer){msg('!',"No valid response");return;}
    remember(question,answer);
    msg('R',answer);
    if(mode=='T'&&!image){
        char *quoted=quote(answer);
        if(quoted){
            msg('M',"TTS");
            if(!opus_play(quoted)){
                msg('M',"FALLBACK");
                char *tts=NULL;
                if(asprintf(&tts,"{\"format\":\"pcm\",\"text\":%s}",quoted)>0){
                    request(true,tts,0,"");free(tts);
                }
            }
            free(quoted);
        }
    }
    free(answer);
}
