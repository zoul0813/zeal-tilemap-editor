#include "map.h"
#include "paths.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint8_t buf[8192]; uint16_t pos,end; } Memory;
static uint8_t get(void *ctx,void *p,uint16_t n) {
    Memory *m=ctx;
    if (m->pos+n>m->end) return 0;
    memcpy(p,m->buf+m->pos,n);m->pos+=n;return 1;
}
static uint8_t put(void *ctx,const void *p,uint16_t n) {
    Memory *m=ctx;
    if (m->pos+n>sizeof(m->buf)) return 0;
    memcpy(m->buf+m->pos,p,n);m->pos+=n;m->end=m->pos;return 1;
}
static void load(void *ctx,uint16_t a,void *p,uint16_t n) { memcpy(p,(uint8_t *)ctx+a,n); }
static void store(void *ctx,uint16_t a,const void *p,uint16_t n) { memcpy((uint8_t *)ctx+a,p,n); }
static Memory file;
static MapPlanes p,decoded;
static MapStream stream={&file,get,put};
static MapStorage storage={&decoded,load,store};

static void test(uint8_t depth,uint8_t w,uint8_t h,uint8_t bg,uint8_t fg,uint16_t payload) {
    uint16_t count=depth==4 ? 512 : 256, n=(uint16_t)w*h;
    MapInfo m={w,h,depth,depth==4 ? 15 : 0,count,count-1,0x10203040,0x05060708,"../art/set.zts","set.ztp"};
    MapInfo d;
    memset(&p,0,sizeof(p));
    for (uint16_t i=0;i<n;++i) {
        map_paint(&p,0,i,(bg==2 || (bg==1 && i<10)) ? i%(count-1) : m.fill,1);
        // Exercise real 0, 255, 256 and 511 where valid and ensure empty stays independent.
        map_paint(&p,1,i,(i%4==0 ? 0 : i%4==1 ? 255 : i%4==2 && depth==4 ? 256 : count-1),
                  fg==2 || (fg==1 && i<10) || (fg==3 && i+1<n));
    }
    file.pos=file.end=0;
    assert(map_save(&stream,&p,&m));
    assert(file.end==payload+MAP_HEADER+strlen(m.art)+strlen(m.pal));
    file.pos=0;
    memset(&decoded,0x92,sizeof(decoded));
    assert(map_load(&stream,&storage,&d,file.end));
    assert(d.width==w && d.height==h && d.depth==depth && d.count==count && d.fill==m.fill && d.bank==m.bank);
    assert(d.art_stamp==m.art_stamp && d.pal_stamp==m.pal_stamp);
    assert(!strcmp(d.art,m.art) && !strcmp(d.pal,m.pal));
    for (uint16_t i=0;i<n;++i) {
        assert(map_tile(&p,0,i)==map_tile(&decoded,0,i));
        uint8_t on=map_bit(p.occupied,i);
        assert(on==map_bit(decoded.occupied,i));
        assert(map_tile(&decoded,1,i)==(on ? map_tile(&p,1,i) : 0));
    }
    file.pos=0;assert(!map_load(&stream,&storage,&d,file.end-1));
    file.pos=0;assert(!map_load(&stream,&storage,&d,file.end+1));
    file.pos=0;file.buf[MAP_HEADER]='/';assert(!map_load(&stream,&storage,&d,file.end));
    printf("%ubpp %ux%u bg=%u fg=%u: %u payload bytes, round trip and malformed controls OK\n",depth,w,h,bg,fg,payload);
}
int main(void) {
    for (uint8_t d=4;d<=8;d+=4) {
        test(d,80,40,0,0,0);
        test(d,80,40,1,1,d==4 ? 824 : 820);
        test(d,80,40,2,3,d==4 ? 7599 : 6799);
        test(d,20,10,2,2,d==4 ? 450 : 400);
        test(d,17,1,2,1,d==4 ? 35 : 30);
    }
    char out[MAP_PATH];
    assert(path_relative("B:/maps/yard.ztme","B:/art/yard.zts",out) && !strcmp(out,"../art/yard.zts"));
    assert(path_relative("B:/maps/yard.ztme","B:/maps/yard.zts",out) && !strcmp(out,"yard.zts"));
    assert(path_relative("B:/maps/yard.ztme","B:/maps/art/yard.zts",out) && !strcmp(out,"art/yard.zts"));
    assert(!path_relative("B:/maps/yard.ztme","C:/maps/yard.zts",out));
    assert(path_asset("B:/maps/yard.ztme","../art/./yard.zts",out) && !strcmp(out,"B:/art/yard.zts"));
    assert(!path_asset("B:/maps/yard.ztme","../../art/yard.zts",out));
    assert(!path_asset("B:/maps/yard.ztme","B:/art/yard.zts",out));
    assert(path_absolute("B:/maps/", "../art/yard.ztS",out) && !strcmp(out,"B:/art/yard.ztS"));
    assert(path_suffix(out,".zts"));
    puts("Relative, same-folder, nested and sibling paths; cross-drive and root traversal controls OK");
}
