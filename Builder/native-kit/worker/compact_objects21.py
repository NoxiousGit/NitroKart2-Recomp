"""Compile paged dispatch indexes from freshly qualified 2.0 AOT IR."""
import json
from pathlib import Path

from builder_support20 import sha256
from compact_dispatch21 import audit


def compile_compact(generated, profile, ndk, work, execute):
    work.mkdir(parents=True, exist_ok=False)
    replacements, inventory = {}, {}
    for member, expected in profile['object_sha256'].items():
        original = generated / member
        if sha256(original) != expected:
            raise ValueError(f'Unqualified AOT input: {member}')
        if member.startswith('frame/') or member == 'core/finish/finish-android.o':
            continue
        if member == 'companions/wheel-graphics-options-android.o':
            ir = generated / 'companions/graphics-options.ll'
        elif member == 'cold/cold-android.o':
            ir = generated / 'cold/cold.ll'
        elif member == 'display/display.o':
            ir = generated / 'display/display.ll'
        else:
            ir = original.parent / 'android.ll'
        compact_ir = (work / member.replace('/', '_')).with_suffix('.ll')
        tables = audit(ir, compact_ir)
        if not tables:
            continue
        obj = work / member.replace('/', '_')
        optimization = '-O1' if member.startswith('cold/') else '-O0' if member.startswith('core/boot/') else '-O2'
        execute(ndk / 'clang.exe', '--target=aarch64-linux-android26', optimization, '-fPIC',
                '-Wno-override-module', '-c', compact_ir, '-o', obj)
        replacements[member] = obj
        inventory[member] = {'original_sha256': expected, 'compact_sha256': sha256(obj), 'tables': tables}
    (work / 'tables.json').write_text(json.dumps(inventory, indent=2) + '\n', encoding='utf-8')
    return replacements
