#pragma once
#include <ctype.h>

// 路径占用现有图元区，每槽两个采样点，坐标保留 1/4 像素。
static void vertex(lua_State *L,mark *m,float x,float y){
    scene *s=get(L);
    float ax=x*s->sx,ay=y*s->sy;
    x=s->tx+s->cs*ax-s->sn*ay;
    y=s->ty+s->sn*ax+s->cs*ay;
    if(m->u>=240||!isfinite(x)||!isfinite(y)||fabsf(x)>4096||fabsf(y)>4096)
        luaL_error(L,"path too long or outside coordinate range");
    int a=lroundf(x*4),b=lroundf(y*4);
    if(m->u%2==0){
        mark *v=reserve_mark(L,true);
        v->x=a;v->y=b;
    }else{
        mark *v=s->list+s->limit;
        v->u=a;v->v=b;
    }
    if(b<m->y)m->y=b;
    if(b>m->v)m->v=b;
    m->u++;
}
static const char *skip_sep(const char *p){
    while(*p==','||isspace((unsigned char)*p))p++;
    return p;
}
static int path_shape_fill(lua_State *L){
    size_t len;
    const char *str=luaL_checklstring(L,1,&len),*p=skip_sep(str);
    if(strlen(str)!=len||(*p!='M'&&*p!='m'))return luaL_error(L,"path must begin with M");
    mark *m=reserve_mark(L,false),*style=reserve_mark(L,true);
    bool clip=lua_toboolean(L,lua_upvalueindex(1));
    if(clip){
        if(get(L)->clipping||lua_gettop(L)!=1)return luaL_error(L,"clip(path) cannot nest");
        get(L)->clipping=true;
    }
    m->op=clip?'[':'D';m->rgb=clip?0:color(L,2);m->extra=get(L)->limit;
    m->x=lua_isnoneornil(L,3)?0:lua_isnoneornil(L,4)?1:number(L,4);
    if(m->x<0||m->x>12)return luaL_error(L,"stroke must be 0..12");
    if(m->x)style->rgb=color(L,3);
    unsigned bottom=lua_isnoneornil(L,5)?m->rgb:color(L,5);
    style->x=bottom>>12;style->y=bottom&4095;
    m->y=16384;m->v=-16384;
    float x=0,y=0;
    int cmd=0;
    while(*p){
        if(isalpha((unsigned char)*p))cmd=*p++;
        int op=toupper(cmd);
        if(op=='Z'){p=skip_sep(p);if(*p)return luaL_error(L,"one contour per path");break;}
        int n=op=='M'||op=='L'?2:op=='Q'?4:op=='C'?6:0;
        if(!n||(op=='M'&&m->u))return luaL_error(L,"path supports M L Q C Z");
        float v[6]={0};
        for(int i=0;i<n;i++){
            p=skip_sep(p);
            char *end;
            v[i]=strtof(p,&end);
            if(p==end||!isfinite(v[i])||fabsf(v[i])>4096)return luaL_error(L,"invalid path coordinate");
            if(islower(cmd))v[i]+=(i%2?y:x);
            p=end;
        }
        // 用二阶差分估计曲率，缩放后弯曲越大，采样越密。
        int steps=1;
        if(n>2){
            scene *s=get(L);
            float bend=0;
            for(int k=0;k<n-2;k++){
                float a=k<2?(k?y:x):v[k-2];
                float d=fabsf((a-2*v[k]+v[k+2])*(k%2?s->sy:s->sx));
                if(d>bend)bend=d;
            }
            steps=(int)ceilf(sqrtf(bend*(n==4?2:6)));
            if(steps<2)steps=2;
            if(steps>32)steps=32;
        }
        for(int i=1;i<=steps;i++){
            float t=(float)i/steps,r=1-t;
            float a[2]={x,y};
            for(int k=0;k<2;k++){
                if(n==2)a[k]=v[k];
                else if(n==4)a[k]=r*r*a[k]+2*t*r*v[k]+t*t*v[k+2];
                else a[k]=r*r*r*a[k]+3*r*r*t*v[k]+3*r*t*t*v[k+2]+t*t*t*v[k+4];
            }
            vertex(L,m,a[0],a[1]);
        }
        x=v[n-2];y=v[n-1];
        if(op=='M')cmd=cmd=='M'?'L':'l';
        p=skip_sep(p);
    }
    if(m->u<3&&(m->u!=2||!m->x||clip))return luaL_error(L,"fill needs 3 vertices; two points require a stroke");
    return 0;
}
static void path_point(const mark *style,int i,int *x,int *y){
    const mark *v=style-1-i/2;
    *x=i%2?v->u:v->x;
    *y=i%2?v->v:v->y;
}
static void scan_path(mark m,int y,int width,const mark *style){
    static uint8_t mask[AXIS_MAX];
    if(m.op=='['){memset(mask,0,width);mask_row=mask;}
    int radius=m.x*2;
    if(y*4+4<m.y-radius||y*4>m.v+radius)return;
    uint8_t cover[AXIS_MAX]={0},edge[AXIS_MAX]={0};
    int xs[240],lo=width,hi=-1;
    for(int sub=0;sub<4;sub++){
        int sy=4*y+sub,n=0,x0,y0;
        path_point(style,m.u-1,&x0,&y0);
        for(int i=0;i<m.u;i++){
            int x1,y1;
            path_point(style,i,&x1,&y1);
            if(m.u>2&&(y0>sy)!=(y1>sy)){
                int x=x0+(sy-y0)*(x1-x0)/(y1-y0),k=n++;
                while(k&&xs[k-1]>x){xs[k]=xs[k-1];k--;}
                xs[k]=x;
            }
            if(radius&&sub==2&&(m.u>2||i)){
                int dx=x1-x0,dy=y1-y0,ax=x0<x1?x0:x1,bx=x0>x1?x0:x1;
                int ay=y0<y1?y0:y1,by=y0>y1?y0:y1;
                if(sy>=ay-radius-2&&sy<=by+radius+2){
                    int left=(ax-radius-2)/4,right=(bx+radius+2)/4;
                    if(left<0)left=0;
                    if(right>=width)right=width-1;
                    float len=(float)dx*dx+(float)dy*dy;
                    for(int j=left;j<=right;j++){
                        int a=4*j+2-x0,b=sy-y0;
                        float t=len?((float)a*dx+(float)b*dy)/len:0;
                        if(t<0)t=0;
                        if(t>1)t=1;
                        float rx=a-dx*t,ry=b-dy*t,d=rx*rx+ry*ry;
                        if(d>=(radius+2)*(radius+2))continue;
                        int c=lroundf((radius+2-sqrtf(d))*63.75f);
                        if(c>255)c=255;
                        if(c>edge[j])edge[j]=c;
                        if(j<lo)lo=j;
                        if(j>hi)hi=j;
                    }
                }
            }
            x0=x1;y0=y1;
        }
        for(int i=1;i<n;i+=2){
            int a=xs[i-1],b=xs[i];
            if(a<0)a=0;
            if(b>width*4)b=width*4;
            if(a>=b)continue;
            if(a/4<lo)lo=a/4;
            if((b-1)/4>hi)hi=(b-1)/4;
            for(int k=a;k<b;k++)cover[k/4]++;
        }
    }
    if(m.op=='['){memcpy(mask,cover,width);return;}
    int t=m.v==m.y?0:(4*y+2-m.y)*255/(m.v-m.y);
    uint32_t fill=blend_color(m.rgb,(style->x<<12)|style->y,t<0?0:t>255?255:t);
    for(int i=lo;i<=hi;i++){
        if(cover[i]){alpha=m.alpha*cover[i]/16;span(i,i,width,fill);}
        if(edge[i]){alpha=m.alpha*edge[i]/255;span(i,i,width,style->rgb);}
    }
}

static int end_clip(lua_State *L){
    if(!get(L)->clipping)return luaL_error(L,"clip missing");
    reserve_mark(L,false)->op=']';
    get(L)->clipping=false;
    return 0;
}
static int transform(lua_State *L){
    scene *s=get(L);
    double v[5]={0,0,0,1,1};
    for(int i=0;i<5;i++){
        v[i]=luaL_optnumber(L,i+1,v[i]);
        if(!isfinite(v[i])||fabs(v[i])>4096)return luaL_error(L,"invalid transform");
    }
    s->tx=v[0];s->ty=v[1];s->cs=cos(v[2]*M_PI/180);s->sn=sin(v[2]*M_PI/180);
    s->sx=v[3];s->sy=v[4];
    return 0;
}
static int radial(lua_State *L){
    mark *m=reserve_mark(L,false);
    m->op=lua_tointeger(L,lua_upvalueindex(1));
    m->x=number(L,1);m->y=number(L,2);m->u=number(L,3);m->v=number(L,4);
    if(m->u<=0||m->v<=0)return luaL_error(L,"invalid radii");
    m->rgb=color(L,5);
    if(m->op=='r'){
        reserve_mark(L,true)->rgb=color(L,6);
        m->extra=get(L)->limit;
    }
    return 0;
}
// 阴影在椭圆边缘平滑衰减到零，无需申请模糊图层。
static void scan_radial(mark m,int dy,int width,const mark *list){
    if(abs(dy)>m.v)return;
    float b=(float)dy/m.v,inv=1.f/m.u;
    for(int i=m.x>m.u?m.x-m.u:0;i<=m.x+m.u&&i<width;i++){
        float a=(i-m.x)*inv,d=a*a+b*b;
        if(d>1)continue;
        uint32_t c=m.rgb;
        if(m.op=='r')c=blend_color(c,list[m.extra].rgb,lroundf(255*sqrtf(d)));
        else alpha=lroundf(m.alpha*(1-d)*(1-d));
        span(i,i,width,c);
    }
}
static void register_paths(lua_State *L){
    for(int i=0;i<2;i++){
        lua_pushboolean(L,i);lua_pushcclosure(L,path_shape_fill,1);lua_setglobal(L,i?"clip":"path");
        lua_pushinteger(L,i?'s':'r');lua_pushcclosure(L,radial,1);lua_setglobal(L,i?"shadow":"radial");
    }
    lua_register(L,"transform",transform);
    lua_register(L,"endclip",end_clip);
}
