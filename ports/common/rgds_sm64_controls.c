#define _POSIX_C_SOURCE 200809L
#include "rgds_sm64_controls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>

void rgds_sm64_controls_defaults(RgdsSm64Controls *p)
{
    *p=(RgdsSm64Controls){.map={SM64_MAP_A,SM64_MAP_B,SM64_MAP_NONE,SM64_MAP_NONE,
        SM64_MAP_Z,SM64_MAP_R,SM64_MAP_Z,SM64_MAP_R,SM64_MAP_C_UP,
        SM64_MAP_C_DOWN,SM64_MAP_C_LEFT,SM64_MAP_C_RIGHT},.deadzone=1,.rumble=0};
}
bool rgds_sm64_controls_valid(const RgdsSm64Controls *p)
{
    if(!p||p->deadzone<0||p->deadzone>=SM64_DEADZONE_COUNT||
        p->rumble<0||p->rumble>=SM64_RUMBLE_COUNT)return false;
    for(unsigned i=0;i<SM64_PAD_COUNT;i++)
        if(p->map[i]<0||p->map[i]>=SM64_MAP_COUNT)return false;
    return true;
}
unsigned rgds_sm64_deadzone(const RgdsSm64Controls *p)
{
    static const unsigned limits[]={3277,4960,6554,8192,9830};
    return limits[p&&p->deadzone>=0&&p->deadzone<SM64_DEADZONE_COUNT?p->deadzone:1];
}
bool rgds_sm64_controls_load(RgdsSm64Controls *p,const char *path)
{
    rgds_sm64_controls_defaults(p);
    FILE *f=path?fopen(path,"r"):NULL;
    if(!f)return false;
    char line[192];
    bool ok=fgets(line,sizeof line,f)&&strchr(line,'\n')&&fgetc(f)==EOF;
    fclose(f);
    const char prefix[]="RGDSM64PAD1 ";
    if(!ok||strncmp(line,prefix,sizeof prefix-1))return false;
    RgdsSm64Controls next={0};
    char *cursor=line+sizeof prefix-1;
    for(unsigned i=0;i<SM64_PAD_COUNT+2;i++){
        if(*cursor<'0'||*cursor>'9')return false;
        char *end;
        errno=0;long v=strtol(cursor,&end,10);
        if(errno||v<0||v>9||(*end!=' '&&*end!='\n'))return false;
        if(i<SM64_PAD_COUNT)next.map[i]=(int)v;
        else if(i==SM64_PAD_COUNT)next.deadzone=(int)v;
        else next.rumble=(int)v;
        if(i<SM64_PAD_COUNT+1&&*end!=' ')return false;
        if(i==SM64_PAD_COUNT+1&&(*end!='\n'||end[1]))return false;
        cursor=end+1;
    }
    if(!rgds_sm64_controls_valid(&next))return false;
    *p=next;return true;
}
bool rgds_sm64_controls_store(const RgdsSm64Controls *p,const char *path)
{
    if(!path||!rgds_sm64_controls_valid(p))return false;
    char tmp[512];
    const int n=snprintf(tmp,sizeof tmp,"%s.XXXXXX",path);
    if(n<0||(size_t)n>=sizeof tmp)return false;
    const int fd=mkstemp(tmp);
    if(fd<0)return false;
    FILE *f=fdopen(fd,"w");
    if(!f){close(fd);unlink(tmp);return false;}
    bool ok=fputs("RGDSM64PAD1",f)>=0;
    for(unsigned i=0;i<SM64_PAD_COUNT&&ok;i++)ok=fprintf(f," %d",p->map[i])>0;
    ok=ok&&fprintf(f," %d %d\n",p->deadzone,p->rumble)>0&&fflush(f)==0&&fsync(fd)==0;
    if(fclose(f)!=0)ok=false;
    if(ok)ok=rename(tmp,path)==0;
    if(!ok)unlink(tmp);
    return ok;
}
