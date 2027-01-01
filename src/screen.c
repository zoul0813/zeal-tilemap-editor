#include "suite_ui.h"
#include "zeal_ui_dark.h"
static void suite_init(void);
#include "screen.h"
#include <string.h>
#include <zos_video.h>
#include <zos_vfs.h>
#include <zvb_hardware.h>
#include <zvb_gfx.h>

#define FB (VID_MEM_TILESET_ADDR >> 14)
#define PAL (VID_MEM_PHYS_ADDR_START >> 14)
/* Keep the shell palette beyond the 320x200 bitmap's visible scanlines. */
#define SAVED_PALETTE_OFFSET (320u * 200u - 3u * 16384u)
#define PALETTE_BYTES 512
// Borrow user page 2, not the kernel's page 0. The stock PIO ISR
// samples the keyboard pin on entry; masking interrupts during a copy can
// outlast that pulse. Keep this module's mapped routines in page 1 and
// their stack in page 3; do not call syscalls while page 2 is borrowed.
#define WINDOW 0x8000u
static __sfr __at(0xf2) mmu_write;
static u8 page2(void) __naked {
    // Reads select the virtual page in the high two address bits.
    __asm
        ld a,#0x80
        in a,(#0xf2)
        ret
    __endasm;
}
static gfx_context gfx;
// File I/O transfers must not cross a user page boundary.
u8 work_pixels[512];
static u16 art_ui_colors[256-BASE];
u8 remap[256-BASE], bank_remap[16];

static u8 overlaps_window(const void *data, u16 n) {
    u16 start=(u16)data;
    return start<0xc000u && (start>=WINDOW || n>WINDOW-start);
}
// SDCC ABI: A = page, DE = offset; stack = buffer, length, write flag.
static void mapped_copy(u8 page, u16 offset, void *data, u16 n, u8 put) __naked {
    (void)page;(void)offset;(void)data;(void)n;(void)put;
    __asm
        ld l,a
        call _page2
        ld h,a
        ld a,l
        push hl
        out (_mmu_write),a
        set 7,d
        ld iy,#4
        add iy,sp
        ld l,0(iy)
        ld h,1(iy)
        ld c,2(iy)
        ld b,3(iy)
        ld a,4(iy)
        or a
        jr nz,ztme_copy_dir
        ex de,hl
    ztme_copy_dir:
        ld a,b
        or c
        jr z,ztme_copy_done
        ldir
    ztme_copy_done:
        pop hl
        ld a,h
        out (_mmu_write),a
        pop hl
        pop bc
        pop bc
        inc sp
        jp (hl)
    __endasm;
}
static void bounced_copy(u8 page, u16 offset, u8 *data, u16 n, u8 put) {
    u8 bounce[256];
    while (n) {
        u16 chunk=n>sizeof(bounce) ? sizeof(bounce) : n;
        if (put) memcpy(bounce,data,chunk);
        mapped_copy(page,offset,bounce,chunk,put);
        if (!put) memcpy(data,bounce,chunk);
        offset+=chunk;data+=chunk;n-=chunk;
    }
}
void bank_copy(u8 page, u16 offset, void *data, u16 n, u8 put) {
    if (overlaps_window(data,n)) bounced_copy(page,offset,data,n,put);
    else mapped_copy(page,offset,data,n,put);
}
// A = page, DE = offset. Read a single byte with the user aperture mapped.
u8 bank_byte(u8 page, u16 offset) __naked {
    (void)page;(void)offset;
    __asm
        ld l,a
        call _page2
        ld h,a
        ld a,l
        out (_mmu_write),a
        set 7,d
        ld a,(de)
        ld l,a
        ld a,h
        out (_mmu_write),a
        ld a,l
        ret
    __endasm;
}
static void row_copy(u16 a, void *data, u16 n, u8 store) {
    u8 *p=data;
    u16 off = a & 16383, room = 16384 - off;
    u8 page = FB + (a >> 14);
    if (n > room) {
        bank_copy(page++, off, p, room, store);
        p += room;
        n -= room;
        off = 0;
    }
    bank_copy(page, off, p, n, store);
}
static void row(u16 a, const u8 *p, u16 n) { row_copy(a,(void *)p,n,1); }
void cursor_transfer(void *target, u16 x, u16 y, u8 w, u8 h, u8 *data, u8 store) {
    u16 a=y*320u+x;
    (void)target;
    while (h--) {
        row_copy(a,data,w,store);
        data+=8;
        a+=320;
    }
}
// HL = framebuffer offset, DE = 256-byte tile. Aligned scanlines:
// copy exactly 16 pixels, restoring the borrowed page at the end.
static void blit_aligned(u16 offset,const u8 *data) __naked {
    (void)offset;(void)data;
    __asm
        push ix
        push hl
        pop ix
        ex de,hl
        call _page2
        push af
        ld a,#16
        .db 0x08 ; EX AF, AF alternate
    ztme_blit_row:
        .db 0xdd,0x7c ; LD A, IXH
        rlca
        rlca
        and #3
        add a,#0x44 ; bitmap physical pages: VID_MEM_TILESET_ADDR >> 14
        out (_mmu_write),a
        .db 0xdd,0x7c ; LD A, IXH
        and #63
        or #0x80
        ld d,a
        .db 0xdd,0x5d ; LD E, IXL
        .rept 16
        ldi
        .endm
        ld bc,#320
        add ix,bc
        .db 0x08 ; EX AF, AF alternate
        dec a
        jr z,ztme_blit_done
        .db 0x08 ; EX AF, AF alternate
        jr ztme_blit_row
    ztme_blit_done:
        pop af
        out (_mmu_write),a
        pop ix
        ret
    __endasm;
}
static void bounced_blit(u16 offset,const u8 *data) {
    u8 bounce[256];
    memcpy(bounce,data,sizeof(bounce));
    blit_aligned(offset,bounce);
}
void blit(u16 x, u8 y, const u8 *data) {
    u16 a = (u16)y * 320 + x;
    // A scanline step is a multiple of 64; only these x positions can
    // straddle a page. The picker uses the split-safe copy there.
    if ((x&63)>48) {
        for (u8 i=0;i<16;++i,a+=320,data+=16) row(a,data,16);
    } else if (overlaps_window(data,256)) bounced_blit(a,data);
    else blit_aligned(a,data);
}
// HL = offset, DE = length (nonzero), stack = ink. Write without reading VRAM.
static void fill_row(u16 off,u16 n,u8 ink) __naked {
    (void)off;(void)n;(void)ink;
    __asm
        set 7,h
        ld iy,#2
        add iy,sp
        srl d
        rr e
        ld b,e
        ld a,0(iy)
        // Enter halfway through the first pair when the width is odd.
        jr nc,ztme_fill_pair
        inc b
        jr ztme_fill_tail
    ztme_fill_pair:
        ld (hl),a
        inc hl
    ztme_fill_tail:
        ld (hl),a
        inc hl
        djnz ztme_fill_pair
        pop hl
        inc sp
        jp (hl)
    __endasm;
}
void rect(u16 x, u8 y, u16 w, u8 h, u8 ink) {
    u16 a = (u16)y * 320 + x;
    if (!w || !h) return;
    u8 former=page2();
    do {
        u16 off=a&16383, room=16384-off;
        u8 page=FB+(a>>14);
        mmu_write=page;
        if (w>room) {
            fill_row(off,room,ink);
            mmu_write=page+1;
            fill_row(0,w-room,ink);
        } else fill_row(off,w,ink);
        a+=320;
    } while (--h);
    mmu_write=former;
}
static u8 ui_color_map[256-BASE];
static void fit_ui_colors(const u16 *colors) {
    for (u16 i=BASE; i<256; ++i) {
        u16 best=65535;
        for (u16 j=0; j<BASE; ++j) {
            int r=(colors[i] >> 11)-(colors[j] >> 11);
            int g=((colors[i] >> 5)&63)-((colors[j] >> 5)&63);
            int b=(colors[i]&31)-(colors[j]&31);
            u16 d=4*(r*r+b*b)+g*g;
            if (d<best) { best=d;ui_color_map[i-BASE]=j; }
        }
    }
}
void screen_colors(const u16 *rgb) {
    memcpy(art_ui_colors,rgb+BASE,sizeof(art_ui_colors));
    fit_ui_colors(rgb);
    bank_copy(PAL,VID_MEM_PALETTE_OFFSET,(void *)rgb,PALETTE_BYTES,1);
    screen_palette(0);
}
void screen_palette(u8 exact) {
    u8 border=exact ? 0 : BASE;
    for (u8 i=0;i<sizeof remap;++i) remap[i]=exact ? BASE+i : ui_color_map[i];
    /* The artwork colors below BASE are already installed in either mode. */
    bank_copy(PAL,VID_MEM_PALETTE_OFFSET+BASE*2,
              exact ? art_ui_colors : (void *)zui_dark_theme.rgb565,sizeof(art_ui_colors),1);
    bank_copy(FB+3, 16383, &border, 1, 1);
}
void screen_bank(u8 bank) {
    u8 color=bank<<4;
    for (u8 i=0;i<16;++i,++color)
        bank_remap[i]=color<BASE ? color : remap[color-BASE];
}
void screen_init(void) {
    u16 *colors=(u16 *)work_pixels;
    suite_init();
    bank_copy(PAL,VID_MEM_PALETTE_OFFSET,work_pixels,PALETTE_BYTES,0);
    gfx_enable_screen(0);
    gfx_initialize(ZVB_CTRL_VID_MODE_BITMAP_320_MODE,&gfx);
    bank_copy(FB+3,SAVED_PALETTE_OFFSET,work_pixels,PALETTE_BYTES,1);
    for (u16 i=0; i<256; ++i) {
        u8 n = i * 181u;
        colors[i] = ((u16)(n >> 5) * 31 / 7 << 11) |
                    ((u16)((n >> 2) & 7) * 63 / 7 << 5) | ((n & 3) * 31 / 3);
    }
    screen_colors(colors);
    gfx_enable_screen(1);
}
void screen_exit(void) {
    bank_copy(FB+3,SAVED_PALETTE_OFFSET,work_pixels,PALETTE_BYTES,0);
    bank_copy(PAL,VID_MEM_PALETTE_OFFSET,work_pixels,PALETTE_BYTES,1);
    ioctl(DEV_STDOUT, CMD_RESET_SCREEN, 0);
}
// 5x7 columns from zoul0813/zeal-sprite-editor, a4e0008, src/video.c.
// Labels fold lowercase; only the ASCII glyphs used after folding are stored.
static const u8 digits[][5]={
    {62, 81, 73, 69, 62}, {0, 66, 127, 64}, {98, 81, 73, 73, 70}, {34, 65, 73, 73, 54}, {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57}, {62, 73, 73, 73, 50}, {1, 113, 9, 5, 3}, {54, 73, 73, 73, 54}, {38, 73, 73, 73, 62}
};
/* Expand one digit per call: keep the inner path short without tripling its code. */
static void digit_span(u8 *dst,const u8 *glyph,u8 mask,u8 paper) {
    dst[0]=glyph[0]&mask ? INK : paper;
    dst[1]=glyph[1]&mask ? INK : paper;
    dst[2]=glyph[2]&mask ? INK : paper;
    dst[3]=glyph[3]&mask ? INK : paper;
    dst[4]=glyph[4]&mask ? INK : paper;
    dst[5]=paper;
}
void num(u16 x,u8 y,u16 n,u8 paper) {
    const u8 *a=digits[n/100], *b=digits[n/10%10], *c=digits[n%10];
    u16 dst=(u16)y*320+x;
    u8 line[18];
    for (u8 mask=1;mask<128;mask<<=1,dst+=320) {
        digit_span(line,a,mask,paper);
        digit_span(line+6,b,mask,paper);
        digit_span(line+12,c,mask,paper);
        row(dst,line,18);
    }
}

zui editor_ui;
static void adapter_fill(void *target, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t c) {
    (void)target;
    rect(x, y, w, h, c);
}
static void adapter_write(void *target, uint16_t x, uint16_t y, const uint8_t *data, uint16_t w) {
    (void)target;
    row(y * 320u + x, data, w);
}
static const zui_renderer adapter = {adapter_fill, adapter_write, 0};
static void suite_init(void) { zui_init(&editor_ui, &zui_dark_theme, &adapter, 0, 320, 200, work_pixels, 320); }
void text(uint16_t x, uint8_t y, const char *s, u8 ink, u8 paper) {
    zui_label(&editor_ui, x, y, s, ink, paper);
}
void suite_button(uint16_t x, uint8_t y, uint16_t w, const char *text, uint8_t active) {
    zui_rect area = {x, y, w, 12};
    zui_button(&editor_ui, area, text, active);
}
void suite_dialog(uint16_t x, uint8_t y, uint16_t w, uint8_t h, const char *title) {
    zui_rect area = {x, y, w, h};
    zui_dialog(&editor_ui, area, title);
}
