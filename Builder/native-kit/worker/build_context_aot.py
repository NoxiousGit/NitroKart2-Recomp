"""Compile the ARM control-flow closure of the context constructor and its settings streams."""
import argparse
import json
import re
import struct
import subprocess
from pathlib import Path

from build_application_aot import BASE, SIZE
from builder_support20 import run, sha256
from build_manager_aot import EVIDENCE, IMAGE, NDK, TRIPLE, checked_code, historical_lower, image
from export_fuse_ranges import export_tables
from fuse_vfp import FuseVfp, map_aliases

CONTEXT = EVIDENCE / "context"
CONFIG_SIZE = 0x100000
BOOT_SIZE = 0x800000
PLAY_SIZE = 32*1024*1024
CONDITIONS = "eq|ne|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|cs|cc"
BRANCH = re.compile(r"(blx|bl|bx|b)(" + CONDITIONS + r")?$")


def reach(objdump, extra_entries=(), start_pc=0x44bc, end_pc=0x4530, switch_targets=None,
          pointer_tables=False, external_entries=()):
    text = subprocess.check_output([objdump, "--mcpu=arm1176jzf-s", "-d", "--no-show-raw-insn",
                                    str(IMAGE)], encoding="utf-8")
    insns = {}
    for match in re.finditer(r"^\s*([0-9a-f]+):[ \t]+([a-z][a-z.0-9]*)[ \t]+([^\n]*)", text, re.M):
        operands = match[3].partition("@")[0].strip()
        insns[int(match[1], 16)] = (match[2], operands)
    pending, seen = [start_pc, *extra_entries], set()
    stops = {end_pc, 0x4990, *external_entries}
    binary=image()
    imported = binary.indirect_bindings()
    while pending:
        pc = pending.pop()
        if pc in seen or pc in stops or pc in imported:
            continue
        if pc not in insns or pc & 3:
            raise ValueError(f"Cannot decode ARM successor {pc:#x}, seen={len(seen)}")
        op, args = insns[pc]
        seen.add(pc)
        branch = BRANCH.fullmatch(op)
        if branch:
            if args.startswith("0x") and branch[1] != "blx":
                pending.append(int(args.split()[0], 16))
            if branch[2] or branch[1] in ("bl", "blx"):
                pending.append(pc + 4)
            continue
        writes_pc = (args.startswith("pc,") and op.startswith(("ldr", "mov", "add", "sub")) or
                     "pc}" in args and op.startswith(("pop", "ldm")))
        index_reg=r"(?:r(?:1[0-4]|[0-9])|lr|ip|fp|sl|sb)"
        if op == "addls" and re.fullmatch(r"pc, pc, "+index_reg+r", lsl #2", args):
            cmp, operands = insns[pc-4]
            reg, limit = operands.split(", ")
            if cmp != "cmp" or reg != args.split(", ")[2] or not limit.startswith("#"):
                raise ValueError(f"Unqualified jump table at {pc:#x}")
            count = int(limit[1:],0)+1
            table = [pc+8+i*4 for i in range(count)]
            if count > 256 or any(insns[t][0] != "b" for t in table):
                raise ValueError(f"Invalid jump table entries at {pc:#x}")
            pending.extend(table)
            if switch_targets is not None:
                switch_targets.update(table)
        match=re.fullmatch(r"pc, \[pc, ("+index_reg+r"), lsl #2\]",args) if pointer_tables and op=="ldrls" else None
        if match:
            cmp,operands=insns[pc-4]
            bound=re.fullmatch(match[1]+r", #(0x[0-9a-f]+|\d+)",operands)
            if cmp=="cmp" and bound:
                count=int(bound[1],0)+1
                if count>256:raise ValueError(f"unchecked pointer table at {pc:#x}")
                table=struct.unpack(f"<{count}I",binary.read_guest(pc+8,4*count))
                if any(t&3 or t not in insns for t in table):raise ValueError(f"invalid table {pc:#x}")
                pending.extend(table)
                if switch_targets is not None:switch_targets.update(table)
        sets_link = insns.get(pc - 4, ("", ""))[1] == "lr, pc"
        if not writes_pc or sets_link or re.search(r"(?:" + CONDITIONS + r")$", op):
            pending.append(pc + 4)
    ranges = {}
    for pc in sorted(seen):
        if ranges and pc == end:
            ranges[name] = (start, pc + 4)
        else:
            start, name = pc, f"block_{pc:x}"
            ranges[name] = (start, pc + 4)
        end = pc + 4
    return ranges


def interactive_entries(guest, loaded):
    classes = {"CBNK3D2App","PGameDispatcher","GameInputManager","GameEventDispatcher",
               "Frontend","YesNoDialogMenu","MenuScreen","TextMenuScreen","UIGenericButton",
               "UIImageButton","UIButton","UICtl","MainMenu","DefaultMenuScreen","UIMenuIcon",
               "UIMenuList","TextInputMenu","TextInputMenuScreen","UITextInputField","StartRaceMenu",
               "CharacterSelectionMenu","CharacterSelectionMenuScreen","TrackSelectionMenu"}
    # Keep the complete virtual interface of concrete classes exercised on the
    # circuit. The order in which karts and temporary objects retire depends on
    # the live clock, input and the CPU racers.
    for capture in (EVIDENCE/"play").glob("*targets.json"):
        for row in json.loads(capture.read_bytes()):
            name=row.get("symbol","")
            match=re.match(r"^__Z(?:Thn\d+_)?NK?(\d+)",name)
            if match:
                begin=match.end()
                classes.add(name[begin:begin+int(match[1])])
    tables = {"__ZTV"+str(len(name))+name for name in classes}
    symbols = {}
    for offset,kind,section,desc,pc in struct.iter_unpack("<IBBHI",guest.symbols):
        if kind&0xe0 or kind&14!=14 or not offset: continue
        name=guest.strings[offset:guest.strings.index(b"\0",offset)].decode(errors="replace")
        symbols.setdefault(pc,set()).add(name)
    addresses=sorted(symbols)
    # The scene collision handler and several other course callbacks have a
    # concrete vtable even when their base has no usable RTTI relocation.
    course_types=re.compile(r"__ZTV\d+([A-Za-z_]\w*)")
    for names in symbols.values():
        for name in names:
            match=course_types.fullmatch(name)
            if not match: continue
            kind=match[1]
            if "Network" in kind or kind.endswith("MP"): continue
            if any(part in kind for part in ("Cart","Track","Collision","Collider","Weapon","Race",
                                             "Pickup","Particle","SceneObject","Trigger","Driver","Projectile")):
                tables.add(name)
    # Recover subclasses from their original Itanium RTTI. Particle effects,
    # collisions and items are selected dynamically by track and kart state.
    type_names={pc:n[5:] for pc,names in symbols.items() for n in names if n.startswith("__ZTI")}
    containers=("10PArrayBaseI","6PArrayI","12PObjectArrayI","9PPtrArrayI","6PTableI")
    tables.update("__ZTV"+name for name in type_names.values() if name.startswith(containers))
    # A PPtrArray owns its elements and calls their virtual deleting destructor.
    all_slots={word for word, in struct.iter_unpack("<I",loaded[0xb34:0xbd08])}
    for pc,names in symbols.items():
        if pc in all_slots and not pc&3 and any(n.endswith("D0Ev") for n in names):
            yield pc
    for name in type_names.values():
        owned=re.fullmatch(r"9PPtrArrayI(\d+\w+)E",name)
        if owned and owned[1] in type_names.values():tables.add("__ZTV"+owned[1])
    runtime_type={}
    for addr,(sym,_) in guest.external_bindings().items():
        if addr in type_names and sym.name.startswith("__ZTVN10__cxxabiv1"):
            runtime_type[addr]=sym.name
    def word(pc):
        return struct.unpack_from("<I",loaded,pc-0x1c7000)[0]
    bases={}
    for pc,name in type_names.items():
        if pc not in runtime_type or not 0x1c7000<=pc<0x1d5780:continue
        kind=runtime_type[pc]
        if "__si_class_type_info" in kind: parents=[word(pc+8)]
        elif "__vmi_class_type_info" in kind:
            count=word(pc+12)
            if count>64: raise ValueError(f"Invalid RTTI at {pc:#x}")
            parents=[word(pc+16+8*i) for i in range(count)]
        else:parents=[]
        bases[name]={type_names[p] for p in parents if p in type_names}
    families={"ParticleEmitter","ParticleSystem","ParticleShader","GameObject","GameDirector",
              "Collider","StaticCollider","SceneCollider","CollisionManager","CollisionHandler",
              "CartPhysics","GameCameraController"}
    derived={str(len(n))+n for n in families}
    while True:
        children={name for name,parents in bases.items() if parents&derived}-derived
        if not children:break
        derived.update(children)
    tables.update("__ZTV"+n for n in derived)
    pointers={value for value, in struct.iter_unpack("<I",loaded[0xb34:0xbd08])}
    for pc,names in symbols.items():
        if pc in pointers and not pc&3 and any("onMouseButtonE" in n or "onMouseMoveE" in n for n in names):
            yield pc
    for manager in json.loads((EVIDENCE/"boot/core-managers.json").read_bytes()):
        offset=int(manager["table"],16)-0x1c7000
        for value, in struct.iter_unpack("<I",loaded[offset+0x20:offset+0x28]):
            if value not in symbols or value&3: raise ValueError("Unresolved process input")
            yield value
    for start,end in zip(addresses,addresses[1:]):
        if not tables.intersection(symbols[start]): continue
        for value, in struct.iter_unpack("<I",loaded[start+8-0x1c7000:end-0x1c7000]):
            if 0x2ea0<=value<0x138a00 and not value&3 and value in symbols:
                yield value

def build(objdump, stage="context", menu=False, play=False, android_only=False):
    engine = stage == "engine"
    output = EVIDENCE / ("play" if play else "menu" if menu else stage)
    original = EVIDENCE/stage
    entry, stop = {"engine": (0x4530, 0x4534), "context": (0x44bc, 0x4530),
                   "config": (0x4534, 0x4564), "boot": (0x4564,0x498c), "frontend": (0x4564,0x45c0),
                   "finish": (0x498c,0x11e3e4), "frame": (0x11e3e4,0x3000a000)}[stage]
    reference = output / "execution.json"
    observed = json.loads(reference.read_bytes()) if reference.exists() else {}
    if stage=="frontend":
        for pc,row in json.loads((EVIDENCE/"boot/execution.json").read_bytes()).items():
            observed[pc]=row
            if int(pc,16)==stop:break
    targets = {row["target"] for row in observed.values() if "target" in row}
    if stage=="frame":
        targets.update((0x12f80c,0x12ff28,0x12ff74,0x1385e4,0x1383bc,0x1387b8,0x131620))
        loaded_data = (EVIDENCE/"boot/data.bin").read_bytes()
        # PPNGLoader::LoadChunks dispatches the four PNG row filters by index.
        targets.update(struct.unpack_from("<4I",loaded_data,0x1d0c60-0x1c7000))
        # Vtables of SplashMenu, SplashImageScreen and its UIImage/UICtl component.
        for lo,hi in ((0x1cf090,0x1cf0c8),(0x1cf404,0x1cf468),(0x1c7f4c,0x1c7fac),(0x1c81f4,0x1c822c),
                      (0x1c7bd0,0x1c7bf8),(0x1c7eac,0x1c7f24),(0x1c8164,0x1c81a4),(0x1c7d64,0x1c7ddc)):
            for (address,) in struct.iter_unpack("<I",loaded_data[lo-0x1c7000:hi-0x1c7000]):
                if 0x2ea0<=address<0x138a00 and not address&3: targets.add(address)
        task_rows = json.loads((original/"task-context.json").read_bytes())
        targets.add(next(row["regs"][1] for row in task_rows if row["pc"]=="0x130cc8"))
        if menu:
            files = list((EVIDENCE/"menu").glob("*targets.json"))
            if play:
                guest=image()
                targets.update(interactive_entries(guest,loaded_data))
                arm={value for _,kind,section,desc,value in struct.iter_unpack("<IBBHI",guest.symbols)
                     if not kind&0xe0 and kind&14==14 and section==1 and not desc&8}
                for section in guest.sections:
                    if section.name=="__DATA,__nl_symbol_ptr":
                        begin=section.address-0x1c7000
                        targets.update(v for v, in struct.iter_unpack("<I",loaded_data[begin:begin+section.size]) if v in arm and 0x2ea0<=v<0x138a00)
                targets.add(0x12e090)  # SetJoystickValues from the platform accelerometer callback.
                targets.add(0x210f0)  # GameState::startRaceTimer, witnessed from 0x97988.
                files.extend(output.glob("*targets.json"))
            source=image()
            for captures in files:
                for row in json.loads(captures.read_bytes()):
                    if "target" not in row: continue
                    dest=row["target"]
                    if dest&3 or not 0x2ea0<=dest<0x138a00 or ("source" in row and source.read_guest(dest,4).hex()!=row["source"]):
                        raise ValueError(f"Unexpected menu entry {dest:#x} in {captures.name}")
                    targets.add(dest)
            targets.update((0x12fb9c,0x12fb6c))
        for trace in original.glob("original-*.json"):
            targets.update(row["target"] for row in json.loads(trace.read_bytes())
                           if "target" in row and 0x2ea0<=row["target"]<0x138a00 and not row["target"]&3)
        witnesses = original/"indirect-arm.json"
        if witnesses.exists():
            binary = image()
            for row in json.loads(witnesses.read_bytes()):
                pc = int(row["pc"],16)
                if pc&3 or not 0x2ea0<=pc<0x138a00 or binary.read_guest(pc,4).hex()!=row["bytes"]:
                    raise ValueError(f"invalid witnessed frame entry {pc:#x}")
                targets.add(pc)
    if stage == "context":
        # A saved Time Attack record requires growing both PArray specializations
        # during context construction, before the frame module is active.
        data = (EVIDENCE/"boot/data.bin").read_bytes()
        for table in (0x1cc984,0x1cc9ac,0x1cc9c0,0x1cc9e8):
            targets.update(struct.unpack_from("<3I",data,table+8-0x1c7000))
    if stage == "boot":
        targets.add(0xf6714)  # PSurface deleting destructor dispatched by PUnicodeFont3D::Load
        targets.add(0x118170)  # PAudioChannel::SetVolume2 from AudioManager::SetVolume
        targets.add(0x4b08)    # CBNK3D2Context::getMenuAudio from Frontend::initialize
        witnesses = output/"indirect-arm.json"
        if witnesses.exists():
            binary = image()
            for row in json.loads(witnesses.read_bytes()):
                pc = int(row["pc"],16)
                if not 0x2ea0<=pc<0x138a00 or pc&3 or binary.read_guest(pc,4).hex()!=row["bytes"]:
                    raise ValueError(f"invalid witnessed ARM entry {pc:#x}")
                targets.add(pc)
        targets.update(manager["initialize"] for manager in
                       json.loads((EVIDENCE/"boot/core-managers.json").read_bytes()))
        data = (EVIDENCE/"boot/data.bin").read_bytes()
        targets.update(struct.unpack_from("<3I",data,0x1cffe4+16-0x1c7000))
        # The multiplayer manager constructs its discovery object and registers
        # its observer through the two vtables before any game loop update.
        for table in (0x1d1d5c,0x1d1e64):
            targets.add(struct.unpack_from("<I",data,table+16-0x1c7000)[0])
        for table in (0x1c8364,0x1c838c,0x1c83a0,0x1c83c8):
            targets.add(struct.unpack_from("<I",data,table+16-0x1c7000)[0])
        for start, end in ((0x1c9bb8,0x1c9bec),(0x1c9c38,0x1c9c44)):
            for (address,) in struct.iter_unpack("<I",data[start-0x1c7000:end-0x1c7000]):
                if 0x2ea0 <= address < 0x138a00 and not address & 3:
                    targets.add(address)
    bound_data = CONTEXT / "data.bin"
    if bound_data.exists() and stage in ("context","config","boot"):
        raw = bound_data.read_bytes()
        tables = (0x1d1390,0x1d17c4) if stage == "context" else (0x1d1390,0x1d146c,0x1d14a4,0x1d17c4)
        for table in tables:
            slots = struct.unpack_from("<9I", raw, table - 0x1c7000 + 8)
            targets.update(pc for pc in slots if 0x2ea0 <= pc < 0x19507c)
    switches = set()
    ranges = reach(objdump, targets, entry, stop, switches,pointer_tables=menu)
    print(f"{len(ranges)} extents, {sum(b-a for a,b in ranges.values())//4} ARM instructions", flush=True)
    if not (CONTEXT / "complete").is_file() and stage == "context":
        export_tables(CONTEXT, ranges)
    guest, lower = image(), historical_lower()
    exported = {}
    for line in (CONTEXT / "ranges.tsv").read_text().splitlines():
        name, start, _, end, _ = line.split("\t")
        exported["context/" + name] = (int(start, 16), int(end, 16))
    all_code, _ = checked_code(lower, guest, exported)
    plans = list(CONTEXT.glob("*/ranges.tsv"))
    if stage != "context":
        output.mkdir(exist_ok=True)
        plans.extend(output.glob("extra_*/ranges.tsv"))
    if stage == "boot":
        for previous in ("engine","config"):
            plans.extend((EVIDENCE/previous).glob("*/ranges.tsv"))
    if stage in ("frontend","frame"):
        for previous in ("engine","config","boot"):
            plans.extend((EVIDENCE/previous).glob("extra_*/ranges.tsv"))
    if menu: plans.extend(original.glob("extra_*/ranges.tsv"))
    if play: plans.extend((EVIDENCE/"menu").glob("extra_*/ranges.tsv"))
    for extra_plan in plans:
        extents = {}
        for line in extra_plan.read_text().splitlines():
            name, start, _, end, _ = line.split("\t")
            extents[(extra_plan.parent/name).relative_to(EVIDENCE).as_posix()] = (int(start, 16), int(end, 16))
        additional, _ = checked_code(lower, guest, extents)
        all_code.update(additional)
    selected = {pc for start, end in ranges.values() for pc in range(start, end, 4)}
    missing = sorted(selected - all_code.keys())
    if missing:
        extra = {}
        for pc in missing:
            if not extra or end != pc:
                start, name = pc, f"pc_{pc:x}"
            end = pc + 4
            extra[name] = (start, end)
        appendix = output / ("extra_" + format(len(missing), "x") + "_" + format(missing[-1], "x"))
        if not (appendix / "complete").exists():
            export_tables(appendix, extra)
        additions, _ = checked_code(lower, guest, {(appendix/k).relative_to(EVIDENCE).as_posix():v for k,v in extra.items()})
        all_code.update(additions)
    code = {pc: all_code[pc] for pc in sorted(selected)}
    entries = targets | switches
    if stage == "boot":
        entries.add(0x45c0)
    if stage in ("config","boot","frontend","frame") and bound_data.exists():
        raw = bound_data.read_bytes()
        static_tables = raw[0x1c7b34-0x1c7000:0x1d2d08-0x1c7000]
        entries.update(n[0] for n in struct.iter_unpack("<I", static_tables) if n[0] in code)
    ir = compile_context(guest, lower, code, entry, stop, entries, output, stage, play)
    if android_only: return
    out = output / f"{stage}.o"
    optimization = "-O0" if stage in ("boot","frame") else "-O2"
    run(NDK / "clang.exe", f"--target={TRIPLE}", optimization, "-fPIC", "-Wno-override-module", "-c", ir, "-o", out)
    run(NDK / "ld.lld.exe", "-static", "-e", f"nk2_{stage}_aot", "--image-base=0x400000",
        out, "-o", output / f"{stage}.elf")
    print(sha256(out), out.name)


def compile_context(guest, lower, code, entry, stop, entries, output, stage, play):
    if stage in ("boot","frontend","frame"):
        code = map_aliases(code,lower)
    calls, exits, indirect = {}, {stop: 0}, {}
    for pc, insn in code.items():
        for op, _, args, _ in insn.ops:
            if op in ("CALL", "BRANCH", "CBRANCH") and args[0].space == "ram":
                dest = args[0].address
                if play and op=="CALL" and dest==0x210f0:
                    calls[pc]=dest
                if dest not in code:
                    if op == "CALL":
                        calls[pc] = dest
                    else:
                        exits[dest] = 0
            if op in ("CALLIND", "BRANCHIND"):
                indirect[pc] = []
    entries = set(entries) | {pc + 4 for pc in calls if pc + 4 in code}
    # Literal data comes from the immutable source image. Mutable globals use guest RAM.
    rom = []
    for section in guest.sections:
        if section.name.startswith("__TEXT,") and section.size:
            rom.append((section.address, guest.read_guest(section.address, section.size)))
    class ContextLower(lower.Lower):
        def indirect(self, op, target):
            if op == "RETURN":
                return super().indirect(op, target)
            # ARM P-code has already set PC and the T bit. Return to the dispatcher,
            # which accepts only compiled continuation and function entry addresses.
            self.emit("br label %done")

    wide = stage in ("engine","config","boot","frontend","finish","frame")
    capacity = BOOT_SIZE if stage in ("boot","finish","frame") else (CONFIG_SIZE if wide else SIZE)
    if play: capacity=PLAY_SIZE
    stack_alias = (0xffff0000, capacity-65536, 65536) if wide else (0xfffff000,0x2000,4096)
    class BootLower(FuseVfp, ContextLower):
        pass

    class FrameLower(BootLower):
        def indirect(self, op, target):
            self.emit("br label %done")
    translator = FrameLower if stage=="frame" else (BootLower if stage in ("boot","frontend") else ContextLower)
    module = translator((entry, 0, 0, 0x1a1), code, memory_base=BASE,
                         memory_size=capacity,
                         memory_aliases=[stack_alias, (0x1c7000, 0x5000, 0x10000)],
                         readonly=rom, save_vfp=True, diagnose_memory=True, indexed_ranges=True, compact_rom=True,
                         indexed_rom=True, local_ssa=True, shared_returns=True, indexed_dispatch=stage!="finish",
                         indirect_entries=[], computed_branches=indirect,
                         computed_calls=[pc for pc in indirect if len(code[pc].ops) >= 3 and
                                         code[pc].ops[-3][0] == "CALLIND"], stop_calls=calls,
                         resume_entries=entries, stop_addresses=exits)
    if stage=="finish":
        module.return_targets = sorted(set(module.return_targets)|{stop})
    module.resume_entries = tuple(sorted((set(module.resume_entries) | set(module.return_targets)) & code.keys()))
    ir = output / f"{stage}.ll"
    generated = module.render().replace("@translated", f"@nk2_{stage}_aot")
    if play: generated+=f"\n@nk2_play_memory_size = hidden constant i32 {capacity}\n"
    generated = generated.replace("declare void @guest_memory_fault(i32, i32, i32)",
        """@nk2_context_fault = global [3 x i32] zeroinitializer
define internal void @guest_memory_fault(i32 %pc, i32 %address, i32 %size) {
  store i32 %pc, ptr @nk2_context_fault
  store i32 %address, ptr getelementptr ([3 x i32], ptr @nk2_context_fault, i32 0, i32 1)
  store i32 %size, ptr getelementptr ([3 x i32], ptr @nk2_context_fault, i32 0, i32 2)
  ret void
}""")
    ir.write_text(generated.replace("@nk2_context_fault",f"@nk2_{stage}_fault"), encoding="ascii")
    (output / "imports.json").write_text(json.dumps(calls, indent=2))
    return ir


def batch_frame_ir(ir):
    """Use the original validated entry table for consecutive ARM transfers."""
    head=ir[ir.index("define i32 @nk2_frame_aot"):ir.index("\nresume_dispatch_lookup:")]
    slots={}
    for idx in (14,15):
        pat=rf"(%v\d+) = getelementptr i32, ptr %state, i32 {idx}\n  (%v\d+) = load i32, ptr \1, align 4\n  store i32 \2, ptr (%s\d+),"
        slots[idx]=re.search(pat,head)[3]
    thumb=re.search(r"(%v\d+) = lshr i32 %v\d+, 5\n  (%v\d+) = trunc i32 \1 to i1\n  (%v\d+) = zext i1 \2 to i8\n  store i8 \3, ptr (%s\d+)",head)[4]
    resume=re.search(r"\nresume:\n  (%v\d+) = or i32 [^\n]+\n  (%v\d+) = sub i32 \1, (\d+)\n  %v\d+ = icmp ult i32 \2, (\d+)",head)
    key,offset,first,size=resume.groups()
    old=f"  {offset} = sub i32 {key}, {first}"
    new=f"""  br label %frame_lookup
frame_lookup:
  %lookup_pc = phi i32 [ {key}, %resume ], [ %edge_pc, %edge_resume ]
  {offset} = sub i32 %lookup_pc, {first}"""
    if ir.count(old)!=1 or ir.count("\ndone:\n")!=1: raise ValueError("unexpected ARM dispatcher layout")
    ir=ir.replace(old,new)
    marker="define i32 @nk2_frame_aot(ptr %state) {\nentry:\n"
    if ir.count(marker)!=1: raise ValueError("unexpected frame entry")
    ir=ir.replace(marker,marker+"  %edges_left = alloca i32, align 4\n  store i32 4096, ptr %edges_left, align 4\n")
    routing=f"""
done:
  %edge_pc = load i32, ptr {slots[15]}, align 1
  %edge_mode = load i8, ptr {thumb}, align 1
  %edge_arm = icmp eq i8 %edge_mode, 0
  %edge_offset = sub i32 %edge_pc, {first}
  %edge_range = icmp ult i32 %edge_offset, {size}
  %edge_internal = and i1 %edge_arm, %edge_range
  br i1 %edge_internal, label %edge_check, label %frame_yield
edge_check:
  %edge_ptr = getelementptr inbounds [{size} x i16], ptr @resume_dispatch_index, i32 0, i32 %edge_offset
  %edge_slot = load i16, ptr %edge_ptr, align 2
  %edge_known = icmp ne i16 %edge_slot, 0
  %edge_lr = load i32, ptr {slots[14]}, align 1
  %edge_host = call i32 @nk2_frame_host_boundary(i32 %edge_pc, i32 %edge_lr)
  %edge_local = icmp eq i32 %edge_host, 0
  %edge_valid = and i1 %edge_known, %edge_local
  %edges = load i32, ptr %edges_left, align 4
  %edge_budget = icmp ne i32 %edges, 0
  %edge_continue = and i1 %edge_valid, %edge_budget
  br i1 %edge_continue, label %edge_resume, label %frame_yield
edge_resume:
  %edges_next = sub i32 %edges, 1
  store i32 %edges_next, ptr %edges_left, align 4
  br label %frame_lookup
frame_yield:
"""
    return ir.replace("\ndone:\n",routing)+"\ndeclare i32 @nk2_frame_host_boundary(i32,i32)\n"

def android_text_ir(output, stage, guest, batch=False):
    """Bind immutable guest addresses to a separately supplied, read-only local input."""
    sections = [s for s in guest.sections if s.name.startswith("__TEXT,") and s.size]
    lines = (output / f"{stage}.ll").read_text(encoding="ascii").splitlines()
    if not all(lines[i].startswith(f"@guest_ro{i} = private constant [{s.size} x i8]")
               for i,s in enumerate(sections)):
        raise ValueError("unexpected immutable section definitions")
    ir = "\n".join(lines[len(sections):])
    for i,s in enumerate(sections):
        pointer = f"ptr getelementptr (i8, ptr @nk2_context_text, i32 {s.address-0x1000})"
        ir = re.sub(rf"ptr @guest_ro{i}\b", pointer, ir)
    if re.search(r"@guest_ro\d+\b", ir): raise ValueError("unbound source data")
    if batch:
        ir=batch_frame_ir(ir)
        output=output/"batch"
        output.mkdir(exist_ok=True)
    path = output / "android.ll"
    path.write_text("@nk2_context_text = external hidden global [1859584 x i8]\n" + ir, encoding="ascii")
    return path


def android_text_object(output, stage, guest, batch=False, *, ndk=NDK, execute=run):
    path = android_text_ir(output, stage, guest, batch)
    obj = path.parent / f"{stage}-android.o"
    execute(ndk / "clang.exe", f"--target={TRIPLE}", "-O0" if stage in ("boot","frame") else "-O2",
        "-fPIC", "-Wno-override-module", "-c", path, "-o", obj)
    return obj


def android_object(stage, menu=False, play=False,batch=False):
    guest = image()
    output = EVIDENCE / ("play" if play else "menu" if menu else stage)
    original = EVIDENCE/stage
    obj = android_text_object(output, stage, guest,batch)
    if stage=="finish":
        print(sha256(obj),obj.name)
        return
    if stage == "boot":
        android_text_object(output/"thumb","thumb",guest)
    source = ((EVIDENCE/"boot" if stage in ("frontend","frame") else output)/"data.bin").read_bytes()
    if stage == "engine":
        # Resolved PiDisplay virtual slot, selector and personality. Other original
        # file-backed data is mapped before the application starts.
        cells = {0x1d17a0, 0x1d2e94, 0x1c7038}
    elif stage in ("config","frontend","boot","frame"):
        cells = {a & ~3 for a in json.loads((original/"saved-initial-reads.json").read_bytes())
                 if a < 0x1d5780}
        cells = {a for a in cells if guest.read_guest(a,4) != source[a-0x1c7000:a-0x1c7000+4]}
        if stage == "frontend":
            # The preceding configuration stage created the live objects in __data.
            cells = {a for a in cells if a in (0x1c7038,0x1c71dc)}
        if stage in ("boot","frame"):
            sections={"__DATA,__nl_symbol_ptr"}
            if stage=="frame": sections.update(("__DATA,__objc_selrefs","__DATA,__objc_classrefs"))
            cells = {a for a in cells if any(s.name in sections and
                     s.address<=a<s.address+s.size for s in guest.sections)}
    else:
        cells = {a & ~3 for mode in ("fresh","saved") for a in json.loads((CONTEXT/f"{mode}-initial-reads.json").read_bytes())}
    table = []
    for a in sorted(cells - {0x1d5780}):
        word = struct.unpack_from("<I",source,a-0x1c7000)[0]
        table.append(f"{{0x{a:x}, 0x{word:x}}},")
    (output/f"{stage}_cells.inc").write_text("\n".join(table)+"\n")
    if stage=="frame":
        reads=json.loads((original/"aarch64-replay.json").read_bytes())["launch_reads"]
        stack=(original/"launch-stack.bin").read_bytes()
        delegate=(original/"launch-delegate.bin").read_bytes()
        values=[]
        for address in sorted({a&~3 for a in reads}):
            data,base=(delegate,0x30011940) if address<0xfffffd00 else (stack,0xfffffd00)
            word=struct.unpack_from("<I",data,address-base)[0]
            values.append(f"{{0x{address:x},0x{word:x}}},")
        (output/"launch_cells.inc").write_text("\n".join(values)+"\n")
    symbols = {a:v[1].name for a,v in guest.indirect_bindings().items() if v[1]}
    imports = set(json.loads((output/"imports.json").read_bytes()).values())
    imports.update(a for a,v in symbols.items() if v == "___umodsi3")
    if stage in ("boot","frame"):
        imports.update(a for a in symbols if 0x19507c <= a < 0x195988)
    (output/f"{stage}_imports.inc").write_text("\n".join(f'case 0x{a:x}: return "{symbols[a]}";'
        for a in sorted(imports) if a in symbols)+"\n")
    print(sha256(obj),obj.name)


def compile_race_candidate():
    """Recompile the existing batch IR without touching the passing Android object."""
    source = EVIDENCE / "play/batch/android.ll"
    output = EVIDENCE / "performance/frame-dag-android.o"
    output.parent.mkdir(exist_ok=True)
    from tempfile import TemporaryDirectory
    with TemporaryDirectory(dir=output.parent) as work:
        candidate = Path(work)/output.name
        run(NDK/"clang.exe", f"--target={TRIPLE}", "-O0", "-fPIC", "-Wno-override-module",
            "-mllvm", "-global-isel=0", "-c", source, "-o", candidate)
        candidate.replace(output)
    print(sha256(output), output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--objdump", type=Path)
    parser.add_argument("--android", action="store_true")
    parser.add_argument("--engine", action="store_true")
    parser.add_argument("--config", action="store_true")
    parser.add_argument("--boot", action="store_true")
    parser.add_argument("--frontend", action="store_true")
    parser.add_argument("--finish", action="store_true")
    parser.add_argument("--frame", action="store_true")
    parser.add_argument("--menu", action="store_true")
    parser.add_argument("--play", action="store_true")
    parser.add_argument("--batch",action="store_true",help="Keep qualified in-game ARM transfers within the native frame function")
    parser.add_argument("--compile-race-candidate", action="store_true",
                        help="Compile the existing interactive batch IR with SelectionDAG into performance/")
    args = parser.parse_args()
    if args.compile_race_candidate:
        if any(value for name,value in vars(args).items() if name != "compile_race_candidate"):
            parser.error("--compile-race-candidate is a standalone operation")
        compile_race_candidate()
        parser.exit()
    stage = next((s for s in ("boot","frontend","config","engine","finish","frame") if getattr(args,s)), "context")
    if args.menu or args.play: stage="frame"
    if args.objdump: build(args.objdump,stage,args.menu or args.play,args.play,args.android)
    if args.batch and not (args.play and args.android): parser.error("--batch requires --play --android")
    if args.android: android_object(stage,args.menu or args.play,args.play,args.batch)
    if args.android and args.play and args.objdump:
        from build_boot_thumb import build as build_thumb
        build_thumb(args.objdump,PLAY_SIZE,EVIDENCE/"play/thumb","nk2_play_thumb_aot")
    if not args.objdump and not args.android: parser.error("Supply --objdump or --android")
