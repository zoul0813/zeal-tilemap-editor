#pragma once
#include "map.h"
// Output buffers are MAP_PATH bytes. Input and output must not alias.
uint8_t path_absolute(const char *directory,const char *name,char *out);
uint8_t path_relative(const char *map,const char *target,char *out);
uint8_t path_asset(const char *map,const char *ref,char *out);
uint8_t path_suffix(const char *name,const char *ext);
const char *path_stem_end(const char *leaf);
void path_parent(const char *name,char *out);
