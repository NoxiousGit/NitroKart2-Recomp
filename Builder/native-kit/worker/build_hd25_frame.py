"""Relink the approved 0.88 dispatcher with a render-only time-effect boundary."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from builder_support20 import run, sha256
from build_final_frame_boundaries import STABLE_HOT, replace_once
from build_manager_aot import NDK, ROOT, TRIPLE
from build_rom_reader_trial import PLAY, append_reader


APPROVED_FRAME = "c066eb7466816e8f3ba1c2ffdc0c76c57e57fd3bec75cbf012d44ec94f6d273d"
COLLECTIBLE = "76d8043d9d1a1a7101f5db133ebf46abee51558c7901a42657053a6da227fc29"


def render_boundary(ir):
    before = b"  call void @nk2_frame_visual_fraction(i32 %fraction_lr, i32 %visual_fraction)\n"
    # At GameWorld::render's entry, %s1 is guest SP and %s18 is its r1
    # argument. The enclosing GameEngine keeps its original r4 and clock.
    ir = replace_once(ir, before, b"""  %render_stack = load i32, ptr %s1, align 1
  %display_fraction = call i32 @nk2_frame_display_fraction(i32 %fraction_lr, i32 %visual_fraction, i32 %render_stack)
  store i32 %display_fraction, ptr %s18, align 1
  call void @nk2_frame_visual_fraction(i32 %fraction_lr, i32 %display_fraction)
""")
    return ir + b"\ndeclare hidden i32 @nk2_frame_display_fraction(i32,i32,i32)\n"


def build(out=ROOT / "out", *, ndk=NDK, base_ir=PLAY / "batch/android.ll", execute=run):
    work = out / "hd-2.5"
    work.mkdir(parents=True, exist_ok=True)
    original = out / "088-frame-parent.ll"
    receipt = json.loads((out / "088-frame-build.json").read_bytes())
    hot, collectible = out / "arch-engine-hot.o", out / "085-collectible-region.o"
    if (receipt["object_sha256"] != APPROVED_FRAME or sha256(out / receipt["object"]) != APPROVED_FRAME or
            sha256(original) != receipt["parent_ir_sha256"] or len(receipt["regions"]) != 6647 or
            sha256(hot) != STABLE_HOT or sha256(collectible) != COLLECTIBLE):
        raise ValueError("Expected the approved frame and optimized native regions")
    with TemporaryDirectory(dir=work, prefix="frame-") as scratch:
        target = Path(scratch) / "hd25-frame.ll"
        target.write_bytes(render_boundary(original.read_bytes()))
        compiled = target.with_suffix(".o")
        execute(ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-Wno-override-module", "-O0",
                        "-mllvm", "-global-isel=0", "-c", target, "-o", compiled)
        combined = target.with_name("hd25-combined.o")
        execute(ndk / "ld.lld.exe", "-r", compiled, hot, collectible, "-o", combined)
        final = work / "hd25-frame-rom4.o"
        result = {**receipt, **append_reader(combined, final, base_ir=base_ir, ndk=ndk, execute=execute), "parent_ir_sha256": sha256(target),
                  "render_fraction_reference_sha256": APPROVED_FRAME, "render_fraction_lr": "0xeabc"}
    (work / "hd25-frame-build.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    print(final.name, result["object_sha256"])


if __name__ == "__main__":
    build()
