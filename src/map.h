#pragma once

#include <stdint.h>

enum { MAP_W=80, MAP_H=40, MAP_N=MAP_W*MAP_H, MAP_BITS=MAP_N/8,
       MAP_PATH=128, MAP_HEADER=26 };

typedef struct {
#ifdef __SDCC
    /* Keep the background bytes and masks resident. An open document owns
       its foreground bytes in a ZealOS page at MAP_LOW(1). */
    uint8_t low[MAP_N];
    uint8_t foreground_page;
#else
    uint8_t low[2][MAP_N];
#endif
    uint8_t high[2][MAP_BITS];
    uint8_t occupied[MAP_BITS];
} MapPlanes;

typedef struct {
    uint8_t width,height,depth,bank;
    uint16_t count,fill;
    uint32_t art_stamp,pal_stamp;
    char art[MAP_PATH],pal[MAP_PATH];  /* map-relative, never the shell CWD */
} MapInfo;

typedef struct {
    void *context;
    uint8_t (*read)(void *,void *,uint16_t);
    uint8_t (*write)(void *,const void *,uint16_t);
} MapStream;

// storage is a resident MapPlanes in the editor, or an offset into one
// allocated physical staging page. Never keep it mapped through stream I/O.
typedef struct {
    void *context;
    void (*read)(void *,uint16_t,void *,uint16_t);
    void (*write)(void *,uint16_t,const void *,uint16_t);
} MapStorage;

uint8_t map_bit(const uint8_t *p,uint16_t n);
void map_setbit(uint8_t *p,uint16_t n,uint8_t value);
uint16_t map_tile(const MapPlanes *p,uint8_t layer,uint16_t n);
void map_paint(MapPlanes *p,uint8_t layer,uint16_t n,uint16_t id,uint8_t present);
uint8_t map_valid(const MapInfo *m);
uint8_t map_load(MapStream *in,MapStorage *p,MapInfo *m,uint32_t bytes);
uint8_t map_save(MapStream *out,const MapPlanes *p,const MapInfo *m);

// Storage offsets are fixed regardless of actual map dimensions.
#define MAP_LOW(l) ((uint16_t)(l)*MAP_N)
#define MAP_HIGH(l) (2*MAP_N+(uint16_t)(l)*MAP_BITS)
#define MAP_OCC (2*MAP_N+2*MAP_BITS)
