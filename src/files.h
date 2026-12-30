#pragma once
#include "map.h"
uint8_t *files_canvas_buffer(void);

extern MapPlanes document;
extern MapInfo info;
extern char map_name[MAP_PATH];
extern uint8_t loaded,dirty,art_ready;
extern uint16_t error_cell;
extern uint8_t error_layer,raw_collision;

// New and relink take paths typed in ZShell's current directory; native
// references are resolved against the specified map instead.
const char *files_new(const char *art,const char *pal,uint8_t width,uint8_t height,uint8_t depth,uint8_t bank);
const char *files_open(const char *path,const char *art_override,const char *pal_override);
const char *files_relink(const char *art,const char *pal);
const char *files_save(const char *path);
const char *files_import(const char *path,uint8_t layer,int16_t empty);
const char *files_export(const char *bg,const char *fg,uint8_t empty,uint8_t acknowledge);
uint8_t files_exists(const char *path);
void files_tile(uint16_t id,uint8_t *data);
void files_release(void);
