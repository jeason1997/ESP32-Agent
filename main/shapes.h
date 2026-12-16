#pragma once
// 扩展图元与原图元共用同一块内存。多边形顶点和渐变色从尾部反向分配。
static mark *reserve_mark(lua_State *L,bool tail){
    scene *s=get(L);
    if(s->count>=s->limit)luaL_error(L,"drawing capacity exceeded");
    mark *m=s->list+(tail?--s->limit:s->count++);
    *m=(mark){.alpha=s->alpha};
    return m;
}
static uint32_t blend_color(uint32_t a,uint32_t b,int t){
    uint32_t v=0;
    for(int i=0;i<=16;i+=8){
        unsigned u=(a>>i)&255,w=(b>>i)&255;
        v|=((u*(255-t)+w*t+127)/255)<<i;
    }
    return v;
}
static int mix_color(lua_State *L){
    int a=color(L,1),b=color(L,2);
    double t=luaL_checknumber(L,3);
    if(!(t>=0&&t<=1))return luaL_error(L,"mix: expected 0..1");
    lua_pushinteger(L,blend_color(a,b,lround(t*255)));return 1;
}
static int opacity(lua_State *L){
    double a=luaL_checknumber(L,1);
    if(!(a>=0&&a<=1))return luaL_error(L,"opacity: expected 0..1");
    get(L)->alpha=lround(a*255);return 0;
}
static int extra_shape(lua_State *L){
    char op=lua_tointeger(L,lua_upvalueindex(1));
    mark *m=reserve_mark(L,false);
    m->op=op;m->x=number(L,1);m->y=number(L,2);m->u=number(L,3);
    if(op=='G'){
        m->rgb=color(L,4);
        if(m->u<=0)return luaL_error(L,"glow radius");
        return 0;
    }
    m->v=number(L,4);
    if(m->u<=0||m->v<=0)return luaL_error(L,"expected positive dimensions");
    if(op=='H'||op=='V'){
        m->rgb=color(L,5);
        reserve_mark(L,true)->rgb=color(L,6);
        m->extra=get(L)->limit;
    }else if(op=='R'){
        int r=number(L,5);
        if(r<0)return luaL_error(L,"negative radius");
        if(r>m->u/2)r=m->u/2;
        if(r>m->v/2)r=m->v/2;
        m->extra=r;m->rgb=color(L,6);
    }else m->rgb=color(L,5);
    return 0;
}
static int polygon(lua_State *L){
    luaL_checktype(L,1,LUA_TTABLE);
    int n=lua_rawlen(L,1);
    if(n<6||n>256||(n&1))return luaL_error(L,"polygon needs 3..128 x,y pairs");
    mark *m=reserve_mark(L,false);
    m->op='Y';m->rgb=color(L,2);m->u=n/2;
    m->y=4096;m->v=-4096;
    for(int i=1;i<=n;i+=2){
        mark *v=reserve_mark(L,true);
        lua_rawgeti(L,1,i);v->x=number(L,-1);lua_pop(L,1);
        lua_rawgeti(L,1,i+1);v->y=number(L,-1);lua_pop(L,1);
        if(v->y<m->y)m->y=v->y;
        if(v->y>m->v)m->v=v->y;
    }
    m->extra=get(L)->limit;
    return 0;
}
static int sprite(lua_State *L){
    int x=number(L,1),y=number(L,2),k=lua_isnoneornil(L,5)?1:number(L,5);
    luaL_checktype(L,3,LUA_TTABLE);luaL_checktype(L,4,LUA_TTABLE);
    size_t h=lua_rawlen(L,3);
    if(!h||h>128||k<1||k>128)return luaL_error(L,"invalid sprite size");
    for(int j=0;j<h;j++){
        lua_rawgeti(L,3,j+1);
        size_t n;const char *row=luaL_checklstring(L,-1,&n);
        if(n>128)return luaL_error(L,"sprite row too wide");
        for(int i=0;i<n;){
            int first=i++;
            while(i<n&&row[first]==row[i])i++;
            lua_pushlstring(L,row+first,1);lua_rawget(L,4);
            if(!lua_isnil(L,-1)){
                mark *m=reserve_mark(L,false);
                *m=(mark){.op='R',.x=x+first*k,.y=y+j*k,.u=(i-first)*k,.v=k,
                          .rgb=color(L,-1),.alpha=get(L)->alpha};
            }
            lua_pop(L,1);
        }
        lua_pop(L,1);
    }
    return 0;
}
static int path_shape(lua_State *L){
    char op=lua_tointeger(L,lua_upvalueindex(1));
    int a[8]={0},n=op=='A'?5:op=='Q'?6:8;
    for(int i=0;i<n;i++)a[i]=number(L,i+1);
    int c=color(L,n+1),x=a[0],y=a[1];
    int steps=op=='A'?1+abs(a[4]-a[3])/6:24;
    if(steps>128)return luaL_error(L,"arc range too large");
    for(int j=0;j<=steps;j++){
        float t=(float)j/steps,u=1-t;
        int p[2];
        for(int i=0;i<2;i++){
            if(op=='A'){
                float r=(a[3]+t*(a[4]-a[3]))*0.017453293f;
                p[i]=a[i]+lroundf(a[2]*(i?sinf(r):cosf(r)));
            }else if(op=='Q')p[i]=lroundf(u*u*a[i]+2*u*t*a[i+2]+t*t*a[i+4]);
            else p[i]=lroundf(u*u*u*a[i]+3*u*u*t*a[i+2]+3*u*t*t*a[i+4]+t*t*t*a[i+6]);
        }
        if(j&&(p[0]!=x||p[1]!=y)){
            mark *m=reserve_mark(L,false);
            *m=(mark){.x=x,.y=y,.u=p[0],.v=p[1],.op='L',.rgb=c,.alpha=get(L)->alpha};
        }
        x=p[0];y=p[1];
    }
    return 0;
}
// 紧凑的 3×5 点阵字，适合状态、时钟和标牌。
static int label(lua_State *L){
    int x=number(L,1),y=number(L,2),c=color(L,4),k=lua_isnoneornil(L,5)?1:number(L,5);
    if(k<1||k>32)return luaL_error(L,"text scale 1..32");
    size_t n;
    const unsigned char *str=(const unsigned char*)luaL_checklstring(L,3,&n);
    if(n>128)return luaL_error(L,"text too long");
    for(int i=0;i<n;i++){
        int ch=str[i];
        if(ch>='a'&&ch<='z')ch-=32;
        if(ch<32||ch>126)return luaL_error(L,"text supports ASCII only");
        mark *m=reserve_mark(L,false);
        *m=(mark){.op='T',.x=x+i*4*k,.y=y,.u=ch,.v=k,.rgb=c,.alpha=get(L)->alpha};
    }
    return 0;
}
static int glyph(int ch,int row){
    static const char chars[]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:.-+/!? ";
    static const char masks[][6]={
        "75557","26227","71747","71717","55711","74717","74757","71222","75757","75717",
        "25755","65656","34443","65556","74647","74644","34553","55755","72227","11152",
        "55655","44447","57755","57775","25552","65644","25573","65655","34216","72222",
        "55557","55552","55775","55255","55222","71247","02020","00002","00700","02720",
        "11244","22202","71202","00000"
    };
    const char *p=strchr(chars,ch);
    return masks[p?p-chars:sizeof(chars)-3][row]-'0';
}
static int triangle(lua_State *L){
    int c=color(L,7);
    lua_createtable(L,6,0);
    for(int i=1;i<=6;i++){lua_pushvalue(L,i);lua_rawseti(L,-2,i);}
    lua_replace(L,1);lua_pushinteger(L,c);lua_replace(L,2);
    return polygon(L);
}
static void register_shapes(lua_State *L){
    lua_register(L,"text",label);
    lua_register(L,"triangle",triangle);
    lua_register(L,"opacity",opacity);
    lua_register(L,"mix",mix_color);
    lua_register(L,"polygon",polygon);
    lua_register(L,"fill_polygon",polygon);
    lua_register(L,"sprite",sprite);
    static const struct {const char *name;char op;} api[]={
        {"ellipse",'e'},{"fill_ellipse",'E'},{"round_rect",'R'},{"glow",'G'},
        {"gradient",'V'},{"hgradient",'H'},{"arc",'A'},{"quad",'Q'},{"bezier",'B'}
    };
    for(int i=0;i<sizeof api/sizeof api[0];i++){
        char op=api[i].op;
        lua_pushinteger(L,op);
        lua_pushcclosure(L,(op=='Q'||op=='B'||op=='A')?path_shape:extra_shape,1);
        lua_setglobal(L,api[i].name);
    }
}
