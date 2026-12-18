"""Relink three integration boundaries without recompiling the 0.81 LLVM regions."""
import argparse
import json
from pathlib import Path

from builder_support20 import run, sha256
from build_manager_aot import NDK, TRIPLE
from build_rom_reader_trial import PLAY, append_reader


STABLE_OBJECT = "bad96810a1f565ddb8c12754c39aa0da81b630e062227727abe4d437d12750c5"
STABLE_PARENT_IR = "4711f6e5a7b2f432a192c9a748b14309ad3f937e48fe04c2e18f1b36655e6793"
STABLE_HOT = "e1f9dcd8b334e4a47e97670aa926d87e1ee92bc784e57fdf9c84561c07c03225"


def replace_once(ir, original, replacement):
    if ir.count(original) != 1:
        raise ValueError(f"Unexpected baseline frame IR at {original!r}")
    return ir.replace(original, replacement, 1)


def build(work, *, ndk=NDK, base_ir=PLAY / "batch/android.ll", execute=run):
    stable = json.loads((work / "arch-engine-build.json").read_bytes())
    parent_source = work / "arch-engine-parent.ll"
    hot = work / "arch-engine-hot.o"
    if (sha256(work / stable["object"]) != STABLE_OBJECT or sha256(parent_source) != STABLE_PARENT_IR
            or sha256(hot) != STABLE_HOT or len(stable["regions"]) != 6647):
        raise ValueError("Expected the qualified 0.81 frame and dispatcher")
    ir = parent_source.read_bytes()
    ir = replace_once(ir, b"\npc75538:\n  br label %call_region_75538\n", b"""
pc75538:
  %multiplayer_lr = load i32, ptr %s2, align 1
  %multiplayer_match = icmp eq i32 %multiplayer_lr, 519512
  br i1 %multiplayer_match, label %android_multiplayer, label %call_region_75538
android_multiplayer:
  %multiplayer_status = call i32 @nk2_frame_multiplayer_entry()
  %multiplayer_handled = icmp ne i32 %multiplayer_status, 0
  br i1 %multiplayer_handled, label %multiplayer_return, label %multiplayer_guest
multiplayer_guest:
  br label %call_region_75538
multiplayer_return:
  store i32 0, ptr %s17, align 1
  store i32 %multiplayer_lr, ptr %s19, align 1
  br label %pc7ed58
""")
    ir = replace_once(ir, b"  %input_75538 = phi i32 [ 0, %pc75538 ],",
                      b"  %input_75538 = phi i32 [ 0, %pc75538 ], [ 0, %multiplayer_guest ],")
    ir = replace_once(ir, b"\npc22fb4:\n  br label %call_region_22fb4\n", b"""
pc22fb4:
  %fraction_lr = load i32, ptr %s2, align 1
  %visual_fraction = load i32, ptr %s18, align 1
  call void @nk2_frame_visual_fraction(i32 %fraction_lr, i32 %visual_fraction)
  br label %call_region_22fb4
""")
    ir = replace_once(ir, b"\npc10c318:\n  br label %call_region_10c318\n", b"""
pc10c318:
  %rotate_lr = load i32, ptr %s2, align 1
  %original_angle = load i32, ptr %s18, align 1
  %render_group = load i32, ptr %s36, align 1
  %render_angle = call i32 @nk2_frame_mask_angle(i32 %rotate_lr, i32 %original_angle, i32 %render_group)
  store i32 %render_angle, ptr %s18, align 1
  br label %call_region_10c318
""")
    ir += b"""
declare hidden i32 @nk2_frame_multiplayer_entry()
declare hidden void @nk2_frame_visual_fraction(i32,i32)
declare hidden i32 @nk2_frame_mask_angle(i32,i32,i32)
"""
    parent = work / "final082-frame-parent.ll"
    parent.write_bytes(ir)
    compiled = parent.with_suffix(".o")
    execute(ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-Wno-override-module",
                    "-O0", "-mllvm", "-global-isel=0", "-c", parent, "-o", compiled)
    linked = work / "final082-frame-combined.o"
    execute(ndk / "ld.lld.exe", "-r", compiled, hot, "-o", linked)
    final = work / "final082-frame-rom4.o"
    receipt = {**stable, **append_reader(linked, final, base_ir=base_ir, ndk=ndk, execute=execute), "variant": "engine-final-boundaries",
               "stable_object_sha256": STABLE_OBJECT, "stable_hot_object_sha256": sha256(hot),
               "parent_ir_sha256": sha256(parent)}
    (work / "final082-frame-build.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(receipt["object_sha256"], final)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    build(parser.parse_args().work)
