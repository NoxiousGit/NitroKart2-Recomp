"""Keep observed direct calls to the signed 64-bit division import inside the race AOT module."""
import argparse
import json
import mmap
from pathlib import Path
import re
import tempfile

from build_manager_aot import EVIDENCE, NDK, TRIPLE, image
from builder_support20 import run, sha256

PLAY = EVIDENCE/"play"
OUTPUT = EVIDENCE/"performance"

# Match service() in context_jni.c, including a rejected zero divisor and a wrapped INT64_MIN / -1.
HELPER = b"""
define internal i1 @nk2_local_divdi3(ptr %r0, ptr %r1, ptr %r2, ptr %r3, ptr %remaining) {
entry:
  %b0 = load i32, ptr %r2, align 1
  %b1 = load i32, ptr %r3, align 1
  %b0wide = zext i32 %b0 to i64
  %b1wide = zext i32 %b1 to i64
  %bhi = shl i64 %b1wide, 32
  %b = or i64 %b0wide, %bhi
  %zero = icmp eq i64 %b, 0
  %budget = load i32, ptr %remaining, align 4
  %empty = icmp eq i32 %budget, 0
  %yield = or i1 %zero, %empty
  br i1 %yield, label %host, label %divide
divide:
  %a0 = load i32, ptr %r0, align 1
  %a1 = load i32, ptr %r1, align 1
  %a0wide = zext i32 %a0 to i64
  %a1wide = zext i32 %a1 to i64
  %ahi = shl i64 %a1wide, 32
  %a = or i64 %a0wide, %ahi
  %minimum = icmp eq i64 %a, -9223372036854775808
  %negative_one = icmp eq i64 %b, -1
  %overflow = and i1 %minimum, %negative_one
  %safe_b = select i1 %overflow, i64 1, i64 %b
  %q = sdiv i64 %a, %safe_b
  %q0 = trunc i64 %q to i32
  %qhi = lshr i64 %q, 32
  %q1 = trunc i64 %qhi to i32
  store i32 %q0, ptr %r0, align 1
  store i32 %q1, ptr %r1, align 1
  %next = sub i32 %budget, 1
  store i32 %next, ptr %remaining, align 4
  ret i1 true
host:
  ret i1 false
}
"""


def translate(src, dest, *, guest=None, imports=PLAY / "imports.json"):
    if guest is None:
        guest = image()
    stub, = (pc for pc, binding in guest.indirect_bindings().items()
             if binding[1] and binding[1].name == "___divdi3" and 0x19507c <= pc < 0x195988)
    calls = sorted(int(pc) for pc, target in json.loads(imports.read_bytes()).items() if target == stub)
    if not calls:
        raise ValueError("No calls to the observed division import")
    with src.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as ir, dest.open("wb") as out:
        head = ir[:ir.find(b"\nresume:")].decode("ascii").replace("\r","")
        slots = {}
        for i in (0,1,2,3,14,15):
            pattern = rf"(%v\d+) = getelementptr i32, ptr %state, i32 {i}\n  (%v\d+) = load i32, ptr \1, align 4\n  store i32 \2, ptr (%s\d+),"
            slots[i] = re.search(pattern,head)[3]
        thumb_pattern = r"(%v\d+) = lshr i32 %v\d+, 5\n  (%v\d+) = trunc i32 \1 to i1\n  (%v\d+) = zext i1 \2 to i8\n  store i8 \3, ptr (%s\d+)"
        thumb = re.search(thumb_pattern,head)[4]
        cursor = 0
        for pc in calls:
            link = pc+4
            instruction = int.from_bytes(guest.read_guest(pc,4),"little")
            displacement = ((instruction & 0xffffff) ^ 0x800000) - 0x800000
            if instruction >> 24 != 0xeb or pc+8+4*displacement != stub:
                raise ValueError(f"Unexpected ARM BL at {pc:#x}")
            start = ir.find(f"\npc{pc:x}:".encode(), cursor)
            if start < cursor:
                raise ValueError(f"Missing or unordered IR block at {pc:#x}")
            end = ir.find(b"\npc", start+1)
            block = ir[start:end].decode("ascii").replace("\r","").strip()
            expected = (f"pc{pc:x}: ; bl\n  store i32 {link}, ptr {slots[14]}, align 1\n"
                        f"  store i32 {stub}, ptr {slots[15]}, align 1\n  br label %done")
            continuation = f"\npc{link:x}:".encode()
            if block != expected or ir[end:end+len(continuation)] != continuation:
                raise ValueError(f"Unrecognized host service boundary or continuation at {pc:#x}")
            args = ", ".join(f"ptr {slots[i]}" for i in range(4))
            optimized = (f"\npc{pc:x}: ; bl\n  store i32 {link}, ptr {slots[14]}, align 1\n"
                         f"  %div_{pc:x} = call i1 @nk2_local_divdi3({args}, ptr %edges_left)\n"
                         f"  br i1 %div_{pc:x}, label %div_ok_{pc:x}, label %div_host_{pc:x}\n"
                         f"div_ok_{pc:x}:\n  store i32 {link}, ptr {slots[15]}, align 1\n"
                         f"  store i8 0, ptr {thumb}, align 1\n  br label %pc{link:x}\n"
                         f"div_host_{pc:x}:\n  store i32 {stub}, ptr {slots[15]}, align 1\n  br label %done")
            out.write(memoryview(ir)[cursor:start])
            out.write(optimized.encode("ascii"))
            cursor = end
        out.write(memoryview(ir)[cursor:])
        out.write(HELPER)
    return calls


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-only", action="store_true", help="Verify and rewrite direct sites without compiling")
    args = parser.parse_args()
    OUTPUT.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUTPUT) as tmp:
        src, obj = Path(tmp)/"division.ll", Path(tmp)/"frame-div-android.o"
        calls = translate(PLAY/"batch/android.ll", src)
        print(f"{len(calls)} verified direct ARM calls, IR {sha256(src)}", flush=True)
        if not args.emit_only:
            run(NDK/"clang.exe", f"--target={TRIPLE}", "-O0", "-fPIC", "-Wno-override-module",
                "-mllvm", "-global-isel=0", "-c", src, "-o", obj)
            obj.replace(OUTPUT/obj.name)
            print(sha256(OUTPUT/obj.name), OUTPUT/obj.name)
