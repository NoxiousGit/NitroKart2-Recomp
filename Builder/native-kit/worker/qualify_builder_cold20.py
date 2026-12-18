"""Rebuild pinned Nitro Kart 2 AOT components from an IPA and tool sources."""
import argparse
from hashlib import sha256 as digest_bytes
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from zipfile import ZipFile

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parent))

from audit_fuse_imports import load_parser
from build_audio_aot import compile_companion
from build_boot_thumb import compile_thumb_ir
from build_cold_start_aot import compile_startup
from build_context_aot import android_text_object, compile_context
from builder_support20 import sha256
from build_display_aot import compile_display, display_ranges
from build_graphics_options import build as compile_graphics_options
from build_manager_aot import checked_code
from build_qualified_frame20 import rebuild as compile_frame
from inventory_ipa import inspect_macho


def check_digest(path, expected):
    if sha256(path) != expected:
        raise ValueError(f"SHA-256 mismatch: {path.name}")


def module_from_file(path):
    spec = importlib.util.spec_from_file_location("nk2_pinned_lower", path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def profile_ranges(path, image_sha, count, *, compare_outputs=False):
    first, second, *rows = path.read_text(encoding="ascii").splitlines()
    if (first, second, len(rows)) != ("nitro-ranges\t1", f"sha256\t{image_sha}", count):
        raise ValueError("Unexpected cold-start range profile")
    plan, thumbs, digests = {}, set(), {}
    for row in rows:
        name, first, transition, last, digest = row.split("\t")
        start, thumb, end = (int(value, 16) for value in (first, transition, last))
        valid_digest = re.fullmatch(r"[0-9a-f]{64}", digest) or (compare_outputs and digest == "-")
        if (not re.fullmatch(r"[A-Za-z0-9_]{1,120}", name) or name in plan or
                not 0 < end - start <= 65536 or thumb not in (start, end) or
                not valid_digest):
            raise ValueError("Invalid cold-start range")
        plan[name] = (start, end)
        digests[name] = digest
        if thumb == start:
            thumbs.add(name)
    return rows, plan, thumbs, digests


def extract_image(ipa, source, profile):
    check_digest(ipa, profile["ipa_sha256"])
    with ZipFile(ipa) as archive:
        item = archive.getinfo(profile["macho_member"])
        if item.file_size > 16 * 1024 * 1024:
            raise ValueError("Unexpected Mach-O length")
        with archive.open(item) as reader, source.open("xb") as writer:
            shutil.copyfileobj(reader, writer)
    check_digest(source, profile["image_sha256"])
    raw = source.read_bytes()
    header = inspect_macho(raw)
    if header.get("encryption_command", {}).get("cryptid") != 0:
        raise ValueError("The selected executable must be accessible and unencrypted")
    return raw


def rebuild_companions(guest, lower, plan, profile, output, exports, ndk, execute):
    for recipe in profile["components"]:
        module = recipe["module"]
        directory = recipe["directory"]
        if not re.fullmatch(r"\w+", module) or not re.fullmatch(r"[\w-]+", directory):
            raise ValueError("Invalid companion name")
        stage = output / directory
        stage.mkdir()
        ranges = {name: plan[name] for name in recipe["ranges"]}
        result = compile_companion(guest, lower, exports, stage, module, recipe["entry"],
                                   ranges, set(recipe["roots"]), set(recipe["switch_targets"]),
                                   set(recipe["external_successors"]), ndk=ndk, execute=execute)
        excluded = recipe["dispatch_excluded"]
        if excluded is not None:
            entries = (stage / f"{module}_entries.inc").read_text(encoding="ascii").splitlines()
            remaining = sorted({int(line[5:-1], 16) for line in entries} - set(excluded))
            if recipe["entry"] not in remaining:
                raise ValueError(f"Missing dispatcher entry for {module}")
            (stage / f"{module}_dispatch.inc").write_text(
                "".join(f"case {pc:#x}:\n" for pc in remaining), encoding="ascii")
        for name, expected in recipe["outputs"].items():
            if Path(name).name != name:
                raise ValueError("Invalid companion output name")
            check_digest(stage / name, expected)
        (stage / "build.json").write_text(json.dumps(result, indent=2) + "\n", encoding="ascii")
    options = compile_graphics_options(output / "touch-wheel", output, ndk=ndk, execute=execute)
    check_digest(options, profile["graphics_options_object_sha256"])
    print(f"Verified {len(profile['components'])} companion units and the graphics options object.")


def rebuild_core(guest, lower, plan, profile, output, exports, ndk, execute):
    for recipe in profile["components"]:
        module = recipe["module"]
        if module not in {"context", "engine", "config", "frontend", "boot", "finish"}:
            raise ValueError("Invalid core module name")
        stage = output / module
        stage.mkdir()
        ranges = {name: plan[name] for name in recipe["ranges"]}
        code, _ = checked_code(lower, guest, ranges, exports)
        ir = compile_context(guest, lower, code, recipe["entry"], recipe["stop"],
                             recipe["resume_entries"], stage, module, False)
        check_digest(ir, recipe["outputs"][ir.name])
        binary = android_text_object(stage, module, guest, ndk=ndk, execute=execute)
        for name in ("android.ll", "imports.json", binary.name):
            check_digest(stage / name, recipe["outputs"][name])
        print(module, len(code), recipe["outputs"][binary.name], flush=True)


def rebuild_thumb(guest, lower, plan, thumbs, profile, output, exports, ndk, execute):
    for recipe in profile["components"]:
        directory = recipe["directory"]
        if directory not in {"boot", "play"}:
            raise ValueError("Invalid Thumb module")
        stage = output / directory
        stage.mkdir()
        code = {}
        for name in recipe["ranges"]:
            start, end = plan[name]
            mode = int(name in thumbs)
            meta, part = lower.parse(exports / (name + ".pcode.tsv"))
            if meta != (start, start if mode else end, end, 0x1a1):
                raise ValueError("Unexpected Thumb range metadata")
            cursor = start
            for pc, insn in part.items():
                if (pc != cursor or pc in code or insn.mode != mode or
                        guest.read_guest(pc, insn.next - pc) != insn.code):
                    raise ValueError(f"Invalid mixed-mode instruction at {pc:#x}")
                code[pc] = insn
                cursor = insn.next
            if cursor != end:
                raise ValueError("Incomplete Thumb coverage")
        ir = compile_thumb_ir(guest, lower, code, recipe["entry"], recipe["resume_entries"],
                              recipe["capacity"], stage, recipe["export_name"])
        check_digest(ir, recipe["outputs"][ir.name])
        binary = android_text_object(stage, "thumb", guest, ndk=ndk, execute=execute)
        for name in ("android.ll", binary.name):
            check_digest(stage / name, recipe["outputs"][name])
        print(directory, len(code), recipe["outputs"][binary.name], flush=True)


def rebuild(args, *, java=None, ghidra=None, ndk=None):
    profile = json.loads(args.profile.read_bytes())
    component = profile.get("component", "cold")
    rows, plan, thumbs, digests = profile_ranges(args.profile.with_name(profile["ranges_profile"]),
                                                 profile["image_sha256"], profile["ranges"],
                                                 compare_outputs=component in {"core", "frame", "thumb"})
    output = args.output
    output.mkdir(parents=True, exist_ok=False)
    temp = output / "tmp"
    temp.mkdir()
    exports = output / "pcode"
    exports.mkdir()
    source = output / "input.macho"
    raw = extract_image(args.ipa, source, profile)
    java = java or args.tools / "jdk25/bin/java.exe"
    ghidra = ghidra or args.tools / "ghidra-12.2"
    jar = ghidra / "Ghidra/Framework/Utility/lib/Utility.jar"
    ndk = ndk or args.tools / "ndk-r29-arm64/toolchains/llvm/prebuilt/windows-x86_64/bin"
    exporter = args.builder_sources / "aot/ExportObjectPcode.java"
    parser = args.builder_sources / "native-kit/inputs/static-recomp/macho_imports.py"
    lowerer = args.builder_sources / "native/historical-lower.py"
    for path, key in ((jar, "ghidra_utility_sha256"), (ndk / "clang.exe", "ndk_clang_sha256"),
                      (ndk / "ld.lld.exe", "ndk_lld_sha256"), (lowerer, "lowerer_sha256"),
                      (exporter, "exporter_sha256")):
        check_digest(path, profile[key])
    guest = load_parser(parser, profile["macho_parser_sha256"])(raw)
    shutil.copyfile(exporter, output / exporter.name)
    range_file = output / "ranges.tsv"
    range_file.write_bytes(("\n".join(rows) + "\n").encode("ascii"))

    env = {**os.environ, "TEMP": str(temp), "TMP": str(temp)}
    command_log = output / "commands.jsonl"

    def execute(*command, log=None):
        argv = [str(arg) for arg in command]
        with command_log.open("a", encoding="utf-8") as stream:
            stream.write(json.dumps(argv) + "\n")
        if log is None:
            subprocess.run(argv, cwd=output, env=env, check=True)
        else:
            with log.open("wb") as log_stream:
                subprocess.run(argv, cwd=output, env=env, check=True,
                               stdout=log_stream, stderr=subprocess.STDOUT)

    execute(java, "-Xmx1024m", "-Djava.awt.headless=true",
            f"-Duser.home={temp}", "-Djava.system.class.loader=ghidra.GhidraClassLoader",
            f"-Dapplication.settingsdir={temp / 'settings'}",
            f"-Dapplication.cachedir={temp / 'cache'}", f"-Dapplication.tempdir={temp}",
            "-cp", jar, "ghidra.Ghidra", "ghidra.app.util.headless.AnalyzeHeadless",
            output, "Cold", "-import", source, "-deleteProject", "-noanalysis", "-max-cpu", "1",
            "-scriptPath", output, "-postScript", exporter.name, "--ranges", range_file, exports,
            log=output / "ghidra.log")
    if not (exports / "complete").is_file():
        raise RuntimeError("Ghidra did not complete the bounded export")
    observed_exports = {}
    for name, digest in digests.items():
        data = exports / (name + ".pcode.tsv")
        actual = sha256(data)
        if digest == "-":
            observed_exports[name] = actual
            continue
        if actual != digest:
            lf = data.read_bytes().replace(b"\r\n", b"\n")
            for candidate in (lf, lf.replace(b"\n", b"\r\n")):
                if digest_bytes(candidate).hexdigest() == digest:
                    data.write_bytes(candidate)
                    break
        check_digest(data, digest)
        observed_exports[name] = digest
    (output / "pcode-sha256.json").write_text(json.dumps(observed_exports, indent=2) + "\n", encoding="ascii")

    lower = module_from_file(lowerer)
    if component == "cold":
        report = compile_startup(guest, lower, plan, thumbs, profile["rom_ranges"],
                                 output, ndk, profile["image_sha256"], execute=execute)
        check_digest(output / "cold_links.inc", profile["bindings_sha256"])
        if any(report[key] != profile[key] for key in report):
            raise ValueError("Cold-start outputs differ from the pinned Android AOT component")
    elif component == "display":
        paths = display_ranges()
        names = {name.replace("/", "_").replace("-", "_"): name for name in paths}
        if thumbs or {names[name]: span for name, span in plan.items()} != paths:
            raise ValueError("Unexpected display ranges")
        for name, relative in names.items():
            file = exports / (relative + ".pcode.tsv")
            file.parent.mkdir(exist_ok=True)
            (exports / (name + ".pcode.tsv")).rename(file)
        compile_display(guest, lower, output, exports, ndk, execute=execute)
        for name in ("display.ll", "display.o", "display_imports.inc"):
            check_digest(output / name, profile["outputs"][name])
    elif component == "companions":
        if thumbs:
            raise ValueError("The ARM companion plan contains a Thumb range")
        rebuild_companions(guest, lower, plan, profile, output, exports, ndk, execute)
    elif component == "core":
        if thumbs:
            raise ValueError("The ARM core plan contains a Thumb range")
        rebuild_core(guest, lower, plan, profile, output, exports, ndk, execute)
    elif component == "thumb":
        rebuild_thumb(guest, lower, plan, thumbs, profile, output, exports, ndk, execute)
    elif component == "frame":
        if thumbs:
            raise ValueError("The frame plan contains a Thumb range")
        recipe, = profile["components"]
        ranges = {name: plan[name] for name in recipe["ranges"]}
        code, _ = checked_code(lower, guest, ranges, exports)
        compile_frame(guest, lower, code, recipe, output, ndk, execute)
    else:
        raise ValueError("Unknown AOT component")
    print(f"Verified {len(digests)} P-code ranges and byte-identical Android ARM64 object.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ipa", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", type=Path, required=True)
    parser.add_argument("--builder-sources", type=Path, required=True)
    parser.add_argument("--tools", type=Path)
    parser.add_argument("--java", type=Path)
    parser.add_argument("--ghidra", type=Path)
    parser.add_argument("--ndk", type=Path)
    args = parser.parse_args()
    for name, value in vars(args).items():
        if value is not None:
            setattr(args, name, value.resolve())
    if args.tools is None and not all((args.java, args.ghidra, args.ndk)):
        parser.error("Provide the tool root or explicit Java, Ghidra and NDK paths")
    rebuild(args, java=args.java, ghidra=args.ghidra, ndk=args.ndk)


if __name__ == "__main__":
    main()

