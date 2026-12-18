"""Link the normal application construction path to the existing guest heap and SjLj services."""
import json
import struct

from builder_support20 import TRIPLE, run, sha256
from build_manager_aot import EVIDENCE, NDK, REGISTER_CALL, checked_code, historical_lower, image

APP = EVIDENCE / "app-init"
PVFS_ENTRY, FINAL = 0x121e80, 0x44b8
BASE, SIZE = 0x2fff0000, 0x28000
RANGES = {
    "create_body": (0x4a34, 0x4a58), "create_done": (0x4a78, 0x4a98),
    "new_object": (0x130180, 0x130190), "alloc": (0x12ffa0, 0x12ffbc),
    "app_ctor": (0x43d0, 0x441c), "dispatch_ctor": (0x11e170, 0x11e190),
    "base_virtual": (0x11e3c4, 0x11e3e4), "app_init": (0x4420, 0x4488),
    "pvfs_ctor": (0x121f28, 0x121f3c), "pvfs_open": (0x121e34, PVFS_ENTRY + 4)}
FILE_RANGES = {
    "pvfs_open_body": (0x121e84, 0x121eb0), "pvfs_close": (0x121b74, 0x121bc8),
    "pfile_ctor1": (0x12de38, 0x12de3c), "pfile_ctor2": (0x12dd38, 0x12ddc8),
    "pfile_open_a": (0x12daa4, 0x12db24), "pfile_open_b": (0x12db40, 0x12db78),
    "pfile_path": (0x12db98, 0x12dbd4), "pfile_readonly": (0x12dbe8, 0x12dbf8),
    "strchr": (0x11fe0c, 0x11fe3c)}
INDEX_RANGES = {
    "file_open_ok": (0x12dbf8, 0x12dc00), "file_open_return": (0x12dcc0, 0x12dcd8),
    "file_construct_ok": (0x12ddc8, 0x12ddcc), "file_construct_exit": (0x12de08, 0x12de24),
    "vfs_construct_ok": (0x121eb0, 0x121eb4), "vfs_exit": (0x121edc, 0x121f1c),
    "vfs_stream": (0x121cfc, 0x121d48), "vfs_init": (0x121bc8, 0x121cfc),
    "pstream_get32": (0x1200dc, 0x120108), "pfile_isopen": (0x12d850, 0x12d880),
    "pfile_read": (0x12da70, 0x12daa4), "array_new": (0x130170, 0x130180),
    "app_vfs": (0x4488, 0x448c), "app_display": (0x4494, FINAL + 4)}


def build():
    lower, guest = historical_lower(), image()
    ranges = {"app-init/" + name: span for name, span in RANGES.items()}
    ranges.update({"vfs/" + name: span for name, span in FILE_RANGES.items()})
    ranges.update({"vfs-index/" + name: span for name, span in INDEX_RANGES.items()})
    code, paths = checked_code(lower, guest, ranges)
    del code[0x12d87c]  # First instruction of the adjacent method.
    prefix, _ = checked_code(lower, guest, {"base/app_slot_and_register": (0x4a1c, REGISTER_CALL + 4)})
    code[REGISTER_CALL] = prefix[REGISTER_CALL]
    calls = {REGISTER_CALL: 0x19513c, 0x4a7c: 0x195154, 0x12ffb4: 0x1956f4, 0x4460: 0x19513c,
             PVFS_ENTRY: 0x19513c, 0x12dd88: 0x19513c, 0x12de0c: 0x195154, 0x121f00: 0x195154,
             0x12db48: 0x19534c, 0x12db6c: 0x1958a4, 0x12dbf0: 0x195784, 0x12da9c: 0x195808}
    symbols = guest.indirect_bindings()
    imports = {0x19513c: ("/usr/lib/libgcc_s.1.dylib", "__Unwind_SjLj_Register"),
               0x195154: ("/usr/lib/libgcc_s.1.dylib", "__Unwind_SjLj_Unregister"),
               0x1956f4: ("/usr/lib/libSystem.B.dylib", "_malloc")}
    for stub, name in ((0x19534c, "_getenv"), (0x1958a4, "_sprintf"), (0x195784, "_open"), (0x195808, "_read")):
        imports[stub] = ("/usr/lib/libSystem.B.dylib", name)
    for stub, identity in imports.items():
        symbol = symbols[stub][1]
        if (symbol.library, symbol.name) != identity:
            raise ValueError(f"Unexpected import at {stub:#x}")
    literals = ((0x441c, 4), (0x11e190, 4), (0x1c7b48, 4), (0x49b8, 20), (0x121f1c, 12),
                (0x12de24, 16), (0x12dce0, 8), (0x1d17cc, 32), (0x195a20, 9))
    rom = [(p, guest.read_guest(p, n)) for p, n in literals]
    live = json.loads((EVIDENCE / "live-manager.json").read_bytes())
    rom.append((0x1c7038, bytes.fromhex(live[hex(REGISTER_CALL)]["slot"])))
    virtual = {0x11e3e0: [0x4420], 0x121b9c: [], 0x121bec: [0x12d850],
               0x121c74: [0x12da70], 0x121ce4: [0x12da70], 0x1200f8: [0x12da70]}
    for address, expected in ((0x19c8a0, b"FUSEAPPPATH\0"), (0x1967e8, b"%s%s\0"), (0x195a20, b"data.vfs\0")):
        if guest.read_guest(address, len(expected)) != expected:
            raise ValueError(f"Unexpected mounted file ABI at {address:#x}")
    # Exceptional/error routes outside the mounted, read-only bundle stop at their guest PC.
    stops = {pc: 0 for pc in (FINAL, 0x12db24, 0x12db78, 0x12db88, 0x12dbd4, 0x12dc00)}
    module = lower.Lower((REGISTER_CALL, 0, 0, 0x1a1), code, memory_base=BASE, memory_size=SIZE,
                         memory_aliases=[(0xfffff000, 0x2000, 0x1000), (0x1d5000, 0x4000, 0x1000)],
                         save_vfp=True, readonly=rom,
                         indexed_dispatch=True, compact_rom=True, indexed_rom=True, local_ssa=True,
                         computed_calls=virtual.keys(), computed_branches=virtual,
                         shared_returns=True, indirect_entries=[], stop_calls=calls,
                         unavailable_calls=[0x130150], resume_entries=[pc+4 for pc in calls], stop_addresses=stops)
    # This caller lives in the preceding manager AOT module. The captured LR
    # enters the base initializer again after PGameApp::Create completes.
    module.return_targets = sorted(set(module.return_targets) | {0x11e3c4})
    ir = APP / "application.ll"
    ir.write_text(module.render().replace("@translated", "@nk2_application_aot"), encoding="ascii")
    obj = APP / "application.o"
    run(NDK / "clang.exe", f"--target={TRIPLE}", "-fPIC", "-Wno-override-module", "-O2", "-c", ir, "-o", obj)
    # Each invocation enters with the application's genuine manager object already alive.
    ref = json.loads((APP / "reference.json").read_bytes())
    start = ref[hex(REGISTER_CALL)]
    arena = bytearray(SIZE)
    manager = 0x30011bc0 - BASE
    arena[manager:manager+544] = bytes.fromhex(start["manager"])
    arena[manager+544:manager+672] = bytes.fromhex(start["new_objects"])
    arena[0x2000:0x2d00] = bytes.fromhex(start["stack"])
    (APP / "arena.bin").write_bytes(arena)
    end = json.loads((EVIDENCE / "vfs-index/reference.json").read_bytes())[hex(FINAL)]
    observed = (struct.pack("<6I", FINAL, end["vfs"], end["flags"], end["count"], end["table"], end["stream"])
                + bytes.fromhex(end["application"]) + bytes.fromhex(end["index_sha256"]))
    (APP / "expected.bin").write_bytes(observed)
    print(f"{len(code)} ARM instructions, SHA-256 {sha256(obj)}")


if __name__ == "__main__":
    build()
