"""Attach the graphics page to the existing Options ARM companion.

Only the Options instructions are extended. The reference wheel sources and
their original indexed dispatch table are inputs, as is the pinned race object.
"""
import re

from builder_support20 import run, sha256
from build_manager_aot import NDK, TRIPLE


def build(directory, work, *, ndk=NDK, execute=run):
    source = directory / "android.ll"
    ir = source.read_text(encoding="ascii")
    registers = (16, 23, 25, 26)
    patches = {
        "b5400": ("store i32 2, ptr %s16,", "store i32 3, ptr %s16,"),
        "b6600": ("  store i32 747012", "  store i32 3, ptr %s26, align 1\n  store i32 747012"),
        "b6cc0": (
            "br i1 %v132656, label %pcb6e9c, label %pcb6cc4",
            """%options.page = load i32, ptr %s2, align 1
  %options.other = icmp ne i32 %options.page, 2
  %options.skip = and i1 %options.other, %v132656
  br i1 %options.skip, label %pcb6e9c, label %pcb6cc4""",
        ),
        "b6d40": (
            "store i32 748868, ptr %s2, align 1",
            f"""%options.init.sp = load i32, ptr %s1, align 1
  call void @nk2_options_begin(i32 %options.init.sp, {', '.join(f'ptr %s{i}' for i in registers)})
  store i32 748868, ptr %s2, align 1""",
        ),
        "b6d44": (
            "  %v133214",
            f"""  %options.end.sp = load i32, ptr %s1, align 1
  %options.rows.done = call i32 @nk2_options_end(i32 %options.end.sp, {', '.join(f'ptr %s{i}' for i in registers)})
  switch i32 %options.rows.done, label %options.original [
    i32 1, label %pcb6e9c
    i32 2, label %pcb6d40
  ]
options.original:
  %v133214""",
        ),
        "b6d6c": (
            "  %v133392",
            f"""  %options.next.sp = load i32, ptr %s1, align 1
  %options.row.next = call i32 @nk2_options_next(i32 %options.next.sp, {', '.join(f'ptr %s{i}' for i in registers)})
  %options.second = icmp ne i32 %options.row.next, 0
  br i1 %options.second, label %pcb6d40, label %options.original.button
options.original.button:
  %v133392""",
        ),
        "b58f0": (
            "store i32 %v112073, ptr %v112072,",
            "%options.button.x = call i32 @nk2_options_button_x(i32 %v112073, i32 %v112056)\n"
            "  store i32 %options.button.x, ptr %v112072,",
        ),
        "b56f4": (
            "  store i32 743160",
            """  call void @nk2_options_label(ptr %s23)
  store i32 743160""",
        ),
        "b5774": (
            "  %v110800",
            """  %options.label.only = call i32 @nk2_options_label_only()
  %options.skip.button = icmp ne i32 %options.label.only, 0
  br i1 %options.skip.button, label %pcb5918, label %options.make.button
options.make.button:
  %v110800""",
        ),
        "bbb28": (
            "  %v136768",
            """  %options.menu = load i32, ptr %s16, align 1
  %options.type = load i32, ptr %s23, align 1
  %options.control = load i32, ptr %s25, align 1
  call void @nk2_options_action(i32 %options.menu, i32 %options.type, i32 %options.control)
  %v136768""",
        ),
    }
    # Both arrow images come from original two-entry tables. Point down until
    # the last page, then use the original up arrow to cycle to the first.
    for pc, value in (("b6734", "%v127637"), ("b6754", "%v127786")):
        original = f"  {value} = load i32, ptr %s25, align 1"
        replacement = f"""  %options.page.{pc} = load i32, ptr %s25, align 1
  %options.last.{pc} = icmp eq i32 %options.page.{pc}, 2
  {value} = zext i1 %options.last.{pc} to i32"""
        patches[pc] = original, replacement
    for pc, (original, replacement) in patches.items():
        match = re.search(rf"(?ms)^pc{pc}:.*?(?=^pc[0-9a-f]+:)", ir)
        if not match or match[0].count(original) != 1:
            raise ValueError(f"Unexpected original Options instructions at {pc}")
        ir = ir[:match.start()] + match[0].replace(original, replacement) + ir[match.end():]
    # Include both label/button pairs and the pause note in the native page fades.
    for pc in ("b5c2c", "b5d7c"):
        match = re.search(rf"(?ms)^pc{pc}: ; cmp\n.*?(?=^pc)", ir)
        if not match or len(re.findall(r"\b23\b", match[0])) != 4:
            raise ValueError(f"Unexpected Options transition range at {pc}")
        ir = ir[:match.start()] + re.sub(r"\b23\b", "28", match[0]) + ir[match.end():]
    ir += """
declare void @nk2_options_begin(i32, ptr, ptr, ptr, ptr)
declare i32 @nk2_options_next(i32, ptr, ptr, ptr, ptr)
declare i32 @nk2_options_end(i32, ptr, ptr, ptr, ptr)
declare i32 @nk2_options_label_only()
declare i32 @nk2_options_button_x(i32, i32)
declare void @nk2_options_label(ptr)
declare void @nk2_options_action(i32, i32, i32)
"""
    output = work / "graphics-options.ll"
    output.write_text(ir, encoding="ascii")
    obj = work / "wheel-graphics-options-android.o"
    execute(ndk / "clang.exe", f"--target={TRIPLE}", "-O2", "-fPIC", "-Wno-override-module",
        "-c", output, "-o", obj)
    print(f"Options source {sha256(source)} object {sha256(obj)}")
    return obj
