#include "screen.h"
#include "files.h"
#include <string.h>
#include <zos_sys.h>
#include <zos_keyboard.h>
#include <zos_vfs.h>

enum { VW=16,VH=10 };
enum { EDIT, PICKER, FORM, EXACT, MENU, NOTICE, HELP, CONFIRM };
#define bg work_pixels
#define fg (work_pixels+256)
#define depth info.depth
#define W info.width
#define H info.height
static u8 pixels[256];
static const u8 *bank_colors;
u8 x,y,left,top,layer,solo,mode,held,grid;
u16 brush,pick;
static u8 running=1,show_pos;
static u16 limit(void) { return info.count; }
static u16 tile(u8 l,u16 n) {
    u16 low=document.low[l][n];
    return depth==8 ? low : low | ((u16)map_bit(document.high[l],n)<<8);
}
static void read_tile(u16 n,u8 *p) { files_tile(n,p); }
// Fixed-buffer hot loops: preserve IX, keep the two packed source pointers
// in alternate HL/DE, and leave the destination pointer in main DE.
static void compose8(void) __naked {
    __asm
        exx
        ld hl,#(_work_pixels+256)
        ld de,#_work_pixels
        exx
        ld de,#_pixels
        ld bc,#_remap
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
        ld l,a
        ld h,#0
        add hl,bc
        ld a,(hl)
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
        ld hl,#(_work_pixels+256)
        ld de,#_work_pixels
        exx
        ld de,#_pixels
        ld bc,(_bank_colors)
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
static void thumb(u16 id,u16 px,u8 py,u8 cursor,u8 lines) {
    read_tile(id,bg);
    memset(fg,0,depth==8 ? 256 : 128);
    compose();
    if (cursor || lines) outline(cursor ? CURSOR : EDGE);
    blit(px,py,pixels);
}
static void cell(u8 cx,u8 cy) {
    u16 n=(u16)cy*W+cx;
    u16 px=(u16)(cx-left)*16;
    u8 py=16+(cy-top)*16;
    u8 present=document.occupied[n>>3]&(1u<<(n&7));
    u8 cursor=mode==EDIT && x==cx && y==cy;
    if (solo && layer) {
        if (present) thumb(tile(1,n),px,py,cursor,grid && mode==EDIT);
        else {
            memset(pixels,BASE,256);
            if (cursor || (grid && mode==EDIT)) outline(cursor ? CURSOR : EDGE);
            blit(px,py,pixels);
        }
        return;
    }
    if (!present || solo) {
        thumb(tile(0,n),px,py,cursor,grid && mode==EDIT);
        return;
    }
    read_tile(tile(0,n),bg);
    read_tile(tile(1,n),fg);
    compose();
    if (cursor || (grid && mode==EDIT)) outline(cursor ? CURSOR : EDGE);
    blit(px,py,pixels);
}
static void coords(void) {
    num(15,180,x,PANEL); num(40,180,y,PANEL);
    num(95,180,left,PANEL); num(115,180,top,PANEL);
    text(225,180,dirty ? "*" : " ",CURSOR,PANEL);
}
static void side(void) {
    rect(256,16,64,160,PANEL);
    text(263,23,"TILE",ACCENT,PANEL);
    thumb(brush,264,34,0,0);
    num(284,39,brush,PANEL);
    text(263,64,"LAYER",ACCENT,PANEL);
    text(263,75,layer ? "FOREGROUND" : "BACKGROUND",INK,PANEL);
    text(263,95,"VIEW",ACCENT,PANEL);
    text(263,106,solo ? "ACTIVE ONLY" : "COMPOSITE",INK,PANEL);
    text(263,130,depth==4 ? "4BPP" : "8BPP",ACCENT,PANEL);
    num(263,142,W,PANEL); text(280,142,"X",INK,PANEL); num(287,142,H,PANEL);
}
static void canvas(void) {
    if (!loaded) return;
    for (u8 cy=top;cy<H && cy<top+VH;++cy)
        for (u8 cx=left;cx<W && cx<left+VW;++cx) cell(cx,cy);
}
static void redraw(void) {
    rect(0,0,320,200,mode==EXACT ? 0 : BASE);
    bank_colors=remap+(u16)info.bank*16;
    canvas();
    if (mode==EXACT) return;
    rect(0,0,320,16,PANEL);
    text(4,5,"ZEAL TILEMAP EDITOR",ACCENT,PANEL);
    text(209,5,"F1 HELP  F10 MENU",INK,PANEL);
    if (loaded) side();
    else {
        text(18,44,"N: NEW MAP   O: OPEN MAP",INK,BASE);
        text(18,59,"LINK ART FROM ZEAL SPRITE EDITOR",ACCENT,BASE);
    }
    rect(0,176,320,24,PANEL);
    if (loaded) {
        text(4,180,"X    Y    SCROLL",INK,PANEL);
        const char *base=strrchr(map_name,'/');
        char short_name[17];
        strncpy(short_name,base ? base+1 : "UNTITLED",16);short_name[16]=0;
        text(141,180,short_name,INK,PANEL);
        coords();
    }
    text(4,191,"N NEW  O OPEN  F2 SAVE  A SAVE AS  F3 TILES  TAB LAYER  F5 ART",INK,PANEL);
}

enum { NEW, OPEN, SAVE_AS, RELINK, IMPORT, EXPORT, FILL, ACTIVE, GRID, QUIT };
static const char *menu_items[]={"NEW MAP","OPEN MAP","SAVE AS","RELINK ART","IMPORT RAW LAYER",
    "EXPORT RAW PAIR","BACKGROUND FILL TILE","TOGGLE ACTIVE-ONLY VIEW","TOGGLE GRID","QUIT"};
static const char *new_labels[]={"TILESET .ZTS","PALETTE .ZTP - BLANK AUTO / - DEFAULT","WIDTH 1-80","HEIGHT 1-40","BPP 4 OR 8","BANK 0-15 (4BPP ONLY)"};
static const char *open_labels[]={"MAP .ZTME","RELINK TILESET .ZTS - OPTIONAL","RELINK PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
static const char *raw_import[]={"LAYER .ZTM","FOREGROUND EMPTY BYTE - BLANK LITERAL"};
static const char *raw_export[]={"NEW BACKGROUND .ZTM","NEW FOREGROUND .ZTM","FOREGROUND EMPTY BYTE - DEFAULT 255"};
static const char *save_labels[]={"MAP .ZTME"};
static const char *relink_labels[]={"TILESET .ZTS","PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
static u8 action,field,choice,picking_fill,shift,ctrl,question;
static char form_paths[3][MAP_PATH], values[4][4];
static const char *message;
static u8 notice_to_form;

enum { DISCARD_DOC, OVERWRITE_MAP, COLLISION };

static void restore(void) { mode=EDIT;held=0;redraw(); }
static void panel(u8 top,u8 height,const char *title) {
    rect(8,top,304,height,EDGE);
    rect(9,top+1,302,height-2,PANEL);
    text(16,top+6,title,ACCENT,PANEL);
}
static void draw_notice(const char *s,u8 flags) {
    mode=NOTICE;message=s;notice_to_form=flags&1;show_pos=flags&2;
    panel(61,71,"ZEAL TILEMAP EDITOR");
    text(16,81,message,INK,PANEL);
    if (show_pos) {
        text(16,94,error_layer ? "FG  X      Y" : "BG  X      Y",ACCENT,PANEL);
        num(45,94,error_cell%W,PANEL);num(81,94,error_cell/W,PANEL);
    }
    text(16,115,"ENTER OR ESC TO CONTINUE",ACCENT,PANEL);
}
#define notice(s,f,p) draw_notice(s,(f)|((p)<<1))
static void confirm(u8 reason,const char *s) {
    mode=CONFIRM;question=reason;held=0;
    panel(64,69,"CONFIRM");
    text(16,84,s,INK,PANEL);
    if (reason==COLLISION) text(16,94,"RAW IMPORT AS EMPTY WILL LOSE THOSE CELLS",INK,PANEL);
    text(16,113,"Y YES     N OR ESC CANCEL",ACCENT,PANEL);
}
static u8 fields(void) {
    return action==NEW ? 6 : action==OPEN || action==EXPORT ? 3 :
           action==RELINK ? 2 : action==IMPORT && layer ? 2 : 1;
}
static char *value(u8 i) {
    if (action==NEW && i>=2) return values[i-2];
    if (action==IMPORT && i==1) return values[0];
    if (action==EXPORT && i==2) return values[0];
    return form_paths[i];
}
static u8 numeric(u8 i) { return (action==NEW && i>=2) || (action==IMPORT && i==1) || (action==EXPORT && i==2); }
static void paint_field(u8 i) {
    u8 yy=53+i*19;
    char *v=value(i);
    u16 len=strlen(v);
    rect(16,yy,288,8,BASE);
    text(19,yy+1,len>56 ? v+len-56 : v,i==field ? CURSOR : INK,BASE);
}
static void form(void) {
    const char **labels=action==NEW ? new_labels : action==OPEN ? open_labels : action==RELINK ? relink_labels :
        action==IMPORT ? raw_import : action==EXPORT ? raw_export : save_labels;
    panel(17,158,menu_items[action]);
    for (u8 i=0;i<fields();++i) {
        text(16,44+i*19,labels[i],ACCENT,PANEL);
        paint_field(i);
    }
    text(16,163,"TAB NEXT FIELD   ENTER APPLY   ESC CANCEL",INK,PANEL);
    if (action==EXPORT) text(16,144,"RAW HAS NO PALETTE BANK OR OCCUPANCY",INK,PANEL);
}
static void default_exports(void) {
    if (!map_name[0]) return;
    uint16_t n=strlen(map_name)-5;
    const char *base=strrchr(map_name,'/');
    if (n+8>=MAP_PATH || !base || n-(base-map_name+1)+7>16) return;
    memcpy(form_paths[0],map_name,n);memcpy(form_paths[1],map_name,n);
    strcpy(form_paths[0]+n,"-bg.ztm");strcpy(form_paths[1]+n,"-fg.ztm");
}
static void begin_action(void) {
    if (action==QUIT) { running=0;return; }
    mode=FORM;field=0;
    memset(form_paths,0,sizeof(form_paths));memset(values,0,sizeof(values));
    if (action==NEW) {
        strcpy(values[0],"80");strcpy(values[1],"40");strcpy(values[2],"8");strcpy(values[3],"0");
    } else if (action==EXPORT) { strcpy(values[0],"255");default_exports(); }
    else if (action==SAVE_AS && map_name[0]) strcpy(form_paths[0],map_name);
    form();
}
static void picker(void) {
    u16 start=(pick/160)*160;
    rect(0,16,256,160,BASE);
    for (u16 i=start;i<start+160 && i<limit();++i) {
        u8 j=i-start;
        thumb(i,(j&15)*16,16+(j>>4)*16,i==pick,0);
    }
    rect(0,191,320,8,PANEL);
    text(4,191,picking_fill ? "BACKGROUND FILL: ARROWS / PAGE / ENTER / ESC" :
                              "TILE PICKER: ARROWS / PAGE / ENTER / ESC",INK,PANEL);
    num(263,157,pick,PANEL);
}
static void start_action(u8 a) {
    if (mode!=EDIT) restore();
    held=0;action=a;
    if ((a==NEW || a==OPEN || a==QUIT) && dirty) confirm(DISCARD_DOC,"DISCARD UNSAVED MAP CHANGES?");
    else if (a==NEW || a==OPEN || a==QUIT) begin_action();
    else if (!loaded) notice("NEW OR OPEN A MAP FIRST",0,0);
    else if (a==ACTIVE) { solo^=1;redraw(); }
    else if (a==GRID) { grid^=1;redraw(); }
    else if (a==FILL) {
        if (!art_ready) { notice("RELINK ART BEFORE PICKING A TILE",0,0);return; }
        mode=PICKER;pick=info.fill;picking_fill=1;picker();
    } else begin_action();
}
static int number(const char *v) {
    int n=0;
    if (!*v) return -1;
    while (*v) {
        if (*v<'0' || *v>'9') return -2;
        n=n*10+*v++-'0';
        if (n>255) return -2;
    }
    return n;
}
static void apply_form(u8 yes) {
    const char *e=0;
    u8 pos=0;
    if (action==NEW) {
        int w=number(values[0]),h=number(values[1]),d=number(values[2]),b=number(values[3]);
        if (w<1 || w>80 || h<1 || h>40 || (d!=4 && d!=8) || b<0 || b>15 || (d==8 && b))
            e="USE VALID DIMENSIONS, DEPTH AND BANK";
        else e=files_new(form_paths[0],form_paths[1],w,h,d,b);
    } else if (action==OPEN) e=files_open(form_paths[0],form_paths[1],form_paths[2]);
    else if (action==SAVE_AS) {
        if (!yes && files_exists(form_paths[0])) { confirm(OVERWRITE_MAP,"REPLACE EXISTING MAP? BACKUP FIRST");return; }
        e=files_save(form_paths[0]);
    } else if (action==RELINK) e=files_relink(form_paths[0],form_paths[1]);
    else if (action==IMPORT) {
        int mark=layer ? number(values[0]) : -1;
        if (mark==-2) e="EMPTY MARKER MUST BE A BYTE OR BLANK";
        else { e=files_import(form_paths[0],layer,mark);pos=e && !strcmp(e,"RAW TILE ID OUTSIDE TILESET"); }
    } else if (action==EXPORT) {
        int mark=number(values[0]);
        if (mark==-2) e="EMPTY MARKER MUST BE A BYTE OR BLANK";
        else {
            e=files_export(form_paths[0],form_paths[1],mark<0 ? 255 : mark,yes);
            if (e && !yes && !strcmp(e,"PAINTED TILE MATCHES RAW EMPTY BYTE")) {
                confirm(COLLISION,e);return;
            }
            pos=e && !strcmp(e,"RAW TILE ID ABOVE 255");
        }
    }
    if (e) { notice(e,1,pos);return; }
    if (action==NEW || action==OPEN) { x=y=left=top=brush=layer=solo=0; }
    if (action==RELINK && brush>=limit()) brush=0;
    restore();
    if (action==EXPORT) notice("EXPORTED BOTH RAW LAYERS",0,0);
}
static void menu(void) {
    panel(17,158,"MAP MENU");
    for (u8 i=0;i<sizeof(menu_items)/sizeof(*menu_items);++i)
        text(16,35+i*11,menu_items[i],choice==i ? CURSOR : INK,PANEL);
    text(16,156,"ARROWS   ENTER SELECT   ESC CANCEL",ACCENT,PANEL);
}
static void help(void) {
    panel(17,158,"KEYS");
    text(16,39,"ARROWS MOVE AND SCROLL - SPACE PAINT",INK,PANEL);
    text(16,52,"BACKSPACE ERASE - HOLD SPACE WITH ARROWS",INK,PANEL);
    text(16,65,"TAB LAYER - I SAMPLE TILE - V ACTIVE ONLY",INK,PANEL);
    text(16,78,"F3 TILE PICKER - PGUP/PGDN CHANGE PAGE",INK,PANEL);
    text(16,91,"F5 EXACT PALETTE - G GRID - F10 MAP MENU",INK,PANEL);
    text(16,104,"N NEW - O OPEN - F2 SAVE - A SAVE AS",INK,PANEL);
    text(16,117,"FILL TILE CHANGES FUTURE BACKGROUND ERASES",INK,PANEL);
    text(16,130,"RAW IMPORT IS LITERAL UNLESS YOU SET A MARKER",INK,PANEL);
    text(16,152,"ESC CLOSE HELP - Q QUITS FROM CANVAS",ACCENT,PANEL);
}
static void paint_cell(u8 op) {
    u16 n=(u16)y*W+x;
    map_paint(&document,layer,n,op==1 ? brush : layer ? 0 : info.fill,op==1);
    dirty=1;
}
void dispatch_key(u8 k) {
    int dx=(k==KB_RIGHT_ARROW)-(k==KB_LEFT_ARROW);
    int dy=(k==KB_DOWN_ARROW)-(k==KB_UP_ARROW);
    if (mode==NOTICE) {
        if (k==KB_ESC || k=='\n') {
            restore();
            if (notice_to_form && k=='\n') { mode=FORM;form(); }
        }
        return;
    }
    if (mode==CONFIRM) {
        if (k=='y') {
            if (question==DISCARD_DOC) begin_action();else apply_form(1);
        } else if (k=='n' || k==KB_ESC) {
            restore();
            if (question!=DISCARD_DOC) { mode=FORM;form(); }
        }
        return;
    }
    if (mode==FORM) {
        if (k==KB_ESC) { restore();return; }
        if (k=='\n') { apply_form(0);return; }
        if (k=='\t' || dy) {
            u8 before=field;
            field=dy<0 || (k=='\t' && shift) ? (field+fields()-1)%fields() : (field+1)%fields();
            paint_field(before);paint_field(field);return;
        }
        char *v=value(field);
        uint16_t n=strlen(v);
        if (k=='u' && ctrl) v[0]=0;
        else if (k=='\b' && n) v[n-1]=0;
        else if (k>=32 && k<127 && n<(numeric(field) ? 3 : MAP_PATH-1)) {
            if (numeric(field) && (k<'0' || k>'9')) return;
            if (shift) {
                if (k>='a' && k<='z') k-=32;
                else if (k==';') k=':';
                else if (k=='-') k='_';
            }
            v[n]=k;v[n+1]=0;
        }
        paint_field(field);return;
    }
    if (mode==EXACT) { screen_palette(0);restore();return; }
    if (mode==HELP) { if (k==KB_ESC || k==KB_F1 || k=='\n') restore();return; }
    if (mode==MENU) {
        if (k==KB_ESC || k==KB_F10) restore();
        else if (k=='\n') start_action(choice);
        else if (dy) { choice=(choice+10+dy)%10;menu(); }
        return;
    }
    if (mode==PICKER) {
        if (k==KB_ESC || k=='\n') {
            if (k=='\n') {
                if (picking_fill) { if (info.fill!=pick) dirty=1;info.fill=pick; }
                else brush=pick;
            }
            restore();return;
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
                thumb(old,(a&15)*16,16+(a>>4)*16,0,0);
                thumb(pick,(b&15)*16,16+(b>>4)*16,1,0);
                num(263,157,pick,PANEL);
            }
        }
        return;
    }
    if (k=='n') { start_action(NEW);return; }
    if (k=='o') { start_action(OPEN);return; }
    if (k=='q' || k==KB_ESC) { start_action(QUIT);return; }
    if (k==KB_F10) { held=0;choice=0;mode=MENU;menu();return; }
    if (k==KB_F1) { held=0;mode=HELP;help();return; }
    if (!loaded) return;
    if (k=='a' || (k==KB_F2 && !map_name[0])) { start_action(SAVE_AS);return; }
    if (k==KB_F2) {
        const char *e=files_save(map_name);
        if (e) notice(e,0,0);else coords();
        return;
    }
    if (dx || dy) {
        int nx=x+dx,ny=y+dy;
        if (nx<0 || nx>=W || ny<0 || ny>=H) return;
        u8 ox=x,oy=y,ol=left,ot=top;
        x=nx;y=ny;
        if (x<left) left=x;
        if (x==left+VW) ++left;
        if (y<top) top=y;
        if (y==top+VH) ++top;
        if (held) paint_cell(held);
        if (left!=ol || top!=ot) { canvas();coords(); }
        else {
            cell(ox,oy);cell(x,y);
            if (dx) num(15,180,x,PANEL);
            if (dy) num(40,180,y,PANEL);
            if (held) text(225,180,"*",CURSOR,PANEL);
        }
    } else if (k==' ' || k=='\b') {
        held=k==' ';
        paint_cell(held ? 1 : 2);cell(x,y);text(225,180,"*",CURSOR,PANEL);
    } else if (k=='\t') { layer^=1;if (solo) redraw();else side(); }
    else if (k=='v') start_action(ACTIVE);
    else if (k=='g') start_action(GRID);
    else if (k=='i') {
        u16 n=(u16)y*W+x;
        if (!layer || map_bit(document.occupied,n)) { brush=tile(layer,n);side(); }
    } else if (k==KB_F3 && art_ready) { mode=PICKER;pick=brush;held=0;picking_fill=0;picker(); }
    else if (k==KB_F5) { mode=EXACT;held=0;screen_palette(1);redraw(); }
}
void poll(void) {
    static u8 released;
    u8 keys[16];
    u16 n=sizeof(keys);
    if (read(DEV_STDIN,keys,&n)) return;
    for (u8 i=0;i<n && running;++i) {
        u8 k=keys[i];
        if (k==KB_RELEASED) { released=1;continue; }
        if (k==KB_LEFT_SHIFT || k==KB_RIGHT_SHIFT) shift=!released;
        else if (k==KB_LEFT_CTRL || k==KB_RIGHT_CTRL) ctrl=!released;
        else if (!released) dispatch_key(k);
        else if (k==' ') held=0;
        released=0;
    }
}
int main(int argc,char **argv) {
    if (ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)(KB_MODE_RAW|KB_READ_NON_BLOCK))) return 1;
    screen_init();
    const char *error=argc && argv[0] && *argv[0] ? files_open(argv[0],"","") : 0;
    redraw();
    if (error) notice(error,0,0);
    while (running) poll();
    files_release();
    screen_exit();
    ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)KB_MODE_COOKED);
    return 0;
}
