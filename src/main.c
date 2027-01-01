#include "suite_ui.h"
#include "screen.h"
#include "zeal_ui_mouse.h"
#include "zeal_ui_form.h"
#include <zvb_hardware.h>
#include "files.h"
#include "paths.h"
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
    u16 low=l ? bank_byte(document.foreground_page,MAP_LOW(1)+n) : document.low[n];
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
        ld bc,#_remap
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
        ; Only the six palette indices used by the UI can be remapped.
        cp #BASE
        jr c,.+7
        ld l,a
        ld h,#0
        add hl,bc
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
static const zui_dropdown_tab tabs[] = {
    {"FILE",26,36,0,5}, {"EDIT",71,36,5,3}, {"TOOLS",116,36,8,3},
    {"TILES",161,36,11,4}, {"VIEW",206,36,15,4}, {"HELP",251,28,19,1}
};
static void menu_item(u8 index, zui_dropdown_item *item);
static void menu_restore(const zui_rect *r);
static const zui_dropdown_bar editor_menu = {&editor_ui, tabs, menu_item, menu_restore, 6, 0};
zui_dropdown dropdown;
static zui_mouse mouse;
static void bar(void) {
    zui_fill(&editor_ui,editor_ui.layout->header,PANEL);
    rect(0,11,320,5,BASE);
    text(2,3,"ZTME",ACCENT,PANEL);
    zui_dropdown_tabs(&editor_menu);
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
static const char map_label[]="NATIVE MAP FILE";
static const char *open_labels[]={map_label,"RELINK TILESET .ZTS - OPTIONAL","RELINK PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
static const char *raw_import[]={"LAYER .ZTM","FOREGROUND EMPTY BYTE - BLANK LITERAL"};
static const char *raw_export[]={"NEW BACKGROUND .ZTM","NEW FOREGROUND .ZTM","FOREGROUND EMPTY BYTE - DEFAULT 255"};
static const char *save_labels[]={map_label};
static const char *relink_labels[]={"TILESET .ZTS","PALETTE .ZTP - BLANK AUTO / - DEFAULT"};
static u8 action,picking_fill,shift,ctrl,question;
static u8 form_dirty,form_painted,form_submit,caps_lock,caps_down;
static u8 field;
static zui_text_form input_form;
static zui_text_field form_fields[6];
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
    suite_button(16,115,84,"OK [ENTER]",1);
}
#define notice(s,f,p) draw_notice(s,(f)|((p)<<1))
static void confirm(u8 reason,const char *s) {
    mode=CONFIRM;question=reason;held=0;
    panel(64,69,"CONFIRM");
    text(16,84,s,INK,PANEL);
    if (reason==COLLISION) text(16,94,"RAW IMPORT AS EMPTY WILL LOSE THOSE CELLS",INK,PANEL);
    suite_button(16,113,84,"YES [Y]",1);
    suite_button(186,113,112,"CANCEL [N/ESC]",0);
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
static void form(void) {
    const char **labels=action==NEW ? new_labels : action==OPEN ? open_labels : action==RELINK ? relink_labels :
        action==IMPORT ? raw_import : action==EXPORT ? raw_export : save_labels;
    const zui_rect area={8,4,304,192};
    input_form.area=area;
    input_form.title=menu_items[action];
    input_form.fields=form_fields;
    input_form.count=fields();
    for (u8 i=0;i<input_form.count;++i) {
        form_fields[i].label=labels[i];
        form_fields[i].text=value(i);
        form_fields[i].capacity=numeric(i) ? 4 : MAP_PATH;
    }
    form_dirty=0;
    form_painted=field;
    zui_text_form_draw(&editor_ui,&input_form,field);
    suite_button(16,180,84,"OK [ENTER]",1);
    text(108,183,"TAB NEXT",INK,PANEL);
    suite_button(208,180,88,"CANCEL [ESC]",0);
    if (action==EXPORT) text(16,144,"RAW HAS NO PALETTE BANK OR OCCUPANCY",INK,PANEL);
}
static void default_exports(void) {
    if (!map_name[0]) return;
    const char *leaf=strrchr(map_name,'/')+1;
    const char *end=path_stem_end(leaf);
    uint8_t n=end-map_name;
    if (n>MAP_PATH-8 || end-leaf>9) return;
    memcpy(form_paths[0],map_name,n);memcpy(form_paths[1],map_name,n);
    strcpy(form_paths[0]+n,"-bg.ztm");strcpy(form_paths[1]+n,"-fg.ztm");
}
static void begin_action(void) {
    if (action==QUIT) { running=0;return; }
    mode=FORM;
    field=shift=form_submit=0;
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
static void start_action(u8 a);
void dispatch_key(u8 k);
static void move_canvas(u8 nx,u8 ny,u8 op);
static void menu_result(u8 result) {
    if (result==ZUI_MENU_OPEN) mode=MENU;
    else if (result!=ZUI_MENU_CLOSED) start_action(result);
}
static void menu_open(u8 tab) {
    held=0;mode=MENU;zui_dropdown_open(&editor_menu,&dropdown,tab);
}
static void mouse_poll(void) {
    static u8 stroke;
    const u8 paint_buttons=MOUSE_BTN_LEFT | MOUSE_BTN_RIGHT;
    u8 sy,pressed,previous=mouse.buttons;
    u16 sx;
    if (!zui_mouse_poll(&mouse)) return;
    sx=mouse.x;sy=mouse.y;
    pressed=mouse.buttons & ~previous & paint_buttons;
    if (mode!=EDIT || !(mouse.buttons&paint_buttons) || pressed) stroke=0;
    if (mode==MENU) {
        if (pressed&MOUSE_BTN_LEFT)
            menu_result(zui_dropdown_click(&editor_menu,&dropdown,sx,sy));
    } else if (mode==PICKER) {
        if ((pressed&MOUSE_BTN_LEFT) && sy>=20 && sy<180) {
            u16 id=(pick&0xff80u)+((u8)(sy-20)/20)*16+sx/20;
            if (id<limit()) { pick=id;dispatch_key('\n'); }
        }
    } else if (mode==EDIT) {
        if (pressed&MOUSE_BTN_LEFT) {
            u8 tab=zui_dropdown_tab_at(&editor_menu,sx,sy);
            if (tab!=ZUI_MENU_CLOSED) { menu_open(tab);goto cursor; }
            if (loaded && sx>=256 && sy>=22 && sy<62) {
                start_action(BROWSE);
                goto cursor;
            }
        }
        if (loaded && sx<256 && sy>=16 && sy<176) {
            u8 nx=left+((u8)sx>>4),ny=top+((u8)(sy-16)>>4);
            if (nx<W && ny<H) {
                if (pressed) stroke=(pressed&MOUSE_BTN_RIGHT) || tool ? 2 : 1;
                if (stroke && (pressed || nx!=x || ny!=y)) move_canvas(nx,ny,stroke);
            }
        }
    } else if ((pressed&MOUSE_BTN_LEFT) && (mode==HELP || mode==EXACT)) {
        dispatch_key(KB_ESC);
    } else if ((pressed&MOUSE_BTN_LEFT) && (mode==FORM || mode==NOTICE || mode==CONFIRM)) {
        u8 row=mode==FORM ? 180 : mode==NOTICE ? 115 : 113;
        if ((u8)(sy-row)<12) {
            if (sx>=16 && sx<100) dispatch_key(mode==CONFIRM ? 'y' : '\n');
            else if (mode==FORM ? sx>=208 && sx<296 : mode==CONFIRM && sx>=186 && sx<298)
                dispatch_key(KB_ESC);
        }
    }
cursor:
    if (mode!=EXACT) zui_mouse_show(&mouse);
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
static const u8 commands[]={NEW,OPEN,SAVE,SAVE_AS,QUIT,IMPORT,EXPORT,FILL,PEN,ERASE,SAMPLE,
                            BROWSE,PREV_TILE,NEXT_TILE,RELINK,SHOW_BG,SHOW_FG,GRID,COLORS,GUIDE};
static const char *const shortcuts[]={"N","O","F2","A","Q","","","","P","E","I","F3","PgUp","PgDn","","1","2","G","F5","F1"};
static void menu_item(u8 index, zui_dropdown_item *item) {
    u8 a=commands[index];
    item->command=a;
    item->label=menu_items[a];
    item->shortcut=shortcuts[index];
    item->checked=(a==SHOW_BG && (visible&1)) || (a==SHOW_FG && (visible&2)) ||
        (a==GRID && grid) || (a==PEN && !tool) || (a==ERASE && tool);
}
static void menu_restore(const zui_rect *r) {
    u16 px=r->x,end=px+r->w,stop=r->y+r->h;
    mode=EDIT;
    zui_fill(&editor_ui,*r,BASE);
    if (!loaded) {
        text(18,44,"N: NEW MAP   O: OPEN MAP",INK,BASE);
        text(18,59,"LINK ART FROM ZEAL SPRITE EDITOR",ACCENT,BASE);
        return;
    }
    if (end>256) side();
    for (u8 cy=top;cy<H && 16+(cy-top)*16<stop;++cy)
        for (u8 cx=left+px/16;cx<W && cx<left+VW && (u16)(cx-left)*16<end;++cx) cell(cx,cy);
}
static void help(void) {
    static const char *const lines[]={
        "ARROWS MOVE   SPACE PAINT   BKSP ERASE",
        "TAB LAYER   I SAMPLE   1 BG / 2 FG",
        "F3 TILES   PGUP / PGDN STEP",
        "F5 EXACT   G GRID   F10 MENU",
        "N NEW   O OPEN   F2 SAVE   A SAVE AS",
        "FILL SETS THE BACKGROUND ERASER TILE",
        "RAW IMPORT USES LITERAL IDS BY DEFAULT"
    };
    panel(17,158,"KEYS");
    for (u8 i=0;i<sizeof lines/sizeof lines[0];++i)
        text(16,39+13*i,lines[i],INK,PANEL);
    text(16,152,"ESC CLOSE   Q QUIT",ACCENT,PANEL);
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
static void move_canvas(u8 nx,u8 ny,u8 op) {
    u8 ox=x,oy=y,ol=left,ot=top,was_dirty=dirty;
    x=nx;y=ny;
    if (x<left) left=x;
    if (x==left+VW) ++left;
    if (y<top) top=y;
    if (y==top+VH) ++top;
    feedback=0;
    if (op) paint_cell(op);
    if (left!=ol || top!=ot) canvas();
    else if (x!=ox || y!=oy) { cell(ox,oy);cell(x,y); }
    else if (feedback!=UNCHANGED && feedback!=HIDDEN) cell(x,y);
    if (x!=ox) num(161,193,x,PANEL);
    if (y!=oy) num(188,193,y,PANEL);
    if (!was_dirty && dirty) text(88,193,"*",CURSOR,PANEL);
    cell_feedback();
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
        u8 event,result;
        if (k==KB_ESC) { restore();return; }
        if (form_submit) return;
        if (k=='\n') { form_submit=1;return; }
        if (k=='\t' || dy) {
            field=(dy<0 || (k=='\t' && shift) ? field+input_form.count-1 : field+1)%input_form.count;
            return;
        }
        if (k==KB_DELETE || (k=='u' && ctrl)) event=ZUI_FORM_CLEAR;
        else if (k=='\b') event=ZUI_FORM_BACKSPACE;
        else {
            if (ctrl) return;
            if (numeric(field) && (k<'0' || k>'9')) return;
            event=ZUI_FORM_TYPE;
            if (k>='a' && k<='z' && (!!shift!=caps_lock)) k-='a'-'A';
            else if (shift && k==';') k=':';
            else if (shift && k=='-') k='_';
        }
        result=zui_text_form_edit(form_fields[field].text,form_fields[field].capacity,event,k);
        if (result==ZUI_FORM_FIELD_CHANGED) form_dirty|=1<<field;
        return;
    }
    if (mode==EXACT) { screen_palette(0);restore();return; }
    if (mode==HELP) { if (k==KB_ESC || k==KB_F1 || k=='\n') restore();return; }
    if (mode==MENU) {
        if (k!=KB_ESC && k!=KB_F10 && k!='\n' && !dx && !dy) return;
        menu_result(zui_dropdown_key(&editor_menu,&dropdown,k==KB_ESC || k==KB_F10 ? ZUI_MENU_CANCEL :
            k=='\n' ? ZUI_MENU_ACCEPT : dx<0 ? ZUI_MENU_LEFT : dx>0 ? ZUI_MENU_RIGHT :
            dy<0 ? ZUI_MENU_UP : ZUI_MENU_DOWN));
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
    if (ctrl) return;
    if (k=='n') { start_action(NEW);return; }
    if (k=='o') { start_action(OPEN);return; }
    if (k=='q') { start_action(QUIT);return; }
    if (k==KB_ESC) { held=0;return; }
    if (k==KB_F10) { menu_open(0);return; }
    if (k==KB_F1) { start_action(GUIDE);return; }
    if (!loaded) return;
    if (k=='a' || k==KB_F2) { start_action(k=='a' ? SAVE_AS : SAVE);return; }
    if (dx || dy) {
        int nx=x+dx,ny=y+dy;
        if (nx<0 || nx>=W || ny<0 || ny>=H) return;
        move_canvas(nx,ny,held);
    } else if (k==' ' || k=='\b') {
        u8 op=k=='\b' || tool ? 2 : 1;
        held=k==' ' && (visible&(1<<layer)) ? op : 0;
        move_canvas(x,y,op);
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
static void flush_form(u8 input) {
    static u8 quiet,was_blank;
    u8 blank;
    if (mode!=FORM || !(form_submit || form_dirty || form_painted!=field)) return;
    blank=(zvb_ctrl_status & (1u << ZVB_CTRL_STATUS_VBLANK_BIT))!=0;
    if (input) quiet=0;
    else if (blank && !was_blank) ++quiet;
    was_blank=blank;
    if (quiet<(shift ? 4 : 2)) return;
    u8 show=mouse.visible;
    zui_mouse_hide(&mouse);
    if (form_submit) { form_submit=0;apply_form(0); }
    else {
        if (form_painted!=field) {
            zui_text_form_draw_field(&editor_ui,&input_form,form_painted,0,1);
            zui_text_form_draw_field(&editor_ui,&input_form,field,1,1);
            form_dirty&=~((1<<form_painted)|(1<<field));
            form_painted=field;
        }
        for (u8 i=0;i<input_form.count;++i)
            if (form_dirty & (1<<i)) zui_text_form_draw_field(&editor_ui,&input_form,i,i==field,0);
        form_dirty=0;
    }
    if (show && running && mode!=EXACT) zui_mouse_show(&mouse);
}
void poll(void) {
    static u8 released,last,changed_mode;
    u8 keys[32],input=0;
    u16 n;
    do {
        n=sizeof keys;
        if (read(DEV_STDIN,keys,&n)) break;
        if (n) input=1;
        for (u8 i=0;i<n && running;++i) {
            u8 k=keys[i];
            if (k==KB_RELEASED) { released=1;continue; }
            if (k==KB_NUMPAD_ENTER) k='\n';
            if (k==KB_LEFT_SHIFT || k==KB_RIGHT_SHIFT) {
                u8 mask=k==KB_LEFT_SHIFT ? 1 : 2;
                if (released) shift&=~mask;else shift|=mask;
            } else if (k==KB_LEFT_CTRL || k==KB_RIGHT_CTRL) ctrl=!released;
            else if (k==KB_CAPS_LOCK) {
                if (!released && !caps_down) caps_lock^=1;
                caps_down=!released;
            } else if (released) {
                if (k==last) last=0;
                if (k==' ') held=0;
            } else if (k!=last || (!changed_mode && ((mode!=FORM && k!='\n') || k=='\b'))) {
                u8 before=mode;
                last=k;
                zui_mouse_hide(&mouse);
                if (mode==FORM) {
                    if (k==KB_NUMPAD_DOT) k='.';
                    else if (k>=KB_NUMPAD_0 && k<=KB_NUMPAD_9) k='0'+k-KB_NUMPAD_0;
                }
                dispatch_key(k);
                changed_mode=mode!=before;
            }
            released=0;
        }
    } while (n && running && mode == FORM);
    flush_form(input);
    if (running) mouse_poll();
}
int main(int argc,char **argv) {
    render_pixels=work_pixels;pixels=files_canvas_buffer();
    if (ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)(KB_MODE_RAW|KB_READ_NON_BLOCK))) return 1;
    screen_init();
    zui_mouse_open(&mouse,&editor_ui,cursor_transfer);
    const char *error=argc && argv[0] && *argv[0] ? files_open(argv[0],"","") : 0;
    redraw();
    if (error) notice(error,0,0);
    while (running) poll();
    zui_mouse_close(&mouse);
    files_release();
    screen_exit();
    ioctl(DEV_STDIN,KB_CMD_SET_MODE,(void *)KB_MODE_COOKED);
    return 0;
}
