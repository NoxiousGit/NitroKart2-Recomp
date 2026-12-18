"""Windows Builder worker for the approved, fixed Nitro Kart 2.0 build profile."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
from types import SimpleNamespace
import uuid
from zipfile import ZipFile

WORKER = Path(__file__).resolve().parent
sys.path.insert(0, str(WORKER))
if "NITRO_BUILDER_PILLOW" in os.environ:
    sys.path.insert(0, os.environ["NITRO_BUILDER_PILLOW"])

from builder_support20 import sha256
from build_pvrtc_atc import main as build_texture_cache, VOLUME_SHA256
from link_builder_game20 import link
from NativeTools import run_tool
from package_generated20 import CACHE_SHA256, IPA_SHA256, package
from repair_texture_cache_subblocks import repair
from compact_objects21 import compile_compact


STAGES = ("cold", "display", "thumb", "core", "companions", "frame")


def tool(name):
    path = Path(os.environ[f"NITRO_BUILDER_{name}"])
    if not path.is_absolute() or not path.exists():
        raise FileNotFoundError(f"Missing Builder dependency: {name}")
    return path


def inputs(recipe, ipa):
    if sha256(ipa) != IPA_SHA256:
        raise ValueError("Unsupported Nitro Kart 2 IPA")
    root = recipe.parent
    for relative, digest in json.loads(recipe.read_bytes())["inputs"].items():
        path = (root / relative).resolve()
        if not path.is_relative_to(root) or not path.is_file() or sha256(path) != digest:
            raise ValueError(f"Invalid worker input: {relative}")
    return root / "project", root / "upstream", root / "profiles"


def checkpoint_id(profiles, upstream):
    sources = sorted(WORKER.glob("*.py"))
    sources += sorted(profiles.glob("NitroKart2-*"))
    sources += [upstream / "aot/ExportObjectPcode.java", upstream / "native/historical-lower.py"]
    return hashlib.sha256("".join(sha256(path) for path in sources).encode("ascii")).hexdigest()[:24]


def build_group(ipa, upstream, profiles, checkpoint, stage, object_pins, java, ghidra, ndk):
    ready = checkpoint / stage
    hashes = {checkpoint / member: expected for member, expected in object_pins.items()
              if member.startswith(stage + "/")}
    if ((ready / "qualified").is_file() and hashes and
            all(path.is_file() and sha256(path) == digest for path, digest in hashes.items())):
        print(f"CHECKPOINT {stage}", flush=True)
        return
    pending = checkpoint / ("pending-" + uuid.uuid4().hex[:12])
    select = "cold" if stage == "cold" else "companion" if stage == "companions" else stage
    profile = profiles / f"NitroKart2-1.0.5-{select}-aot.json"
    command = [sys.executable, "-X", "utf8", "-I", "-B", WORKER / "qualify_builder_cold20.py", ipa, pending,
               "--profile", profile, "--builder-sources", upstream, "--java", java, "--ghidra", ghidra, "--ndk", ndk]
    transcript = pending.with_suffix(".log")
    try:
        run_tool(command, transcript, workload="heavy", cwd=checkpoint)
    finally:
        if transcript.exists():
            print(transcript.read_text(encoding="utf-8", errors="replace"), end="", flush=True)
        ghidra_log = pending / "ghidra.log"
        if ghidra_log.exists():
            print(ghidra_log.read_text(encoding="utf-8", errors="replace"), end="", flush=True)
    (pending / "qualified").touch()
    if ready.exists():
        ready.rename(checkpoint / f"prior-{stage}-{uuid.uuid4().hex[:8]}")
    pending.rename(ready)


def original_cache(ipa, root, decoder, encoder):
    ready = root / "corrected.bin"
    if ready.is_file() and sha256(ready) == CACHE_SHA256:
        print("CHECKPOINT texture cache", flush=True)
        return ready
    work = root / ("texture-" + uuid.uuid4().hex[:12])
    work.mkdir()
    initial = work / "initial.bin"
    from shutil import copyfileobj

    with ZipFile(ipa) as archive, archive.open("Payload/CBNK2.app/data.vfs") as source:
        volume = work / "data.vfs"
        with volume.open("xb") as target:
            copyfileobj(source, target)
    if sha256(volume) != VOLUME_SHA256:
        raise ValueError("Wrong VFS digest")
    status = build_texture_cache(["--vfs", str(volume), "--decoder", str(decoder), "--encoder", str(encoder),
                                  "--explicit-alpha", "--edge-pad", "--output", str(initial)])
    if status:
        raise RuntimeError("Texture cache generation failed")
    output = work / "corrected.bin"
    repair(SimpleNamespace(cache=initial, receipt=initial.with_suffix(".json"), vfs=volume, decoder=decoder,
                           encoder=encoder, output=output))
    if sha256(output) != CACHE_SHA256:
        raise ValueError("Corrected texture cache does not match the approved build")
    output.replace(ready)
    return ready


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recipe", type=Path)
    parser.add_argument("ipa", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--builder", type=Path, required=True)
    args = parser.parse_args()
    for key, value in vars(args).items():
        setattr(args, key, value.resolve())
    profile = json.loads(args.recipe.read_bytes())
    password = os.environ.pop("NITRO_BUILDER_STORE_PASSWORD")
    os.environ.pop("NITRO_BUILDER_KEY_PASSWORD", None)
    project, upstream, profiles = inputs(args.recipe, args.ipa)
    java, ghidra = tool("JAVA"), tool("GHIDRA")
    ndk = tool("NDK") / "toolchains/llvm/prebuilt/windows-x86_64/bin"
    platform, sdk = tool("ANDROID_JAR"), tool("BUILD_TOOLS")
    decoder = args.recipe.parent / "tools/pvrtc-decoder.exe"
    encoder = tool("COMPRESSONATOR")
    if sha256(encoder) != profile["encoder_sha256"]:
        raise ValueError("Compressonator differs from the qualified version")
    checkpoint = Path(os.environ["NITRO_BUILDER_CHECKPOINTS"]) / checkpoint_id(profiles, upstream)
    checkpoint.mkdir(parents=True, exist_ok=True)
    link_plan = json.loads((profiles / "NitroKart2-2.0-runtime-link.json").read_bytes())

    print("PHASE\t1", flush=True)
    with args.ipa.open("rb") as reader:
        local_ipa = args.output.parent / "input.ipa"
        with local_ipa.open("xb") as writer:
            shutil.copyfileobj(reader, writer)
    if sha256(local_ipa) != IPA_SHA256:
        raise ValueError("IPA changed during staging")
    print("PHASE\t2", flush=True)
    for stage in STAGES:
        print(f"AOT {stage}", flush=True)
        build_group(local_ipa, upstream, profiles, checkpoint, stage,
                    link_plan["object_sha256"], java, ghidra, ndk)
    print("PHASE\t4", flush=True)
    cache = original_cache(local_ipa, checkpoint, decoder, encoder)

    def execute(*argv):
        command = [str(value) for value in argv]
        env = dict(os.environ)
        if command[0] == str(java) and "sign" in command:
            env["NITRO_BUILDER_STORE_PASSWORD"] = password
        print(subprocess.list2cmdline(command), flush=True)
        subprocess.run(command, cwd=args.output.parent, env=env, check=True)

    print("PHASE\t5", flush=True)
    compact = compile_compact(checkpoint, link_plan, ndk, args.output.parent / 'compact', execute)
    library = link(link_plan, project, checkpoint, upstream / "native-kit/inputs", ndk,
                   args.output.parent / "link", execute=execute, replacements=compact,
                   expected_library=profile['compact_unstripped_sha256'])
    stripped = args.output.parent / 'libnk2manager_jni.so'
    debug = args.output.parent / 'libnk2manager_jni.so.debug'
    execute(ndk / 'llvm-objcopy.exe', '--only-keep-debug', library, debug)
    execute(ndk / 'llvm-strip.exe', '--strip-all', '-o', stripped, library)
    library = stripped
    print("PHASE\t6", flush=True)
    args.output.mkdir()
    package(local_ipa, library, cache, project, None, upstream / "LICENSE", args.output,
            tool("KEYSTORE"), os.environ["NITRO_BUILDER_KEY_ALIAS"], execute=execute,
            store_pass="env:NITRO_BUILDER_STORE_PASSWORD", jdk=java.parent, sdk=sdk, platform=platform)


if __name__ == "__main__":
    main()

