"""Compact the bounded dispatch indexes emitted by the 2.0 AOT lowerer."""

import argparse
from array import array
import hashlib
import json
import mmap
from pathlib import Path
import re


DEFINITION = re.compile(
    rb'^@(?P<name>(?:resume|return)_dispatch_index) = private unnamed_addr constant '
    rb'\[(?P<count>\d+) x i16\] \[\r?\n(?P<values>.*?)^\]', re.M | re.S,
)
VALUE = re.compile(rb'i16 (\d+)')
VAR = rb'%[\w.]+ '


def pages(values, shift):
    width = 1 << shift
    empty = bytes(width * values.itemsize)
    unique = {empty: 0}
    payload = [empty]
    directory = array('H')
    for start in range(0, len(values), width):
        page = values[start:start + width].tobytes().ljust(len(empty), b'\0')
        if page not in unique:
            unique[page] = len(payload)
            payload.append(page)
        directory.append(unique[page])
    return directory, payload


def make_constant(name, values):
    escaped = ''.join(f'\\{value:02X}' for value in values.tobytes())
    return (f'@{name} = private unnamed_addr constant '
            f'[{len(values) * 2} x i8] c"{escaped}", align 2').encode()


def edits_for_table(ir, definition, transform):
    name = definition['name']
    count = int(definition['count'])
    values = array('H', (int(v[1]) for v in VALUE.finditer(definition['values'])))
    cls = name.removesuffix(b'_index')
    uses = list(re.finditer(rb'@' + name + rb'\b', ir))
    if len(values) != count or len(uses) < 2 or (transform and len(uses) != 2):
        raise ValueError(f'Unexpected initializer or use count for {name!r}')

    # Require the emitter's unsigned range check, zero-hole destination, and typed load.
    lookup = re.compile(
        rb'(?P<bounds>  (?P<offset>%[\w.]+) = sub i32 (?P<pc>%[\w.]+), (?P<base>\d+)\r?\n'
        rb'  (?P<ok>%[\w.]+) = icmp ult i32 (?P=offset), ' + str(count).encode() + rb'\r?\n'
        rb'  br i1 (?P=ok), label %' + cls + rb'_lookup, label %bad_target\r?\n'
        + cls + rb'_lookup:\r?\n)'
        rb'  (?P<ptr>%[\w.]+) = getelementptr inbounds \[\d+ x i16\], ptr @' + name +
        rb', i32 0, i32 (?P=offset)\r?\n'
        rb'  (?P<id>%[\w.]+) = load i16, ptr (?P=ptr), align 2\r?\n'
        rb'(?=  (?P<extended>%[\w.]+) = zext i16 (?P=id) to i32\r?\n'
        rb'  ' + VAR + rb'= getelementptr inbounds \[(?P<targets>\d+) x ptr\], ptr @'
        + cls + rb'_destinations, i32 0, i32 (?P=extended))', re.M,
    )
    site = lookup.search(ir)
    sentinel = re.search(rb'^@' + cls + rb'_destinations = private (?:unnamed_addr )?constant '
                         rb'\[\d+ x ptr\] \[\s*ptr blockaddress\(@[^,]+, %bad_target\)', ir, re.M)
    if site is None or sentinel is None or not max(values) < int(site['targets']):
        raise ValueError(f'Unexpected bounds, destinations or sentinel for {name!r}')
    base = int(site['base'])
    if base + count > 2**32:
        raise ValueError('Wrapped dispatch domain')

    sizes = {}
    for shift in range(4, 12):
        directory, payload = pages(values, shift)
        sizes[shift] = len(directory) * 2 + sum(map(len, payload))
    shift = min(sizes, key=sizes.get)
    directory, payload = pages(values, shift)
    combined = array('H')
    combined.frombytes(b''.join(payload))

    # Reconstruct the complete dispatch domain from the serialized directory and pages.
    # Values outside it take the original unsigned check, with the original PC expression.
    width = 1 << shift
    raw = b''.join(payload)
    decoded = b''.join(raw[page * width * 2:(page + 1) * width * 2] for page in directory)
    if decoded[:count * 2] != values.tobytes() or any(decoded[count * 2:]):
        raise ValueError('Dispatch domain differs')
    for pc in {0, (base - 1) % 2**32, base, base + count - 1, (base + count) % 2**32,
               0xffffffff, 0xfffffff0, 0x30000000, 0x3000a000, 0x3000a004}:
        offset = (pc - base) % 2**32
        if (offset < count) != (base <= pc < base + count):
            raise ValueError('Dispatch domain bound differs')

    nonzero = [i for i, v in enumerate(values) if v]
    stride = 4 if all(i % 4 == 0 for i in nonzero) else 2 if all(i % 2 == 0 for i in nonzero) else 1
    gaps = sorted(((right - left) // stride - 1 for left, right in zip(nonzero, nonzero[1:])), reverse=True)
    span = (nonzero[-1] - nonzero[0]) // stride + 1 if nonzero else 0
    range_bytes = {parts: 2 * (span - sum(gaps[:parts - 1])) for parts in (1, 2, 4)}
    table = name.decode()
    report = dict(name=table, base=base, slots=count, targets=len(nonzero), holes=count-len(nonzero),
                  lookup_sites=len(uses)-1,
                  original_bytes=count * 2, destination_bytes=int(site['targets']) * 8,
                  dense_aligned_bytes=(count + stride - 1) // stride * 2,
                  split_aligned_bytes=range_bytes,
                  startup_pairs_bytes=len(nonzero) * 6, page_sizes=sizes, selected_shift=shift,
                  page_count=len(directory), unique_pages=len(payload),
                  output_bytes=sizes[shift] if transform else count * 2,
                  mapping_sha256=hashlib.sha256(values.tobytes()).hexdigest())
    if not transform:
        return [], report

    index = site['offset'].decode()
    dest_id = site['id'].decode()
    prefix = f'%{table}.compact'
    lookup_ir = f'''  {prefix}.page = lshr i32 {index}, {shift}
  {prefix}.low = and i32 {index}, {width - 1}
  {prefix}.directory.ptr = getelementptr inbounds [{len(directory)} x i16], ptr @{table}.directory, i32 0, i32 {prefix}.page
  {prefix}.page.id = load i16, ptr {prefix}.directory.ptr, align 2
  {prefix}.page.zext = zext i16 {prefix}.page.id to i32
  {prefix}.page.base = shl i32 {prefix}.page.zext, {shift}
  {prefix}.slot = or i32 {prefix}.page.base, {prefix}.low
  {prefix}.value.ptr = getelementptr inbounds [{len(combined)} x i16], ptr @{table}.pages, i32 0, i32 {prefix}.slot
  {dest_id} = load i16, ptr {prefix}.value.ptr, align 2
'''.encode()
    constants = b'\n'.join((make_constant(table + '.directory', directory),
                           make_constant(table + '.pages', combined)))
    return [(site.end('bounds'), site.end(), lookup_ir), (*definition.span(), constants)], report


def audit(source, output=None):
    with source.open('rb') as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as ir:
        edits, reports = [], []
        for match in DEFINITION.finditer(ir):
            changes, report = edits_for_table(ir, match, output is not None)
            edits.extend(changes)
            reports.append(report)
        if len(re.findall(rb'^@(?:resume|return)_dispatch_index =', ir, re.M)) != len(reports):
            raise ValueError(f'Unrecognized dispatch definition in {source}')
        if output is not None and edits:
            with output.open('xb') as writer:
                offset = 0
                for start, end, content in sorted(edits):
                    for block in range(offset, start, 4 * 1024 * 1024):
                        writer.write(ir[block:min(block + 4 * 1024 * 1024, start)])
                    writer.write(content)
                    offset = end
                for block in range(offset, len(ir), 4 * 1024 * 1024):
                    writer.write(ir[block:block + 4 * 1024 * 1024])
        return reports


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.input, args.output), indent=2))


if __name__ == '__main__':
    main()
