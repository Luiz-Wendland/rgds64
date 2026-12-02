#define _GNU_SOURCE
#include "capture.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"snapshot line %d: %s\n",__LINE__,#x);goto done;}}while(0)
int main(void){
    char dir[]="/tmp/rg64-fi-test.XXXXXX",path[256];
    if(!mkdtemp(dir))return 1;
    int fd=open(dir,O_RDONLY|O_DIRECTORY),rc=1;
    uint8_t *ram=calloc(1,4096+13);
    GxCapState state={0};oot_capture cap={0};
    snprintf(path,sizeof path,"%s/frame.cap",dir);
    CHECK(fd>=0&&ram);
    ram[0]=0x12;ram[4096+12]=0x34;
    CHECK(oot_capture_snapshot_at(fd,ram,OOT_CAPTURE_BASE,OOT_CAPTURE_BASE+4096+13,&state));
    CHECK(!oot_capture_snapshot_at(fd,ram,OOT_CAPTURE_BASE,OOT_CAPTURE_BASE+4096+13,&state));
    CHECK(oot_capture_read(path,&cap)&&cap.count==2&&cap.dl==OOT_CAPTURE_BASE);
    CHECK(cap.pages[0].bytes[0]==0x12&&cap.pages[1].bytes[12]==0x34&&cap.pages[1].bytes[13]==0);
    rc=0;
done:
    oot_capture_free(&cap);free(ram);
    if(fd>=0)close(fd);
    unlink(path);rmdir(dir);return rc;
}
