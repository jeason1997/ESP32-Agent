#pragma once
// 仅在用户要检查成图时，板端重绘首帧，等比缩小到最长边 64。
// 从 BMP 扫描行抽取 RGB，PNG 使用单个无压缩 DEFLATE 块。
typedef struct {
    uint8_t *png;
    int w,h,sw,sh,y,frames;
} thumb_t;
static thumb_t thumb;
static void be32(uint8_t *p,uint32_t n){
    for(int i=0;i<4;i++)p[i]=n>>(24-i*8);
}
static void png_chunk(uint8_t *p,const char *tag,int len){
    be32(p,len);memcpy(p+4,tag,4);
    be32(p+8+len,esp_crc32_le(0,p+4,len+4));
}
static void thumbnail(char kind,const void *data,int n){
    if(kind!='P')return;
    if(n==54){thumb.frames++;return;}
    if(thumb.frames!=1)return;
    int y=--thumb.y;
    for(int j=0;j<thumb.h;j++){
        if((2*j+1)*thumb.sh/(2*thumb.h)!=y)continue;
        uint8_t *row=thumb.png+49+j*(1+3*thumb.w);
        for(int i=0;i<thumb.w;i++){
            int x=(2*i+1)*thumb.sw/(2*thumb.w);
            const uint8_t *src=(const uint8_t*)data+3*x;
            *row++=src[2];*row++=src[1];*row++=src[0];
        }
    }
}
static bool make_preview(const program_t *p){
    int side=p->w>p->h?p->w:p->h;
    int w=(p->w*64+side-1)/side,h=(p->h*64+side-1)/side;
    int raw=h*(1+3*w);
    uint8_t *png=calloc(1,68+raw);
    if(!png)return false;
    thumb=(thumb_t){png,w,h,p->w,p->h,p->h,0};
    char report[160];
    bool ok=lua_display(p->code,p->w,p->h,resp,sizeof resp,thumbnail,report,sizeof report);
    thumb.png=NULL;
    if(ok){
        memcpy(png,"\x89PNG\r\n\x1a\n",8);
        be32(png+16,w);be32(png+20,h);png[24]=8;png[25]=2;
        png_chunk(png+8,"IHDR",13);
        png[41]=0x78;png[42]=1;png[43]=1;
        png[44]=raw;png[45]=raw>>8;png[46]=~png[44];png[47]=~png[45];
        unsigned a=1,b=0;
        for(int i=0;i<raw;i++){a=(a+png[48+i])%65521;b=(b+a)%65521;}
        be32(png+48+raw,(b<<16)|a);
        png_chunk(png+33,"IDAT",raw+11);
        png_chunk(png+56+raw,"IEND",0);
        size_t len=0;
        ok=!mbedtls_base64_encode((unsigned char*)resp,sizeof resp,&len,png,68+raw);
        resp[len]=0;
    }
    free(png);
    return ok;
}
