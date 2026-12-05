"""Fail-closed audit of the linked native VROM map.

The converted source declares guest offsets, not native allocation lengths.
The final native asset linker must emit a dedicated .rgds.asset.<segment>
file-backed section for each mapped segment. The verifier checks the actual
ELF map pointer and native symbol against that section, including adjusted
bases. This proves storage bounds only; asset semantics remain a separate gate.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys

from source_static import Image, need


class LinkedMap(Image):
    def __init__(self,data,machine):
        super().__init__(data,machine)
        shoff=struct.unpack_from("<Q",data,40)[0]
        shnum=struct.unpack_from("<H",data,60)[0]
        raw=[struct.unpack_from("<IIQQQQIIQQ",data,shoff+i*64) for i in range(shnum)]
        tables=[s for s in raw if s[1]==2]
        need(len(tables)==1,"expected one unstripped ELF symbol table")
        sym=tables[0]
        need(sym[9]==24 and sym[5]%24==0 and sym[6]<shnum,"invalid symbol table geometry")
        strings=raw[sym[6]]
        need(strings[1]==3,"invalid symbol string table")
        names=self.slice(strings[4],strings[5])
        self.symbols={}
        for off in range(sym[4],sym[4]+sym[5],24):
            name,info,other,index,value,size=struct.unpack_from("<IBBHQQ",data,off)
            if name==0 or not 0<index<shnum:continue
            need(name<len(names),"invalid symbol name")
            end=names.find(b"\0",name)
            need(end>=0,"unterminated symbol name")
            label=names[name:end].decode("utf-8")
            self.symbols.setdefault(label,[]).append((index,value,size,info&15))

    def symbol(self,label):
        candidates=self.symbols.get(label,[])
        need(len(candidates)==1,"missing or ambiguous linked symbol: "+label)
        return candidates[0]

    def section_bytes(self,index,start,size):
        label,typ,flags,va,off,length,_=self.sections[index]
        need(typ==1 and flags&2 and not flags&(4|0x800),"not ordinary allocated data: "+label)
        need(va<=start and start-va<=length and size<=length-(start-va),
             "storage extent outside section: "+label)
        position=off+start-va
        matches=[l for l in self.loads if l[0]<=start and start+size<=l[0]+l[3]
                 and l[2]+start-l[0]==position and not l[4]&1]
        need(len(matches)==1,"data not in an unambiguous file-backed NX segment: "+label)
        return self.slice(position,size)

    def relro_ranges(self):
        phoff=struct.unpack_from("<Q",self.data,32)[0]
        phsize=struct.unpack_from("<H",self.data,54)[0]
        phnum=struct.unpack_from("<H",self.data,56)[0]
        ranges=[]
        for n in range(phnum):
            typ,_flags,_off,va,_pa,_filesz,memsz,_align=struct.unpack_from("<IIQQQQQQ",self.data,phoff+n*phsize)
            if typ==0x6474e552 and memsz>0:
                ranges.append((va,va+memsz))
        return ranges

    def verify_nobits_asset(self,index,start,size,page_align=4096):
        label,typ,flags,va,_off,length,_=self.sections[index]
        need(typ==8 and flags&2 and flags&1 and not flags&(4|0x800),
             "not writable allocated NX NOBITS asset section: "+label)
        need(va%page_align==0,"NOBITS asset section not page-aligned: "+label)
        need(va<=start and start-va<=length and size<=length-(start-va),
             "NOBITS storage extent outside section: "+label)
        matches=[l for l in self.loads if l[0]<=start and start+size<=l[1]
                 and (l[4]&2) and not (l[4]&1)]
        need(len(matches)==1,"NOBITS asset not in an unambiguous RW NX PT_LOAD segment: "+label)
        for r_start,r_end in self.relro_ranges():
            need(start+size<=r_start or start>=r_end,
                 "NOBITS asset overlaps PT_GNU_RELRO: "+label)

    def object(self,label,length):
        index,start,size,kind=self.symbol(label)
        need(size==length and kind==1,"wrong native object size/type: "+label)
        return start,self.section_bytes(index,start,length)

    def no_dynamic_relocs(self,ranges):
        for label,typ,flags,addr,off,size,stride in self.sections:
            if not flags&2:continue
            need(typ!=19,"packed RELR requires an explicit VROM audit")
            if typ not in (4,9):continue
            expected=24 if typ==4 else 16
            need(stride==expected and size%stride==0,"invalid dynamic relocation geometry")
            for p in range(off,off+size,stride):
                target=struct.unpack_from("<Q",self.data,p)[0]
                need(all(not (start-7<=target<end) for start,end in ranges),
                     "dynamic relocation may rewrite VROM map")


def audit(data,rows,machine=183,allow_nobits=False,page_align=4096):
    need(rows and len({x["segment"] for x in rows})==len(rows),"invalid source map census")
    image=LinkedMap(data,machine)
    map_addr,map_bytes=image.object("gVromMap",24*len(rows))
    count_addr,count_bytes=image.object("gVromMapCount",4)
    need(struct.unpack("<I",count_bytes)[0]==len(rows),"linked VROM count differs")
    image.no_dynamic_relocs([(map_addr,map_addr+len(map_bytes)),(count_addr,count_addr+4)])
    extents=[]
    nobits_sections=0
    for i,row in enumerate(rows):
        label=row["segment"]
        start,end,native=struct.unpack_from("<QQQ",map_bytes,i*24)
        need((start,end)==(row["start"],row["end"]) and 0<=start<end<=0xffffffff,
             "linked guest interval differs: "+label)
        index,addr,_,_=image.symbol(row["native_symbol"])
        section=image.sections[index]
        expected=".rgds.asset."+label
        need(section[0]==expected and sum(s[0]==expected for s in image.sections)==1,
             "missing independent asset section: "+label)
        bias=row["base_subtract"]
        need(0<=bias<end-start and addr>=bias and addr-bias==native and native==section[3],
             "linked native base/adjustment differs: "+label)
        need(native<=addr<native+section[5],"native symbol outside storage: "+label)
        if section[1]==8:
            need(allow_nobits,"unauthorized SHT_NOBITS asset section: "+label)
            image.verify_nobits_asset(index,native,section[5],page_align=page_align)
            nobits_sections+=1
        else:
            # Check the whole independently bounded blob, not just its first byte.
            image.section_bytes(index,native,section[5])
        need(end-start<=section[5],"linked asset shorter than guest DMA span: "+label)
        extents.append((native,native+section[5],label))
    extents.sort()
    need(all(a[1]<=b[0] for a,b in zip(extents,extents[1:])),"linked asset spans overlap")
    scope=("first-boot NOBITS reservations and file-backed VROM map only"
           if nobits_sections else "file-backed native storage and exact map values only")
    return {"schema":1,"rows":len(rows),"elf_sha256":hashlib.sha256(data).hexdigest(),
            "linked_native_extent":"PASS","adjusted_bases":sum(bool(x["base_subtract"]) for x in rows),
            "first_boot_nobits_mode":bool(allow_nobits),"nobits_sections":nobits_sections,
            "scope":scope,"asset_semantics":"NOT RUN","release_allowed":False}


def audit_workspace(game,workspace,elf,allow_nobits=False):
    import source_flow as flow
    recipe,rules,lock,source=flow.checked(game,workspace)
    report,changes=flow.plan(recipe,rules,lock,source)
    need(report["conversion_status"]=="ready","conversion plan is blocked")
    expected=dict(lock["source_manifest"])
    for path,(_,after,_) in changes.items():
        expected[path]=dict(expected[path],blob=flow.blob(after))
    tree=workspace/"conversion/tree"
    need(tree.is_dir() and not tree.is_symlink() and flow.snapshot(tree)==expected,
         "converted source tree differs from locked plan")
    row=next((r for r in report["rules"] if r["rule"]=="dma.vrom-map-count@1"),None)
    need(row is not None,"no VROM map rule in recipe")
    constants=tree/"port/include/3ds_segment_consts.h"
    need(flow.blob(constants.read_bytes())==row["segment_constants_blob"],"segment constants differ")
    metadata=flow.audit_vrom_source((tree/row["path"]).read_text(),constants.read_text(),
                                   row["map_entry_count"],include_rows=True)
    result=audit(elf.read_bytes(),metadata["entries"],allow_nobits=allow_nobits)
    result.update(game=game,converted_tree=flow.tree_oid(expected),
                  map_metadata_sha256=metadata["map_metadata_sha256"])
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--game",required=True)
    p.add_argument("--workspace",type=Path,required=True)
    p.add_argument("--elf",type=Path,required=True)
    p.add_argument("--allow-nobits",action="store_true")
    args=p.parse_args()
    try:
        print(json.dumps(audit_workspace(args.game,args.workspace,args.elf,allow_nobits=args.allow_nobits),sort_keys=True))
        return 0
    except (OSError,ValueError,UnicodeError,struct.error) as exc:
        print("linked VROM rejected: "+str(exc),file=sys.stderr)
        return 1


if __name__=="__main__":
    raise SystemExit(main())
