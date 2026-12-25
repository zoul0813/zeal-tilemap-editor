#include "screen.h"
#include <string.h>
#include <zos_video.h>
#include <zos_vfs.h>
#include <zvb_hardware.h>
#include <zvb_gfx.h>

#define FB (VID_MEM_TILESET_ADDR >> 14)
#define PAL (VID_MEM_PHYS_ADDR_START >> 14)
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
static u16 saved[256], colors[256];
static u8 remap_storage[511];
u8 *remap;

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
// HL = offset, DE = length (nonzero), stack = ink. Seed and propagate.
static void fill_row(u16 off,u16 n,u8 ink) __naked {
    (void)off;(void)n;(void)ink;
    __asm
        set 7,h
        ld iy,#2
        add iy,sp
        ld a,0(iy)
        ld (hl),a
        dec de
        ld a,d
        or e
        jr z,ztme_fill_done
        ld b,d
        ld c,e
        ld d,h
        ld e,l
        inc de
        ldir
    ztme_fill_done:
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
static void fit_ui_colors(void) {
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
    memcpy(colors,rgb,sizeof(colors));
    fit_ui_colors();screen_palette(0);
}
void screen_palette(u8 exact) {
    static const u16 ui[]={0x10c5,0x21a9,0x42ae,0xef9e,0x46f7,0xfe67};
    u8 border=exact ? 0 : BASE;
    for (u16 i=BASE;i<256;++i) remap[i]=exact ? i : ui_color_map[i-BASE];
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, colors, sizeof(colors), 1);
    if (!exact) bank_copy(PAL, VID_MEM_PALETTE_OFFSET+BASE*2, (void *)ui, sizeof(ui), 1);
    bank_copy(FB+3, 16383, &border, 1, 1);
}
void screen_init(void) {
    // The 8bpp compositing loop uses the index directly as the low byte.
    remap=(u8 *)(((u16)remap_storage+255u)&0xff00u);
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, saved, sizeof(saved), 0);
    for (u16 i=0; i<256; ++i) {
        u8 n = i * 181u;
        colors[i] = ((u16)(n >> 5) * 31 / 7 << 11) |
                    ((u16)((n >> 2) & 7) * 63 / 7 << 5) | ((n & 3) * 31 / 3);
    }
    gfx_enable_screen(0);
    gfx_initialize(ZVB_CTRL_VID_MODE_BITMAP_320_MODE, &gfx);
    for (u16 i=0;i<BASE;++i) remap[i]=i;
    fit_ui_colors();screen_palette(0);
    gfx_enable_screen(1);
}
void screen_exit(void) {
    bank_copy(PAL, VID_MEM_PALETTE_OFFSET, saved, sizeof(saved), 1);
    ioctl(DEV_STDOUT, CMD_RESET_SCREEN, 0);
}
// 5x7 columns from zoul0813/zeal-sprite-editor, a4e0008, src/video.c.
// Labels fold lowercase; only the ASCII glyphs used after folding are stored.
static const u8 digits[][5]={
    {62, 81, 73, 69, 62}, {0, 66, 127, 64}, {98, 81, 73, 73, 70}, {34, 65, 73, 73, 54}, {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57}, {62, 73, 73, 73, 50}, {1, 113, 9, 5, 3}, {54, 73, 73, 73, 54}, {38, 73, 73, 73, 62}
};
// Same font, transposed to packed scanlines for faster multi-character labels.
static const u8 scanlines[][7]={
    {0,0,0,0,0,0,0}, {4,4,4,4,4,0,4}, {20,20,0,0,0,0,0}, {10,10,31,10,31,10,10}, {4,15,20,14,5,30,4},
    {25,25,2,4,8,19,19}, {12,18,20,8,21,18,13}, {8,8,0,0,0,0,0}, {2,4,8,8,8,4,2}, {8,4,2,2,2,4,8},
    {0,4,21,14,21,4,0}, {0,4,4,31,4,4,0}, {0,0,0,0,12,4,8}, {0,0,0,31,0,0,0}, {0,0,0,0,0,12,12},
    {0,0,1,2,4,8,16}, {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,6,8,16,31}, {14,17,1,6,1,17,14},
    {2,6,10,18,31,2,2}, {31,16,30,1,1,17,14}, {14,17,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,17,14}, {0,12,12,0,12,12,0}, {0,12,12,0,12,4,8}, {2,4,8,16,8,4,2}, {0,0,31,0,31,0,0},
    {16,8,4,2,4,8,16}, {14,17,1,2,4,0,4}, {14,17,23,21,23,16,14}, {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30},
    {14,17,16,16,16,17,14}, {28,18,17,17,17,18,28}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16}, {14,17,16,23,17,17,15},
    {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14}, {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17}, {17,17,25,21,19,17,17}, {14,17,17,17,17,17,14}, {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13},
    {30,17,17,30,20,18,17}, {14,17,16,14,1,17,14}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14}, {17,17,17,17,17,10,4},
    {17,17,17,21,21,27,17}, {17,17,10,4,10,17,17}, {17,17,17,10,4,4,4}, {31,1,2,4,8,16,31}, {14,8,8,8,8,8,14},
    {0,0,16,8,4,2,1}, {14,2,2,2,2,2,14}, {4,10,17,0,0,0,0}, {0,0,0,0,0,0,31}, {8,4,2,0,0,0,0},
};
// SDCC: A holds the packed pixels, DE points at six output bytes.
static void glyph_row(u8 bits,u8 *dest,u8 ink,u8 paper) __naked {
    (void)bits;(void)dest;(void)ink;(void)paper;
    __asm
        ld hl,#2
        add hl,sp
        ld b,(hl)
        inc hl
        ld c,(hl)
        add a,a
        add a,a
        add a,a
        ld h,a
        .rept 5
        sla h
        ld a,c
        jr nc,.+3
        ld a,b
        ld (de),a
        inc de
        .endm
        ld a,c
        ld (de),a
        pop hl
        inc sp
        inc sp
        jp (hl)
    __endasm;
}
void text(u16 x, u8 y, const char *s, u8 ink, u8 paper) {
    u8 line[60];
    const u8 *glyph[53];
    u8 count=0, max=(320-x)/6;
    while (*s && count<max) {
        u8 c=*s++;
        if (c>='a' && c<='z') c-=32;
        glyph[count++]=scanlines[c>=32 && c<=96 ? c-32 : 0];
    }
    u16 dst=(u16)y*320+x;
    for (u8 r=0;r<7;++r,dst+=320) {
        u16 pos=dst;
        u8 n=0;
        for (u8 j=0;j<count;++j) {
            glyph_row(glyph[j][r],line+n,ink,paper);
            n+=6;
            if (n==sizeof(line)) { row(pos,line,n);pos+=n;n=0; }
        }
        if (n) row(pos,line,n);
    }
}
// Fast path for the frequently repainted status counters.
void num(u16 x, u8 y, u16 n, u8 paper) {
    const u8 *a=digits[n/100], *b=digits[n/10%10], *c=digits[n%10];
    u8 line[18];
    u16 dst=(u16)y*320+x;
    line[5]=line[11]=line[17]=paper;
    for (u8 bit=1;bit<128;bit<<=1,dst+=320) {
        line[0]=a[0]&bit ? INK : paper;
        line[1]=a[1]&bit ? INK : paper;
        line[2]=a[2]&bit ? INK : paper;
        line[3]=a[3]&bit ? INK : paper;
        line[4]=a[4]&bit ? INK : paper;
        line[6]=b[0]&bit ? INK : paper;
        line[7]=b[1]&bit ? INK : paper;
        line[8]=b[2]&bit ? INK : paper;
        line[9]=b[3]&bit ? INK : paper;
        line[10]=b[4]&bit ? INK : paper;
        line[12]=c[0]&bit ? INK : paper;
        line[13]=c[1]&bit ? INK : paper;
        line[14]=c[2]&bit ? INK : paper;
        line[15]=c[3]&bit ? INK : paper;
        line[16]=c[4]&bit ? INK : paper;
        row(dst,line,18);
    }
}
