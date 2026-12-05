"""Deterministic, conservative source census of native platform API boundaries.

This is not the preprocessor or a link graph. Inactive classification is
limited to exact known target guards; unknown conditionals remain possible.
A token occurrence can be a declaration, definition, or call. Never claim
a possible occurrence was selected by the final title build.
"""
import hashlib
import json
from pathlib import Path
import re

MASK=re.compile(r'/\*[\s\S]*?\*/|//[^\n]*|"(?:\\[\s\S]|[^"\\])*"|\'(?:\\[\s\S]|[^\'\\])*\'')
PATTERNS=(
    ("thread",r"\bos(?:CreateThread|StartThread|StopThread|DestroyThread|YieldThread|GetThreadId|GetThreadPri|SetThreadPri)\s*\("),
    ("queue",r"\bos(?:CreateMesgQueue|SendMesg|JamMesg|RecvMesg)\s*\("),
    ("blocking-queue",r"\bos(?:SendMesg|JamMesg|RecvMesg)\s*\([^;{}]{0,1024}?\bOS_MESG_BLOCK\b"),
    ("timer-event",r"\b(?:osSetTimer|osStopTimer|osSetEventMesg|osViSetEvent|PortShim_RaiseEvent|PortShim_PumpTimers)\s*\("),
    ("guest-mmio",r"\b(?:IO_READ|IO_WRITE|PHYS_TO_K1|HW_REG)\s*\("),
    ("guest-device",r"\bos(?:EPiStartDma|EPiReadIo|EPiWriteIo|AiSetNextBuffer|AiSetFrequency|AiGetLength|SpTaskLoad|SpTaskStartGo)\s*\("),
    ("flash-hardware",r"\bosFlash[A-Za-z0-9_]+\s*\("),
    ("flash-api",r"\bSysFlashrom_[A-Za-z0-9_]+\s*\("),
    ("legacy-platform",r"\b(?:Port3ds_[A-Za-z0-9_]+|svcGetSystemTick|ndsp[A-Za-z0-9_]+|hidScanInput|hidTouchRead)\s*\("),
    ("native-contract",r"\bPortRgds_[A-Za-z0-9_]+\s*\("),
)
MATCHERS=[(k,re.compile(p)) for k,p in PATTERNS]
DIRECTIVE=re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
NATIVE="defined(PORT_RGDS_NATIVE)&&defined(__LP64__)&&!defined(__3DS__)"
NOT_NATIVE="!defined(PORT_RGDS_NATIVE)||!defined(__LP64__)||defined(__3DS__)"
KNOWN={"defined(PORT_RGDS_NATIVE)":True,"defined(__LP64__)":True,
       "defined(__3DS__)":False,"!defined(__3DS__)":True,
       "!defined(PORT_RGDS_NATIVE)":False,"!defined(__LP64__)":False,
       NATIVE:True,NOT_NATIVE:False,
       "defined(__3DS__)||(defined(PORT_RGDS_NATIVE)&&defined(__LP64__))":True,
       "0":False,"1":True}

def cond(kind,expr):
    expr=re.sub(r"\s+","",expr)
    if kind=="ifdef":expr="defined("+expr+")"
    elif kind=="ifndef":expr="!defined("+expr+")"
    return KNOWN.get(expr)

def neg(a):
    return None if a is None else not a

def both(a,b):
    if a is False or b is False:return False
    return True if a is True and b is True else None

def either(a,b):
    if a is True or b is True:return True
    return False if a is False and b is False else None

def blank(match):
    return re.sub(r"[^\n]"," ",match.group(0))

def scan_text(text):
    # Preserve source line numbers while masking comments and literals.
    masked=MASK.sub(blank,text)
    lines=masked.splitlines(keepends=True)
    active=True;stack=[];status=[];offsets=[0]
    # A continued directive is deliberately treated as unknown, not
    # incorrectly as an exact target guard.
    continued=False
    for line in lines:
        m=DIRECTIVE.match(line)
        if m:
            op,arg=m.groups()
            value=None if line.rstrip().endswith("\\") else cond(op,arg)
            if op in ("if","ifdef","ifndef"):
                stack.append([active,value])
                active=both(active,value)
            elif op=="elif" and stack:
                parent,prior=stack[-1]
                active=both(parent,both(neg(prior),value))
                stack[-1][1]=either(prior,value)
            elif op=="else" and stack:
                parent,prior=stack[-1]
                active=both(parent,neg(prior));stack[-1][1]=True
            elif op=="endif" and stack:
                active=stack.pop()[0]
            status.append("directive")
        elif continued:
            status.append("directive")
        else:
            status.append("native-excluded" if active is False else
                          "native-possible" if active is None else "native-candidate")
        continued=(m is not None or continued) and line.rstrip().endswith("\\")
        offsets.append(offsets[-1]+len(line))
    import bisect
    out=[]
    for category,regex in MATCHERS:
        for m in regex.finditer(masked):
            lineno=bisect.bisect_right(offsets,m.start())-1
            if lineno>=len(status) or status[lineno]=="directive":continue
            symbol=re.match(r"\w+",m.group(0)).group(0)
            out.append((lineno+1,category,symbol,status[lineno]))
    return sorted(set(out))

def scan_tree(tree):
    rows=[];files=0
    for rootname in ("src","include","port/src","port/include"):
        root=tree/rootname
        if not root.is_dir():continue
        for path in sorted(root.rglob("*")):
            if path.suffix not in (".c",".h",".cpp",".cc") or not path.is_file() or path.is_symlink():
                continue
            files+=1
            text=path.read_text(errors="replace")
            for line,category,symbol,activation in scan_text(text):
                rows.append({"path":path.relative_to(tree).as_posix(),"line":line,
                             "category":category,"symbol":symbol,"activation":activation})
    return files,rows

BASE_HOOKS={
    "PortRgds_RunGraphicsTask","PortRgds_RunAudioTask",
    "PortRgds_SramTransfer","PortRgds_AudioSetRate","PortRgds_AudioQueuedFrames",
    "PortRgds_AudioSubmit","PortRgds_ThreadTransition","PortRgds_CurrentThread",
}
FLASH_HOOKS={"PortRgds_FlashOpen","PortRgds_FlashRead","PortRgds_FlashWriteAtomic","PortRgds_FlashErase"}

def audit(tree,rules):
    files,rows=scan_tree(tree)
    possible=[r for r in rows if r["activation"]!="native-excluded"]
    hooks={r["symbol"] for r in possible if r["category"]=="native-contract"}
    required=BASE_HOOKS|(FLASH_HOOKS if "platform.flashrom-boundary@1" in rules else set())
    missing=required-hooks
    if missing:
        raise ValueError("platform contract disappeared from native candidate source: "+", ".join(sorted(missing)))
    counts={}
    for row in rows:
        key=row["category"]
        sub=counts.setdefault(key,{"native-candidate":0,"native-possible":0,"native-excluded":0})
        sub[row["activation"]]+=1
    obligations=[
        {"id":"native-backend-symbols","state":"BLOCKED_RUNTIME","symbols":sorted(required)},
        {"id":"cooperative-waits","state":"BLOCKED_RUNTIME",
         "occurrences":sum(r["category"]=="blocking-queue" for r in possible),
         "reason":"audit callers and ensure progress; empty BLOCK is not a successful wait"},
        {"id":"guest-thread-roles","state":"BLOCKED_RUNTIME",
         "occurrences":sum(r["category"]=="thread" for r in possible),
         "reason":"runtime owns explicit thread classification and transitions"},
        {"id":"guest-mmio-selection","state":"BLOCKED_BUILD",
         "occurrences":sum(r["category"]=="guest-mmio" for r in possible),
         "reason":"actual native build must exclude or adapt each selected hardware call"},
        {"id":"legacy-platform-selection","state":"BLOCKED_BUILD",
         "occurrences":sum(r["category"]=="legacy-platform" for r in possible),
         "reason":"do not link 3DS code into Linux native title"},
    ]
    if FLASH_HOOKS<=required:
        obligations.append({"id":"raw-flash-driver-selection","state":"BLOCKED_BUILD",
                            "exclude":["src/code/osFlash.c"],
                            "reason":"native SysFlashrom replaces physical flash access; review remaining direct callers"})
    return {"schema":1,"source_files_scanned":files,"counts":counts,
            "required_native_hooks":sorted(required),"hook_source_presence":"PASS",
            "occurrences":rows,"obligations":obligations,"source_census":"PASS",
            "runtime_scheduler":"NOT RUN","full_build_selection":"NOT RUN",
            "release_allowed":False,
            "scope":"lexical candidate occurrences, including declarations/definitions; no complete preprocessor or link graph"}
