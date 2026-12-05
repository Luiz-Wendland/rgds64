"""RGDS static GBI lowering and checked final ELF word relocation.

Input is the compiler-preprocessed native source, with address word markers
from the actual donor GBI header. The compiler still owns all ordinary
expressions and symbol relocations. Only explicitly marked Gfx word-1
initializers are lowered. Unsupported syntax and ambiguous placement fail.
"""
from pathlib import Path
import re
import struct
import subprocess

MARK = "rgds_static_word_record"
SECTION = ".rgds_addr_fixups"
TOKEN = re.compile(r""" "(?:[^"\\]|\\.)*" | '(?:[^'\\]|\\.)*' | [A-Za-z_]\w* | \d[\w.]* | [^\s] """,re.X)
LOW = 0x10000000
HIGH = 0x80000000

def need(condition,message):
    if not condition:
        raise ValueError(message)

def lower(source):
    matches=list(TOKEN.finditer(source))
    words=[m.group() for m in matches]
    marked={i for i,w in enumerate(words) if w==MARK}
    if not marked:return source,0
    closing={"(":")","[":"]","{":"}"}
    pair={}
    stack=[]
    level=[]
    braces=0
    for i,w in enumerate(words):
        level.append(braces)
        if w in closing:
            stack.append(i)
            if w=="{":braces+=1
        elif w in closing.values():
            need(stack and closing[words[stack[-1]]]==w,"unbalanced preprocessed source")
            a=stack.pop();pair[a]=i
            if w=="}":braces-=1
    need(not stack,"unclosed preprocessed source")
    def items(a,b):
        """Split a comma list while skipping all balanced subexpressions."""
        start=a
        while a<b:
            if words[a] in closing:
                a=pair[a]+1
                continue
            if words[a]==",":
                need(start<a,"empty initializer field")
                yield start,a
                start=a+1
            a+=1
        if start<b:yield start,b
    def fragment(span):
        a,b=span
        need(a<b,"empty relocation expression")
        return source[matches[a].start():matches[b-1].end()]
    edits=[]
    done=set()
    records=[]
    def command(name,index,fields):
        local=set()
        for a,b in fields:local.update(i for i in marked if a<=i<b)
        if not local:return
        need(len(fields)==2,"unsupported marked Gfx initializer")
        a,b=fields[1]
        need(local=={a} and words[a]==MARK and words[a+1]=="(" and pair[a+1]==b-1,
             "static marker must occupy complete Gfx word 1")
        args=list(items(a+2,b-1))
        need(len(args)==2,"static marker requires address and kind")
        records.append((name,index,fragment(args[0]),fragment(args[1])))
        edits.append((matches[a].start(),matches[b-1].end(),"0u"))
        done.add(a)
    for i,w in enumerate(words):
        if w!="Gfx" or level[i]!=0 or i+3>=len(words):continue
        j=i+1
        while j<len(words) and words[j] in ("const","volatile","__restrict__"):
            j+=1
        if j+1>=len(words) or not re.fullmatch(r"[A-Za-z_]\w*",words[j]) or words[j+1]!="[":continue
        name=words[j]
        j=pair[j+1]+1
        while j+1<len(words) and words[j]=="__attribute__" and words[j+1]=="(":
            j=pair[j+1]+1
        if words[j:j+2]!=["=","{"]:continue
        end=pair[j+1]
        if not any(j+1<k<end for k in marked):continue
        # A writable array is required: replacing a const initializer after
        # compilation could otherwise disagree with compiler-folded reads.
        k=i-1
        while k>=0 and words[k] in ("static","const","volatile","extern"):
            k-=1
        need("const" not in words[k+1:i] and "const" not in words[i+1:i+3],
             "const marked Gfx requires reviewed source adaptation")
        index=0
        pending=[]
        for a,z in items(j+2,end):
            need(words[a] not in ("[","."),"designated Gfx initializer needs explicit support")
            if words[a]=="{" and pair[a]==z-1:
                need(not pending,"mixed incomplete flat Gfx words")
                command(name,index,list(items(a+1,z-1)))
                index+=1
            else:
                pending.append((a,z))
                if len(pending)==2:
                    command(name,index,pending)
                    pending=[]
                    index+=1
        need(not pending,"unpaired flat Gfx word")
    need(done==marked,"static marker outside supported file-scope Gfx array")
    for a,b,replacement in sorted(edits,reverse=True):
        source=source[:a]+replacement+source[b:]
    need(MARK not in source,"unconsumed static address marker")
    for n,(name,index,value,kind) in enumerate(records):
        source+=(
          "\nstatic struct { unsigned long site, value; unsigned int kind, reserved; } "
          "__rgds_addr_record_%d __attribute__((used,section(\"%s\"),aligned(8))) = "
          "{ (unsigned long)&%s[%d].words.w1, (unsigned long)(%s), (unsigned int)(%s), 0u };\n"
          %(n,SECTION,name,index,value,kind))
    return source,len(records)

class Image:
    def __init__(self,data,machine):
        self.data=data
        need(len(data)>=64 and data[:7]==b"\x7fELF\x02\x01\x01","expected ELF64 little-endian")
        typ,arch,version,entry,phoff,shoff,flags,ehsize,phsize,phnum,shsize,shnum,shstr=struct.unpack_from("<HHIQQQIHHHHHH",data,16)
        need(typ==2 and arch==machine and version==1,"expected non-PIE target ET_EXEC")
        need(ehsize==64 and phsize==56 and shsize==64 and phnum and shnum and shstr<shnum,
             "unsupported ELF header geometry")
        self.slice(phoff,phsize*phnum)
        self.slice(shoff,shsize*shnum)
        self.loads=[]
        for n in range(phnum):
            typ,flags,off,va,pa,filesz,memsz,align=struct.unpack_from("<IIQQQQQQ",data,phoff+n*phsize)
            if typ!=1:continue
            need(filesz<=memsz and LOW<=va and va+memsz<=HIGH,
                 "native image PT_LOAD outside low address interval")
            self.slice(off,filesz)
            self.loads.append((va,va+memsz,off,filesz,flags))
        need(self.loads,"no PT_LOAD segments")
        raw=[struct.unpack_from("<IIQQQQIIQQ",data,shoff+n*shsize) for n in range(shnum)]
        strings=self.slice(raw[shstr][4],raw[shstr][5])
        self.sections=[]
        for row in raw:
            name,typ,flags,va,off,size,link,info,align,entsize=row
            need(name<len(strings),"bad section name")
            end=strings.find(b"\0",name)
            need(end>=0,"unterminated section name")
            label=strings[name:end].decode("ascii")
            if typ!=8:self.slice(off,size)
            self.sections.append((label,typ,flags,va,off,size,entsize))
    def slice(self,off,n):
        need(0<=off<=len(self.data) and 0<=n<=len(self.data)-off,"ELF range outside file")
        return self.data[off:off+n]
    def mapped(self,addr):
        return any(a<=addr<z for a,z,_,_,_ in self.loads)
    def file_word(self,addr):
        sections=[s for s in self.sections if s[1]==1 and s[2]&2 and not s[2]&4
                  and s[0]!=SECTION and s[3]<=addr and addr+4<=s[3]+s[5]]
        need(len(sections)==1,"fixup site must be unambiguous non-executable allocated data")
        s=sections[0]
        offset=s[4]+addr-s[3]
        maps=[l for l in self.loads if l[0]<=addr and addr+4<=l[0]+l[3] and not l[4]&1
              and l[2]+addr-l[0]==offset]
        need(len(maps)==1,"fixup site does not match file-backed non-executable PT_LOAD")
        return offset

def _collect_fixups(data,machine=183,expected=None):
    img=Image(data,machine)
    rows=[s for s in img.sections if s[0]==SECTION]
    need(len(rows)==1,"expected exactly one static address record section")
    name,typ,flags,va,off,size,entsize=rows[0]
    # Keep compiler relocation records in writable data. Some AArch64
    # linker defaults combine read-only data with executable PT_LOAD.
    # Never relax the no-executable-patch-site rule for that layout.
    need(typ==1 and flags&1 and flags&2 and not flags&4 and size and size%24==0 and va%8==0,
         "invalid writable static address record section")
    need(any(a<=va and va+size<=a+n and o+va-a==off and fl&2 and not fl&1
             for a,z,o,n,fl in img.loads),
         "record section is not file-backed writable non-executable data: "+repr((va,off,size,img.loads)))
    count=size//24
    need(expected is None or count==expected,"static record count differs from lowering")
    patch=[]
    targets=set()
    for k in range(count):
        site,value,kind,reserved=struct.unpack_from("<QQII",data,off+k*24)
        need(not reserved and site%8==4 and site not in targets,"invalid or duplicate static Gfx site")
        targets.add(site)
        if kind==0: # mixed segmented/native address
            need(value<HIGH,"mixed static address outside wire range")
            if value>=LOW:need(img.mapped(value),"native static address outside linked image")
        elif kind==1: # explicit native segment base
            need(value==0 or LOW<=value<HIGH and img.mapped(value),
                 "static segment base outside native image")
        elif kind==2: # scalar command data; retain signed/unsigned 32-bit payload
            need(value<=0xffffffff or value>=0xffffffff80000000,"static scalar exceeds 32 bits")
        else:raise ValueError("unknown static address kind")
        dest=img.file_word(site)
        patch.append((dest,value&0xffffffff))
    # The dynamic loader must not overwrite a fixup or resolve the sidecar
    # after we consumed its link-time values.
    for label,typ,flags,addr,off,n,entsize in img.sections:
        if not flags&2:continue
        need(typ!=19,"packed RELR needs explicit static fixup support")
        if typ not in (4,9):continue
        stride=24 if typ==4 else 16
        need(entsize==stride and n%stride==0,"malformed dynamic relocation section")
        for k in range(0,n,stride):
            target=struct.unpack_from("<Q",data,off+k)[0]
            need(not (va-7<=target<va+size) and all(not (s-7<=target<s+4) for s in targets),
                 "dynamic relocation overlaps a static fixup")
    return img,count,patch

def patch_bytes(data,machine=183,expected=None):
    img,count,patch=_collect_fixups(data,machine,expected)
    out=bytearray(data)
    for dest,value in patch:
        need(img.slice(dest,4)==b"\0"*4,"static address placeholder already changed")
        struct.pack_into("<I",out,dest,value)
    return bytes(out),{"records":count,"placement":"non-PIE low PT_LOAD; static word-1 fixups only"}

def verify_sealed(data,machine=183,expected=None):
    """Independently verify that all static GBI fixups in a linked ELF are sealed."""
    img,count,patch=_collect_fixups(data,machine,expected)
    for dest,value in patch:
        actual=struct.unpack_from("<I",img.slice(dest,4),0)[0]
        need(actual==value,"static address fixup not sealed or tampered")
    return {"records":count,"sealed":True,"placement":"non-PIE low PT_LOAD; static word-1 fixups only"}
    
def build_probe(cc,flags,source,out,work,machine=183):
    work=Path(work)
    source=Path(source);out=Path(out)
    pre=subprocess.run([str(cc),*map(str,flags),"-E","-P",str(source)],check=True,
                       stdout=subprocess.PIPE,text=True).stdout
    lowered,count=lower(pre)
    need(count>0,"static probe did not emit any relocation records")
    unit=work/"rgds-static-lowered.i"
    unit.write_text(lowered)
    subprocess.run([str(cc),*map(str,flags),"-O0","-fno-lto","-fno-pie","-no-pie",
                    "-Wl,-Ttext-segment=0x20000000",str(unit),"-o",str(out)],check=True)
    original=out.read_bytes()
    patched,receipt=patch_bytes(original,machine,count)
    out.write_bytes(patched)
    return receipt

def main():
    """Standalone title-build entrypoint; never modifies the input in place."""
    import argparse
    import hashlib
    import json
    parser=argparse.ArgumentParser(description=__doc__)
    sub=parser.add_subparsers(dest="command",required=True)
    lower_parser=sub.add_parser("lower")
    lower_parser.add_argument("input",type=Path)
    lower_parser.add_argument("output",type=Path)
    seal_parser=sub.add_parser("seal")
    seal_parser.add_argument("input",type=Path)
    seal_parser.add_argument("output",type=Path)
    seal_parser.add_argument("--records",required=True,type=int)
    args=parser.parse_args()
    try:
        need(args.input.resolve()!=args.output.resolve(),"input/output must differ")
        need(not args.output.exists() and not args.output.is_symlink(),"output already exists")
        original=args.input.read_bytes()
        if args.command=="lower":
            lowered,count=lower(original.decode("utf-8"))
            result=lowered.encode("utf-8")
            receipt={"records":count,"stage":"preprocessed static lowering"}
        else:
            need(args.records>0,"expected positive relocation count")
            result,receipt=patch_bytes(original,183,args.records)
        with args.output.open("xb") as out:out.write(result)
        if args.command=="seal":
            args.output.chmod(args.input.stat().st_mode&0o777)
        receipt.update(input_sha256=hashlib.sha256(original).hexdigest(),
                       output_sha256=hashlib.sha256(result).hexdigest(),
                       release_allowed=False)
        print(json.dumps(receipt,sort_keys=True))
        return 0
    except (OSError,ValueError,UnicodeError,struct.error) as exc:
        print("static GBI rejected: "+str(exc),file=__import__("sys").stderr)
        return 1

if __name__=="__main__":
    raise SystemExit(main())
