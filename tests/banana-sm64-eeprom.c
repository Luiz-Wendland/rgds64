/* Real native EEPROM functions from the prepared SM64 tree. No game data. */
#include <ultra64.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
static int fail_rename;
extern int __real_rename(const char *,const char *);
int __wrap_rename(const char *a,const char *b){
    if(fail_rename){errno=EIO;return -1;}
    return __real_rename(a,b);
}
static void pattern(u8 a[512]){
    for(unsigned i=0;i<512;i++)a[i]=(u8)(i*17u+3u);
    memset(a+24,0x5a,8);
}
int main(int argc,char **argv){
    assert(argc==2);
    u8 a[512],b[512],chunk[8];
    pattern(a);
    if(!strcmp(argv[1],"write")){
        assert(osEepromLongRead(NULL,0,b,512)==-1);
        assert(osEepromLongWrite(NULL,3,a+24,8)==0); /* first boot partial */
        assert(osEepromLongRead(NULL,3,chunk,8)==0&&!memcmp(chunk,a+24,8));
        assert(osEepromLongWrite(NULL,0,a,512)==0);
    }else if(!strcmp(argv[1],"read")){
        assert(osEepromLongRead(NULL,0,b,512)==0&&!memcmp(a,b,512));
        assert(osEepromLongRead(NULL,64,NULL,0)==0);
        assert(osEepromLongRead(NULL,63,b,9)==-1);
        assert(osEepromLongWrite(NULL,65,b,0)==-1);
        memset(chunk,0x77,sizeof chunk);
        fail_rename=1;
        assert(osEepromLongWrite(NULL,3,chunk,8)==-1);
        assert(osEepromLongRead(NULL,0,b,512)==0&&!memcmp(a,b,512));
        fail_rename=0;
        FILE *f=fopen("sm64_save_file.bin","wb");
        assert(f&&fwrite(a,1,7,f)==7&&!fclose(f));
        assert(osEepromLongWrite(NULL,3,chunk,8)==-1);
        f=fopen("sm64_save_file.bin","rb");
        assert(f&&fread(b,1,512,f)==7&&!memcmp(a,b,7)&&!fclose(f));
    }else return 1;
    puts("EEPROM: exact native backend read/write and failure guard passed");
}
