"""Build a separate static Thumb module for the secondary middleware called by the boot code."""
import json
import re
import subprocess
from pathlib import Path

from build_context_aot import BASE, BOOT_SIZE, CONDITIONS
from builder_support20 import run, sha256
from build_manager_aot import EVIDENCE, IMAGE, NDK, TRIPLE, checked_code, historical_lower, image
from export_fuse_ranges import export_tables
from fuse_vfp import FuseVfp

OUT = EVIDENCE/"boot/thumb"


def build(objdump,capacity=BOOT_SIZE,output=OUT,android_name=None):
    guest, lower = image(), historical_lower()
    bindings=guest.indirect_bindings()
    roots={a for a in json.loads((EVIDENCE/"boot/imports.json").read_bytes()).values()
           if a not in bindings and 0x138a00<=a<0x19507c}
    syms = subprocess.check_output([NDK/"llvm-nm.exe","-n",IMAGE],text=True)
    allocator = re.findall(r"^([0-9a-f]+) T __ZN14bdMallocMemory\d+(?:allocate|deallocate|reallocate|alignedAllocate|alignedDeallocate|alignedReallocate)E\w+$",syms,re.M)
    if len(allocator)!=6: raise ValueError("unexpected bdMallocMemory symbols")
    roots.update(int(address,16) for address in allocator)
    # Additional Thumb entry encountered by the mixed-mode AArch64 replay.
    roots.add(0x151690)
    asm=subprocess.check_output([objdump,"--triple=thumbv6-apple-ios","-d","--start-address=0x138a00",
                                 "--stop-address=0x19507c",IMAGE],text=True)
    insns={}
    for m in re.finditer(r"^\s*([\da-f]+):\s+((?:[\da-f]{4} )+)\s*\t([\w.]+)\s*([^\n]*)",asm,re.M):
        insns[int(m[1],16)]=(2*len(m[2].split()),m[3],m[4].partition("@")[0].strip())
    pending=list(roots)
    pcs=set()
    while pending:
        pc=pending.pop()
        if pc in pcs or pc in bindings: continue
        if pc not in insns:raise ValueError(f"Undecoded Thumb target {pc:#x}")
        width,op,args=insns[pc]
        pcs.add(pc)
        branch=re.fullmatch(r"(blx|bl|bx|b)("+CONDITIONS+r")?(?:\.n|\.w)?",op)
        if branch:
            if args.startswith("0x") and branch[1]!="blx":
                target=int(args.split()[0],16)
                if 0x138a00<=target<0x19507c: pending.append(target)
            if branch[2] or branch[1] in ("bl","blx"):pending.append(pc+width)
        elif not ("pc}" in args and op.startswith("pop") or args.startswith("pc,") and op in ("mov","add","ldr")):
            pending.append(pc+width)
    ranges={}
    end=0
    for pc in sorted(pcs):
        if pc!=end:start,name=pc,f"thumb_{pc:x}"
        end=pc+insns[pc][0]
        ranges[name]=(start,end)
    print(f"{len(ranges)} extents, {len(pcs)} Thumb instructions",flush=True)
    if not (OUT/"complete").exists():export_tables(OUT,ranges,thumb=True)
    sources = {}
    for plan in [OUT/"ranges.tsv", *OUT.glob("allocator*/ranges.tsv")]:
        for line in plan.read_text().splitlines():
            name, beg, _, end, _ = line.split("\t")
            sources[(name,int(beg,16),int(end,16))]=plan.parent
    missing = {name:extent for name,extent in ranges.items() if (name,*extent) not in sources}
    supplemental = OUT/f"allocator_{min((a for a,b in missing.values()),default=0):x}"
    if missing and not (supplemental/"complete").exists():
        export_tables(supplemental,missing,thumb=True)
    code={}
    for name,(start,end) in ranges.items():
        path = sources.get((name,start,end),supplemental)/(name+".pcode.tsv")
        meta,part=lower.parse(path)
        if meta!=(start,start,end,0x1a1):raise ValueError(name)
        pc=start
        while pc<end:
            insn=part[pc]
            if not insn.mode or insn.code!=guest.read_guest(pc,insns[pc][0]):raise ValueError(f"Thumb mismatch {pc:#x}")
            code[pc]=insn
            pc=insn.next
        if pc!=end or set(part)-set(code):raise ValueError(name)
    if set(code)!=pcs:raise ValueError("incomplete Thumb module")
    helpers={"save_restore":(0x19503c,0x19504c)}
    if not (OUT/"vfp-helpers/complete").exists():export_tables(OUT/"vfp-helpers",helpers)
    arm_code,_=checked_code(lower,guest,{"boot/thumb/vfp-helpers/"+k:v for k,v in helpers.items()})
    code.update(arm_code)
    targets = set(roots)
    for pc,insn in code.items():
        if pc in insns and insns[pc][1] == "blx" and insn.next in code:
            targets.add(insn.next)
    output.mkdir(parents=True,exist_ok=True)
    ir = compile_thumb_ir(guest, lower, code, min(roots), targets, capacity, output,
                          android_name or "nk2_thumb_aot")
    if android_name:
        from build_context_aot import android_text_object
        return android_text_object(output,"thumb",guest)
    obj=OUT/"thumb.o"
    run(NDK/"clang.exe",f"--target={TRIPLE}","-O1","-fPIC","-Wno-override-module","-c",ir,"-o",obj)
    run(NDK/"ld.lld.exe","-static","-e","nk2_thumb_aot","--image-base=0x6000000",obj,"-o",OUT/"thumb.elf")
    print(sha256(obj),obj.name)


def compile_thumb_ir(guest, lower, code, entry, targets, capacity, output, export_name):
    imports, stops, targets = {}, {}, set(targets)
    for pc, insn in code.items():
        for op,_,args,_ in insn.ops:
            if op in ("BRANCH","CBRANCH","CALL") and args[0].space=="ram":
                dest=args[0].address
                if op=="CALL":
                    if insn.next in code:targets.add(insn.next)
                    if dest not in code:imports[pc]=dest
                elif dest not in code:stops[dest]=0
    class ThumbLower(FuseVfp,lower.Lower):
        def indirect(self,op,target):
            self.emit("br label %done")
    rom=[(s.address,guest.read_guest(s.address,s.size)) for s in guest.sections if s.name.startswith("__TEXT,")]
    backend=ThumbLower((entry,entry,0,0x1a1),code,memory_base=BASE,memory_size=capacity,
                      memory_aliases=[(0xffff0000,capacity-65536,65536),(0x1c7000,0x5000,65536)],
                      readonly=rom,indexed_ranges=True,compact_rom=True,indexed_rom=True,
                      indexed_dispatch=True,save_vfp=True,local_ssa=True,indirect_entries=[],
                      resume_entries=sorted(targets-{entry}),stop_calls=imports,stop_addresses=stops)
    ir=output/"thumb.ll"
    ir.write_text(backend.render().replace("@translated","@"+export_name),encoding="ascii")
    return ir


if __name__=="__main__":
    import argparse
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--objdump",required=True,type=Path)
    build(p.parse_args().objdump)
