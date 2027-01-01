#include "files.h"
#include "paths.h"
#include "screen.h"
#include <string.h>
#include <zos_sys.h>
#include <zos_vfs.h>

MapPlanes document;
MapInfo info;
uint8_t loaded,dirty,art_ready;
uint16_t error_cell;
uint8_t error_layer,raw_collision;
char map_name[MAP_PATH];
static char art_name[MAP_PATH],pal_name[MAP_PATH];
static char dest[MAP_PATH];
/* File paths live only during a file operation. Canvas rendering uses this
 * buffer after that operation has finished, leaving room on the Z80 stack. */
static union {
    struct { char art[MAP_PATH], pal[MAP_PATH]; } paths;
    uint8_t pixels[256];
} staging;
#define art_next staging.paths.art
#define pal_next staging.paths.pal
static MapInfo next;
static uint8_t pages[4],allocated;
#define bytes_work work_pixels
#define rgb_work ((uint16_t *)work_pixels)
static const char missing_art[]="CHECK TILESET PATH, SIZE AND DEPTH";
static const char missing_pal[]="CHECK PALETTE PATH AND SIZE";
static const char changed[]="LINKED ASSET CHANGED - RELINK TO ACCEPT";
static const char bad_path[]="INVALID PATH OR FILE EXTENSION";

uint8_t *files_canvas_buffer(void) { return staging.pixels; }

static uint8_t absolute(const char *path,char *out) {
    char cwd[MAP_PATH];
    return !curdir(cwd) && path_absolute(cwd,path,out);
}
static uint8_t file_size(const char *path,uint32_t *size) {
    zos_stat_t st;
    if (stat(path,&st) || !D_ISFILE(st.s_flags)) return 0;
    *size=st.s_size;
    return 1;
}
static uint8_t absent(const char *path) {
    zos_stat_t st;
    return stat(path,&st)==ERR_NO_SUCH_ENTRY;
}
static uint8_t io(zos_dev_t f,void *p,uint16_t len,uint8_t put) {
    uint16_t n=len;
    return !(put ? write(f,p,&n) : read(f,p,&n)) && n==len;
}
static uint8_t in_read(void *f,void *p,uint16_t len) { return io(*(zos_dev_t *)f,p,len,0); }
static uint8_t out_write(void *f,const void *p,uint16_t len) { return io(*(zos_dev_t *)f,(void *)p,len,1); }
static void stage_read(void *page,uint16_t a,void *p,uint16_t n) { bank_copy(*(u8 *)page,a,p,n,0); }
static void stage_write(void *page,uint16_t a,const void *p,uint16_t n) { bank_copy(*(u8 *)page,a,(void *)p,n,1); }
static uint16_t art_stride(uint8_t d) { return d==4 ? 128 : 256; }
void files_tile(uint16_t id,uint8_t *data) {
    uint16_t len=art_stride(info.depth),off=id*len;
    if (art_ready) bank_copy(pages[off>>14],off&16383,data,len,0);
    else memset(data,0,len);
}
void files_release(void) {
    if (loaded) pfree(document.foreground_page);
    while (allocated) pfree(pages[--allocated]);
    art_ready=0;
}
static const uint16_t base_palette[16]={
    0x0000,0x0015,0x0540,0x0555,0xA800,0xA815,0xAAA0,0xAD55,
    0x52AA,0x52BF,0x57EA,0x57FF,0xFAAA,0xFABF,0xFFEA,0xFFFF
};
static void defaults(void) {
    for (uint16_t i=0;i<256;++i) rgb_work[i]=i<16 ? base_palette[i] :
        ((i&224)<<8)|((i&28)<<6)|((i&3)*10);
}
// Fletcher-style change detector over bytes, not an authentication feature.
static uint32_t checksum(uint32_t state,const uint8_t *p,uint16_t n) {
    uint16_t a=state,b=state>>16;
    while (n--) { a+=*p++;b+=a; }
    return ((uint32_t)b<<16)|a;
}
static uint8_t tiles(const char *path,uint16_t count,uint8_t depth,uint8_t cache,uint32_t *sum) {
    zos_dev_t f=open(path,O_RDONLY);
    if (f<0) return 0;
    uint16_t len=art_stride(depth);
    uint32_t state=0;
    uint16_t i;
    for (i=0;i<count;++i) {
        if (!io(f,bytes_work,len,0)) break;
        state=checksum(state,bytes_work,len);
        if (cache) {
            uint16_t off=i*len;
            bank_copy(pages[off>>14],off&16383,bytes_work,len,1);
        }
    }
    if (close(f) || i!=count) return 0;
    *sum=state;
    return 1;
}
static uint8_t palette_file(const char *path,uint32_t *sum) {
    defaults();*sum=0;
    if (!*path) return 1;
    uint32_t len;
    if (!path_suffix(path,".ztp") || !file_size(path,&len) || !len || len>512 || (len&1)) return 0;
    zos_dev_t f=open(path,O_RDONLY);
    if (f<0) return 0;
    uint8_t ok=io(f,bytes_work,len,0);
    if (close(f) || !ok) return 0;
    *sum=checksum(0,bytes_work,len);
    return 1;
}
static void rollback_art(uint8_t before) {
    while (allocated>before) pfree(pages[--allocated]);
    uint32_t sum;
    art_ready=loaded && tiles(art_name,info.count,info.depth,1,&sum) && sum==info.art_stamp;
}
static const char *load_assets(uint8_t verify,uint16_t minimum) {
    uint32_t size,art_sum,pal_sum;
    uint16_t stride=art_stride(next.depth);
    if (!path_suffix(art_next,".zts") || !file_size(art_next,&size) || !size || size>65536UL || size%stride)
        return missing_art;
    uint16_t count=size/stride;
    if (verify && count!=next.count) return changed;
    if (count<minimum || count> (next.depth==4 ? 512 : 256)) return "TILESET DOES NOT COVER MAP IDS";
    if (!palette_file(pal_next,&pal_sum)) return missing_pal;
    if (verify && pal_sum!=next.pal_stamp) return changed;
    if (!tiles(art_next,count,next.depth,0,&art_sum)) return missing_art;
    if (verify && art_sum!=next.art_stamp) return changed;
    uint8_t need=(size+16383UL)>>14,before=allocated;
    while (allocated<need) {
        if (palloc(pages+allocated)) {
            while (allocated>before) pfree(pages[--allocated]);
            return "NOT ENOUGH RAM FOR TILESET";
        }
        ++allocated;
    }
    uint32_t after;
    if (!tiles(art_next,count,next.depth,1,&after) || after!=art_sum ||
        !palette_file(pal_next,&after) || after!=pal_sum) {
        rollback_art(before);
        return art_ready ? "ASSET READ FAILED - OLD MAP KEPT" : "ASSET READ FAILED - RELINK OLD MAP ART";
    }
    while (allocated>need) pfree(pages[--allocated]);
    screen_colors(rgb_work);
    strcpy(art_name,art_next);strcpy(pal_name,pal_next);
    next.count=count;next.art_stamp=art_sum;next.pal_stamp=pal_sum;
    art_ready=1;
    return 0;
}
static uint8_t paths(const char *art,const char *pal) {
    if (!absolute(art,art_next) || !path_suffix(art_next,".zts")) return 0;
    if (*pal && strcmp(pal,"-")) return absolute(pal,pal_next) && path_suffix(pal_next,".ztp");
    pal_next[0]=0;
    if (!*pal) {
        strcpy(pal_next,art_next);
        pal_next[strlen(pal_next)-1]='p';
        if (absent(pal_next)) {
            pal_next[strlen(pal_next)-1]='P';
            if (absent(pal_next)) pal_next[0]=0;
        }
    }
    return 1;
}
const char *files_new(const char *art,const char *pal,uint8_t w,uint8_t h,uint8_t depth,uint8_t bank) {
    if (!paths(art,pal)) return bad_path;
    memset(&next,0,sizeof(next));
    next.width=w;next.height=h;next.depth=depth;next.bank=bank;next.count=1;
    if (!map_valid(&next)) return "INVALID MAP DIMENSIONS OR DEPTH";
    uint8_t page=document.foreground_page;
    if (!loaded && palloc(&page)) return "NOT ENOUGH RAM FOR FOREGROUND";
    const char *e=load_assets(0,1);
    if (e) {
        if (!loaded) pfree(page);
        return e;
    }
    memset(&document,0,sizeof(document));
    /* Empty foreground cells have no tile ID until painted or imported. */
    document.foreground_page=page;
    info=next;map_name[0]=0;loaded=dirty=1;
    return 0;
}
static uint16_t required(const MapPlanes *p,const MapInfo *m) {
    uint16_t max=m->fill,n=(uint16_t)m->width*m->height;
    for (uint8_t l=0;l<2;++l) for (uint16_t i=0;i<n;++i) {
        if (l && !map_bit(p->occupied,i)) continue;
        uint16_t id=map_tile(p,l,i);
        if (id>max) max=id;
    }
    return max+1;
}
static uint16_t stage_required(uint8_t page,const MapInfo *m) {
    uint16_t max=m->fill,n=(uint16_t)m->width*m->height;
    for (uint8_t l=0;l<2;++l) for (uint16_t i=0;i<n;++i) {
        uint8_t bits,low;
        if (l) {
            stage_read(&page,MAP_OCC+(i>>3),&bits,1);
            if (!(bits&(1u<<(i&7)))) continue;
        }
        stage_read(&page,MAP_LOW(l)+i,&low,1);
        stage_read(&page,MAP_HIGH(l)+(i>>3),&bits,1);
        uint16_t id=low+((bits&(1u<<(i&7))) ? 256 : 0);
        if (id>max) max=id;
    }
    return max+1;
}
const char *files_open(const char *path,const char *art_override,const char *pal_override) {
    uint32_t size;
    if (!absolute(path,dest)) return bad_path;
    if (!file_size(dest,&size)) return "CANNOT OPEN MAP";
    if (size>MAP_HEADER+2*MAP_PATH+7600) return "NATIVE MAP TOO LARGE";
    uint8_t page;
    if (palloc(&page)) return "NOT ENOUGH RAM TO STAGE MAP";
    const char *e="INVALID OR TRUNCATED NATIVE MAP";
    zos_dev_t f=open(dest,O_RDONLY);
    if (f>=0) {
        MapStream stream={&f,in_read,0};
        MapStorage store={&page,stage_read,stage_write};
        uint8_t ok=map_load(&stream,&store,&next,size);
        if (!close(f) && ok) {
            e=0;
            if (*art_override) {
                if (!paths(art_override,pal_override)) e=bad_path;
            } else if (!path_asset(dest,next.art,art_next) ||
                       (*next.pal && !path_asset(dest,next.pal,pal_next))) e="INVALID MAP ASSET REFERENCE";
            else if (!*next.pal) pal_next[0]=0;
            if (!e) e=load_assets(!*art_override,*art_override ? stage_required(page,&next) : next.count);
            if (!e) {
                // Keep the staged foreground bytes and move the hot data into RAM.
                if (loaded) pfree(document.foreground_page);
                document.foreground_page=page;
                uint16_t n=(uint16_t)next.width*next.height,b=(n+7)>>3;
                stage_read(&page,MAP_LOW(0),document.low,n);
                for (uint8_t l=0;l<2;++l) stage_read(&page,MAP_HIGH(l),document.high[l],b);
                stage_read(&page,MAP_OCC,document.occupied,b);
                info=next;strcpy(map_name,dest);loaded=1;dirty=*art_override!=0;
                return 0;
            }
        }
    }
    pfree(page);
    return e;
}
const char *files_relink(const char *art,const char *pal) {
    if (!paths(art,pal)) return bad_path;
    next=info;
    const char *e=load_assets(0,required(&document,&info));
    if (!e) { info=next;dirty=1; }
    return e;
}
uint8_t files_exists(const char *path) { return absolute(path,dest) && !absent(dest); }
static uint8_t copy(const char *src,const char *dst,uint32_t len,uint8_t trunc) {
    zos_dev_t in=open(src,O_RDONLY);
    if (in<0) return 0;
    zos_dev_t out=open(dst,O_WRONLY|O_CREAT|(trunc ? O_TRUNC : 0));
    if (out<0) { close(in);return 0; }
    while (len) {
        uint16_t n=len>sizeof(bytes_work) ? sizeof(bytes_work) : len;
        if (!io(in,bytes_work,n,0) || !io(out,bytes_work,n,1)) break;
        len-=n;
    }
    uint8_t fail=close(in);
    fail|=close(out);
    return !fail && !len;
}
static uint8_t temporary_paths(void) {
    strcpy(art_next,dest);
    char *leaf=strrchr(art_next,'/')+1;
    uint8_t stem=path_stem_end(leaf)-art_next;
    if (stem>MAP_PATH-5) return 0;
    // A recovery file being edited needs its own pair of companions.
    strcpy(art_next+stem,path_suffix(leaf,".ztt") || path_suffix(leaf,".ztb") ? ".zst" : ".ztt");
    strcpy(pal_next,art_next);
    pal_next[stem+3]='b';
    return 1;
}
const char *files_save(const char *path) {
    uint32_t len,old=0;
    if (!absolute(path,dest)) return bad_path;
    next=info;
    if (!path_relative(dest,art_name,next.art) || (*pal_name && !path_relative(dest,pal_name,next.pal)))
        return "SAVE ON ASSET DRIVE OR RELINK";
    if (!*pal_name) next.pal[0]=0;
    if (!temporary_paths() || !absent(art_next) || !absent(pal_next)) return "CHECK RECOVERY PATHS";
    uint8_t exists=!absent(dest);
    if (exists && (!file_size(dest,&old) || old>65536UL)) return "CANNOT BACK UP MAP";
    zos_dev_t f=open(art_next,O_WRONLY|O_CREAT);
    if (f<0) return "CANNOT STAGE SAVE";
    MapStream stream={&f,0,out_write};
    uint8_t ok=map_save(&stream,&document,&next);
    if (close(f) || !ok || !file_size(art_next,&len)) {
        rm(art_next);
        return "STAGE FAILED - MAP UNCHANGED";
    }
    if (exists && !copy(dest,pal_next,old,0)) {
        rm(pal_next);rm(art_next);
        return "BACKUP FAILED - MAP UNCHANGED";
    }
    if (!copy(art_next,dest,len,1)) return "SAVE FAILED - KEEP RECOVERY FILES";
    strcpy(map_name,dest);info=next;dirty=0;
    ok=rm(art_next);
    if (exists) ok|=rm(pal_next);
    return ok ? "SAVED - CHECK RECOVERY FILES" : 0;
}
const char *files_import(const char *path,uint8_t layer,int16_t empty) {
    uint32_t bytes;
    uint16_t n=(uint16_t)info.width*info.height;
    if (!absolute(path,dest) || !path_suffix(dest,".ztm")) return bad_path;
    if (!file_size(dest,&bytes) || bytes!=n) return "RAW SIZE MUST MATCH MAP WIDTH X HEIGHT";
    uint8_t page;
    if (palloc(&page)) return "NOT ENOUGH RAM TO STAGE IMPORT";
    zos_dev_t f=open(dest,O_RDONLY);
    const char *e=f<0 ? "CANNOT OPEN RAW MAP" : 0;
    for (uint16_t a=0;!e && a<n;) {
        uint16_t len=n-a>sizeof(bytes_work) ? sizeof(bytes_work) : n-a;
        if (!io(f,bytes_work,len,0)) e="RAW READ FAILED - MAP UNCHANGED";
        else for (uint16_t i=0;i<len;++i) if (bytes_work[i]>=info.count && (!layer || bytes_work[i]!=empty)) {
            error_layer=layer;error_cell=a+i;e="RAW TILE ID OUTSIDE TILESET";break;
        }
        if (!e) stage_write(&page,a,bytes_work,len);
        a+=len;
    }
    if (f>=0 && close(f) && !e) e="RAW CLOSE FAILED - MAP UNCHANGED";
    if (!e) {
        memset(document.high[layer],0,MAP_BITS);
        if (!layer) stage_read(&page,0,document.low,n);
        else {
            for (uint16_t a=0;a<n;) {
                uint16_t len=n-a>sizeof(bytes_work) ? sizeof(bytes_work) : n-a;
                stage_read(&page,a,bytes_work,len);
                for (uint16_t i=0;i<len;++i)
                    map_setbit(document.occupied,a+i,bytes_work[i]!=empty);
                stage_write(&document.foreground_page,MAP_LOW(1)+a,bytes_work,len);
                a+=len;
            }
        }
        dirty=1;
    }
    pfree(page);
    return e;
}
static uint8_t accessible_parent(const char *file) {
    char dir[MAP_PATH];
    path_parent(file,dir);
    zos_dev_t d=opendir(dir);
    return d>=0 && !close(d);
}
static uint8_t export_layer(const char *path,uint8_t layer,uint8_t marker,uint16_t n) {
    zos_dev_t f=open(path,O_WRONLY|O_CREAT);
    if (f<0) return 0;
    uint8_t ok=1;
    for (uint16_t a=0;ok && a<n;) {
        uint16_t len=n-a>sizeof(bytes_work) ? sizeof(bytes_work) : n-a;
        if (!layer) memcpy(bytes_work,document.low+a,len);
        else {
            stage_read(&document.foreground_page,MAP_LOW(1)+a,bytes_work,len);
            for (uint16_t i=0;i<len;++i)
                if (!map_bit(document.occupied,a+i)) bytes_work[i]=marker;
        }
        ok=io(f,bytes_work,len,1);a+=len;
    }
    return !close(f) && ok;
}
const char *files_export(const char *bg,const char *fg,uint8_t marker,uint8_t acknowledge) {
    raw_collision=0;
    if (!absolute(bg,art_next) || !absolute(fg,pal_next) || !path_suffix(art_next,".ztm") ||
        !path_suffix(pal_next,".ztm") || !strcmp(art_next,pal_next)) return bad_path;
    if (!absent(art_next) || !absent(pal_next)) return "RAW DESTINATIONS MUST BOTH BE NEW";
    if (!accessible_parent(art_next) || !accessible_parent(pal_next)) return "RAW OUTPUT FOLDER MISSING";
    uint16_t n=(uint16_t)info.width*info.height;
    for (uint8_t l=0;l<2;++l) for (uint16_t i=0;i<n;++i) if (!l || map_bit(document.occupied,i)) {
        uint16_t id=map_tile(&document,l,i);
        if (id>255) { error_layer=l;error_cell=i;return "RAW TILE ID ABOVE 255"; }
        if (l && id==marker) raw_collision=1;
    }
    if (raw_collision && !acknowledge) return "PAINTED TILE MATCHES RAW EMPTY BYTE";
    if (!export_layer(art_next,0,marker,n)) return "BG WRITE FAILED - REMOVE INCOMPLETE BG";
    if (!export_layer(pal_next,1,marker,n)) return "BG SAVED - REMOVE INCOMPLETE FG";
    return 0;
}
