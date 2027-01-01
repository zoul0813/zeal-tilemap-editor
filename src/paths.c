#include "paths.h"
#include <string.h>

static char upper(char c) { return c>='a' && c<='z' ? c-32 : c; }
static uint8_t alphas(char c) { c=upper(c);return c>='A' && c<='Z'; }
static uint8_t append(const char *input,char *out,uint8_t *pos) {
    while (*input) {
        while (*input=='/') ++input;
        const char *start=input;
        while (*input && *input!='/') {
            if (*input<32 || *input>126 || *input==':' || *input=='\\') return 0;
            ++input;
        }
        uint8_t len=input-start;
        if (!len || (len==1 && *start=='.')) continue;
        if (len==2 && start[0]=='.' && start[1]=='.') {
            if (*pos==3) return 0;
            while (*pos>3 && out[--*pos]!='/') {}
            continue;
        }
        if (len>16 || (uint16_t)*pos+len+1>=MAP_PATH) return 0;
        if (*pos>3) out[(*pos)++]='/';
        memcpy(out+*pos,start,len);
        *pos+=len;
    }
    return 1;
}
uint8_t path_absolute(const char *directory,const char *name,char *out) {
    if (!*name || strlen(name)>=MAP_PATH || strlen(directory)>=MAP_PATH ||
        !alphas(directory[0]) || directory[1]!=':' || directory[2]!='/') return 0;
    uint8_t pos=3;
    out[0]=upper(directory[0]);out[1]=':';out[2]='/';
    if (name[1]==':') {
        if (!alphas(name[0]) || name[2]!='/') return 0;
        out[0]=upper(name[0]);name+=3;
    } else if (*name!='/' && !append(directory+3,out,&pos)) return 0;
    if (!append(name,out,&pos)) return 0;
    out[pos]=0;
    return pos>3;
}
void path_parent(const char *name,char *out) {
    uint8_t n=strrchr(name,'/')-name;
    if (n<3) n=3;
    memmove(out,name,n);out[n]=0;
}
uint8_t path_relative(const char *map,const char *target,char *out) {
    if (map[0]!=target[0]) return 0;
    const char *end=strrchr(map,'/'),*a=map+3,*b=target+3;
    if (end<a) end=a;
    while (a<end) {
        uint8_t len=strchr(a,'/')-a;
        if (strncmp(a,b,len) || b[len]!='/') break;
        a+=len+1;b+=len+1;
    }
    uint8_t n=0;
    while (a<end) {
        if (n+3>=MAP_PATH) return 0;
        memcpy(out+n,"../",3);n+=3;
        a=strchr(a,'/')+1;
    }
    if ((uint16_t)n+strlen(b)>=MAP_PATH) return 0;
    strcpy(out+n,b);
    return *b!=0;
}
uint8_t path_asset(const char *map,const char *ref,char *out) {
    char dir[MAP_PATH];
    if (!*ref || *ref=='/' || strchr(ref,':') || strchr(ref,'\\')) return 0;
    path_parent(map,dir);
    return path_absolute(dir,ref,out);
}
uint8_t path_suffix(const char *name,const char *ext) {
    uint8_t n=strlen(name), m=strlen(ext);
    if (n<=m) return 0;
    name+=n-m;
    while (*ext) if (upper(*name++)!=upper(*ext++)) return 0;
    return 1;
}
const char *path_stem_end(const char *leaf) {
    const char *ext=strrchr(leaf,'.');
    return ext && ext!=leaf ? ext : leaf+strlen(leaf);
}
