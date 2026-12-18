"""Replicate source edges before encoding cache levels smaller than one GPU block."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import struct
import tempfile

from build_pvrtc_atc import (
    COMPRESSONATOR, ConvertedLevel, acceptable, cache, decode_worker, hash_source,
    roundtrip_batch, sources,
)
from check_pvrtc_cache import check


def repair(args):
    check(args.cache, args.receipt, args.vfs, [])
    old = args.cache.read_bytes()
    receipt = json.loads(args.receipt.read_bytes())
    original = sources(args.vfs.read_bytes())
    entries = [record for record in receipt["entries"] if record["result"] == "accepted"]
    scene_records = {}
    for record in entries:
        chain = original[int(record["vfs_key"],16)]
        identity = hash_source(chain.base.data), chain.source_format, chain.base.width, chain.base.height
        scene_records[identity] = chain

    count, = struct.unpack_from("<I", old, 40)
    records = {}
    tiny = defaultdict(dict)
    fingerprints = {}
    with tempfile.TemporaryDirectory(dir=args.output.parent, prefix="subblock-") as root:
        scratch = Path(root)
        with decode_worker([args.decoder.resolve()], scratch) as decode:
            for i in range(count):
                fnv, source, width, height, target, levels, directory = struct.unpack_from("<Q6I", old, 48 + 32*i)
                chain = scene_records[fnv, source, width, height]
                previous = []
                for mip, level in enumerate(chain.levels):
                    signature, _, offset, size = struct.unpack_from("<Q3I", old, directory + 20*mip)
                    fingerprints[level] = signature
                    previous.append(ConvertedLevel(old[offset:offset + size], {}))
                    if min(level.width, level.height) < 4 and (source, level) not in tiny[target]:
                        tiny[target][source, level] = decode(source, level)
                records[chain] = target, previous

        replacements = {}
        for fmt, images in tiny.items():
            directory = scratch / f"{fmt:x}"
            directory.mkdir()
            replacements[fmt] = roundtrip_batch(args.encoder.resolve(), images, fmt, directory, edge_pad=True)
        qualified = {}
        audits = {}
        for chain, (fmt, levels) in records.items():
            failed = False
            changes = []
            for mip, level in enumerate(chain.levels):
                fixed = replacements.get(fmt, {}).get((chain.source_format, level))
                if fixed is None:
                    continue
                passes = acceptable(fixed.metrics, **receipt["thresholds"])
                changes.append({"mip": mip, "dimensions": [level.width, level.height],
                                "changed": fixed.blocks != levels[mip].blocks, "passes": passes,
                                "quality": fixed.metrics})
                levels[mip] = fixed
                failed |= not passes
            audits[chain] = changes
            if not failed:
                qualified[chain] = fmt, levels
    packed = cache(qualified, fingerprints)
    for entry in entries:
        chain = original[int(entry["vfs_key"],16)]
        entry["subblock_edge_replication"] = audits[chain]
        if chain not in qualified:
            entry.update(selected_gl_format=None, selected_bytes=0, result="subblock_quality")
    receipt["source_cache_sha256"] = receipt["cache_sha256"]
    receipt["cache_sha256"] = sha256(packed).hexdigest()
    receipt["subblock_edge_replication"] = True
    receipt["cache_chains"] = len(qualified)
    receipt["accepted_chains"] = sum(e["result"] == "accepted" for e in entries)
    receipt["accepted_levels"] = sum(e["mip_levels"] for e in entries if e["result"] == "accepted")
    receipt["outcomes"] = dict(Counter(e["result"] for e in receipt["entries"]))
    receipt["accepted_format_counts"] = dict(Counter(e["selected_gl_format"] for e in entries if e["result"] == "accepted"))
    receipt["logical_bytes_for_accepted_chains"] = {
        "rgba8": sum(e["rgba8_bytes"] for e in entries if e["result"] == "accepted"),
        "compressed": sum(e["selected_bytes"] for e in entries if e["result"] == "accepted"),
    }
    receipt["level"] = "Offline validation of unchanged cached blocks and edge-replicated sub-block mips."
    with args.output.open("xb") as output:
        output.write(packed)
    with args.output.with_suffix(".json").open("x", encoding="utf-8") as output:
        json.dump(receipt, output, indent=2)
        output.write("\n")
    print(f"{len(qualified)}/{count} chains retained, SHA-256 {receipt['cache_sha256']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cache", type=Path, required=True)
    parser.add_argument("--receipt", type=Path, required=True)
    parser.add_argument("--vfs", type=Path, required=True)
    parser.add_argument("--decoder", type=Path, required=True)
    parser.add_argument("--encoder", type=Path, default=COMPRESSONATOR)
    parser.add_argument("--output", type=Path, required=True)
    repair(parser.parse_args())


if __name__ == "__main__":
    main()
