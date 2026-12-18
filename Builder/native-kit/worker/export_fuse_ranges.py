"""Export the selected ARM extents once into a fresh private evidence directory."""
import argparse
from pathlib import Path
import shutil
import tempfile

import build_application_aot as app
import build_manager_aot as manager
import build_display_aot as display
from builder_support20 import ROOT, run, sha256


def export(target):
    tables = {**manager.RANGES, **{"app-init/" + k: v for k, v in app.RANGES.items()},
              **{"vfs/" + k: v for k, v in app.FILE_RANGES.items()},
              **{"vfs-index/" + k: v for k, v in app.INDEX_RANGES.items()},
              **{"display/" + k: v for k, v in display.RANGES.items()},
              "display-tail/view_return": (0x131528, 0x13152c)}
    export_tables(target, tables)


def export_tables(target, tables, thumb=False, thumb_ranges=()):
    manager.image()
    thumb_names = set(thumb_ranges)
    if thumb_names - tables.keys():
        raise ValueError("Unknown Thumb extent in export plan")
    target.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=ROOT / "out", prefix="fuse-sleigh-") as directory:
        work = Path(directory)
        script = ROOT.parent / "NitroKart3D/Builder/sources/aot/ExportObjectPcode.java"
        shutil.copyfile(script, work / script.name)
        plan = work / "ranges.tsv"
        plan.write_text("".join(f"{Path(name).name}\t{start:x}\t{(start if thumb or name in thumb_names else end):x}\t{end:x}\t-\n"
                                for name, (start, end) in tables.items()), encoding="ascii")
        run(manager.TOOLS / "jdk25/bin/java.exe", "-Xmx1024m", "-Djava.awt.headless=true",
            f"-Duser.home={work}", "-Djava.system.class.loader=ghidra.GhidraClassLoader",
            f"-Dapplication.settingsdir={work}/settings", f"-Dapplication.cachedir={work}/cache",
            f"-Dapplication.tempdir={work}/temp", "-cp",
            manager.TOOLS / "ghidra-12.2/Ghidra/Framework/Utility/lib/Utility.jar",
            "ghidra.Ghidra", "ghidra.app.util.headless.AnalyzeHeadless", work, "NK2",
            "-import", manager.IMAGE, "-deleteProject", "-noanalysis", "-max-cpu", "1",
            "-scriptPath", work, "-postScript", script.name, "--ranges", plan, target, log=target / "export.log")
        if not (target / "complete").is_file():
            raise RuntimeError(f"Incomplete SLEIGH export in {target}")
        shutil.copyfile(plan, target / plan.name)
        for name in tables:
            src = target / (Path(name).name + ".pcode.tsv")
            dest = target / (name + ".pcode.tsv")
            if src != dest:
                dest.parent.mkdir(exist_ok=True)
                src.rename(dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    dest = args.destination.resolve()
    if not any(dest.is_relative_to(ROOT / folder) for folder in ("evidence", "out")):
        parser.error("Les exports doivent rester dans evidence/ ou out/.")
    export(dest)
