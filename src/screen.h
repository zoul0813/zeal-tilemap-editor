#pragma once
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
#define BASE 250
enum { PANEL = BASE + 1, EDGE, INK, ACCENT, CURSOR };
void screen_init(void);
void screen_exit(void);
void screen_colors(const u16 *rgb);
void screen_palette(u8 exact);
void screen_bank(u8 bank);
void cursor_transfer(void *, u16 x, u16 y, u8 w, u8 h, u8 *data, u8 store);
void bank_copy(u8 page, u16 offset, void *data, u16 n, u8 put);
u8 bank_byte(u8 page, u16 offset);
void rect(u16 x, u8 y, u16 w, u8 h, u8 ink);
void text(u16 x, u8 y, const char *s, u8 ink, u8 paper);
void num(u16 x, u8 y, u16 n, u8 paper);
void blit(u16 x, u8 y, const u8 *data);
extern u8 remap[256-BASE], bank_remap[16], work_pixels[512];
