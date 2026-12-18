"""Lower the private ARMv6 manager exports to a bounded Android AArch64 entry."""
from collections import defaultdict
from hashlib import sha256 as digest
import importlib.util
import json
from pathlib import Path
import re
import struct
import sys

from audit_fuse_imports import PARSER, PROFILE, load_parser
from builder_support20 import ROOT, TRIPLE, run, sha256

EVIDENCE = ROOT / "evidence/fuse-manager-aot"
IMAGE = ROOT / "analyses/ios-analysis/CBNK2/CBNK2"
TOOLS = ROOT.parent / "Shared/builder-cache/tools"
NDK = TOOLS / "ndk-r29-arm64/toolchains/llvm/prebuilt/windows-x86_64/bin"
LOWER = ROOT.parent / "NitroKart3D/Builder/sources/native/historical-lower.py"
ENTRY, AFTER_MEMSET, BASE_CALL, APP_SLOT = 0x12f720, 0x12f748, 0x12f808, 0x4a18
REGISTER_CALL = 0x4a30
RAM_BASE, RAM_SIZE = 0x1d6000, 0x4000
RANGES = {"manager": (ENTRY, BASE_CALL + 4), "pmemset": (0x11e5dc, 0x11e688),
          "base/base_init": (0x11e3b4, 0x11e3c4), "base/app_create": (0x49f4, APP_SLOT + 4),
          "base/app_slot_and_register": (APP_SLOT + 4, REGISTER_CALL + 4)}


def image():
    profile = json.loads(PROFILE.read_bytes())
    raw = IMAGE.read_bytes()
    if digest(raw).hexdigest() != profile["samples"]["2"]["sha256"]:
        raise ValueError("ARMv6 image differs from the selected version")
    return load_parser(PARSER, profile["parser_sha256"])(raw)


def historical_lower():
    if sha256(LOWER) != "742f698fdde2df9629a5827f8e9e6c86ff5b13683848aaf02e1152ac778416cb":
        raise ValueError("Unexpected Nitro Kart 3D lowerer")
    spec = importlib.util.spec_from_file_location("nk2_lower", LOWER)
    lower = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = lower
    spec.loader.exec_module(lower)
    return lower


def guest_symbols(guest):
    text = next(section for section in guest.sections if section.name == "__TEXT,__text")
    names = defaultdict(list)
    for offset, kind, section, _, address in struct.iter_unpack("<IBBHI", guest.symbols):
        if kind & 0xe0 or kind & 14 != 14 or not section or not offset:
            continue
        if text.address <= address < text.address + text.size:
            name = guest.strings[offset:guest.strings.index(b"\0", offset)].decode("ascii", "replace")
            names[address & ~1].append(name)
    return sorted(names), names


def checked_code(lower, guest, ranges, exports=EVIDENCE):
    code = {}
    paths = []
    relocations = guest.external_bindings()
    for name, (start, end) in ranges.items():
        path = exports / (name + ".pcode.tsv")
        paths.append(path)
        meta, instructions = lower.parse(path)
        if (meta != (start, end, end, 0x1a1) or set(instructions) != set(range(start, end, 4))
                or code.keys() & instructions.keys() or any(start <= pc < end for pc in relocations)):
            raise ValueError(f"Unexpected extent, mode, relocation or address space: {name}")
        for pc, insn in instructions.items():
            if insn.code != guest.read_guest(pc, 4):
                raise ValueError(f"Exported instruction differs from image at {pc:#x}")
        code.update(instructions)
    return code, paths


def build():
    guest = image()
    lower = historical_lower()
    code, paths = checked_code(lower, guest, RANGES)
    live = json.loads((EVIDENCE / "live-manager.json").read_bytes())
    initial = live[hex(ENTRY)]
    stack_base = int(initial["regs"][13], 16) - len(bytes.fromhex(initial["stack"]))
    slot = 0x1c7038
    symbol = guest.indirect_bindings()[slot][1]
    if (symbol.name, symbol.library) != ("___gxx_personality_sj0", "/usr/lib/libstdc++.6.dylib"):
        raise ValueError("Unexpected SjLj personality binding")
    if guest.read_guest(slot, 4) != bytes(4) or len(bytes.fromhex(initial["slot"])) != 4:
        raise ValueError("Unexpected SjLj slot")
    literal_ranges = ((0x12f818, 12), (0x4a98, 12))
    readonly = [(pc, guest.read_guest(pc, size)) for pc, size in literal_ranges]
    readonly.append((slot, bytes.fromhex(initial["slot"])))

    class CheckpointLower(lower.Lower):
        def render_instruction(self):
            # The original body and the pre-instruction checkpoint share one entry.
            index = len(self.lines)
            super().render_instruction()
            pc = self.insn.pc
            if pc in (AFTER_MEMSET, BASE_CALL, APP_SLOT):
                self.lines[index + 1:index + 1] = [
                    f"  %at_{pc:x} = icmp eq i32 %until, {pc}",
                    f"  br i1 %at_{pc:x}, label %save_{pc:x}, label %exec_{pc:x}",
                    f"save_{pc:x}:",
                    f"  store i32 {pc}, ptr {self.slot(self.regs['pc'])}, align 1",
                    f"  store i8 0, ptr {self.slot(self.regs['TB'])}, align 1",
                    "  br label %done", f"exec_{pc:x}:"]

    module = CheckpointLower((ENTRY, 0, 0, 0x1a1), code, memory_base=RAM_BASE, memory_size=RAM_SIZE,
                             save_vfp=True, readonly=readonly, compact_rom=True, indexed_rom=True,
                             local_ssa=True, indexed_dispatch=True, shared_returns=True, indirect_entries=[],
                             memory_aliases=[(stack_base, 0x3000, 256)], stop_addresses={REGISTER_CALL: 0})
    ir = module.render().replace("define i32 @translated(ptr %state)",
                                 "define i32 @nk2_manager_aot(ptr %state, i32 %until)")
    ir_path = EVIDENCE / "manager.ll"
    ir_path.write_text(ir, encoding="ascii")
    obj, elf = EVIDENCE / "manager.o", EVIDENCE / "libnk2manager.so"
    clang = NDK / "clang.exe"
    # A freestanding ELF with no imports also runs under a bare AArch64 CPU oracle.
    run(clang, f"--target={TRIPLE}", "-O2", "-Wno-override-module", "-fPIC", "-c", ir_path, "-o", obj)
    run(clang, f"--target={TRIPLE}", "-nostdlib", "-shared", "-Wl,-z,defs,-z,max-page-size=16384",
        "-Wl,-e,nk2_manager_aot", obj, "-o", elf)
    report = run(NDK / "llvm-readelf.exe", "-h", "-r", "-l", "--dyn-syms", "--wide", elf,
                 log=EVIDENCE / "elf.txt")
    relocations = set(re.findall(r"\bR_AARCH64_\w+", report))
    if "AArch64" not in report or "nk2_manager_aot" not in report or relocations - {"R_AARCH64_RELATIVE"}:
        raise ValueError("Unexpected linked manager ELF")
    manifest = {"target": TRIPLE, "image": sha256(IMAGE), "lower": sha256(LOWER),
                "instructions": len(code), "pcode_ops": sum(len(i.ops) for i in code.values()),
                "sha256": {p.relative_to(EVIDENCE).as_posix(): sha256(p) for p in (*paths, ir_path, obj, elf)}}
    (EVIDENCE / "build.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    build()
