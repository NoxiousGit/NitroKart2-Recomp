"""Compile the original WaveOut callbacks and audio implementations missing from the play module."""
import argparse
import json
import re
import struct
from pathlib import Path

from build_context_aot import BASE, PLAY_SIZE, android_text_object, reach
from builder_support20 import run, sha256
from build_manager_aot import EVIDENCE, NDK, checked_code, historical_lower, image
from export_fuse_ranges import export_tables
from fuse_vfp import FuseVfp, map_aliases


OUTPUT = EVIDENCE / "play/audio"
TIMER = 0x12d418


def frame_entries():
    with (EVIDENCE / "play/batch/android.ll").open("rb") as stream:
        for line in stream:
            if line.startswith(b"  indirectbr "):
                return {int(pc, 16) for pc in re.findall(rb"label %pc([0-9a-f]+)", line)}
    raise ValueError("Missing play resume dispatch")


def image_symbols(guest):
    functions = {}
    data_symbols = {}
    for offset, kind, section, desc, pc in struct.iter_unpack("<IBBHI", guest.symbols):
        if kind & 0xe0 or kind & 14 != 14 or not offset:
            continue
        name = guest.strings[offset:guest.strings.index(b"\0", offset)].decode(errors="replace")
        if section == 1 and not desc & 8 and not pc & 3:
            functions[pc] = name
        elif 0x1c7000 <= pc < 0x1d5780:
            data_symbols.setdefault(pc, set()).add(name)
    return functions, data_symbols


def audio_roots(guest):
    functions, data_symbols = image_symbols(guest)
    roots = {pc for pc, name in functions.items()
             if name.startswith(("_PMix", "__Z16AQBufferCallback", "__Z15ASStateCallback", "__Z12AudioRestart"))}
    classes = {"PAudioDeviceWaveOut", "PAudioPlayerWaveOut", "PAudioChannel", "PAudioSound", "PMusicModulePlayer",
               "GameAudio", "MenuAudio", "GameAudioModule", "CBNK3D2GameAudio", "CBNK3D2MenuAudio", "AudioManager"}
    tables = {f"__ZTV{len(name)}{name}" for name in classes}
    loaded = (EVIDENCE / "boot/data.bin").read_bytes()
    data_addresses = sorted(data_symbols)
    for start, end in zip(data_addresses, data_addresses[1:]):
        if tables & data_symbols[start]:
            raw = loaded[start+8-0x1c7000:end-0x1c7000]
            roots.update(value for value, in struct.iter_unpack("<I", raw) if value in functions)
    if not {TIMER, 0x12cb2c, 0x12d30c, 0x1191e4} <= roots:
        raise ValueError("Unrecognized audio entry symbols")
    return functions, roots


def build(objdump, plan_only, export_only=False):
    guest = image()
    frame = frame_entries()
    functions, roots = audio_roots(guest)
    # Stop only at named functions which the existing object can actually enter.
    external = frame & functions.keys()
    targets = roots - external
    return build_companion(guest, objdump, OUTPUT, "audio", TIMER, targets, external, plan_only, export_only)


def build_companion(guest, objdump, output, module_name, entry, targets, external, plan_only=False, export_only=False):
    switches = set()
    ranges = reach(objdump, targets, entry, 0x3000a000, switches, True, external)
    print(f"{len(targets)} {module_name} roots, {len(ranges)} extents, "
          f"{sum(b-a for a,b in ranges.values())//4} instructions", flush=True)
    if plan_only:
        return
    output.mkdir(parents=True, exist_ok=True)
    export = output / "pcode"
    if not (export / "complete").is_file():
        export_tables(export, ranges)
    if export_only:
        return
    lower = historical_lower()
    result = compile_companion(guest, lower, export, output, module_name, entry,
                               ranges, targets, switches, external)
    result["frame_abi"] = sha256(EVIDENCE / "play/batch/frame-android.o")
    (output / "build.json").write_text(json.dumps(result, indent=2))
    print(result["object"], output / f"{module_name}-android.o", flush=True)


def compile_companion(guest, lower, export, output, module_name, entry, ranges, targets,
                      switches, external, *, ndk=NDK, execute=run):
    code, _ = checked_code(lower, guest, ranges, export)
    code = map_aliases(code, lower)
    calls, exits, entries, indirect = {}, {}, targets | switches, {}
    for pc, insn in code.items():
        for op, _, args, _ in insn.ops:
            if op in ("CALL", "BRANCH", "CBRANCH") and args[0].space == "ram":
                dest = args[0].address
                if dest not in code:
                    if op == "CALL":
                        calls[pc] = dest
                    else:
                        exits[dest] = 0
            if op in ("CALL", "CALLIND", "BRANCHIND") and pc + 4 in code:
                entries.add(pc + 4)
            if op in ("CALLIND", "BRANCHIND"):
                indirect[pc] = []
        if pc + 4 in external and pc + 4 not in code:
            exits[pc + 4] = 0

    class CompanionLower(FuseVfp, lower.Lower):
        def indirect(self, op, target):
            self.emit("br label %done")

        def operation(self, op, dst, args, user, index, next_label):
            # WaveOut::Start adds 0.3 seconds to the Core Foundation wall clock.
            if op == "FLOAT_ADD" and dst.size == 8 and all(n.size == 8 for n in args):
                left, right = [self.value(f"bitcast i64 {self.read(n)} to double") for n in args]
                result = self.value(f"fadd double {left}, {right}")
                self.write(dst, self.value(f"bitcast double {result} to i64"))
                return False
            return super().operation(op, dst, args, user, index, next_label)

    rom = [(s.address, guest.read_guest(s.address, s.size)) for s in guest.sections
           if s.name.startswith("__TEXT,") and s.size]
    lowerer = CompanionLower((entry, 0, 0, 0x1a1), code, memory_base=BASE, memory_size=PLAY_SIZE,
                         memory_aliases=[(0xffff0000, PLAY_SIZE-65536, 65536), (0x1c7000, 0x5000, 65536)],
                         readonly=rom, save_vfp=True, indexed_ranges=True, compact_rom=True, indexed_rom=True,
                         indexed_dispatch=True, local_ssa=True, indirect_entries=[],
                         computed_branches=indirect, computed_calls=[pc for pc in indirect
                             if len(code[pc].ops) >= 3 and code[pc].ops[-3][0] == "CALLIND"],
                         stop_calls=calls, resume_entries=sorted(entries - {entry}), stop_addresses=exits)
    entries.update(lowerer.return_targets)
    entries.intersection_update(code)
    lowerer.resume_entries = tuple(sorted(entries - {entry}))
    # The generated switch also routes continuations of calls into the frame object back here.
    (output/f"{module_name}_entries.inc").write_text("".join(f"case {pc:#x}:\n" for pc in sorted(entries | {entry})))
    ir = lowerer.render().replace("@translated", f"@nk2_{module_name}_aot")
    (output/f"{module_name}.ll").write_text(ir, encoding="ascii")
    obj = android_text_object(output, module_name, guest, ndk=ndk, execute=execute)
    return {
        "source_ranges": len(ranges), "instructions": len(code), "resume_entries": len(entries | {entry}),
        "object": sha256(obj),
        "direct_host_or_frame_targets": sorted(set(calls.values()) | exits.keys()),
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--objdump", required=True, type=Path)
    parser.add_argument("--plan", action="store_true")
    parser.add_argument("--export", action="store_true")
    args = parser.parse_args()
    build(args.objdump, args.plan, args.export)
