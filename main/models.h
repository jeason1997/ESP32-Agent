#pragma once
// 0、1 是官方模型，2 是局域网服务，3、4 是独立的兼容接口。
typedef struct { char id[96],base[192],token[256]; } model_profile;
static model_profile model;
static unsigned char selected;
static char endpoint[224];
static const char *official[]={"deepseek-flash","deepseek-v4-pro"};
static const char *slots[]={"flash","pro","lan","custom1","custom2"};
static bool valid_base(const char *s,bool local);
static bool load_model(int i,model_profile *p){
    memset(p,0,sizeof *p);
    if(i<2){strcpy(p->id,official[i]);return true;}
    size_t size=sizeof *p;
    return nvs_get_blob(settings,slots[i],p,&size)==ESP_OK&&size==sizeof *p&&p->id[0]&&valid_base(p->base,i==2);
}
static void init_model(void){
    unsigned char i=0;
    nvs_get_u8(settings,"active",&i);
    if(i>=5||!load_model(i,&model)){i=0;load_model(i,&model);}
    selected=i;
    if(i>=2)snprintf(endpoint,sizeof endpoint,"%s/chat/completions",model.base);
}
static bool valid_base(const char *s,bool local){
    bool plain=!strncmp(s,"http://",7);
    if(!plain&&strncmp(s,"https://",8))return false;
    const char *host=s+(plain?7:8);
    if(!*host||*host=='/'||*host==':'||strspn(host,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_:/")!=strlen(host))return false;
    if(!plain)return true;
    int a,b,c,d,n=0;
    return local&&sscanf(host,"%3d.%3d.%3d.%3d%n",&a,&b,&c,&d,&n)==4&&
        (!host[n]||host[n]==':'||host[n]=='/')&&b>=0&&b<256&&c>=0&&c<256&&d>=0&&d<256&&
        (a==10||(a==172&&b>=16&&b<=31)||(a==192&&b==168));
}
// 配置协议仅返回模型、地址、密钥是否存在。地址变化时禁止沿用旧密钥。
static bool model_command(int len){
    if(!settings)return false;
    model_profile *p=(void*)resp;
    if(len){
        int i=buf[0]-'0';
        if(i<0||i>=5||memchr(buf,0,len))return false;
        bool exists=load_model(i,p);
        if(len>1){
            if(i<2||buf[1]!='\n')return false;
            char *id=(char*)buf+2,*base=strchr(id,'\n');
            if(!base)return false;
            *base++=0;
            char *key=strchr(base,'\n');
            if(!key)return false;
            *key++=0;
            if(!*id||strlen(id)>=sizeof p->id||strspn(id,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/:@+")!=strlen(id)||
               strlen(base)>=sizeof p->base||!valid_base(base,i==2)||strlen(key)>=sizeof p->token)return false;
            for(char *s=key;*s;s++)if(*s<'!'||*s>'~')return false;
            if(*key||!exists||strcmp(base,p->base))memset(p,0,sizeof *p);
            strcpy(p->id,id);strcpy(p->base,base);
            if(*key)strcpy(p->token,key);
            if(nvs_set_blob(settings,slots[i],p,sizeof *p)!=ESP_OK)return false;
        }else if(!exists)return false;
        if(nvs_set_u8(settings,"active",i)!=ESP_OK||nvs_commit(settings)!=ESP_OK)return false;
        init_model();
    }
    char *out=(char*)buf;
    int n=sprintf(out,"%d",selected);
    for(int i=0;i<5;i++){
        if(!load_model(i,p))memset(p,0,sizeof *p);
        n+=sprintf(out+n,"\n%.95s\t%.191s\t%d",p->id,p->base,!!p->token[0]);
    }
    msg('d',out);
    return true;
}
