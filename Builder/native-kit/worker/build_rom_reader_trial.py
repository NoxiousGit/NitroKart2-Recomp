"""Append an O2 ROM reader to the validated relocatable frame object for a separate Galaxy A/B."""
import hashlib
import json
import mmap
import os
from pathlib import Path
import re
import struct
import tempfile

from builder_support20 import run
from build_manager_aot import EVIDENCE, NDK, TRIPLE


BASELINE="2ca473cf0c08446b887fa9f57375e5b547c5d16dd38e12b35d2b0f1ab7d1a4a1"
WORK=EVIDENCE/"performance"
PLAY=EVIDENCE/"play"


def excerpt(path):
    with path.open("rb") as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as ir:
        def section(start, end):
            begin = ir.find(start)
            finish = ir.find(end, begin)
            if begin < 0 or finish < 0:
                raise ValueError("Unrecognized reader IR")
            return ir[begin:finish + len(end)].replace(b"\r", b"")

        context = section(b"@nk2_context_text = ", b"\n")
        table = section(b"@guest_ro_index4 = ", b"\n]")
        function = section(b"define internal { i32, i1 } @guest_read_ro4(", b"\n}")
    ranges = re.findall(
        rb"\{ i32 (\d+), i32 (\d+), i32 (\d+), ptr getelementptr \(i8, ptr @nk2_context_text, i32 (\d+)\)", table)
    intervals = [tuple(map(int, row)) for row in ranges]
    if len(intervals) != 5:
        raise ValueError("Expected the five original ROM ranges")
    return b"\n".join((context, table, function.replace(b"define internal ", b"define ", 1))), intervals


def layout(data):
    if data[:6]!=b"\x7fELF\x02\x01" or struct.unpack_from("<HH",data,16)!=(1,183):
        raise ValueError("Expected a relocatable AArch64 ELF")
    shoff,=struct.unpack_from("<Q",data,40)
    step,count=struct.unpack_from("<HH",data,58)
    sections=[struct.unpack_from("<IIQQQQIIQQ",data,shoff+i*step) for i in range(count)]
    symbols={}
    for _,kind,_,_,offset,size,link,_,_,stride in sections:
        if kind!=2: continue
        strings=sections[link][4]
        for pos in range(offset,offset+size,stride):
            key,_,_,section,address,length=struct.unpack_from("<IBBHQQ",data,pos)
            start=strings+key
            symbols[bytes(data[start:data.index(b"\0",start)])]=(section,address,length)
    return sections,symbols


def build():
    original=(WORK/"frame-div-android.o").read_bytes()
    if hashlib.sha256(original).hexdigest()!=BASELINE:
        raise ValueError("Input frame object differs from the verified division candidate")
    return append_reader(WORK/"frame-div-android.o", WORK/"frame-div-rom4-android.o", original)


def append_reader(source, destination, original=None, *, base_ir=PLAY / "batch/android.ll",
                  ndk=NDK, execute=run):
    if original is None:
        original = source.read_bytes()
    baseline_digest = hashlib.sha256(original).hexdigest()
    ir,_=excerpt(base_ir)
    ir=ir.replace(b"define { i32, i1 } @guest_read_ro4(",b"define hidden { i32, i1 } @nk2_trial_read_ro4(")
    if ir.count(b"define hidden { i32, i1 } @nk2_trial_read_ro4(")!=1: raise ValueError("Missing new entry")
    old_sh,old_syms=layout(original)
    old_text=old_sh[old_syms[b"guest_read_ro4"][0]]
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        tmp=Path(tmp)
        ll=tmp/"reader.ll"
        additional=tmp/"reader.o"
        combined=tmp/"frame-and-reader.o"
        ll.write_bytes(ir)
        execute(ndk/"clang.exe", f"--target={TRIPLE}", "-O2", "-fPIC", "-fno-function-sections",
                "-Wno-override-module", "-c", ll, "-o", additional)
        execute(ndk/"ld.lld.exe", "-r", source, additional, "-o", combined)
        obj=bytearray(combined.read_bytes())
        sections,symbols=layout(obj)
        old_section,entry,old_size=symbols[b"guest_read_ro4"]
        new_section,target,new_size=symbols[b"nk2_trial_read_ro4"]
        if old_section!=new_section or (entry,old_size)!=old_syms[b"guest_read_ro4"][1:]:
            raise ValueError("The partial link moved the original helper")
        text=sections[old_section]
        if memoryview(obj)[text[4]:text[4]+old_text[5]]!=memoryview(original)[old_text[4]:old_text[4]+old_text[5]]:
            raise ValueError("The partial link changed original machine code")
        if target<old_text[5] or not new_size or target+new_size>text[5]:
            raise ValueError("Appended reader outside the expected region")
        delta=target-entry
        if delta%4 or not 0<delta<1<<27: raise ValueError("AArch64 B displacement out of range")
        for sec in sections:
            if sec[1]==4 and sec[7]==old_section:
                if any(struct.unpack_from("<Q",obj,i)[0]==entry for i in range(sec[4],sec[4]+sec[5],sec[9])):
                    raise ValueError("The final linker would overwrite the trampoline")
        offset=text[4]+entry
        saved=bytes(obj[offset:offset+4])
        if saved!=bytes.fromhex("ff0301d1"):
            raise ValueError("Unexpected original reader prologue")
        struct.pack_into("<I",obj,offset,0x14000000|(delta//4))
        with combined.open("r+b") as result:
            result.seek(offset)
            result.write(obj[offset:offset+4])
        os.replace(combined,destination)
    return {"baseline_sha256":baseline_digest,"object":destination.name,"object_sha256":hashlib.sha256(obj).hexdigest(),
            "bytes":len(obj),"original_text_bytes":old_text[5],"appended_entry":hex(target),
            "appended_function_bytes":new_size,"original_reader_entry":hex(entry),"original_reader_size":old_size,
            "original_instruction":saved.hex(),"branch_instruction":bytes(obj[offset:offset+4]).hex()}


if __name__=="__main__":
    print(json.dumps(build(),indent=2))
