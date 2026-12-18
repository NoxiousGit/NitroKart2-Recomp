"""Build the ARM64 entry-to-first-display module witnessed by the cold ARM1176 run."""
from collections import Counter
import json
import re
import struct

from build_application_aot import BASE, FINAL, SIZE
from builder_support20 import run, sha256
from build_manager_aot import EVIDENCE, IMAGE, NDK, ROOT, TRIPLE, historical_lower, image
from export_fuse_ranges import export_tables

OUT = EVIDENCE / "cold-start"
SENTINEL = 0x3000a000


def require(condition, message):
    if not condition:
        raise ValueError(message)


def write_binding_header(guest, output=OUT):
    """Produce local relocations and supported host symbol slots from the Mach-O."""
    definitions = {}
    for off, kind, sec, desc, value in struct.iter_unpack("<IBBHI", guest.symbols):
        if off and not kind & 0xe0 and kind & 14 == 14:
            name = guest.cstring(guest.strings, off)
            definitions.setdefault(name, set()).add(value | int(sec == 1 and bool(desc & 8)))
    bindings = guest.external_bindings()
    for slot, (section, symbol, _) in guest.indirect_bindings().items():
        if section.kind == 6 and symbol:
            bindings.setdefault(slot, (symbol, 0))
    classes = {"NSAutoreleasePool", "UIWindow", "NSBundle", "UIScreen", "UIAccelerometer",
               "EAGLContext", "NSThread", "NSTimer", "NSDictionary", "NSNumber"}
    constants = {"_kCFRunLoopCommonModes", "_kEAGLColorFormatRGBA8",
                 "_kEAGLDrawablePropertyRetainedBacking", "_kEAGLDrawablePropertyColorFormat"}
    local, host = [], []
    for slot, (symbol, addend) in sorted(bindings.items()):
        name = symbol.name
        if symbol.library == "self":
            targets = definitions[name]
            require(len(targets) == 1, f"ambiguous {name}")
            local.append((slot, (next(iter(targets)) + addend) & 0xffffffff))
        elif name.startswith("_OBJC_CLASS_$_") and name[14:] in classes:
            require(addend == 0, name)
            host.append((slot, name[14:]))
        elif name in constants or name == "___gxx_personality_sj0":
            require(addend == 0, name)
            host.append((slot, name.strip("_")))
    names = sorted(set(name for _, name in host))
    require(classes.issubset(names), "missing startup class binding")
    lines = ["enum ColdSymbol { " + ", ".join("symbol_" + name for name in names) + ", symbol_count };",
             "static const uint32_t local_bindings[][2] = {"]
    lines.extend(f"    {{{slot:#x}, {value:#x}}}," for slot, value in local)
    lines.extend(["};", "static const uint32_t host_slots[][2] = {"])
    lines.extend(f"    {{{slot:#x}, symbol_{name}}}," for slot, name in host)
    lines.append("};")
    (output / "cold_links.inc").write_text("\n".join(lines) + "\n", encoding="ascii")


def collect():
    from check_cold_start import ColdBoot, arm, unicorn

    class Coverage(ColdBoot):
        def __init__(self, *args):
            self.instructions = {}
            self.rom_reads = set()
            super().__init__(*args)
            self.cpu.hook_add(unicorn.UC_HOOK_MEM_READ, self.read_rom, begin=0x1000, end=0x1c6fff)

        def observe(self, cpu, pc, size, user):
            if pc not in self.imports:
                self.instructions[pc] = (size, self.cpu.reg_read(arm.UC_ARM_REG_CPSR) >> 5 & 1)
            super().observe(cpu, pc, size, user)

        def read_rom(self, cpu, access, address, size, value, user):
            self.rom_reads.update(range(address, address + size))

    with (ROOT / "out/fuse-private-bundle/data.vfs").open("rb") as stream:
        witness = Coverage(0x30010000, 0xffff0000, stream)
        witness.run()
    tables, thumb_names = {}, set()
    end = previous_mode = None
    for pc, (size, mode) in sorted(witness.instructions.items()):
        if pc != end or mode != previous_mode:
            start, name = pc, f"cold_{pc:x}"
            if mode:
                thumb_names.add(name)
        end, previous_mode = pc + size, mode
        tables[name] = (start, end)
    return witness, tables, thumb_names


def build():
    witness, tables, thumbs = collect()
    export = OUT / "pcode"
    if not (export / "complete").exists():
        export_tables(export, tables, thumb_ranges=thumbs)
    rom_ranges = []
    for page in sorted({address & ~4095 for address in witness.rom_reads}):
        if rom_ranges and rom_ranges[-1][1] == page:
            rom_ranges[-1][1] += 4096
        else:
            rom_ranges.append([page, page + 4096])
    compile_startup(image(), historical_lower(), tables, thumbs, rom_ranges,
                    OUT, NDK, sha256(IMAGE), instructions=witness.instructions)


def compile_startup(guest, lower, tables, thumbs, rom_ranges, output, ndk,
                    image_sha256, instructions=None, *, execute=run):
    export = output / "pcode"
    write_binding_header(guest, output)
    code = {}
    for name, (start, end) in tables.items():
        meta, insns = lower.parse(export / (name + ".pcode.tsv"))
        mode = int(name in thumbs)
        require(meta == (start, start if mode else end, end, 0x1a1), name)
        cursor = start
        for pc, insn in insns.items():
            size = insn.next - pc
            require(pc == cursor and pc not in code and insn.mode == mode and
                    insn.code == guest.read_guest(pc, size), f"instruction {pc:#x}")
            if instructions is not None:
                require((size, mode) == instructions[pc], f"witnessed instruction {pc:#x}")
            code[pc] = insn
            cursor = insn.next
        require(cursor == end, f"incomplete SLEIGH extent: {name}")
    if instructions is not None:
        require(code.keys() == instructions.keys(), "incomplete SLEIGH export")
    calls, exits, computed = {}, {}, set()
    for pc, insn in code.items():
        if insn.next not in code:
            exits[insn.next] = insn.mode
        for op, dest, args, user in insn.ops:
            if op in ("CALL", "BRANCH", "CBRANCH") and args[0].space == "ram":
                target = args[0].address
                if target not in code:
                    if op == "CALL":
                        calls[pc] = target
                    else:
                        exits[target] = insn.mode
        if len(insn.ops) >= 3 and insn.ops[-3][0] == "CALLIND":
            computed.add(pc)

    class ColdLower(lower.Lower):
        def indirect(self, op, target):
            # An indirect transfer is resumed through the verified guest PC and mode.
            self.emit("br label %done")

    # The module reads the same supplied executable as the later Android modules.
    # Restrict ROM to observed source pages; pointer reads inside those pages retain
    # their original guest addresses. Unmapped ROM accesses fail in the lowerer.
    rom = [(start, guest.read_guest(start, end - start)) for start, end in rom_ranges]
    module = ColdLower((guest.entry, 0, 0, 0x1a1), code, memory_base=BASE, memory_size=SIZE,
        memory_aliases=[(0xfffff000, 0x2000, 4096), (0x1c7000, 0x5000, 65536)], readonly=rom,
        indexed_ranges=True, indexed_rom=True, compact_rom=True, indexed_dispatch=True, local_ssa=True,
        indirect_entries=[], save_vfp=True, stop_calls=calls, stop_addresses=exits,
        computed_calls=computed, resume_entries=sorted(code.keys() - {guest.entry}))
    lines = module.render().splitlines()
    require(all(lines[i].startswith(f"@guest_ro{i} = private constant [") for i in range(len(rom))),
            "unexpected immutable section declarations")
    ir = "\n".join(lines[len(rom):]).replace("@translated", "@nk2_cold_aot")
    for i, (start, _) in enumerate(rom):
        value = f"ptr getelementptr (i8, ptr @nk2_context_text, i32 {start - 0x1000})"
        ir = re.sub(rf"ptr @guest_ro{i}\b", value, ir)
    require(re.search(r"@guest_ro\d+\b", ir) is None, "unbound immutable range")
    ir = "@nk2_context_text = external hidden global [1859584 x i8]\n" + ir + "\n"
    path, obj = output / "cold.ll", output / "cold-android.o"
    path.write_text(ir, encoding="ascii")
    execute(ndk / "clang.exe", f"--target={TRIPLE}", "-O1", "-fPIC", "-Wno-override-module",
        "-c", path, "-o", obj)
    # The scratch ELF links TEXT at a known address for the standalone ARM64 runner.
    elf = output / "cold.elf"
    execute(ndk / "ld.lld.exe", "-static", "-e", "nk2_cold_aot", "--image-base=0x400000",
        "--defsym=nk2_context_text=0x10000000", obj, "-o", elf)
    counts = Counter(insn.mode for insn in code.values())
    report = {"image_sha256": image_sha256, "target": TRIPLE, "arm_instructions": counts[0],
              "thumb_instructions": counts[1], "ranges": len(tables), "rom_ranges": rom_ranges,
              "final_pc": hex(FINAL), "ir_sha256": sha256(path), "object_sha256": sha256(obj),
              "elf_sha256": sha256(elf)}
    (output / "aot-build.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, indent=2))
    return report


if __name__ == "__main__":
    build()
