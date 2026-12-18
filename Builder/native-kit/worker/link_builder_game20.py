"""Link the frozen Android runtime from regenerated AOT units and original host sources."""
import argparse
import json
import os
from pathlib import Path
import subprocess

from audit_fuse_imports import load_parser
from builder_support20 import sha256


def write_runtime_headers(profile, guest, generated, headers):
    symbols = {address: value[1].name for address, value in guest.indirect_bindings().items() if value[1]}
    for name, source in profile["import_sources"].items():
        path = generated / source
        imported = set(json.loads(path.read_bytes()).values())
        imported.update(address for address, symbol in symbols.items() if symbol == "___umodsi3")
        if name in {"boot", "frame"}:
            imported.update(address for address in symbols if 0x19507c <= address < 0x195988)
        content = "".join(f'case 0x{address:x}: return "{symbols[address]}";\n'
                          for address in sorted(imported & symbols.keys()))
        (headers / f"{name}_imports.inc").write_text(content, encoding="ascii")
    for name, rows in profile["runtime_cells"].items():
        if name == "launch":
            content = "".join(f"{{{address:#x},{value:#x}}},\n" for address, value in rows)
        else:
            content = "".join(f"{{{address:#x}, {value:#x}}},\n" for address, value in rows)
        (headers / f"{name}_cells.inc").write_text(content, encoding="ascii")
    for name, expected in profile["header_sha256"].items():
        if sha256(headers / name) != expected:
            raise ValueError(f"Runtime header differs: {name}")


def link(profile, project, generated, upstream, ndk, work, *, execute, replacements=None, expected_library=None):
    work.mkdir(parents=True, exist_ok=False)
    parser = upstream / "static-recomp/macho_imports.py"
    exe = generated / "cold/input.macho"
    if sha256(exe) != profile["image_sha256"]:
        raise ValueError("Wrong generated input image")
    guest = load_parser(parser, profile["parser_sha256"])(exe.read_bytes())
    write_runtime_headers(profile, guest, generated, work)
    heap = (upstream / "host/runtime/ifuse_heap.h").read_text(encoding="ascii")
    default = "GUEST_HEAP_ALLOCATION_SLOTS = 4096"
    if heap.count(default) != 1:
        raise ValueError("Wrong runtime heap template")
    (work / "ifuse_heap.h").write_text(
        heap.replace(default, "GUEST_HEAP_ALLOCATION_SLOTS = 32768"), encoding="ascii")
    for path, expected in profile["object_sha256"].items():
        if sha256(generated / path) != expected:
            raise ValueError(f"Unexpected regenerated input: {path}")

    locations = {"project": project, "generated": generated, "upstream": upstream, "ndk": ndk, "work": work}

    def resolve(value):
        if not value.startswith("@"):
            return value
        key, _, path = value[1:].partition("/")
        root = locations[key]
        candidate = (root / path).resolve()
        if not candidate.is_relative_to(root):
            raise ValueError(f"Invalid release link path: {key}")
        return candidate

    for command in profile["commands"]:
        arguments = [replacements.get(value[len('@generated/'):], resolve(value))
                     if replacements and value.startswith('@generated/') else resolve(value)
                     for value in command]
        if any(isinstance(arg, Path) and arg.name == "PVRTDecompress.cpp" for arg in arguments):
            arguments.insert(1, f"-fmacro-prefix-map={project}={profile['assertion_source_root']}")
        execute(*arguments)

    library = work / "libnk2manager_jni.so"
    digest = sha256(library)
    (work / "library-sha256.txt").write_text(f"{digest}  {library.name}\n", encoding="ascii")
    if digest != (expected_library or profile["native_library_sha256"]):
        raise ValueError(f"Linked Android library differs from the frozen one: {digest}")
    print(f"Byte-identical ARM64 library {digest}", flush=True)
    return library


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("profile", "project", "generated", "upstream", "ndk", "work"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    for name, value in vars(args).items():
        setattr(args, name, value.resolve())
    profile = json.loads(args.profile.read_bytes())

    def execute(*argv):
        command = [str(arg) for arg in argv]
        with (args.work / "commands.jsonl").open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(command) + "\n")
        env = {**os.environ, "TEMP": str(args.work), "TMP": str(args.work)}
        subprocess.run(command, cwd=args.work, env=env, check=True)

    link(profile, args.project, args.generated, args.upstream, args.ndk, args.work, execute=execute)


if __name__ == "__main__":
    main()

