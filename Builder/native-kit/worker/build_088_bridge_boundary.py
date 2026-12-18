"""Add the Bandicoot Beach render-only fallback to the shipping frame dispatcher."""

import argparse
import json
from pathlib import Path

from builder_support20 import run, sha256
from build_final_frame_boundaries import STABLE_HOT, replace_once
from build_manager_aot import NDK, TRIPLE
from build_rom_reader_trial import PLAY, append_reader


REFERENCE_FRAME = "adc4a3391a43d124e26fabe266ea3a994b3719b81ef835ceb053c2d38a65bc58"


def bridge_boundary(ir):
    # r10 = EnhancedScene, r6 = GLES. Save the original ARM BL return address.
    # The fallback calls the same guest method as QuadTree::TestNode. On return,
    # that call's usage count makes the hook ineligible for a second submission.
    ir = replace_once(ir, b"\npc2e8c0:\n  br label %call_region_2e7ac\n", b"""
pc2e8c0:
  %bridge_scene = load i32, ptr %s37, align 1
  %bridge_chunk = call i32 @nk2_frame_bridge_chunk(i32 %bridge_scene)
  %bridge_missing = icmp ne i32 %bridge_chunk, 0
  br i1 %bridge_missing, label %bridge_enqueue, label %call_region_2e7ac
bridge_enqueue:
  %bridge_gles = load i32, ptr %s36, align 1
  store i32 %bridge_scene, ptr %s17, align 1
  store i32 %bridge_gles, ptr %s18, align 1
  store i32 %bridge_chunk, ptr %s29, align 1
  store i32 1, ptr %s26, align 1
  store i32 190656, ptr %s2, align 1
  br label %pc7244c
""")
    return ir + b"\ndeclare hidden i32 @nk2_frame_bridge_chunk(i32)\n"


def build(work, *, ndk=NDK, base_ir=PLAY / "batch/android.ll", execute=run):
    reference = json.loads((work / "085-frame-build.json").read_bytes())
    original = work / "085-frame-parent.ll"
    hot = work / "arch-engine-hot.o"
    collectible = work / "085-collectible-region.o"
    if (reference["object_sha256"] != REFERENCE_FRAME or
            sha256(work / reference["object"]) != REFERENCE_FRAME or
            sha256(original) != reference["parent_ir_sha256"] or
            sha256(hot) != STABLE_HOT or len(reference["regions"]) != 6647 or
            sha256(collectible) != "76d8043d9d1a1a7101f5db133ebf46abee51558c7901a42657053a6da227fc29"):
        raise ValueError("The 0.87 delivery's frame, dispatcher and optimized regions are required")
    target = work / "088-frame-parent.ll"
    target.write_bytes(bridge_boundary(original.read_bytes()))
    compiled = target.with_suffix(".o")
    execute(ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-Wno-override-module",
                    "-O0", "-mllvm", "-global-isel=0", "-c", target, "-o", compiled)
    combined = work / "088-frame-combined.o"
    execute(ndk / "ld.lld.exe", "-r", compiled, hot, collectible, "-o", combined)
    final = work / "088-frame-rom4.o"
    result = {**reference, **append_reader(combined, final, base_ir=base_ir, ndk=ndk, execute=execute), "parent_ir_sha256": sha256(target),
              "bridge_reference_object_sha256": REFERENCE_FRAME}
    (work / "088-frame-build.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(result["object_sha256"], final)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    build(parser.parse_args().work)
