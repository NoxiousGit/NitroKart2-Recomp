"""Lower the original display, Objective-C view and FBO methods for the mapped startup path."""
import json

from build_application_aot import BASE, SIZE
from builder_support20 import TRIPLE, run, sha256
from build_manager_aot import EVIDENCE, NDK, checked_code, historical_lower, image

DISPLAY = EVIDENCE / "display"
RANGES = {"get3d": (0x12d5a8, 0x12d5b4), "get_display": (0x12d53c, 0x12d5a8),
          "display_ctor": (0x12d500, 0x12d52c), "display_init": (0x131a04, 0x131afc),
          "view_init": (0x13128c, 0x131528), "framebuffer": (0x13178c, 0x131938)}
APP_RANGES = {"app-init/new_object": (0x130180, 0x130190), "app-init/alloc": (0x12ffa0, 0x12ffbc)}
PREVIOUS = {"vfs-index/app_display": (0x4494, 0x44bc)}


def display_ranges():
    ranges = {"display/" + name: span for name, span in RANGES.items()}
    ranges["display-tail/view_return"] = (0x131528, 0x13152c)
    return {**ranges, **APP_RANGES, **PREVIOUS}


def compile_display(guest, lower, output, exports, ndk, *, execute=run):
    ranges = display_ranges()
    for name in PREVIOUS:
        del ranges[name]
    code, _ = checked_code(lower, guest, ranges, exports)
    prev, _ = checked_code(lower, guest, PREVIOUS, exports)
    code[0x44b8] = prev[0x44b8]
    stubs = guest.indirect_bindings()
    calls, services = {}, {}
    for pc, insn in code.items():
        for op, _, args, _ in insn.ops:
            if op != "CALL" or args[0].address not in stubs:
                continue
            stub = args[0].address
            calls[pc] = stub
            services[stub] = stubs[stub][1].name
    literal_ranges = ((0x12d52c, 4), (0x131afc, 44), (0x13152c, 0x1315c8-0x13152c),
                      (0x131938, 0x131978-0x131938))
    rom = [(pc, guest.read_guest(pc, length)) for pc, length in literal_ranges]
    resume = sorted({pc + 4 for pc in calls} | {0x13128c, 0x13178c})
    module = lower.Lower((0x44b8, 0, 0, 0x1a1), code, memory_base=BASE, memory_size=SIZE,
                         memory_aliases=[(0xfffff000, 0x2000, 0x1000), (0x1c7000, 0x5000, 0x10000)],
                         readonly=rom, save_vfp=True, compact_rom=True, indexed_rom=True,
                         indexed_dispatch=True, local_ssa=True, shared_returns=True,
                         computed_calls=[0x12d598], computed_branches={0x12d598: []}, indirect_entries=[],
                         stop_calls=calls, resume_entries=resume, stop_addresses={0x44bc: 0})
    ir = output / "display.ll"
    ir.write_text(module.render().replace("@translated", "@nk2_display_aot"), encoding="ascii")
    obj = output / "display.o"
    execute(ndk / "clang.exe", f"--target={TRIPLE}", "-O2", "-fPIC", "-Wno-override-module", "-c", ir, "-o", obj)
    table = "\n".join(f'case 0x{stub:x}: return "{name}";' for stub, name in sorted(services.items()))
    (output / "display_imports.inc").write_text(table + "\n", encoding="ascii")
    print(f"{len(code)} instructions, {len(calls)} import sites, {sha256(obj)}")


def build():
    compile_display(image(), historical_lower(), DISPLAY, EVIDENCE, NDK)
    # Only the observed dyld binding/initialization words travel with this replay.
    # Sparse records are applied to the owned guest arena before the first display call.
    import struct
    records = bytearray()
    for address, value in json.loads((DISPLAY / "binding-cells.json").read_bytes()).items():
        addr, data = int(address, 16), bytes.fromhex(value)
        if 0x1c7000 <= addr < 0x1d7000:
            offset = 0x5000 + addr - 0x1c7000
        elif BASE <= addr < BASE + SIZE:
            offset = addr - BASE
        else:
            raise ValueError(f"Unmapped graphics binding at {address}")
        records.extend(struct.pack("<III", offset, len(data), int.from_bytes(data, "little")))
    (DISPLAY / "cells.bin").write_bytes(records)


if __name__ == "__main__":
    build()
