"""Recreate the frozen 2.0 race dispatcher and regions from freshly exported guest code."""
import json
import mmap

from build_085_render_boundaries import build as build_render_boundaries
from build_088_bridge_boundary import build as build_bridge_boundary
from build_context_aot import android_text_ir, compile_context
from builder_support20 import TRIPLE, sha256
from build_final_frame_boundaries import build as build_final_boundaries
from build_hd25_frame import build as build_render_fraction
from build_race_division import translate
from build_race_fault_candidate import BASE_FRAME, BASE_IR
from build_race_regions import emit
from build_rom_reader_trial import append_reader


def rebuild(guest, lower, code, recipe, work, ndk, execute):
    def verify(path, key):
        if sha256(path) != recipe["outputs"][key]:
            raise ValueError(f"The regenerated frame differs at {key}")

    ir = compile_context(guest, lower, code, recipe["entry"], recipe["stop"],
                         recipe["resume_entries"], work, "frame", True)
    verify(ir, "frame.ll")
    verify(work / "imports.json", "imports.json")
    base_ir = android_text_ir(work, "frame", guest, batch=True)
    if sha256(base_ir) != BASE_IR:
        raise ValueError("The regenerated indexed dispatcher IR differs")
    print("Frame IR and indexed dispatcher reproduced from the IPA.", flush=True)

    division_ir = work / "arch077-division.ll"
    calls = translate(base_ir, division_ir, guest=guest, imports=work / "imports.json")
    verify(division_ir, "arch077-division.ll")
    if len(calls) != 99:
        raise ValueError("The frozen signed division boundaries differ")
    parent, hot = (work / f"arch-engine-{part}.ll" for part in ("parent", "hot"))
    with division_ir.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as input_ir:
        with parent.open("wb") as dispatcher, hot.open("wb") as regions:
            inventory = emit(input_ir, {"frame_block_owners": []}, dispatcher, regions,
                             whole_engine=True, guest=guest)
    for path in (parent, hot):
        verify(path, path.name)
    if len(inventory) != 6647:
        raise ValueError("The frozen optimized region table differs")
    print(f"Verified LLVM IR for {len(inventory)} regions. Compiling ARM64.", flush=True)

    clang = (ndk / "clang.exe", "--target=" + TRIPLE, "-fPIC", "-Wno-override-module")
    hot_object = hot.with_suffix(".o")
    parent_object = parent.with_suffix(".o")
    execute(*clang, "-O2", "-c", hot, "-o", hot_object)
    verify(hot_object, hot_object.name)
    execute(*clang, "-O0", "-mllvm", "-global-isel=0", "-c", parent, "-o", parent_object)
    combined = work / "arch-engine-combined.o"
    execute(ndk / "ld.lld.exe", "-r", parent_object, hot_object, "-o", combined)
    qualified = work / "frame-engine-rom4.o"
    options = {"base_ir": base_ir, "ndk": ndk, "execute": execute}
    linked = append_reader(combined, qualified, **options)
    verify(qualified, qualified.name)
    receipt = {"variant": "engine-regions", "baseline_ir_sha256": BASE_IR,
               "qualified_frame_sha256": BASE_FRAME, "division_calls": len(calls),
               "parent_ir_sha256": sha256(parent), "hot_ir_sha256": sha256(hot),
               "regions": inventory, **linked}
    (work / "arch-engine-build.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")

    build_final_boundaries(work, **options)
    build_render_boundaries(work, **options)
    build_bridge_boundary(work, **options)
    build_render_fraction(work, **options)
    final = work / "hd-2.5/hd25-frame-rom4.o"
    verify(final, final.relative_to(work).as_posix())
    print("The frozen final Android AOT frame object is byte-identical.", flush=True)

