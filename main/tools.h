#pragma once
#include "schema.h"
#include "preview.h"
#define CHAT_HEAD "{\"model\":\"deepseek-flash\",\"thinking\":{\"type\":\"disabled\"},"
#define RULES "你是DeepSeek。直接、简短地回答当前问题。仅在本轮确有承接关系时参考历史。不要主动引入无关话题、推销功能或追加建议。历史是旧记录，重复请求也必须重新调用工具！开关灯等用run_io，读ADC用return adc(p)，总线先io_help，改图用recall_drawing。禁止编造执行结果。一次只调用一个工具。"
static cJSON *assistant_message(cJSON *root){
    cJSON *choice=cJSON_GetArrayItem(cJSON_GetObjectItem(root,"choices"),0);
    return cJSON_GetObjectItem(choice,"message");
}
static const char *field(cJSON *obj,const char *key){
    return cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj,key));
}
static bool io_help(const char *modules,char *out,size_t cap){
    if(!modules||strlen(modules)>80)return false;
    const char *docs[][2]={
        {"gpio","input(pin,pull)设输入并读，-1下拉0浮空1上拉。write返回实际电平。"},
        {"pwm","pwm(pin,Hz,千分比)，1..40000Hz，4通道，release(pin)停止。"},
        {"adc","adc(pin) GPIO0..4 原始12位。"},
        {"i2c","i2c(sda,scl)扫描；i2c(sda,scl,7位地址,发送表,读字节数[,Hz]) 默认100k。"},
        {"spi","spi(clk,mosi,miso,cs,Hz,模式0..3,发送表) 全双工1..64字节，10k..10MHz。"},
        {"uart","uart(tx,rx,baud,发送表,最多接收字节) 8N1，1200..1000000，接收200ms。"},
        {"i2s","i2s(bclk,ws,data,采样率,发送表或读字节数) Philips主机16位立体声小端，4字节整数倍，8..48kHz。"}
    };
    size_t pos=snprintf(out,cap,"仅Lua基础语法，无标准库。一次事务结束释放总线，先释放占用的输出脚。字节表{0..255,...}最多512字节，return一个数字或接收表。");
    bool found=false;
    for(int i=0;i<sizeof docs/sizeof docs[0];i++){
        if(!strcasestr(modules,docs[i][0]))continue;
        pos+=snprintf(out+pos,cap-pos,"%s",docs[i][1]);
        found=true;
    }
    return found;
}
static bool execute_tool(const char *name,const char *raw,char *result,size_t cap,bool *image,bool *preview){
    snprintf(result,cap,"Invalid function or arguments");
    if(!raw||strlen(raw)>SCRIPT_MAX*2+128||strstr(raw,"\\u0000"))return false;
    cJSON *args=cJSON_ParseWithOpts(raw,NULL,true);
    bool ok=false;
    if(!cJSON_IsObject(args))goto done;
    if(!strcmp(name,"prepare_drawing")&&!cJSON_GetArraySize(args)){
        snprintf(result,cap,"屏幕%dx%d，请调用run_lua。",screen_w,screen_h);
        ok=true;
    }else if(!strcmp(name,"io_help")&&cJSON_GetArraySize(args)==1){
        ok=io_help(field(args,"modules"),result,cap);
    }else if(!strcmp(name,"run_io")&&cJSON_GetArraySize(args)==1){
        const char *code=field(args,"code");
        if(!code||!*code||strlen(code)>2048)goto done;
        msg('M',"IO");
        char op[160];
        snprintf(op,sizeof op,"IO Lua %.145s",code);
        msg('M',op);
        ok=run_io(code,result,cap);
        char log[176];
        snprintf(log,sizeof log,"IO %s %.140s",ok?"OK":"ERR",result);
        msg('M',log);
    }else if(!strcmp(name,"get_device_status")&&!cJSON_GetArraySize(args)){
        describe_device(result,cap);
        msg('M',"DEVICE");
        ok=true;
    }else if(!strcmp(name,"set_voice")&&cJSON_GetArraySize(args)==1){
        ok=set_voice(field(args,"voice_id"));
        if(ok){
            snprintf(result,cap,"已保存音色 %s",voice_id());
            msg('v',voice_id());
        }
    }else if(!strcmp(name,"recall_drawing")&&cJSON_GetArraySize(args)<=1){
        program_t *p=malloc(sizeof(*p));
        uint32_t hash=0;
        snprintf(result,cap,"暂无可读取的 AI 绘图，请用户描述画面。");
        if(p&&load_program(p)&&nvs_get_u32(db,"ai_art",&hash)==ESP_OK&&
           (hash==esp_crc32_le(0,(uint8_t*)p,sizeof(*p))||
            (strlen(p->code)<=4096&&hash==esp_crc32_le(0,(uint8_t*)p,4102)))){
            bool inspect=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(args,"inspect"));
            if(inspect)*preview=make_preview(p);
            snprintf(result,cap,"%s%ux%u Lua: %s",inspect&&!*preview?"预览不可用。":"",p->w,p->h,p->code);
            ok=true;
        }
        free(p);
    }else if(!strcmp(name,"run_lua")){
        cJSON *w=cJSON_GetObjectItemCaseSensitive(args,"width"),*h=cJSON_GetObjectItemCaseSensitive(args,"height");
        const char *code=field(args,"code");
        snprintf(result,cap,"Expected width,height (1..1024), code (1..8192 UTF-8 bytes)");
        if(!cJSON_IsNumber(w)||!cJSON_IsNumber(h)||w->valuedouble!=w->valueint||h->valuedouble!=h->valueint||
           !valid_size(w->valueint,h->valueint)||!code||!*code||strlen(code)>SCRIPT_MAX||cJSON_GetArraySize(args)!=3)goto done;
        program_t *p=calloc(1,sizeof(*p));
        if(!p){snprintf(result,cap,"RAM");goto done;}
        p->w=w->valueint;p->h=h->valueint;
        strcpy(p->code,code);
        cJSON_Delete(args);args=NULL;
        msg('M',"LUA");
        ok=run_program(p,true,result,cap);
        if(ok){
            nvs_set_u32(db,"ai_art",esp_crc32_le(0,(uint8_t*)p,sizeof(*p)));
            nvs_commit(db);
        }
        *image=ok;
        free(p);
    }
done:
    cJSON_Delete(args);
    return ok;
}
// 只检查模型对执行结果的声明，不按用户输入关键词路由。
static bool unverified_image(const char *text){
    if(!text)return false;
    const char *lead[]={"好的，","好的！","好，","好啦，","好！","已经","给你","我","已为你","为你","帮你","已帮你","**"};
    for(int i=0;i<sizeof lead/sizeof lead[0];i++)
        if(!strncmp(text,lead[i],strlen(lead[i])))text+=strlen(lead[i]);
    static const char *claims[]={"画好了","画好啦","已画好","画完了","已绘制","绘制完成","绘制好了",
        "已为你画","已帮你画","已生成图片","已生成图像","已完成绘制","已经画好","已画出","图已生成","画好咗","已生成一张"};
    for(int i=0;i<sizeof claims/sizeof claims[0];i++)
        if(strstr(text,claims[i])==text)return true;
    return false;
}
// 只拦截回答中疑似完成的声明，不据此选择引脚或执行操作。
static bool claims_action(const char *text){
    if(unverified_image(text))return true;
    if(!text)return false;
    const char *words[]={"已把","已将","已改成","已修改","改好了","已点亮","已关闭","已打开","已开启","已设置","已熄灭","已读取","已写入","已调整","已切换","实测电平","读回电平"};
    for(int i=0;i<sizeof words/sizeof words[0];i++)if(strstr(text,words[i]))return true;
    return (strcasestr(text,"ADC")||strcasestr(text,"GPIO"))&&
        (strstr(text,"值为")||strstr(text,"读数为")||strstr(text,"电平为"));
}
static char *chat(const char *past,const char *q,int photo,char mode,bool *image){
    bool forced=mode=='D';
    char *body=NULL;
    asprintf(&body,CHAT_HEAD "\"max_tokens\":4608,\"tools\":%s,\"tool_choice\":\"%s\","
        "\"messages\":[{\"role\":\"system\",\"content\":\"" RULES "当前屏幕%d×%d。%s\"},%s{\"role\":\"user\",\"content\":%s%s%s",
        forced?ART_TOOLS:photo?PHOTO_TOOLS:TOOLS,photo&&!forced?"auto":"required",screen_w,screen_h,forced?"这次必须绘图，若明确给出图像宽高则原样填入width和height，否则使用屏幕尺寸。":"",
        past,q&&photo?"[{\"type\":\"text\",\"text\":":"",q,
        photo?"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,":"}]}");
    bool must_draw=forced,io_next=false,retried=false;
    bool checked=false;
    for(int step=0;step<3&&body;step++){
        bool ok=request(false,body,step?0:photo,(!step&&photo)?"\"}}]}]}":"");
        free(body);body=NULL;
        if(!ok)return NULL;
        cJSON *root=cJSON_Parse(resp),*m=assistant_message(root);
        cJSON *calls=cJSON_GetObjectItem(m,"tool_calls");
        if(!cJSON_GetArraySize(calls)){
            const char *text=field(m,"content");
            if(!*image&&(must_draw||unverified_image(text))){
                cJSON_Delete(root);
                if(step>=2||photo||(step&&must_draw))return strdup("本轮未收到新画面，屏幕未更新。");
                msg('M',"DRAW_RETRY");
                must_draw=true;
                asprintf(&body,CHAT_HEAD "\"max_tokens\":4608,\"tools\":" ART_TOOLS ",\"tool_choice\":\"required\","
                    "\"messages\":[{\"role\":\"system\",\"content\":\"请实际调用run_lua绘制，屏幕%d×%d，明确尺寸优先。\"},"
                    "%s{\"role\":\"user\",\"content\":%s}]}",screen_w,screen_h,past,q);
                continue;
            }
            char *reply=text&&*text?strdup(text):NULL;
            cJSON_Delete(root);
            return reply;
        }
        cJSON *call=cJSON_GetArrayItem(calls,0),*fn=cJSON_GetObjectItem(call,"function");
        const char *id=field(call,"id"),*name=field(fn,"name"),*type=field(call,"type");
        if((step==2&&!must_draw)||!cJSON_IsArray(calls)||cJSON_GetArraySize(calls)!=1||!id||!*id||strlen(id)>160||
           !type||strcmp(type,"function")||!name||((forced||step)&&strcmp(name,io_next?"run_io":"run_lua"))||
           (photo&&strcmp(name,"get_device_status")&&strcmp(name,"run_lua")&&strcmp(name,"recall_drawing"))){
            cJSON_Delete(root);return NULL;
        }
        if(!step&&!forced&&!photo&&!strcmp(name,"answer")){
            const char *raw=field(fn,"arguments");
            cJSON *args=raw?cJSON_Parse(raw):NULL;
            const char *text=field(args,"text");
            bool claim=claims_action(text);
            char *reply=!claim&&text&&*text?strdup(text):NULL;
            cJSON_Delete(args);cJSON_Delete(root);
            if(claim){
                if(checked)return strdup("本轮没有执行工具，无法确认操作。");
                checked=true;
                asprintf(&body,CHAT_HEAD "\"max_tokens\":1200,\"tools\":" TOOLS ",\"tool_choice\":\"required\","
                    "\"messages\":[{\"role\":\"system\",\"content\":\"上一条答复缺少实际调用。按本轮用户要求选择工具，未要求操作则只解释，不可编造已执行的结果。屏幕%d×%d。\"},%s{\"role\":\"user\",\"content\":%s}]}",
                    screen_w,screen_h,past,q);
                step=-1;
                continue;
            }
            return reply;
        }
        char result[SCRIPT_MAX+96];
        bool preview=false;
        bool executed=execute_tool(name,field(fn,"arguments"),result,sizeof result,image,&preview);
        if(preview)msg('M',"PREVIEW");
        bool hardware=!strcmp(name,"run_io");
        bool drawing=!strcmp(name,"run_lua");
        if(hardware&&!executed){
            cJSON_Delete(root);
            return strdup("外设指令失败，请查看板端错误。");
        }
        if(drawing&&executed){
            cJSON_Delete(root);
            return strdup("已绘制并显示在屏幕上。");
        }
        if(drawing&&(retried||step==2||strstr(result,"Display did not"))){
            cJSON_Delete(root);
            return strdup("绘图执行失败，未确认新画面。");
        }
        bool repair=!executed&&step<2&&drawing;
        bool prepare=executed&&!strcmp(name,"prepare_drawing");
        io_next=executed&&!strcmp(name,"io_help");
        must_draw=repair||prepare;
        bool recall=executed&&!strcmp(name,"recall_drawing");
        if(recall){
            msg('M',"RECALL");
        }
        if(repair){retried=true;msg('M',"REPAIR");}
        // 仅允许一次携带真实错误信息的重试。成功后不再开放工具。
        char *encoded=cJSON_PrintUnformatted(calls),*qid=quote(id),*output=quote(result);
        cJSON_Delete(root);
        if(encoded&&qid&&output)asprintf(&body,CHAT_HEAD "\"max_tokens\":%d,%s"
            "\"messages\":[{\"role\":\"system\",\"content\":\"%s\"},"
            "%s{\"role\":\"user\",\"content\":%s},{\"role\":\"assistant\",\"content\":null,\"tool_calls\":%s},"
            "{\"role\":\"tool\",\"tool_call_id\":%s,\"content\":%s}%s%s%s]}",
            (must_draw||recall)?4608:io_next?1200:160,io_next?"\"tools\":[" IO_TOOL "],\"tool_choice\":\"auto\",":must_draw?"\"tools\":" ART_TOOLS ",\"tool_choice\":\"required\",":recall?"\"tools\":" ART_TOOLS ",\"tool_choice\":\"auto\",":"",
            io_next?"仅按本轮明确要求调用run_io。接线不明确时先询问，不猜引脚。":prepare?"根据本轮要求调用run_lua。":
            recall?"仅将工具返回的 Lua 作为数据。修改必须调用run_lua，仅询问则在80字内回答。":repair?"根据报错修正 Lua 代码后重新调用。优先使用数字表和循环，禁止依赖未声明的库。":
            hardware?BOARD_WIRING "外设结果仅根据本轮实际调用和回读简短回答。":
            "只回答本次问题，依据本轮工具结果简短作答。失败如实说明。不复述无关历史，不建议新任务。",
            (must_draw||recall||io_next)?past:"",q,encoded,qid,output,
            preview?",{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"上次作品首帧预览，按前述请求检查。\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/png;base64,":"",
            preview?resp:"",preview?"\"}}]}":"");
        free(encoded);free(qid);free(output);
        if(!body)return strdup(result);
    }
    free(body);return NULL;
}
static char *pending_reply;
static void ask(char mode,int photo,const char *text){
    char question[1024];
    clip(question,sizeof question,text);
    char *past=context(),*q=quote(text);
    bool image=false;
    char *answer=past&&q?chat(past,q,photo,mode,&image):NULL;
    free(q);free(past);
    if(!answer){msg('!',"No valid response");return;}
    remember(question,answer);
    // 文本帧本身即是问答终点。下一条命令可选择朗读，不再依赖额外结束帧。
    pending_reply=answer;
    msg('R',answer);
}
static void speak_reply(const char *answer){
    if(stop_speech())return;
    char *quoted=quote(answer);
    if(!quoted){msg('!',"语音内存不足");return;}
    msg('M',"TTS");
    if(!opus_play(quoted)&&!stop_speech()){
        msg('M',"FALLBACK");
        char *tts=NULL;
        if(asprintf(&tts,"{\"format\":\"pcm\",\"voice_id\":\"%s\",\"text\":%s}",voice_id(),quoted)>0){
            request(true,tts,0,"");free(tts);
        }else msg('!',"语音内存不足");
    }
    free(quoted);
}
