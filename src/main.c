#include "suite_ui.h"
#include "screen.h"
#include "files.h"
#include <string.h>
#include <zos_sys.h>
#include <zos_keyboard.h>
#include <zos_vfs.h>

enum { VW=16,VH=10 };
enum { EDIT, PICKER, FORM, EXACT, MENU, NOTICE, HELP, CONFIRM };
#define bg render_pixels
#define fg (render_pixels+256)
static u8 *render_pixels;
#define depth info.depth
#define W info.width
#define H info.height
static u8 *pixels;
static const u8 *bank_colors;
u8 x,y,left,top,layer,mode,held,grid;
u8 visible=3,tool;
static u8 feedback;
enum { CELL_INFO, UNCHANGED, HIDDEN, UNDER_FG };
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
        ld de,(_render_pixels)
        ld hl,#256
        add hl,de
        exx
        ld de,(_pixels)
        ld bc,(_remap)
        ld a,#64
    ztme_8_loop:
        .db 0x08 ; EX AF, AF alternate
        .rept 4
        exx
        ld a,(hl)
        or a
        jr nz,.+3
        ld a,(de)
        inc hl
        inc de
        exx
        ld l,a
        ld h,b
        ld a,(hl)
        ld (de),a
        inc de
        .endm
        .db 0x08 ; EX AF, AF alternate
        dec a
        jp nz,ztme_8_loop
        ret
    __endasm;
}
static void compose4(void) __naked {
    __asm
        exx
        ld de,(_render_pixels)
        ld hl,#256
        add hl,de
        exx
        ld de,(_pixels)
        ld bc,(_bank_colors)
        ld a,#32
    ztme_4_loop:
        .db 0x08 ; EX AF, AF alternate
        .rept 4
        exx
        ld a,(hl)
        inc hl
        ld c,a
        ld a,(de)
        inc de
        ld b,a
        ld a,c
        and #0xf0
        jr nz,.+3
        ld a,b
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
        jr nz,.+5
        ld a,b
        and #15
        exx
        ld l,a
        ld h,#0
        add hl,bc
        ld a,(hl)
        ld (de),a
        inc de
        .endm
        .db 0x08 ; EX AF, AF alternate
        dec a
        jp nz,ztme_4_loop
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
    if (!(visible&1)) {
        if ((visible&2) && present) thumb(tile(1,n),px,py,cursor,grid && mode==EDIT);
        else {
            memset(pixels,mode==EXACT ? 0 : BASE,256);
            if (cursor || (grid && mode==EDIT)) outline(cursor ? CURSOR : EDGE);
            blit(px,py,pixels);
        }
        return;
    }
    if (!present || !(visible&2)) {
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
    num(161,193,x,PANEL);num(188,193,y,PANEL);
    text(88,193,dirty ? "*" : " ",CURSOR,PANEL);
}
static const char *feedback_label;
static u16 feedback_id=65535;
static void cell_feedback(void) {
    u16 n=(u16)y*W+x, id=65535;
    const char *label;
    u8 ink=INK;
    if (feedback==UNCHANGED) { label="NO CHANGE";ink=ACCENT; }
    else if (feedback==HIDDEN) { label=layer ? "FG HIDDEN" : "BG HIDDEN";ink=CURSOR; }
    else if (feedback==UNDER_FG) { label="BG UNDER FG";ink=CURSOR; }
    else if (layer && !map_bit(document.occupied,n)) label="FG EMPTY";
    else { label=layer ? "FG ID" : "BG ID";id=tile(layer,n); }
    if (label!=feedback_label) {
        rect(0,184,160,8,PANEL);
        text(4,185,label,ink,PANEL);
        feedback_label=label;feedback_id=65535;
    }
    if (id!=feedback_id) { num(36,185,id,PANEL);feedback_id=id; }
}
static void brush_panel(void) {
    if (art_ready) thumb(brush,263,32,0,0);
    num(298,38,brush,PANEL);
}
static void side(void) {
    rect(256,16,64,160,PANEL);
    text(263,23,"BRUSH",ACCENT,PANEL);
    text(282,38,"ID",INK,PANEL);brush_panel();
    text(263,54,"F3 TILES",INK,PANEL);
    text(263,66,"PGUP PREV",INK,PANEL);
    text(263,75,"PGDN NEXT",INK,PANEL);
    text(263,87,layer ? "ACTIVE FG" : "ACTIVE BG",CURSOR,PANEL);
    text(263,99,layer ? " " : "*",CURSOR,PANEL);
    text(270,99,visible&1 ? "BG ON  1" : "BG OFF 1",INK,PANEL);
    text(263,113,layer ? "*" : " ",CURSOR,PANEL);
    text(270,113,visible&2 ? "FG ON  2" : "FG OFF 2",INK,PANEL);
    text(263,132,"TAB LAYER",ACCENT,PANEL);
}
static const char *const tabs[]={"FILE","EDIT","TOOLS","TILES","VIEW","HELP"};
static void tab(u8 i,u8 active) {
    u16 px=26+45*i;
    u8 paper=active ? ACCENT : PANEL;
    rect(px,0,i==5 ? 28 : 36,11,paper);
    text(px+2,3,tabs[i],active ? BASE : INK,paper);
}
static void bar(void) {
    zui_fill(&editor_ui,editor_ui.layout->header,PANEL);
    rect(0,11,320,5,BASE);
    text(2,3,"ZTME",ACCENT,PANEL);
    for (u8 i=0;i<6;++i) text(28+45*i,3,tabs[i],INK,PANEL);
    text(279,3,!loaded ? "- BPP" : depth==4 ? "4 BPP" : "8 BPP",ACCENT,PANEL);
}
static void status(void) {
    zui_fill(&editor_ui,editor_ui.layout->status,PANEL);
    if (loaded) {
        const char *base=strrchr(map_name,'/');
        char short_name[17];
        strncpy(short_name,base ? base+1 : "UNTITLED",14);short_name[14]=0;
        text(4,193,short_name,INK,PANEL);
        text(101,193,tool ? "ERASER" : "PENCIL",CURSOR,PANEL);
        text(151,193,"X",INK,PANEL);text(178,193,"Y",INK,PANEL);coords();
    }
    text(268,193,"F1 HELP",ACCENT,PANEL);
}
static void canvas(void) {
    if (!loaded) return;
    for (u8 cy=top;cy<H && cy<top+VH;++cy)
        for (u8 cx=left;cx<W && cx<left+VW;++cx) cell(cx,cy);
}
static void redraw(void) {
    u8 paper=mode==EXACT ? 0 : BASE;
    u16 right=loaded ? (u16)(W-left<VW ? W-left : VW)*16 : 0;
    u8 bottom=loaded ? (H-top<VH ? H-top : VH)*16 : 0;
    if (right<256) rect(right,16,256-right,160,paper);
    if (bottom<160 && right) rect(0,16+bottom,right,160-bottom,paper);
    if (mode==EXACT) {
        rect(0,0,320,16,paper);rect(256,16,64,160,paper);rect(0,176,320,24,paper);
    } else if (!loaded) rect(256,16,64,160,paper);
    bank_colors=remap+(u16)info.bank*16;
    canvas();
    if (mode==EXACT) return;
    bar();
    if (loaded) side();
    else {
        text(18,44,"N: NEW MAP   O: OPEN MAP",INK,BASE);
        text(18,59,"LINK ART FROM ZEAL SPRITE EDITOR",ACCENT,BASE);
    }
    rect(0,176,320,16,PANEL);
    text(4,177,"SPACE APPLY   BKSP ERASE   F10 MENU",INK,PANEL);
    feedback_label=0;
    if (loaded) cell_feedback();
    status();
}

enum { NEW, OPEN, SAVE_AS, RELINK, IMPORT, EXPORT, FILL, SHOW_BG, GRID, QUIT, SHOW_FG, SAVE, PEN, ERASE, SAMPLE, BROWSE, COLORS, GUIDE, PREV_TILE, NEXT_TILE };
static const char *const menu_items[]={"NEW","OPEN","SAVE AS","RELINK ART","IMPORT RAW LAYER",
    "EXPORT RAW PAIR","BACKGROUND FILL","SHOW BG","GRID","QUIT", "SHOW FG","SAVE","PENCIL","ERASER","PICK","BROWSE","EXACT PALETTE","HELP","PREVIOUS TILE","NEXT TILE"};
static const char *new_labels[]={"TILESET .ZTS","PALETTE .ZTP - BLANK AUTO / - DEFAULT","WIDTH 1-80","HEIGHT 1-40","BPP 4 OR 8","BANK 0-15 (4BPP ONLY)"};
static const char *open_labels[]={"MAP .ZTME","RELINK TILESET .ZTS - OPTIONAL","RELINK PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
static const char *raw_import[]={"LAYER .ZTM","FOREGROUND EMPTY BYTE - BLANK LITERAL"};
static const char *raw_export[]={"NEW BACKGROUND .ZTM","NEW FOREGROUND .ZTM","FOREGROUND EMPTY BYTE - DEFAULT 255"};
static const char *save_labels[]={"MAP .ZTME"};
static const char *relink_labels[]={"TILESET .ZTS","PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
u8 choice,menu_tab;
static u8 dropdown_width;
static u8 action,field,picking_fill,shift,ctrl,question;
static char form_paths[3][MAP_PATH], values[4][4];
static const char *message;
static u8 notice_to_form;

enum { DISCARD_DOC, OVERWRITE_MAP, COLLISION };

static void restore(void) { mode=EDIT;held=0;redraw(); }
static void panel(u8 top,u8 height,const char *title) {
    suite_dialog(8,top,304,height,title);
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
    text(19,yy+1,len>47 ? v+len-47 : v,i==field ? CURSOR : INK,BASE);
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
static void border(u16 id,u8 active) {
    u8 j=id%128;
    zui_rect r = {(u16)(j&15)*20,18+(j>>4)*20,20,20};
    zui_selection(&editor_ui,r,active);
}
static void picker_header(void) {
    rect(0,0,320,11,PANEL);rect(0,11,320,5,BASE);
    text(3,4,picking_fill ? "TILES / BG FILL" : "TILES / BRUSH",ACCENT,PANEL);
    text(125,4,"ID",INK,PANEL);num(140,4,pick,PANEL);
    text(170,4,"COUNT",INK,PANEL);num(200,4,limit(),PANEL);
    text(230,4,"PAGE",INK,PANEL);num(256,4,pick/128+1,PANEL);
}
static void picker(void) {
    u16 start=(pick/128)*128;
    rect(0,16,320,168,BASE);
    for (u16 i=start;i<start+128 && i<limit();++i) {
        u8 j=i-start;
        thumb(i,2+(u16)(j&15)*20,20+(j>>4)*20,0,0);
    }
    border(pick,1);picker_header();
    rect(0,184,320,16,PANEL);
    text(4,187,"ARROWS MOVE   PGUP/DN PAGE   ENTER APPLY   ESC CANCEL",INK,PANEL);
}
static void help(void);
static void start_action(u8 a) {
    held=0;action=a;
    if ((a==NEW || a==OPEN || a==QUIT) && dirty) confirm(DISCARD_DOC,"DISCARD UNSAVED MAP CHANGES?");
    else if (a==NEW || a==OPEN || a==QUIT) begin_action();
    else if (a==GUIDE) { mode=HELP;help(); }
    else if (!loaded) notice("NEW OR OPEN A MAP FIRST",0,0);
    else if (a==SHOW_BG || a==SHOW_FG) { visible^=a==SHOW_BG ? 1 : 2;feedback=0;redraw(); }
    else if (a==GRID) { grid^=1;redraw(); }
    else if (a==PEN || a==ERASE) { tool=a==ERASE;feedback=0;status();cell_feedback(); }
    else if (a==PREV_TILE || a==NEXT_TILE) {
        u16 old=brush;
        if (a==PREV_TILE && brush) --brush;
        if (a==NEXT_TILE && brush+1<limit()) ++brush;
        if (old!=brush) brush_panel();
    }
    else if (a==COLORS) { mode=EXACT;screen_palette(1);redraw(); }
    else if (a==SAMPLE) {
        u16 n=(u16)y*W+x;
        feedback=0;
        if (!(visible&(1<<layer))) feedback=HIDDEN;
        else if (!layer || map_bit(document.occupied,n)) { brush=tile(layer,n);brush_panel(); }
        cell_feedback();
    } else if (a==SAVE && map_name[0]) {
        const char *e=files_save(map_name);
        if (e) notice(e,0,0);else coords();
    } else if (a==FILL || a==BROWSE) {
        if (!art_ready) { notice("RELINK ART BEFORE PICKING A TILE",0,0);return; }
        mode=PICKER;picking_fill=a==FILL;pick=picking_fill ? info.fill : brush;picker();
    } else { if (a==SAVE) action=SAVE_AS;begin_action(); }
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
    if (action==NEW || action==OPEN) { x=y=left=top=brush=layer=feedback=0;visible=3; }
    if (action==RELINK && brush>=limit()) brush=0;
    restore();
    if (action==EXPORT) notice("EXPORTED BOTH RAW LAYERS",0,0);
}
static const u8 offsets[]={0,5,8,11,15,19,20};
static const u8 commands[]={NEW,OPEN,SAVE,SAVE_AS,QUIT,IMPORT,EXPORT,FILL,PEN,ERASE,SAMPLE,
                            BROWSE,PREV_TILE,NEXT_TILE,RELINK,SHOW_BG,SHOW_FG,GRID,COLORS,GUIDE};
static const char *const shortcuts[]={"N","O","F2","A","Q","","","","P","E","I","F3","PgUp","PgDn","","1","2","G","F5","F1"};
static u8 menu_width(void) {
    u8 width=0;
    for (u8 i=offsets[menu_tab];i<offsets[menu_tab+1];++i) {
        u8 keylen=strlen(shortcuts[i]);
        u8 w=15+6*(strlen(menu_items[commands[i]])+(keylen ? keylen+2 : 0));
        if (w>width) width=w;
    }
    return width;
}
static u16 menu_x(u8 width) {
    u16 x=26+45*menu_tab;
    return x+width>320 ? 320-width : x;
}
static void menu_row(u8 i) {
    u8 width=dropdown_width;u16 px=menu_x(width);u8 py=12+12*(i-offsets[menu_tab]);
    u8 a=commands[i],paper=i==choice ? ACCENT : EDGE;
    u8 ink=i==choice ? BASE : INK;
    suite_button(px,py,width,"",i==choice);
    if ((a==SHOW_BG && (visible&1)) || (a==SHOW_FG && (visible&2)) ||
        (a==GRID && grid) || (a==PEN && !tool) || (a==ERASE && tool))
        text(px+3,py+3,"*",ink,paper);
    text(px+11,py+3,menu_items[a],ink,paper);
    text(px+width-4-6*strlen(shortcuts[i]),py+3,shortcuts[i],ink,paper);
}
static void menu(void) {
    dropdown_width=menu_width();
    tab(menu_tab,1);
    for (u8 i=offsets[menu_tab];i<offsets[menu_tab+1];++i) menu_row(i);
}
static void menu_restore(void) {
    u8 width=dropdown_width;u16 px=menu_x(width),end=px+width;
    u8 stop=12+12*(offsets[menu_tab+1]-offsets[menu_tab]);
    mode=EDIT;tab(menu_tab,0);
    rect(px,12,width,4,BASE);
    rect(px,16,width,stop-16,BASE);
    if (!loaded) { redraw();return; }
    if (end>256) side();
    for (u8 cy=top;cy<H && 16+(cy-top)*16<stop;++cy)
        for (u8 cx=left+px/16;cx<W && cx<left+VW && (u16)(cx-left)*16<end;++cx) cell(cx,cy);
}
static void help(void) {
    panel(17,158,"KEYS");
    text(16,39,"ARROWS MOVE AND SCROLL - SPACE PAINT",INK,PANEL);
    text(16,52,"BACKSPACE ERASE - HOLD SPACE WITH ARROWS",INK,PANEL);
    text(16,65,"TAB LAYER - I SAMPLE TILE - 1 BG / 2 FG",INK,PANEL);
    text(16,78,"F3 BROWSE - PGUP PREV TILE / PGDN NEXT TILE",INK,PANEL);
    text(16,91,"F5 EXACT PALETTE - G GRID - F10 MAP MENU",INK,PANEL);
    text(16,104,"N NEW - O OPEN - F2 SAVE - A SAVE AS",INK,PANEL);
    text(16,117,"FILL TILE CHANGES FUTURE BACKGROUND ERASES",INK,PANEL);
    text(16,130,"RAW IMPORT IS LITERAL UNLESS YOU SET A MARKER",INK,PANEL);
    text(16,152,"ESC CLOSE HELP - Q QUITS FROM CANVAS",ACCENT,PANEL);
}
static void paint_cell(u8 op) {
    u16 n=(u16)y*W+x;
    u16 id=op==1 ? brush : layer ? 0 : info.fill;
    u8 present=!layer || map_bit(document.occupied,n);
    if (!(visible&(1<<layer))) { feedback=HIDDEN;return; }
    if ((layer && op==2) ? !present : present && tile(layer,n)==id) { feedback=UNCHANGED;return; }
    map_paint(&document,layer,n,id,op==1);
    dirty=1;feedback=CELL_INFO;
    if (!layer && (visible&2) && map_bit(document.occupied,n)) {
        read_tile(tile(1,n),fg);
        u16 count=depth==8 ? 256 : 128;
        u8 opaque=1;
        for (u16 j=0;j<count;++j) if (!fg[j] || (depth==4 && (!(fg[j]&15) || !(fg[j]&240)))) { opaque=0;break; }
        if (opaque) feedback=UNDER_FG;
    }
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
        if (k==KB_ESC || k==KB_F10) menu_restore();
        else if (k=='\n') { u8 a=commands[choice];menu_restore();start_action(a); }
        else if (dx && ((dx<0 && menu_tab>0) || (dx>0 && menu_tab<5))) { menu_restore();menu_tab+=dx;choice=offsets[menu_tab];mode=MENU;menu(); }
        else if (dy) {
            u8 old=choice,first=offsets[menu_tab],last=offsets[menu_tab+1]-1;
            if (dy>0 && choice<last) ++choice;
            if (dy<0 && choice>first) --choice;
            if (old!=choice) { menu_row(old);menu_row(choice); }
        }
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
        int n=pick+dx+16*dy+(k==KB_PG_DOWN ? 128 : k==KB_PG_UP ? -128 : 0);
        if (n<0) n=0;
        if (n>=limit()) n=limit()-1;
        if (n!=pick) {
            u16 old=pick;pick=n;
            if (old/128!=pick/128) picker();
            else { border(old,0);border(pick,1);num(140,4,pick,PANEL); }
        }
        return;
    }
    if (k=='n') { start_action(NEW);return; }
    if (k=='o') { start_action(OPEN);return; }
    if (k=='q' || k==KB_ESC) { start_action(QUIT);return; }
    if (k==KB_F10) { held=0;menu_tab=choice=0;mode=MENU;menu();return; }
    if (k==KB_F1) { start_action(GUIDE);return; }
    if (!loaded) return;
    if (k=='a' || k==KB_F2) { start_action(k=='a' ? SAVE_AS : SAVE);return; }
    if (dx || dy) {
        int nx=x+dx,ny=y+dy;
        if (nx<0 || nx>=W || ny<0 || ny>=H) return;
        u8 ox=x,oy=y,ol=left,ot=top,was_dirty=dirty;
        x=nx;y=ny;
        if (x<left) left=x;
        if (x==left+VW) ++left;
        if (y<top) top=y;
        if (y==top+VH) ++top;
        feedback=0;
        if (held) paint_cell(held);
        if (left!=ol || top!=ot) canvas();
        else { cell(ox,oy);cell(x,y); }
        if (x!=ox) num(161,193,x,PANEL);
        if (y!=oy) num(188,193,y,PANEL);
        if (!was_dirty && dirty) text(88,193,"*",CURSOR,PANEL);
        cell_feedback();
    } else if (k==' ' || k=='\b') {
        u8 op=k=='\b' || tool ? 2 : 1;
        held=k==' ' && (visible&(1<<layer)) ? op : 0;
        u8 was_dirty=dirty;
        paint_cell(op);
        if (feedback!=UNCHANGED && feedback!=HIDDEN) cell(x,y);
        if (!was_dirty && dirty) text(88,193,"*",CURSOR,PANEL);
        cell_feedback();
    } else if (k=='\t') { held=feedback=0;layer^=1;side();cell_feedback(); }
    else if (k=='1' || k=='2') start_action(k=='1' ? SHOW_BG : SHOW_FG);
    else if (k=='p' || k=='e' || k=='i') start_action(k=='p' ? PEN : k=='e' ? ERASE : SAMPLE);
    else if (k=='g') start_action(GRID);
    else if (k==KB_F3 || k==KB_F5) start_action(k==KB_F3 ? BROWSE : COLORS);
    else if (k==KB_PG_UP || k==KB_PG_DOWN) start_action(k==KB_PG_UP ? PREV_TILE : NEXT_TILE);
    else if (k==KB_HOME || k==KB_END) {
        held=0;
        if (!limit()) return;
        if (k==KB_HOME) brush=0;
        else brush=limit()-1;
        brush_panel();
    }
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
    // File I/O, chrome spans and tile compositing run in separate, synchronous
    // phases. Reuse the 512-byte transfer scratch for the two source tiles;
    // keep the output tile separate on the user stack for the banked blitter.
    u8 tile_pixels[256];
    render_pixels=work_pixels;pixels=tile_pixels;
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
