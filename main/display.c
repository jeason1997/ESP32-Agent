#include "display.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// 每次调用独立创建 Lua 状态。先录制图元，检查成功后再逐行输出，避免错误脚本留下半张图片。
typedef struct {int16_t x,y,u,v;uint32_t rgb;char op;uint8_t alpha;uint16_t extra;} mark;
typedef struct {
    int w,h,count,limit,ticks,frames,bytes,last;
    uint8_t alpha;
    size_t used,peak;
    int64_t deadline;
    bool clipping;
    float tx,ty,cs,sn,sx,sy;
    mark *list;
} scene;
static scene *get(lua_State *L){
    void *ptr=NULL;
    lua_getallocf(L,&ptr);
    return ptr;
}
static void *limited(void *ud,void *p,size_t old,size_t n){
    scene *s=ud;
    if(!p)old=0;
    if(!n){s->used-=old;free(p);return NULL;}
    if(n>32768-(s->used-old))return NULL;
    void *q=realloc(p,n);
    if(q){s->used=s->used-old+n;if(s->used>s->peak)s->peak=s->used;}
    return q;
}
static void budget(lua_State *L,lua_Debug *ar){
    (void)ar;
    scene *s=get(L);
    if(script_cancelled())luaL_error(L,"cancelled");
    if(++s->ticks>1000||esp_timer_get_time()>s->deadline)luaL_error(L,"execution limit");
    if(!(s->ticks%100))taskYIELD();
}
static int number(lua_State *L,int i){
    double n=luaL_checknumber(L,i);
    if(!isfinite(n)||fabs(n)>4096)return luaL_error(L,"coordinate out of bounds");
    return (int)lround(n);
}
static int color(lua_State *L,int i){
    if(lua_type(L,i)==LUA_TSTRING){
        size_t n;
        const char *v=lua_tolstring(L,i,&n);
        if(n==7&&*v=='#'&&strspn(v+1,"0123456789ABCDEFabcdef")==6)return strtol(v+1,NULL,16);
    }
    lua_Integer c=luaL_checkinteger(L,i);
    // 兼容带不透明前缀的 ARGB，不丢弃其他透明度。
    if((uint64_t)c>=0xff000000ULL&&(uint64_t)c<=0xffffffffULL)return c&0xffffff;
    if(c<0||c>0xffffff)return luaL_error(L,"expected 0xRRGGBB or 0xFFRRGGBB; use opacity(0..1) for alpha");
    return c;
}
static int rgb(lua_State *L){
    unsigned c=0;
    for(int i=1;i<=3;i++){
        int v=number(L,i);
        if(v<0)v=0;
        if(v>255)v=255;
        c=c*256+v;
    }
    lua_pushinteger(L,c);return 1;
}
#include "shapes.h"
static void register_paths(lua_State *L);
static int record(lua_State *L){
    scene *s=get(L);
    char op=lua_tointeger(L,lua_upvalueindex(1));
    if(s->count>=s->limit)return luaL_error(L,"too many shapes; simplify with lines or rectangles");
    mark *m=&s->list[s->count++];
    *m=(mark){.op=op,.alpha=s->alpha};
    if(op=='F'){
        if(s->clipping)return luaL_error(L,"endclip required");
        if(s->last==s->count-1)return luaL_error(L,"empty frame");
        int ms=lua_gettop(L)?number(L,1):0;
        if(ms<0||ms>1000)return luaL_error(L,"frame delay must be 0..1000 ms");
        m->x=ms;
        s->bytes+=54+((s->w*3+3)&~3)*s->h;
        if(++s->frames>24||s->bytes>4194304)return luaL_error(L,"frame limit");
        s->last=s->count;s->alpha=255;
        return 0;
    }
    int args=op=='B'?1:op=='P'?3:(op=='C'||op=='O')?4:5;
    if(lua_gettop(L)!=args)return luaL_error(L,"wrong argument count");
    m->rgb=color(L,args);
    if(args>=3){m->x=number(L,1);m->y=number(L,2);}
    if(args>=4)m->u=number(L,3);
    if(args==5)m->v=number(L,4);
    if((op=='C'||op=='O')&&m->u<0)return luaL_error(L,"negative radius");
    return 0;
}
static int next_index(lua_State *L){
    luaL_checktype(L,1,LUA_TTABLE);
    lua_Integer i=luaL_checkinteger(L,2);
    if(i<0||i>32768)return 0;
    lua_pushinteger(L,i+1);
    return lua_rawgeti(L,1,i+1)==LUA_TNIL?0:2;
}
static int ipairs_fn(lua_State *L){
    luaL_checktype(L,1,LUA_TTABLE);
    lua_pushcfunction(L,next_index);lua_pushvalue(L,1);lua_pushinteger(L,0);return 3;
}
static int device_info(lua_State *L){
    struct tm now;
    float c;
    lua_newtable(L);
    if(device_time(&now)){
        lua_pushinteger(L,now.tm_hour);lua_setfield(L,-2,"hour");
        lua_pushinteger(L,now.tm_min);lua_setfield(L,-2,"minute");
        lua_pushinteger(L,now.tm_sec);lua_setfield(L,-2,"second");
        lua_pushinteger(L,now.tm_year+1900);lua_setfield(L,-2,"year");
        lua_pushinteger(L,now.tm_mon+1);lua_setfield(L,-2,"month");
        lua_pushinteger(L,now.tm_mday);lua_setfield(L,-2,"day");
    }
    if(device_temperature(&c)){lua_pushnumber(L,c);lua_setfield(L,-2,"chip_c");}
    lua_pushinteger(L,esp_timer_get_time()/1000000);lua_setfield(L,-2,"uptime");
    return 1;
}
// 像素图常用字符串存储图案。仅开放按字节读取，不加载模式匹配和字节码导出。
static lua_Integer position(lua_Integer i,size_t n){
    return i<0?i+(lua_Integer)n+1:i;
}
static int read_string(lua_State *L){
    size_t n;
    const char *s=luaL_checklstring(L,1,&n);
    bool bytes=lua_toboolean(L,lua_upvalueindex(1));
    lua_Integer start=position(luaL_optinteger(L,2,1),n);
    lua_Integer end=position(luaL_optinteger(L,3,bytes?start:-1),n);
    if(start<1)start=1;
    if(end>(lua_Integer)n)end=n;
    int len=start>end?0:(int)(end-start+1);
    if(!bytes){
        lua_pushlstring(L,len?s+start-1:"",len);
        return 1;
    }
    if(len>128||!lua_checkstack(L,len))return luaL_error(L,"string.byte limit");
    for(int i=0;i<len;i++)lua_pushinteger(L,(unsigned char)s[start-1+i]);
    return len;
}
static int string_length(lua_State *L){
    size_t len;
    luaL_checklstring(L,1,&len);
    lua_pushinteger(L,len);
    return 1;
}
static void register_strings(lua_State *L){
    lua_newtable(L);
    for(int i=0;i<=1;i++){
        lua_pushboolean(L,i);
        lua_pushcclosure(L,read_string,1);
        lua_setfield(L,-2,i?"byte":"sub");
    }
    lua_pushcfunction(L,string_length);lua_setfield(L,-2,"len");
    lua_pushliteral(L,"");
    lua_newtable(L);
    lua_pushvalue(L,-3);lua_setfield(L,-2,"__index");
    lua_setmetatable(L,-2);
    lua_pop(L,1);
    lua_setglobal(L,"string");
}
static int init(lua_State *L){
    scene *s=get(L);
    register_strings(L);
    register_shapes(L);
    register_paths(L);
    luaopen_math(L);lua_setglobal(L,"math");
    lua_pushinteger(L,s->w);lua_setglobal(L,"width");
    lua_pushinteger(L,s->h);lua_setglobal(L,"height");
    lua_register(L,"device",device_info);
    lua_register(L,"rgb",rgb);
    lua_register(L,"ipairs",ipairs_fn);
    static const struct {const char *name;char op;} api[]={
        {"clear",'B'},{"pixel",'P'},{"line",'L'},{"rect",'R'},{"fill_rect",'R'},
        {"circle",'O'},{"fill_circle",'C'},{"show",'F'}
    };
    for(int i=0;i<sizeof api/sizeof api[0];i++){
        lua_pushinteger(L,api[i].op);lua_pushcclosure(L,record,1);lua_setglobal(L,api[i].name);
    }
    lua_getglobal(L,"show");
    return 1;
}
static unsigned char row[AXIS_MAX*3];
static unsigned alpha;
static uint8_t *mask_row;
static void span(int x,int end,int width,uint32_t c){
    if(x<0)x=0;
    if(end>=width)end=width-1;
    if(!alpha)return;
    if(alpha!=255||mask_row){
        for(;x<=end;x++){
            unsigned char *p=row+3*x;
            uint32_t v=blend_color(p[0]|(p[1]<<8)|(p[2]<<16),c,mask_row?(alpha*mask_row[x]+8)/16:alpha);
            p[0]=v;p[1]=v>>8;p[2]=v>>16;
        }
        return;
    }
    for(;x<=end;x++){
        row[3*x]=c;row[3*x+1]=c>>8;row[3*x+2]=c>>16;
    }
}
#include "path.h"
static void scan(mark m,int y,int width,const mark *list){
    alpha=m.alpha;
    int x=m.x,dy=y-m.y;
    switch(m.op){
    case '[':case 'D':scan_path(m,y,width,list+m.extra);break;
    case ']':mask_row=NULL;break;
    case 'r':case 's':scan_radial(m,dy,width,list);break;
    case 'B':span(0,width-1,width,m.rgb);break;
    case 'P':if(!dy)span(x,x,width,m.rgb);break;
    case 'R':{
        if(dy<0||dy>=m.v)break;
        int r=m.extra,d=dy<m.v/2?dy:m.v-1-dy;
        int inset=d>=r?0:r-(int)lroundf(sqrtf(r*r-(r-d-0.5f)*(r-d-0.5f)));
        span(x+inset,x+m.u-1-inset,width,m.rgb);break;
    }
    case 'V':case 'H':{
        if(dy<0||dy>=m.v)break;
        uint32_t to=list[m.extra].rgb;
        if(m.op=='V')span(x,x+m.u-1,width,blend_color(m.rgb,to,m.v>1?dy*255/(m.v-1):0));
        else for(int i=x<0?0:x;i<x+m.u&&i<width;i++)
            span(i,i,width,blend_color(m.rgb,to,m.u>1?(i-x)*255/(m.u-1):0));
        break;
    }
    case 'G':{
        int r=m.u;
        if(abs(dy)>=r)break;
        int rr=r*r;
        for(int i=x-r<0?0:x-r;i<=x+r&&i<width;i++){
            int d=rr-dy*dy-(i-x)*(i-x);
            if(d<=0)continue;
            unsigned t=(unsigned)d*255/rr;
            alpha=m.alpha*t*t/65025;
            span(i,i,width,m.rgb);
        }
        break;
    }
    case 'E':case 'e':{
        if(abs(dy)>m.v)break;
        float t=(float)dy/m.v;
        int d=lroundf(m.u*sqrtf(1-t*t));
        if(m.op=='E'||abs(dy)==m.v)span(x-d,x+d,width,m.rgb);
        else{
            float k=(float)(abs(dy)+1)/m.v;
            int inner=lroundf(m.u*sqrtf(1-k*k));
            if(inner<d)inner++;
            span(x-d,x-inner,width,m.rgb);span(x+inner,x+d,width,m.rgb);
        }
        break;
    }
    case 'T':{
        if(dy<0||dy>=5*m.v)break;
        int bits=glyph(m.u,dy/m.v);
        for(int i=0;i<3;i++)if(bits&(4>>i))span(x+i*m.v,x+(i+1)*m.v-1,width,m.rgb);
        break;
    }
    case 'Y':{
        if(y<m.y||y>=m.v)break;
        int xs[128],n=0;
        const mark *v=list+m.extra;
        for(int i=0,j=m.u-1;i<m.u;j=i++){
            if((v[i].y>y)==(v[j].y>y))continue;
            int cross=v[i].x+(y-v[i].y)*(v[j].x-v[i].x)/(v[j].y-v[i].y);
            int k=n++;
            while(k&&xs[k-1]>cross){xs[k]=xs[k-1];k--;}
            xs[k]=cross;
        }
        for(int i=1;i<n;i+=2)span(xs[i-1],xs[i],width,m.rgb);
        break;
    }
    case 'L':{
        int dx=m.u-x,h=m.v-m.y;
        if(!h){if(!dy)span(dx<0?m.u:x,dx<0?x:m.u,width,m.rgb);break;}
        if(h<0){h=-h;dy=-dy;}
        if(dy<0||dy>h)break;
        if(abs(dx)<=h){int a=x+(dx*dy+(dx<0?-h:h)/2)/h;span(a,a,width,m.rgb);}
        else{
            int left=dy?((2*dy-1)*abs(dx)+2*h-1)/(2*h):0;
            int right=dy==h?abs(dx):((2*dy+1)*abs(dx)-1)/(2*h);
            if(dx<0)span(x-right,x-left,width,m.rgb);
            else span(x+left,x+right,width,m.rgb);
        }
        break;
    }
    case 'C':case 'O':{
        if(abs(dy)>m.u)break;
        int d=(int)sqrtf(m.u*m.u-dy*dy);
        if(m.op=='C'||abs(dy)==m.u)span(x-d,x+d,width,m.rgb);
        else{
            int inner=(int)sqrtf((m.u-1)*(m.u-1)-dy*dy);
            span(x-d,x-inner,width,m.rgb);span(x+inner,x+d,width,m.rgb);
        }
        break;
    }}
}
static void le32(unsigned char *p,uint32_t n){
    for(int i=0;i<4;i++)p[i]=n>>(8*i);
}
static void render(scene *s,frame_sink send){
    mask_row=NULL;
    int stride=(3*s->w+3)&~3,first=0;
    unsigned char head[54]={'B','M',[10]=54,[14]=40,[26]=1,[28]=24};
    le32(head+2,54+s->h*stride);le32(head+18,s->w);le32(head+22,s->h);le32(head+34,s->h*stride);
    for(int j=0;j<s->count;j++){
        if(s->list[j].op!='F')continue;
        int64_t t=esp_timer_get_time();
        send('P',head,54);
        for(int y=s->h-1;y>=0;y--){
            if(script_cancelled())return;
            memset(row,0,stride);
            for(int i=first;i<j;i++)scan(s->list[i],y,s->w,s->list);
            send('P',row,stride);
            if(!(y%64))vTaskDelay(1);
        }
        int ms=s->list[j].x-(esp_timer_get_time()-t)/1000;
        while(ms>0&&j+1<s->count){
            if(script_cancelled())return;
            int part=ms>20?20:ms;
            vTaskDelay(pdMS_TO_TICKS(part));ms-=part;
        }
        first=j+1;
    }
}
bool lua_display(const char *src,int w,int h,void *arena,size_t bytes,frame_sink send,char *report,size_t cap){
    snprintf(report,cap,"invalid dimensions or script length");
    if(w<1||w>AXIS_MAX||h<1||h>AXIS_MAX||!src||!*src||strlen(src)>SCRIPT_MAX)return false;
    scene s={.cs=1,.sx=1,.sy=1,.alpha=255,.w=w,.h=h,.list=arena,.limit=bytes/sizeof(mark),.deadline=esp_timer_get_time()+1200000};
    lua_State *L=lua_newstate(limited,&s);
    if(!L){snprintf(report,cap,"Lua RAM");return false;}
    lua_pushcfunction(L,init);
    int rc=lua_pcall(L,0,1,0);
    lua_sethook(L,budget,LUA_MASKCOUNT,500);
    if(!rc)rc=luaL_loadbufferx(L,src,strlen(src),"=drawing","t");
    if(!rc)rc=lua_pcall(L,0,0,0);
    if(!rc&&s.count>s.last){
        rc=lua_pcall(L,0,0,0);
    }
    if(rc||!s.frames||s.last!=s.count){
        snprintf(report,cap,"%.130s",rc&&lua_type(L,-1)==LUA_TSTRING?lua_tostring(L,-1):"no completed drawing");
        lua_close(L);return false;
    }
    lua_close(L);
    render(&s,send);
    snprintf(report,cap,"Rendered %dx%d BMP, %d frames, %d marks, Lua heap peak %u bytes",w,h,s.frames,s.count-s.frames,(unsigned)s.peak);
    return true;
}
