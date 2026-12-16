#pragma once
// HTTP 响应已被解析后，其缓冲区可以复用为绘图命令表。
static bool run_program(const program_t *p,bool save,char *report,size_t cap){
    if(!lua_display(p->code,p->w,p->h,resp,sizeof resp,push,report,cap))return false;
    // 显示端确认完整 BMP 已被接收并绘制，才保存脚本、报告成功。
    push('K',p,4);
    int ack=receive();
    if(ack!=(('K'<<16)|4)||memcmp(buf,p,4)){
        snprintf(report,cap,"Display did not acknowledge frame");
        return false;
    }
    if(save&&(nvs_set_blob(db,"last_lua",p,sizeof(*p))!=ESP_OK||nvs_commit(db)!=ESP_OK))
        msg('M',"SAVE_ERROR");
    send_program(p);
    msg('M',report);
    return true;
}
static void offline_program(bool replay,int n){
    program_t *p=calloc(1,sizeof(*p));
    if(!p){msg('!',"RAM");return;}
    bool ok=false;
    char report[192]="No saved script";
    if(replay)ok=load_program(p);
    else{
        snprintf(report,sizeof report,"Invalid Lua packet");
        uint16_t dims[3]={0};
        if(n==6)memcpy(dims,buf,6);
        p->w=dims[0];p->h=dims[1];
        int len=dims[2],pos=0;
        if(valid_size(p->w,p->h)&&len&&len<=SCRIPT_MAX){
            while(pos<len){
                push('F',NULL,0);
                int f=receive(),k=f&65535;
                if((f>>16)!='F'||!k||k>len-pos||memchr(buf,0,k))break;
                memcpy(p->code+pos,buf,k);pos+=k;
            }
            ok=pos==len;
        }
    }
    if(ok)ok=run_program(p,!replay,report,sizeof report);
    if(ok&&!replay){nvs_erase_key(db,"ai_art");nvs_commit(db);}
    if(!ok)msg('!',report);
    else push('E',NULL,0);
    free(p);
}
