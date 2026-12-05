"""Negative controls for source platform census; no donor assets needed."""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import source_platform as p

s='''/* osStartThread(fake); */
const char* msg="osRecvMesg(q,m,OS_MESG_BLOCK)";
#if defined(PORT_RGDS_NATIVE) && defined(__LP64__) && !defined(__3DS__)
PortRgds_RunGraphicsTask(task);
#if FEATURE
osRecvMesg(q,
    m,OS_MESG_BLOCK);
#else
osStartThread(t);
#endif
#else
Port3ds_Draw();
#endif
#ifdef __3DS__
IO_READ(REG);
#endif
'''
rows=p.scan_text(s)
assert (4,"native-contract","PortRgds_RunGraphicsTask","native-candidate") in rows,rows
assert (6,"blocking-queue","osRecvMesg","native-possible") in rows,rows
assert (9,"thread","osStartThread","native-possible") in rows,rows
assert (12,"legacy-platform","Port3ds_Draw","native-excluded") in rows,rows
assert (15,"guest-mmio","IO_READ","native-excluded") in rows,rows
assert not any(r[0] in (1,2) for r in rows),rows
assert len(rows)==6,rows
print("platform census controls PASS: comments, strings, known and unknown guards, multiline BLOCK")
