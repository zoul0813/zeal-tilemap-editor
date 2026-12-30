#include "map.h"
#include <string.h>

#define MIN(a,b) ((a)<(b) ? (a) : (b))
enum { OMITTED, DENSE, MASKED };
#ifdef __SDCC
#include "screen.h"
extern uint8_t work_pixels[512];
#define bitmap work_pixels
#define chunk (work_pixels+MAP_BITS)
#else
static uint8_t bitmap[MAP_BITS], chunk[64];
#endif
#define CHUNK_LEN 64

uint8_t map_bit(const uint8_t *p,uint16_t n) {
    return (p[n>>3]>>(n&7))&1;
}
void map_setbit(uint8_t *p,uint16_t n,uint8_t value) {
    uint8_t m=1u<<(n&7);
    if (value) p[n>>3]|=m; else p[n>>3]&=~m;
}
static uint8_t low_tile(const MapPlanes *p,uint8_t layer,uint16_t n) {
#ifdef __SDCC
    return layer ? bank_byte(p->foreground_page,MAP_LOW(1)+n) : p->low[n];
#else
    return p->low[layer][n];
#endif
}
uint16_t map_tile(const MapPlanes *p,uint8_t layer,uint16_t n) {
    return low_tile(p,layer,n) | ((uint16_t)map_bit(p->high[layer],n)<<8);
}
void map_paint(MapPlanes *p,uint8_t layer,uint16_t n,uint16_t id,uint8_t present) {
#ifdef __SDCC
    if (layer) {
        uint8_t low=id;
        bank_copy(p->foreground_page,MAP_LOW(1)+n,&low,1,1);
    } else p->low[n]=id;
#else
    p->low[layer][n]=id;
#endif
    map_setbit(p->high[layer],n,id>>8);
    if (layer) map_setbit(p->occupied,n,present);
}
uint8_t map_valid(const MapInfo *m) {
    return m->width && m->width<=MAP_W && m->height && m->height<=MAP_H &&
           ((m->depth==4 && m->bank<16 && m->count<=512) ||
            (m->depth==8 && !m->bank && m->count<=256)) && m->count && m->fill<m->count;
}
static uint16_t bitsize(uint16_t n) { return (n+7)>>3; }
static uint16_t idsize(uint16_t n,uint8_t depth) { return n+(depth==4 ? bitsize(n) : 0); }
static void put16(uint8_t *p,uint16_t n) { p[0]=n;p[1]=n>>8; }
static uint16_t get16(const uint8_t *p) { return p[0] | ((uint16_t)p[1]<<8); }
static void put32(uint8_t *p,uint32_t n) { put16(p,n);put16(p+2,n>>16); }
static uint32_t get32(const uint8_t *p) { return get16(p) | ((uint32_t)get16(p+2)<<16); }
static uint8_t tail_ok(const uint8_t *p,uint16_t n) {
    return !(n&7) || !(p[n>>3]>>(n&7));
}
static uint8_t relative(const char *p,uint8_t len) {
    if (!len || *p=='/' || p[len-1]=='/') return 0;
    while (len--) {
        char c=*p++;
        if (c<32 || c>126 || c==':' || c=='\\') return 0;
    }
    return 1;
}
static uint8_t selected(uint8_t encoding,uint16_t i) {
    return encoding==DENSE || (encoding==MASKED && map_bit(bitmap,i));
}
static uint16_t select_layer(const MapPlanes *p,const MapInfo *m,uint8_t l,uint16_t n) {
    uint16_t count=0;
    memset(bitmap,0,bitsize(n));
    for (uint16_t i=0;i<n;++i) {
        uint8_t yes=l ? map_bit(p->occupied,i) : map_tile(p,0,i)!=m->fill;
        if (yes) { map_setbit(bitmap,i,1);++count; }
    }
    return count;
}
static uint8_t save_layer(MapStream *out,const MapPlanes *p,uint8_t l,uint8_t enc,uint16_t n,uint8_t depth) {
    if (enc==OMITTED) return 1;
    if (enc==MASKED && !out->write(out->context,bitmap,bitsize(n))) return 0;
    uint8_t used=0;
    for (uint16_t i=0;i<n;++i) if (selected(enc,i)) {
        chunk[used++]=low_tile(p,l,i);
        if (used==CHUNK_LEN) {
            if (!out->write(out->context,chunk,used)) return 0;
            used=0;
        }
    }
    if (used && !out->write(out->context,chunk,used)) return 0;
    if (depth==8) return 1;
    used=0;
    uint8_t bit=1,b=0;
    for (uint16_t i=0;i<n;++i) if (selected(enc,i)) {
        if (map_bit(p->high[l],i)) b|=bit;
        bit<<=1;
        if (!bit) {
            chunk[used++]=b;b=0;bit=1;
            if (used==CHUNK_LEN) {
                if (!out->write(out->context,chunk,used)) return 0;
                used=0;
            }
        }
    }
    if (bit!=1) chunk[used++]=b;
    return !used || out->write(out->context,chunk,used);
}
uint8_t map_save(MapStream *out,const MapPlanes *p,const MapInfo *m) {
    if (!map_valid(m)) return 0;
    uint8_t al=strlen(m->art), pl=strlen(m->pal);
    if (!relative(m->art,al) || (pl && !relative(m->pal,pl))) return 0;
    uint16_t n=(uint16_t)m->width*m->height;
    uint16_t d=select_layer(p,m,0,n), k=select_layer(p,m,1,n);
    uint8_t bg=!d ? OMITTED : bitsize(n)+idsize(d,m->depth)<idsize(n,m->depth) ? MASKED : DENSE;
    uint8_t fg=!k ? OMITTED : k==n ? DENSE : MASKED;
    uint8_t h[MAP_HEADER]={'Z','T','M','E',1,m->width,m->height,m->depth,m->bank,bg,fg,al,pl,0};
    put16(h+14,m->count);put16(h+16,m->fill);
    put32(h+18,m->art_stamp);
    put32(h+22,m->pal_stamp);
    if (!out->write(out->context,h,sizeof(h)) ||
        !out->write(out->context,m->art,al) || (pl && !out->write(out->context,m->pal,pl))) return 0;
    if (bg==MASKED) select_layer(p,m,0,n);
    if (!save_layer(out,p,0,bg,n,m->depth)) return 0;
    if (fg==MASKED) select_layer(p,m,1,n);
    return save_layer(out,p,1,fg,n,m->depth);
}
static uint8_t take(MapStream *in,void *p,uint16_t n,uint32_t *left) {
    if (n>*left || !in->read(in->context,p,n)) return 0;
    *left-=n;
    return 1;
}
static uint8_t load_layer(MapStream *in,MapStorage *p,const MapInfo *m,uint8_t l,uint8_t enc,
                          uint16_t n,uint32_t *left) {
    uint16_t k=0,b=bitsize(n);
    if (enc==MASKED) {
        if (!take(in,bitmap,b,left) || !tail_ok(bitmap,n)) return 0;
        for (uint16_t i=0;i<n;++i) k+=map_bit(bitmap,i);
        if (!k || k==n) return 0;
    } else if (enc==DENSE) k=n;
    if (idsize(k,m->depth)>*left) return 0;
    if (l) {
        if (enc!=MASKED) {
            memset(bitmap,enc==DENSE ? 255 : 0,b);
            if (enc==DENSE && (n&7)) bitmap[b-1]=(1u<<(n&7))-1;
        }
        p->write(p->context,MAP_OCC,bitmap,b);
    }
    uint16_t remain=k;
    uint8_t cursor=0, size=0;
    // Fill the staged low plane in ascending order; each byte has a fixed
    // offset, including default-filled and empty cells.
    for (uint16_t i=0;i<n;++i) {
        uint8_t low=l ? 0 : m->fill;
        if (selected(enc,i)) {
            if (cursor==size) {
                size=MIN(CHUNK_LEN,remain);
                if (!take(in,chunk,size,left)) return 0;
                remain-=size;cursor=0;
            }
            low=chunk[cursor++];
            if (low>=m->count) return 0;
        }
        p->write(p->context,MAP_LOW(l)+i,&low,1);
    }
    remain=m->depth==4 ? bitsize(k) : 0;
    uint8_t packed=0,bit=0,c=0,outbit=1;
    cursor=size=0;
    for (uint16_t i=0;i<n;++i) {
        uint8_t high=!l && (m->fill>>8);
        if (selected(enc,i)) {
            high=0;
            if (m->depth==4) {
                if (!bit) {
                    if (cursor==size) {
                        size=MIN(CHUNK_LEN,remain);
                        if (!take(in,chunk,size,left)) return 0;
                        remain-=size;cursor=0;
                    }
                    c=chunk[cursor++];bit=1;
                }
                high=(c&bit)!=0;bit<<=1;
                if (high) {
                    uint8_t low;
                    p->read(p->context,MAP_LOW(l)+i,&low,1);
                    if (256u+low>=m->count) return 0;
                }
            }
        }
        if (high) packed|=outbit;
        outbit<<=1;
        if (!outbit || i+1==n) {
            p->write(p->context,MAP_HIGH(l)+(i>>3),&packed,1);
            packed=0;outbit=1;
        }
    }
    return !bit || !(c & (uint8_t)~(bit-1));
}
uint8_t map_load(MapStream *in,MapStorage *p,MapInfo *m,uint32_t bytes) {
    uint8_t h[MAP_HEADER];
    if (!take(in,h,sizeof(h),&bytes) ||
        memcmp(h,"ZTME",4) || h[4]!=1 || h[9]>MASKED || h[10]>MASKED || h[13] ||
        !h[11] || h[11]>=MAP_PATH || h[12]>=MAP_PATH) return 0;
    m->width=h[5];m->height=h[6];m->depth=h[7];m->bank=h[8];
    m->count=get16(h+14);m->fill=get16(h+16);
    m->art_stamp=get32(h+18);m->pal_stamp=get32(h+22);
    if (!map_valid(m) || !take(in,m->art,h[11],&bytes) || !relative(m->art,h[11]) ||
        (h[12] && (!take(in,m->pal,h[12],&bytes) || !relative(m->pal,h[12])))) return 0;
    m->art[h[11]]=m->pal[h[12]]=0;
    uint16_t n=(uint16_t)m->width*m->height;
    return load_layer(in,p,m,0,h[9],n,&bytes) && load_layer(in,p,m,1,h[10],n,&bytes) && !bytes;
}
