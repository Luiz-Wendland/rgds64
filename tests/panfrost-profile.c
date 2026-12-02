#define _POSIX_C_SOURCE 200809L
#include "panfrost_profile.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;} } while(0)
static int read_state(const char *path){
    FILE *f=fopen(path,"r");if(!f)return -1;int c=fgetc(f);fclose(f);return c;
}
int main(void){
    char path[]="/tmp/rg64-profile-XXXXXX";
    int fd=mkstemp(path);CHECK(fd>=0);CHECK(write(fd,"0\n",2)==2);close(fd);
    Rg64PanfrostProfile p={0};
    CHECK(rg64_panfrost_profile_open(&p,path));CHECK(p.changed&&p.active);
    CHECK(read_state(path)=='1');CHECK(rg64_panfrost_profile_close(&p));
    CHECK(read_state(path)=='0');
    FILE *f=fopen(path,"w");CHECK(f);CHECK(fputs("1\n",f)>=0);CHECK(!fclose(f));
    CHECK(rg64_panfrost_profile_open(&p,path));CHECK(!p.changed&&p.active);
    CHECK(rg64_panfrost_profile_close(&p));CHECK(read_state(path)=='1');
    f=fopen(path,"w");CHECK(f);CHECK(fputs("x\n",f)>=0);CHECK(!fclose(f));
    CHECK(!rg64_panfrost_profile_open(&p,path));CHECK(read_state(path)=='x');
    CHECK(!unlink(path));CHECK(!rg64_panfrost_profile_open(&p,path));return 0;
}
