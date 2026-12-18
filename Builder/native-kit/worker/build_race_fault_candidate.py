"""Move private fault-record stores onto the fault edges of the qualified race IR."""
import argparse
from collections import Counter
import io
import json
from pathlib import Path
import re
import tempfile

from builder_support20 import ROOT, run, sha256
from build_race_division import NDK, PLAY, TRIPLE, translate
from build_rom_reader_trial import append_reader


BASE_IR = "fb30ce5970c31b5435ca254cc4a9c00265b2a0f09acf8c8cc8d1d8aee0980b04"
BASE_FRAME = "77febc7e5149673a790cb88da255e95ae695908653d78aa2b5d6f06bc4db7582"
SLOTS = (b"pc", b"address", b"size")
STORE = re.compile(rb"  store i32 (?:%v\d+|-?\d+), ptr %fault_(pc|address|size), align 4\r*\n")
GUARD = re.compile(rb"  br i1 (?:%v\d+|true|false), label %[\w.]+, label %[\w.]+\r*\n")


def defer_fault_records(source, output):
    pending = []
    cold = io.BytesIO()
    count = 0
    by_width = Counter()
    in_frame = False
    for line in source:
        if line.startswith(b"define i32 @nk2_frame_aot("):
            in_frame = True
        if in_frame and b", ptr %fault_" in line and line.startswith(b"  store "):
            match = STORE.fullmatch(line)
            if not match or len(pending) >= len(SLOTS) or match[1] != SLOTS[len(pending)]:
                raise ValueError("Unexpected store to the private fault record")
            pending.append(line)
            continue
        if in_frame and b"label %bad_memory" in line:
            if len(pending) != len(SLOTS) or not GUARD.fullmatch(line) or line.count(b"label %bad_memory") != 1:
                raise ValueError("Fault edge does not have its expected private record")
            label = f"deferred_fault_{count}".encode("ascii")
            count += 1
            by_width[int(pending[2].split()[2].rstrip(b","))] += 1
            output.write(line.replace(b"label %bad_memory", b"label %" + label))
            cold.write(label + b":\n")
            cold.writelines(pending)
            cold.write(b"  br label %bad_memory\n")
            pending.clear()
            continue
        if pending:
            guest_pc = int(pending[0].split()[2].rstrip(b","))
            memory_label = f"mem{guest_pc:x}_".encode("ascii")
            branches = re.findall(rb"label %([\w.]+)", line) if line.startswith(b"  br ") else []
            if (len(pending) != len(SLOTS) or b"%fault_" in line or
                    not line.startswith((b"  ", memory_label)) or
                    line.startswith((b"  ret ", b"  switch ", b"  indirectbr ")) or
                    any(not branch.startswith(memory_label) for branch in branches)):
                raise ValueError(f"Fault metadata escaped its defining LLVM memory operation at {guest_pc:#x}: {line[:160]!r}")
        if in_frame and line.startswith(b"}"):
            output.write(cold.getbuffer())
            in_frame = False
        output.write(line)
    if not count or in_frame or pending:
        raise ValueError("Incomplete frame rewrite")
    return {"fault_edges": count, "widths": dict(by_width)}


def build(directory):
    qualified = PLAY.parent / "performance/frame-div-rom4-android.o"
    source = PLAY / "batch/android.ll"
    if sha256(qualified) != BASE_FRAME or sha256(source) != BASE_IR:
        raise ValueError("The original 0.76 AOT inputs differ from the pinned inputs")
    directory.mkdir(parents=True, exist_ok=True)
    target = directory / "frame-deferred-fault-rom4-android.o"
    if target.exists():
        raise ValueError("Candidate output already exists")
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        tmp = Path(tmp)
        division, rewritten, obj = (tmp / name for name in ("division.ll", "deferred-fault.ll", "deferred-fault.o"))
        calls = translate(source, division)
        with division.open("rb") as original, rewritten.open("wb") as candidate:
            proof = defer_fault_records(original, candidate)
        ir_digest = sha256(rewritten)
        print(f"{proof['fault_edges']} fault edges and {len(calls)} qualified division calls, IR {ir_digest}", flush=True)
        run(NDK / "clang.exe", f"--target={TRIPLE}", "-O0", "-fPIC", "-Wno-override-module",
            "-mllvm", "-global-isel=0", "-c", rewritten, "-o", obj)
        reader = append_reader(obj, target)
    report = {**proof, "division_calls": len(calls), "qualified_frame_sha256": BASE_FRAME,
              "baseline_ir_sha256": BASE_IR, "candidate_ir_sha256": ir_digest, **reader}
    with (directory / "build.json").open("x", encoding="utf-8") as stream:
        json.dump(report, stream, indent=2)
        stream.write("\n")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, default=ROOT / "out/race-fault-candidate", nargs="?")
    print(json.dumps(build(parser.parse_args().output), indent=2))
