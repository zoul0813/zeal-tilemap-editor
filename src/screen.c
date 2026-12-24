#include "screen.h"
#include <string.h>
#include <zos_video.h>
#include <zos_vfs.h>
#include <zvb_hardware.h>
#include <zvb_gfx.h>

#define FB (VID_MEM_TILESET_ADDR >> 14)
#define PAL (VID_MEM_PHYS_ADDR_START >> 14)
static const __sfr __banked __at(0xf0) mmu_read;
static __sfr __at(0xf0) mmu_write;
static u8 kernel_page;
static gfx_context gfx;
static u16 saved[256], colors[256];
u8 remap[256], work_pixels[512];

// Only code, buffers and stack outside the borrowed first 16 KiB are used here.
void bank_copy(u8 page, u16 offset, void *data, u16 n, u8 put) {
    __asm__("di");
    mmu_write = page;
    if (put) memcpy((void *)offset, data, n);
    else memcpy(data, (const void *)offset, n);
    mmu_write = kernel_page;
    __asm__("ei");
}
static void row(u16 a, const u8 *p, u16 n) {
    u16 off = a & 16383, room = 16384 - off;
    u8 page = FB + (a >> 14);
    if (n > room) {
        bank_copy(page++, off, (void *)p, room, 1);
        p += room;
        n -= room;
        off = 0;
    }
    bank_copy(page, off, (void *)p, n, 1);
}
void blit(u16 x, u8 y, const u8 *data) {
    u16 a = (u16)y * 320 + x;
    // Tiles and the 320-byte scanline stride are 16-byte aligned. No row
    // can span pages. The side thumbnail uses x=264, which also cannot
    // straddle a page at its screen rows (y=34..49).
    for (u8 i=0; i<16; ++i, a+=320, data+=16) {
        u8 page=FB+(a>>14);
        u16 off=a&16383;
        __asm__("di");
        mmu_write=page;
        memcpy((void *)off,data,16);
        mmu_write=kernel_page;
        __asm__("ei");
    }
}
static u8 line[80];
void rect(u16 x, u8 y, u16 w, u8 h, u8 ink) {
    u16 a = (u16)y * 320 + x;
    while (h--) {
        u16 off=a&16383, room=16384-off;
        u8 page=FB+(a>>14);
        __asm__("di");
        mmu_write=page;
        if (w>room) {
            memset((void *)off,ink,room);
            mmu_write=page+1;
            memset((void *)0,ink,w-room);
        } else memset((void *)off,ink,w);
        mmu_write=kernel_page;
        __asm__("ei");
        a+=320;
    }
}
void screen_colors(const u16 *rgb) { memcpy(colors,rgb,sizeof(colors));screen_palette(0); }
void screen_palette(u8 exact) {
    static const u16 ui[] = {0x10c5, 0x21a9, 0x42ae, 0xef9e, 0x46f7, 0xfe67};
    u8 border = exact ? 0 : BASE;
    for (u16 i=0; i<256; ++i) remap[i] = i;
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, colors, sizeof(colors), 1);
    if (!exact) {
        bank_copy(PAL, VID_MEM_PALETTE_OFFSET + BASE*2, (void *)ui, sizeof(ui), 1);
        for (u16 i=BASE; i<256; ++i) {
            u16 best = 65535;
            for (u16 j=0; j<BASE; ++j) {
                int r = (colors[i] >> 11) - (colors[j] >> 11);
                int g = ((colors[i] >> 5) & 63) - ((colors[j] >> 5) & 63);
                int b = (colors[i] & 31) - (colors[j] & 31);
                u16 d = 4*(r*r+b*b) + g*g;
                if (d < best) { best = d; remap[i] = j; }
            }
        }
    }
    bank_copy(FB+3, 16383, &border, 1, 1);
}
void screen_init(void) {
    kernel_page = mmu_read;
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, saved, sizeof(saved), 0);
    for (u16 i=0; i<256; ++i) {
        u8 n = i * 181u;
        colors[i] = ((u16)(n >> 5) * 31 / 7 << 11) |
                    ((u16)((n >> 2) & 7) * 63 / 7 << 5) | ((n & 3) * 31 / 3);
    }
    gfx_enable_screen(0);
    gfx_initialize(ZVB_CTRL_VID_MODE_BITMAP_320_MODE, &gfx);
    screen_palette(0);
    gfx_enable_screen(1);
}
void screen_exit(void) {
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, saved, sizeof(saved), 1);
    ioctl(DEV_STDOUT, CMD_RESET_SCREEN, 0);
}
// Original 3x5 labels, one packed three-bit row per octal digit.
static const u16 glyphs[] = {
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
    025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227, 071153,
    055655, 044447, 057555, 057755, 025552, 065644, 025573, 065655, 034216, 072222,
    055557, 055552, 055775, 055255, 055222, 071247
};
void text(u16 x, u8 y, const char *s, u8 ink, u8 paper) {
    for (u8 r=0; r<6; ++r) {
        u16 n=0, start=x;
        for (const char *p=s; *p && start+n+5<=320; ++p) {
            char c=*p;
            if (c>='a' && c<='z') c-=32;
            u16 g = c>='A' && c<='Z' ? glyphs[c-'A'+10] : c>='0' && c<='9' ? glyphs[c-'0'] :
                c=='-' ? 00700 : c=='.' ? 00002 : c=='/' ? 011244 : c=='*' ? 02720 :
                c==':' ? 02020 : c=='?' ? 061202 : 0;
            u8 bits = r<5 ? (g >> ((4-r)*3)) & 7 : 0;
            line[n++] = (bits & 4) ? ink : paper;
            line[n++] = (bits & 2) ? ink : paper;
            line[n++] = (bits & 1) ? ink : paper;
            line[n++] = paper;
            line[n++] = paper;
            if (n==sizeof(line)) {
                row((u16)(y+r)*320+start,line,n);
                start+=n;
                n=0;
            }
        }
        if (n) row((u16)(y+r)*320+start, line, n);
    }
}
void num(u16 x, u8 y, u16 n, u8 paper) {
    u16 a=glyphs[n/100], b=glyphs[n/10%10], c=glyphs[n%10];
    u16 dst=(u16)y*320+x;
    for (u8 i=0; i<5; ++i, dst+=320) {
        line[0] = a&040000 ? INK : paper;
        line[1] = a&020000 ? INK : paper;
        line[2] = a&010000 ? INK : paper;
        line[3] = line[4] = paper;
        line[5] = b&040000 ? INK : paper;
        line[6] = b&020000 ? INK : paper;
        line[7] = b&010000 ? INK : paper;
        line[8] = line[9] = paper;
        line[10] = c&040000 ? INK : paper;
        line[11] = c&020000 ? INK : paper;
        line[12] = c&010000 ? INK : paper;
        row(dst,line,13);
        a <<= 3; b <<= 3; c <<= 3;
    }
}
