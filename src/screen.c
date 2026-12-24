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
static u16 saved[256], colors[256];
static u8 remap_storage[511];
u8 *remap, work_pixels[512];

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
// Original 3x5 labels, one packed three-bit row per octal digit.
static const u16 glyphs[] = {
    075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
    025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227, 071153,
    055655, 044447, 057555, 057755, 025552, 065644, 025573, 065655, 034216, 072222,
    055557, 055552, 055775, 055255, 055222, 071247
};
void text(u16 x, u8 y, const char *s, u8 ink, u8 paper) {
    u8 line[80];
    u16 packed[64];
    u8 shades[8][3];
    u8 count=0, max=(320-x)/5;
    // Decode each glyph once and advance its packed scanline in place.
    while (*s && count<max) {
        char c=*s++;
        if (c>='a' && c<='z') c-=32;
        packed[count++]=c>='A' && c<='Z' ? glyphs[c-'A'+10] : c>='0' && c<='9' ? glyphs[c-'0'] :
            c=='-' ? 00700 : c=='.' ? 00002 : c=='/' ? 011244 : c=='*' ? 02720 :
            c==':' ? 02020 : c=='?' ? 061202 : 0;
    }
    if (!count) return;
    for (u8 i=0;i<8;++i) {
        shades[i][0]=i&4 ? ink : paper;
        shades[i][1]=i&2 ? ink : paper;
        shades[i][2]=i&1 ? ink : paper;
    }
    u16 dst=(u16)y*320+x;
    for (u8 r=0;r<5;++r,dst+=320) {
        u16 pos=dst;
        u8 n=0;
        for (u8 j=0;j<count;++j) {
            const u8 *color=shades[packed[j]>>12&7];
            packed[j]<<=3;
            line[n++]=color[0];line[n++]=color[1];line[n++]=color[2];
            line[n++]=paper;line[n++]=paper;
            if (n==sizeof(line)) { row(pos,line,n);pos+=n;n=0; }
        }
        if (n) row(pos,line,n);
    }
    rect(x,y+5,(u16)count*5,1,paper);
}
void num(u16 x, u8 y, u16 n, u8 paper) {
    u8 line[15];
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
