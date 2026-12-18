"""Compile sampled guest CFG regions at O2, retaining the original dispatcher and yield budget."""
import argparse
from bisect import bisect_right
from collections import defaultdict
import json
import mmap
from pathlib import Path
import re
import subprocess

from builder_support20 import sha256
from build_race_division import NDK, PLAY, TRIPLE, translate
from build_race_fault_candidate import BASE_FRAME, BASE_IR
from build_manager_aot import guest_symbols, image
from build_rom_reader_trial import append_reader


LOCAL = re.compile(rb"^  %(s\d+|edges_left|fault_pc|fault_address|fault_size) = alloca i(?:8|16|32|64), align 4\r*$", re.M)
PC = re.compile(rb"^pc([0-9a-f]+):", re.M)
BRANCH = re.compile(rb"\blabel %(\w+)")
SLOT = re.compile(rb"%(s\d+|edges_left|fault_pc|fault_address|fault_size)\b")


def emit(source, report, parent, hot, whole_engine=False, *, guest=None):
    starts, names = guest_symbols(image() if guest is None else guest)
    by_name = {" / ".join(names[addr]): addr for addr in starts}
    ranked = [by_name[n] for n in report["frame_block_owners"] if n in by_name][:100]
    spans = {}
    for match in PC.finditer(source):
        pc = int(match[1],16)
        owner = starts[bisect_right(starts,pc)-1]
        spans.setdefault(owner,match.start())
    done = source.find(b"\ndone:")+1
    ordered = sorted((lo, owner) for owner, lo in spans.items())
    ranges = []
    for index,(lo, owner) in enumerate(ordered):
        hi = ordered[index+1][0] if index+1 < len(ordered) else done
        if (whole_engine or owner in ranked) and hi-lo <= 2_000_000:
            ranges.append((lo,hi,owner))
    if not ranges or done <= ordered[-1][0]:
        raise ValueError("Unexpected guest layout")
    # Construct disjoint chunks. Only original labels with outside predecessors
    # need an entrance in the optimized function, including every indirectbr destination.
    chunks, owner_of, entry = [], {}, defaultdict(set)
    pos = 0
    for lo, hi, owner in ranges:
        chunks.extend(((pos,lo,None),(lo,hi,owner)))
        for m in PC.finditer(source,lo,hi):
            owner_of[b"pc"+m[1]] = owner
        pos = hi
    chunks.append((pos,len(source),None))
    for lo, hi, owner in chunks:
        for m in re.finditer(rb"label %(pc[0-9a-f]+)\b", source[lo:hi]):
            target = owner_of.get(m[1])
            if target is not None and target != owner:
                entry[target].add(m[1])

    header_end = source.find(b"\nresume:")
    header = source[:header_end]
    slots = {name:i for i,name in enumerate(LOCAL.findall(header))}
    if len(slots) != 75 or max(int(name[1:]) for name in slots if name.startswith(b"s")) != 70:
        raise ValueError("Unexpected parent stack locals")

    def address(name):
        return b"  %%%s = getelementptr i64, ptr %%region_locals, i32 %d" % (name,slots[name])

    header = LOCAL.sub(lambda m: address(m[1]),header)
    header = header.replace(b"entry:", b"entry:\n  %region_locals = alloca [75 x i64], align 8", 1)
    parent.write(header)
    declarations = set()
    hot.write(b'target triple = "aarch64-linux-android26"\n')
    for width in (1,2,4,8):
        hot.write(b"declare hidden { i%d, i1 } @nk2_region_read%d(i32)\n" % (8*width,width))
    helper_at = source.find(b"define internal i1 @nk2_local_divdi3")
    if helper_at < 0:
        raise ValueError("Missing bounded division helper")
    hot.write(source[helper_at:])
    inventory = []
    for lo, hi, owner in chunks:
        if owner is None:
            parent.write(memoryview(source)[max(lo,header_end):hi])
            continue
        body = source[lo:hi].replace(b"\r",b"")
        labels = set(re.findall(rb"^(\w+):",body,re.M))
        entrances = sorted(entry[owner])
        exits = sorted(set(BRANCH.findall(body)) - labels)
        if not entrances or not exits:
            parent.write(memoryview(source)[lo:hi])
            continue
        if any(not (x.startswith(b"pc") or x in (b"done",b"bad_memory")) for x in exits):
            raise ValueError(f"Unsupported exits {owner:x} {exits}")
        # PHI incoming edges live inside guest memory blocks. The compiler
        # verifier also checks that no SSA value crosses the outlined boundary.
        fn = b"nk2_region_%x" % owner
        common = b"call_region_%x" % owner
        for label in entrances:
            parent.write(label+b":\n  br label %"+common+b"\n")
        parent.write(common+b":\n")
        arg = b"0"
        if len(entrances)>1:
            arg = b"%%input_%x" % owner
            parent.write(b"  "+arg+b" = phi i32 "+b", ".join(b"[ %d, %%%s ]" % (i,label) for i,label in enumerate(entrances))+b"\n")
        result = b"%%result_%x" % owner
        parent.write(b"  "+result+b" = call i32 @"+fn+b"(ptr %region_locals, ptr %memory, i32 "+arg+b")\n")
        parent.write(b"  switch i32 "+result+b", label %"+exits[0]+b" [\n")
        for i,label in enumerate(exits[1:],1):
            parent.write(b"    i32 %d, label %%%s\n" % (i,label))
        parent.write(b"  ]\n")
        declarations.add(b"declare hidden i32 @"+fn+b"(ptr,ptr,i32)\n")
        hot.write(b"\ndefine hidden i32 @"+fn+b"(ptr noalias %region_locals, ptr noalias %memory, i32 %input) {\nentry:\n")
        for local in sorted(set(SLOT.findall(body))):
            hot.write(address(local)+b"\n")
        hot.write(b"  switch i32 %input, label %"+entrances[0]+b" [\n")
        for i,label in enumerate(entrances[1:],1):
            hot.write(b"    i32 %d, label %%%s\n" % (i,label))
        hot.write(b"  ]\n")
        hot.write(body.replace(b"@guest_read_ro", b"@nk2_region_read"))
        for i,label in enumerate(exits):
            hot.write(label+b":\n  ret i32 %d\n" % i)
        hot.write(b"}\n")
        inventory.append(dict(guest=hex(owner),symbols=names[owner],ir_bytes=hi-lo,entries=len(entrances),exits=len(exits)))
    parent.writelines(sorted(declarations))
    for width in (1,2,4,8):
        sig = b"{ i%d, i1 } (i32)" % (8*width)
        parent.write(b"@nk2_region_read%d = hidden alias " % width + sig + b", ptr @guest_read_ro%d\n" % width)
    return inventory


def build(work, profile, whole_engine=False):
    source = work/"arch077-division.ll"
    if not source.exists() and sha256(PLAY/"batch/android.ll") == BASE_IR:
        translate(PLAY/"batch/android.ll",source)
    if (sha256(source) != "d9375d1eba585daf4e5d10d301daa30a15c3ee489a0800ca1d2b794a772132ee" or
            sha256(PLAY.parent/"performance/frame-div-rom4-android.o") != BASE_FRAME):
        raise ValueError("Qualified IR or object differs")
    prefix = "arch-engine" if whole_engine else "arch-regions"
    parent, hot = (work/(prefix+n) for n in ("-parent.ll","-hot.ll"))
    with source.open("rb") as f, mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as ir, parent.open("wb") as p, hot.open("wb") as h:
        inventory = emit(ir,json.loads(profile.read_bytes()),p,h,whole_engine)
    print(f"{len(inventory)} compiled regions; {hot.stat().st_size} bytes of O2 IR",flush=True)
    clang = [NDK/"clang.exe","--target="+TRIPLE,"-fPIC","-Wno-override-module"]
    subprocess.run([*clang,"-O2","-c",hot,"-o",hot.with_suffix(".o")],check=True)
    subprocess.run([*clang,"-O0","-mllvm","-global-isel=0","-c",parent,"-o",parent.with_suffix(".o")],check=True)
    combined = work/(prefix+"-combined.o")
    subprocess.run([NDK/"ld.lld.exe","-r",parent.with_suffix(".o"),hot.with_suffix(".o"),"-o",combined],check=True)
    final = work/("frame-engine-rom4.o" if whole_engine else "frame-regions-rom4.o")
    result = dict(variant="engine-regions" if whole_engine else "optimized-regions", baseline_ir_sha256=BASE_IR, qualified_frame_sha256=BASE_FRAME,
                  division_calls=99, sample_profile_sha256=sha256(profile), parent_ir_sha256=sha256(parent),
                  hot_ir_sha256=sha256(hot), regions=inventory, **append_reader(combined,final))
    (work/(prefix+"-build.json")).write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work",type=Path)
    parser.add_argument("profile",type=Path)
    parser.add_argument("--whole-engine",action="store_true")
    args = parser.parse_args()
    build(args.work,args.profile,args.whole_engine)
