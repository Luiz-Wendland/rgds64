"""Independent synthetic linked-VROM extent regressions for host and AArch64."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
sys.path.insert(0,str(ROOT/"tools"))
import source_vrom as vrom

ROWS=[
    {"segment":"_aSegment","start":0x100,"end":0x10c,"native_symbol":"direct","base_subtract":0},
    {"segment":"_bSegment","start":0x200,"end":0x210,"native_symbol":"interior","base_subtract":4},
]
C=r'''
#include <stdint.h>
#include <stddef.h>
#ifdef SHORT_ASSET
#define A_SIZE 4
#else
#define A_SIZE 16
#endif
char direct[A_SIZE] __attribute__((section(".rgds.asset._aSegment"),used,aligned(8)))={1};
char blob_b[16] __attribute__((section(".rgds.asset._bSegment"),used,aligned(8)))={2};
extern char interior[];
__asm__(".globl interior\n.set interior, blob_b+4\n");
typedef struct { void* start; void* end; void* native; } Entry;
#ifdef BAD_BIAS
#define BIAS 3
#else
#define BIAS 4
#endif
Entry gVromMap[]={
    {(void*)0x100,(void*)0x10c,direct},
    {(void*)0x200,(void*)0x210,interior-BIAS}
};
#ifdef BAD_COUNT
uint32_t gVromMapCount=1;
#else
uint32_t gVromMapCount=2;
#endif
int main(void) { return gVromMapCount!=2 || *(char*)gVromMap[0].native!=1; }
'''


def run(cc,machine):
    with tempfile.TemporaryDirectory(prefix="rgds-vrom-linked-") as d:
        work=Path(d)
        src=work/"fixture.c"
        src.write_text(C)
        for tag,define,error in (
            ("positive",None,None),
            ("short","SHORT_ASSET","shorter than guest"),
            ("bias","BAD_BIAS","base/adjustment differs"),
            ("count","BAD_COUNT","count differs"),
        ):
            out=work/tag
            flags=["-std=gnu11","-Werror","-O0","-fno-lto","-fno-pie","-no-pie",
                   "-Wl,-Ttext-segment=0x20000000"]
            if machine==183:flags+=["-mcpu=cortex-a55"]
            if define:flags+=["-D"+define]
            subprocess.run([str(cc),*flags,str(src),"-o",str(out)],check=True)
            if error:
                try:vrom.audit(out.read_bytes(),ROWS,machine)
                except ValueError as exc:
                    if error not in str(exc):raise
                else:raise AssertionError("accepted invalid linked map: "+tag)
            else:
                report=vrom.audit(out.read_bytes(),ROWS,machine)
                assert report["linked_native_extent"]=="PASS" and report["adjusted_bases"]==1
                if machine==62:subprocess.run([str(out)],check=True)
                print("linked VROM extent probe PASS:",report)
    print("linked VROM negative controls PASS: truncated storage, adjusted base, count")


if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("--sdk",type=Path)
    args=p.parse_args()
    if args.sdk:
        from rgds_sdk import sdk_paths
        run(sdk_paths(args.sdk,("CMAKE_C_COMPILER",),make_safe=True)["CMAKE_C_COMPILER"],183)
    else:run("cc",62)
