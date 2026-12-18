"""Add render-only inputs to the 0.84 dispatcher and reuse its optimized regions."""
import argparse
import json
import mmap
import re
from pathlib import Path

from builder_support20 import run, sha256
from build_final_frame_boundaries import STABLE_HOT, STABLE_OBJECT, replace_once
from build_manager_aot import NDK, TRIPLE
from build_rom_reader_trial import PLAY, append_reader


def collectible_region(work, qualified_sha, *, ndk=NDK, execute=run):
    hot_ir = work / "arch-engine-hot.ll"
    if sha256(hot_ir) != qualified_sha:
        raise ValueError("The optimized HUD region source differs from the baseline")
    with hot_ir.open("rb") as source, mmap.mmap(source.fileno(), 0, access=mmap.ACCESS_READ) as ir:
        def function(signature):
            start = ir.find(signature)
            end = ir.find(b"\n}", start)
            if start < 0 or end < start:
                raise ValueError(f"Missing qualified function {signature!r}")
            return ir[start:end+3]

        region = function(b"define hidden i32 @nk2_region_c0fb8(").replace(
            b"@nk2_region_c0fb8(", b"@nk2_region_c0fb8_visual(", 1)
        division = function(b"define internal i1 @nk2_local_divdi3(")
        header = ir[:ir.find(division)]
        intrinsics = sorted(set(re.findall(rb"@llvm\.[\w.]+", region)))
        if any(not re.fullmatch(rb"@llvm\.(sadd|ssub|uadd)\.with\.overflow\.i32", name) for name in intrinsics):
            raise ValueError("Review the optimized HUD region's intrinsic signatures")
        declarations = [b"declare { i32, i1 } " + name + b"(i32,i32)" for name in intrinsics]
    region = replace_once(region, b"div_ok_c1038:\n", b"""div_ok_c1038:
  %wumpa_progress = load i32, ptr %s17, align 1
  %wumpa_hud = load i32, ptr %s34, align 1
  %wumpa_index = load i32, ptr %s36, align 1
  %wumpa_visual = call i32 @nk2_frame_collectible(i32 %wumpa_progress, i32 %wumpa_hud, i32 %wumpa_index)
  store i32 %wumpa_visual, ptr %s17, align 1
""")
    target = work / "085-collectible-region.ll"
    target.write_bytes(b"\n".join([header, b"declare hidden i32 @nk2_frame_collectible(i32,i32,i32)",
                                  *declarations, division, region]))
    obj = target.with_suffix(".o")
    execute(ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-O2", "-c", target, "-o", obj)
    return target, obj


def build(work, *, ndk=NDK, base_ir=PLAY / "batch/android.ll", execute=run):
    reference = json.loads((work / "final082-frame-build.json").read_bytes())
    parent = work / "final082-frame-parent.ll"
    hot = work / "arch-engine-hot.o"
    if (sha256(parent) != reference["parent_ir_sha256"] or sha256(hot) != STABLE_HOT
            or reference["stable_object_sha256"] != STABLE_OBJECT or len(reference["regions"]) != 6647):
        raise ValueError("The 0.84 dispatcher and qualified 0.81 regions are required")
    ir = parent.read_bytes()
    ir = replace_once(ir, b"  store i32 %render_angle, ptr %s18, align 1\n  br label %call_region_10c318",
                      b"""  %wheel_owner = load i32, ptr %s38, align 1
  %wheel_roll = call i32 @nk2_frame_wheel_spin(i32 %rotate_lr, i32 %wheel_owner, i32 %render_angle)
  store i32 %wheel_roll, ptr %s18, align 1
  br label %call_region_10c318""")
    ir = replace_once(ir, b"\npc131b8:\n  br label %call_region_131b8\n", b"""
pc131b8:
  %steer_owner = load i32, ptr %s17, align 1
  %steer_game = load i32, ptr %s26, align 1
  %steer_visual = call i32 @nk2_frame_wheel_steer(i32 %steer_owner, i32 %steer_game)
  store i32 %steer_visual, ptr %s26, align 1
  br label %call_region_131b8
""")
    ir = replace_once(ir, b"\npcfa5a0:\n  br label %call_region_fa5a0\n", b"""
pcfa5a0:
  %rect_x = load i32, ptr %s18, align 1
  %rect_y = load i32, ptr %s29, align 1
  %rect_w = load i32, ptr %s26, align 1
  %rect_stack = load i32, ptr %s1, align 1
  %rect_out = call i64 @nk2_frame_effect_cover(i32 %rect_x, i32 %rect_y, i32 %rect_w, i32 %rect_stack)
  %rect_left = trunc i64 %rect_out to i32
  %rect_upper = lshr i64 %rect_out, 32
  %rect_width = trunc i64 %rect_upper to i32
  store i32 %rect_left, ptr %s18, align 1
  store i32 %rect_width, ptr %s26, align 1
  br label %call_region_fa5a0
""")
    ir = replace_once(ir, b"\npce7090:\n  br label %call_region_e7090\n", b"""
pce7090:
  %pose_caller = load i32, ptr %s2, align 1
  %pose_animator = load i32, ptr %s17, align 1
  call void @nk2_frame_rider_begin(i32 %pose_caller, i32 %pose_animator)
  br label %call_region_e7090
""")
    ir = replace_once(ir, b"\npc14204:\n  br label %call_region_13f18\n", b"""
pc14204:
  call void @nk2_frame_rider_end()
  br label %call_region_13f18
""")
    ir = replace_once(ir, b"\npc106e6c:\n  br label %call_region_106e6c\n", b"""
pc106e6c:
  %bone_caller = load i32, ptr %s2, align 1
  %bone_force = load i32, ptr %s18, align 1
  %bone_visual_force = call i32 @nk2_frame_rider_force(i32 %bone_caller, i32 %bone_force)
  store i32 %bone_visual_force, ptr %s18, align 1
  br label %call_region_106e6c
""")
    ir = replace_once(ir, b"\npc116694:\n  br label %call_region_116694\n", b"""
pc116694:
  %transform_caller = load i32, ptr %s2, align 1
  %transform_spec = load i32, ptr %s18, align 1
  %transform_count = load i32, ptr %s29, align 1
  %transform_data = load i32, ptr %s26, align 1
  %transform_visual_data = call i32 @nk2_frame_rider_pose(i32 %transform_caller, i32 %transform_spec, i32 %transform_count, i32 %transform_data)
  store i32 %transform_visual_data, ptr %s26, align 1
  br label %call_region_116694
""")
    ir = replace_once(ir, b"\npcef7c0:\n  br label %call_region_ef7c0\n", b"""
pcef7c0:
  %crate_effect = load i32, ptr %s17, align 1
  call void @nk2_frame_crate_effect(i32 %crate_effect)
  br label %call_region_ef7c0
""")
    for resume, region in [('e2908','e28d8'), ('f1ca8','f1bf0'), ('f1de8','f1bf0')]:
        # Legacy billboards and the mesh shader read the same set through
        # ParticleSystem::getParticles. Keep its physics callers untouched.
        marker = f"\npc{resume}:\n  br label %call_region_{region}\n"
        hook = f"""
pc{resume}:
  %crate_particles_{resume} = load i32, ptr %s17, align 1
  %crate_visual_{resume} = call i32 @nk2_frame_crate_sample(i32 %crate_particles_{resume})
  store i32 %crate_visual_{resume}, ptr %s17, align 1
  br label %call_region_{region}
"""
        ir = replace_once(ir, marker.encode(), hook.encode())
    ir = replace_once(ir, b"\npcc103c:\n  br label %call_region_c0fb8\n", b"""
pcc103c:
  %wumpa_progress = load i32, ptr %s17, align 1
  %wumpa_hud = load i32, ptr %s34, align 1
  %wumpa_index = load i32, ptr %s36, align 1
  %wumpa_visual = call i32 @nk2_frame_collectible(i32 %wumpa_progress, i32 %wumpa_hud, i32 %wumpa_index)
  store i32 %wumpa_visual, ptr %s17, align 1
  br label %call_region_c0fb8
""")
    # The usual 64-bit divide is handled inside the optimized region. Its
    # exceptional host-service path can return through the outer dispatcher.
    ir = ir.replace(b"@nk2_region_c0fb8(", b"@nk2_region_c0fb8_visual(")
    ir += b"""
declare hidden i32 @nk2_frame_wheel_spin(i32,i32,i32)
declare hidden i32 @nk2_frame_wheel_steer(i32,i32)
declare hidden i64 @nk2_frame_effect_cover(i32,i32,i32,i32)
declare hidden void @nk2_frame_rider_begin(i32,i32)
declare hidden void @nk2_frame_rider_end()
declare hidden i32 @nk2_frame_rider_force(i32,i32)
declare hidden i32 @nk2_frame_rider_pose(i32,i32,i32,i32)
declare hidden void @nk2_frame_crate_effect(i32)
declare hidden i32 @nk2_frame_crate_sample(i32)
declare hidden i32 @nk2_frame_collectible(i32,i32,i32)
"""
    edited = work / "085-frame-parent.ll"
    edited.write_bytes(ir)
    compiled = edited.with_suffix(".o")
    execute(ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-Wno-override-module",
                    "-O0", "-mllvm", "-global-isel=0", "-c", edited, "-o", compiled)
    hud_ir, hud_object = collectible_region(work, reference["hot_ir_sha256"], ndk=ndk, execute=execute)
    combined = work / "085-frame-combined.o"
    execute(ndk / "ld.lld.exe", "-r", compiled, hot, hud_object, "-o", combined)
    final = work / "085-frame-rom4.o"
    receipt = {**reference, **append_reader(combined, final, base_ir=base_ir, ndk=ndk, execute=execute),
               "parent_ir_sha256": sha256(edited), "collectible_region_ir_sha256": sha256(hud_ir),
               "reference_084_object_sha256": reference["object_sha256"]}
    (work / "085-frame-build.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    print(receipt["object_sha256"], final)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    build(parser.parse_args().work)
