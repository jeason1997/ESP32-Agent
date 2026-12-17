#pragma once
// HTTP 响应已被解析后，其缓冲区可以复用为绘图命令表。
static bool run_program(const program_t *p,bool save,char *report,size_t cap){
    if(!draw_job(p,push,report,cap))return false;
    // 显示端确认完整 BMP 已被接收并绘制，才保存脚本、报告成功。
    push('K',p,4);
    int ack;
    do{ack=receive();}while(ack==('x'<<16));
    if(ack!=(('K'<<16)|4)||memcmp(buf,p,4)){
        snprintf(report,cap,"Display did not acknowledge frame");
        return false;
    }
    if(save&&(nvs_set_blob(db,"last_lua",p,sizeof(*p))!=ESP_OK||nvs_commit(db)!=ESP_OK))
        msg('M',"SAVE_ERROR");
    msg('M',report);
    return true;
}
static void offline_program(bool replay,int n,const script_ref *ref){
    program_t *p=calloc(1,sizeof(*p));
    if(!p){msg('!',"RAM");return;}
    bool ok=false;
    char report[192]="No saved script";
    if(replay)ok=load_program(p);
    else{
        snprintf(report,sizeof report,"Invalid Lua packet");
        uint16_t dims[3]={0};
        if(n==6)memcpy(dims,buf+(ref?sizeof(*ref):0),6);
        p->w=dims[0];p->h=dims[1];
        int len=dims[2],pos=0;
        bool io=ref?!ref->w:(!p->w&&!p->h);
        if(len&&(io?(!p->w&&!p->h&&len<=2048):(valid_size(p->w,p->h)&&len<=SCRIPT_MAX))){
            while(pos<len){
                push('F',NULL,0);
                int f=receive(),k=f&65535;
                if((f>>16)!='F'||!k||k>len-pos||memchr(buf,0,k))break;
                memcpy(p->code+pos,buf,k);pos+=k;
            }
            ok=pos==len;
        }
    }
    if(ok){
        bool io=!p->w;
        ok=io?io_job(p->code,resp,sizeof resp):run_program(p,!replay,report,sizeof report);
        if(io)snprintf(report,sizeof report,"%.180s",resp);
        if(ok&&!io&&!replay){nvs_erase_key(db,"ai_art");nvs_commit(db);}
        archive_step(p->code,p->w,p->h,ok);
        char summary[256];
        snprintf(summary,sizeof summary,"%s · %s · %s",io?"外设":"绘图",started_id?"已调度":ok?"执行完成":"执行失败",report);
        remember("",summary);
        if(ok)msg('m',summary);
    }
    if(!ok)msg('!',report);
    else push('E',NULL,0);
    free(p);
}
