// Native feasibility preview, not a file editor. See tests/README.md.
#include "screen.h"
#include <string.h>
#include <zos_sys.h>
#include <zos_keyboard.h>
#include <zos_vfs.h>

enum { W=80,H=40,N=W*H,B=N/8,VW=16,VH=10 };
enum { EDIT, PICKER, DIALOG, EXACT };
u8 plane[2][N], high[2][B], occupied[B];
static u8 art[4], bg[256], fg[256], pixels[256];
u8 x,y,left,top,depth=8,layer,solo,dirty,mode,held;
u16 brush=1, pick;
static u8 running=1;
static char path[32];
static u8 mask(u16 n) { return 1u << (n&7); }
static u16 tile(u8 l, u16 n) { return plane[l][n] + ((high[l][n>>3]&mask(n)) ? 256 : 0); }
static void set_tile(u8 l,u16 n,u16 id,u8 present) {
    u8 m=mask(n);
    plane[l][n]=id;
    if (id&256) high[l][n>>3]|=m; else high[l][n>>3]&=~m;
    if (l) {
        if (present) occupied[n>>3]|=m; else occupied[n>>3]&=~m;
    }
}
static u16 limit(void) { return depth==4 ? 512 : 256; }
static void read_tile(u16 n,u8 *p) {
    if (depth==8) bank_copy(art[n>>6],(n&63)<<8,p,256,0);
    else bank_copy(art[n>>7],(n&127)<<7,p,128,0);
}
// Fixed-buffer hot loops: preserve IX, keep the two packed source pointers
// in alternate HL/DE, and leave the destination pointer in main DE.
static void compose8(void) __naked {
    __asm
        exx
        ld hl,#_fg
        ld de,#_bg
        exx
        ld de,#_pixels
        ld bc,#(_remap-BASE)
        xor a
    ztme_8_loop:
        .db 0x08 ; EX AF, AF alternate
        exx
        ld a,(hl)
        or a
        jr nz,ztme_8_opaque
        ld a,(de)
    ztme_8_opaque:
        inc hl
        inc de
        exx
        cp #BASE
        jr c,ztme_8_store
        ld l,a
        ld h,#0
        add hl,bc
        ld a,(hl)
    ztme_8_store:
        ld (de),a
        inc de
        .db 0x08 ; EX AF, AF alternate
        dec a
        jr nz,ztme_8_loop
        ret
    __endasm;
}
static void compose4(void) __naked {
    __asm
        exx
        ld hl,#_fg
        ld de,#_bg
        exx
        ld de,#_pixels
        ld bc,#_bank_remap
        ld a,#128
    ztme_4_loop:
        .db 0x08 ; EX AF, AF alternate
        exx
        ld a,(hl)
        inc hl
        ld c,a
        ld a,(de)
        inc de
        ld b,a
        ld a,c
        and #0xf0
        jr nz,ztme_4_high
        ld a,b
    ztme_4_high:
        rrca
        rrca
        rrca
        rrca
        and #15
        exx
        ld l,a
        ld h,#0
        add hl,bc
        ld a,(hl)
        ld (de),a
        inc de
        exx
        ld a,c
        and #15
        jr nz,ztme_4_low
        ld a,b
        and #15
    ztme_4_low:
        exx
        ld l,a
        ld h,#0
        add hl,bc
        ld a,(hl)
        ld (de),a
        inc de
        .db 0x08 ; EX AF, AF alternate
        dec a
        jr nz,ztme_4_loop
        ret
    __endasm;
}
static void compose(void) {
    if (depth==8) compose8(); else compose4();
}
static void outline(u8 c) {
    memset(pixels,c,16);
    memset(pixels+240,c,16);
    for (u8 i=16; i<240; i+=16) pixels[i]=pixels[i+15]=c;
}
static void thumb(u16 id,u16 px,u8 py,u8 cursor) {
    read_tile(id,bg);
    memset(fg,0,depth==8 ? 256 : 128);
    compose();
    if (cursor) outline(CURSOR);
    blit(px,py,pixels);
}
static void cell(u8 cx,u8 cy) {
    u16 n=(u16)cy*W+cx;
    u16 px=(u16)(cx-left)*16;
    u8 py=16+(cy-top)*16;
    u8 present=occupied[n>>3]&mask(n);
    u8 cursor=mode==EDIT && x==cx && y==cy;
    if (solo && layer) {
        if (present) thumb(tile(1,n),px,py,cursor);
        else {
            memset(pixels,BASE,256);
            if (cursor) outline(CURSOR);
            blit(px,py,pixels);
        }
        return;
    }
    if (!present || solo) {
        thumb(tile(0,n),px,py,cursor);
        return;
    }
    read_tile(tile(0,n),bg);
    read_tile(tile(1,n),fg);
    compose();
    if (cursor) outline(CURSOR);
    blit(px,py,pixels);
}
static void coords(void) {
    num(15,180,x,PANEL); num(40,180,y,PANEL);
    num(95,180,left,PANEL); num(115,180,top,PANEL);
    text(220,180,dirty ? "*" : " ",CURSOR,PANEL);
}
static void side(void) {
    rect(256,16,64,160,PANEL);
    text(263,23,"TILE",ACCENT,PANEL);
    thumb(brush,264,34,0);
    num(284,39,brush,PANEL);
    text(263,64,"LAYER",ACCENT,PANEL);
    text(263,75,layer ? "FOREGROUND" : "BACKGROUND",INK,PANEL);
    text(263,95,"VIEW",ACCENT,PANEL);
    text(263,106,solo ? "ACTIVE ONLY" : "COMPOSITE",INK,PANEL);
    text(263,130,depth==4 ? "4BPP" : "8BPP",ACCENT,PANEL);
    text(263,142,"80 X 40",INK,PANEL);
}
static void canvas(void) {
    for (u8 cy=top;cy<top+VH;++cy)
        for (u8 cx=left;cx<left+VW;++cx) cell(cx,cy);
}
static void redraw(void) {
    if (mode==EXACT) rect(0,0,320,200,0);
    if (depth==4) screen_bank(5);
    canvas();
    if (mode==EXACT) return;
    rect(0,0,320,16,PANEL);
    text(4,5,"ZEAL TILEMAP EDITOR - NATIVE PREVIEW",ACCENT,PANEL);
    side();
    rect(0,176,320,24,PANEL);
    text(4,180,"X    Y    SCROLL          PREVIEW.ZTME",INK,PANEL);
    coords();
    text(4,191,"ARROWS MOVE  SPACE PAINT  TAB LAYER  F3 TILES  F10 MENU  F5 ART",INK,PANEL);
}
static void picker(void) {
    u16 start=(pick/160)*160;
    rect(0,16,256,160,BASE);
    for (u16 i=start;i<start+160 && i<limit();++i) {
        u8 j=i-start;
        thumb(i,(j&15)*16,16+(j>>4)*16,i==pick);
    }
    text(4,191,"TILE PICKER: ARROWS   PGUP/PGDN   ENTER PICK   ESC CANCEL       ",INK,PANEL);
    num(263,157,pick,PANEL);
}
static void dialog(void) {
    rect(16,54,224,72,EDGE);
    rect(17,55,222,70,PANEL);
    text(25,63,"OPEN MAP - PREVIEW ONLY",ACCENT,PANEL);
    rect(25,79,202,12,BASE);
    text(28,82,path,INK,BASE);
    text(25,107,"ESC CANCELS - FILE I/O NOT WIRED",INK,PANEL);
}
static void fixture(void) {
    u8 count=0;
    while (count<4) {
        if (palloc(&art[count])) {
            while (count) pfree(art[--count]);
            running=0;
            return;
        }
        ++count;
    }
    // Different pixel patterns in each physical slot; the 8bpp set uses all indices.
    for (u16 id=0;id<limit();++id) {
        for (u16 i=0;i<256;++i) {
            u8 a=i&15,b=i>>4;
            u8 v=((a^b)&4) ? id + (a^b)*7 : id*13 + a*3+b*5;
            if (((a+b+id)&7)<2) v=0;
            if (depth==8) pixels[i]=v;
            else if (i&1) pixels[i>>1]|=v&15;
            else pixels[i>>1]=v<<4;
        }
        if (depth==8) bank_copy(art[id>>6],(id&63)<<8,pixels,256,1);
        else bank_copy(art[id>>7],(id&127)<<7,pixels,128,1);
    }
    for (u8 r=0;r<H;++r) for (u8 c=0;c<W;++c) {
        u16 n=(u16)r*W+c;
        set_tile(0,n,(n*17+r*7)&(limit()-1),1);
        set_tile(1,n,(limit()-1-n*3)&(limit()-1),(r+c)%3!=0);
    }
}
void dispatch_key(u8 k) {
    int dx=(k==KB_RIGHT_ARROW)-(k==KB_LEFT_ARROW);
    int dy=(k==KB_DOWN_ARROW)-(k==KB_UP_ARROW);
    if (mode==DIALOG) {
        u8 n=strlen(path);
        if (k==KB_ESC) { mode=EDIT;redraw(); }
        else if (k=='\b' && n) { path[n-1]=0;dialog(); }
        else if (k>=32 && k<127 && n+1<sizeof(path)) { path[n]=k;path[n+1]=0;dialog(); }
        return;
    }
    if (mode==EXACT) {
        mode=EDIT;screen_palette(0);redraw();return;
    }
    if (mode==PICKER) {
        if (k==KB_ESC || k=='\n') {
            if (k=='\n') brush=pick;
            mode=EDIT;redraw();return;
        }
        int n=pick+dx+16*dy+(k==KB_PG_DOWN ? 160 : k==KB_PG_UP ? -160 : 0);
        if (n<0) n=0;
        if (n>=limit()) n=limit()-1;
        if (n!=pick) {
            u16 old=pick;
            pick=n;
            if (old/160!=pick/160) picker();
            else {
                u8 a=old%160,b=pick%160;
                thumb(old,(a&15)*16,16+(a>>4)*16,0);
                thumb(pick,(b&15)*16,16+(b>>4)*16,1);
                num(263,157,pick,PANEL);
            }
        }
        return;
    }
    if (dx || dy) {
        int nx=x+dx,ny=y+dy;
        if (nx<0 || nx>=W || ny<0 || ny>=H) return;
        u8 ox=x,oy=y,ol=left,ot=top;
        x=nx; y=ny;
        if (x<left) left=x;
        if (x==left+VW) ++left;
        if (y<top) top=y;
        if (y==top+VH) ++top;
        if (held) {
            set_tile(layer,(u16)y*W+x,held==1 ? brush : 0,held==1);
            dirty=1;
        }
        if (left!=ol || top!=ot) { canvas();coords(); }
        else {
            cell(ox,oy);cell(x,y);
            if (dx) num(15,180,x,PANEL);
            if (dy) num(40,180,y,PANEL);
            if (held) text(220,180,"*",CURSOR,PANEL);
        }
    } else if (k==' ' || k=='\b') {
        held=k==' ' ? 1 : 2;
        set_tile(layer,(u16)y*W+x,held==1 ? brush : 0,held==1);
        dirty=1;cell(x,y);text(220,180,"*",CURSOR,PANEL);
    } else if (k=='\t') { layer^=1; if (solo) redraw(); else side(); }
    else if (k=='v') { solo^=1;redraw(); }
    else if (k==KB_F3) { mode=PICKER;pick=brush;held=0;picker(); }
    else if (k==KB_F5) { mode=EXACT;held=0;screen_palette(1);redraw(); }
    else if (k=='o' || k=='n' || k=='a' || k==KB_F10) { mode=DIALOG;held=0;path[0]=0;dialog(); }
    else if (k=='q' || k==KB_ESC) running=0;
}
// Measured at entry with a pending key and at the next entry after rendering.
void poll(void) {
    static u8 released;
    u8 keys[16];
    u16 n=sizeof(keys);
    if (read(DEV_STDIN,keys,&n)) return;
    for (u8 i=0;i<n;++i) {
        u8 k=keys[i];
        if (k==KB_RELEASED) { released=1;continue; }
        if (!released) dispatch_key(k);
        else if ((k==' ' && held==1) || (k=='\b' && held==2)) held=0;
        released=0;
    }
}
int main(int argc,char **argv) {
    if (argc && argv[0] && argv[0][0]=='4') depth=4;
    if (ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)(KB_MODE_RAW|KB_READ_NON_BLOCK))) return 1;
    screen_init();
    fixture();
    if (running) {
        redraw();
        while (running) poll();
        for (u8 i=0;i<4;++i) pfree(art[i]);
    }
    screen_exit();
    ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)KB_MODE_COOKED);
    return 0;
}
