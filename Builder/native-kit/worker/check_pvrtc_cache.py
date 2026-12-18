"""Audit a local v2 texture cache and optionally map observed PVRTC transfers."""

import argparse
from collections import Counter, defaultdict
from hashlib import sha256
import json
from pathlib import Path
import re
import struct

from build_pvrtc_atc import ALPHA_CODECS, CODECS, VOLUME_SHA256, hash_source, sources
from inventory_manager_textures import ROOT


UPLOAD = re.compile(r"pvrtc_submit=(\d+) format=([0-9a-f]+) level=(\d+) size=(\d+)x(\d+) "
                    r"source_bytes=(\d+) software=(\d+) us=(\d+) frame=(\d+)(?: atc=(\d+))?")


def check(cache_path, proof_path, vfs_path, traces):
    cache = cache_path.read_bytes()
    proof = json.loads(proof_path.read_bytes())
    digest = sha256(cache).hexdigest()
    magic, volume_hash, count, stride = struct.unpack_from("<8s32sII", cache)
    if (magic != b"NK2ATC2\0" or volume_hash.hex() != VOLUME_SHA256 or stride != 32 or
            digest != proof["cache_sha256"] or count != proof["cache_chains"] or not 0 < count <= 294):
        raise ValueError("Cache/header/offline proof disagreement")

    original = sources(vfs_path.read_bytes())
    recorded = {int(entry["vfs_key"], 16): entry for entry in proof["entries"] if entry["result"] == "accepted"}
    by_base = defaultdict(set)
    formats = Counter()
    for key, entry in recorded.items():
        chain = original[key]
        base = chain.base
        identity = hash_source(base.data), chain.source_format, base.width, base.height
        by_base[identity].add((chain, int(entry["selected_gl_format"], 16)))
    if len(by_base) != count:
        raise ValueError("Incorrect deduplication of accepted original chains")

    directories = []
    directory = 48 + count * 32
    previous = None
    for index in range(count):
        fnv, source, width, height, target, mip_count, offset = struct.unpack_from("<Q6I", cache, 48 + index*32)
        identity = fnv, source, width, height
        candidates = by_base.get(identity, set())
        if (len(candidates) != 1 or (previous is not None and identity <= previous) or
                offset != directory or target not in CODECS):
            raise ValueError(f"Invalid cache chain {index}")
        ((chain, expected_target),) = candidates
        if target != expected_target or mip_count != len(chain.levels):
            raise ValueError(f"Changed target or mip topology at cache chain {index}")
        directories.append((directory, chain, target))
        formats[f"{target:04x}"] += 1
        directory += mip_count * 20
        previous = identity

    cursor = directory
    resident = Counter()
    for start, chain, target in directories:
        for index, level in enumerate(chain.levels):
            fingerprint, source_bytes, offset, size = struct.unpack_from("<Q3I", cache, start + index*20)
            block_bytes = 16 if target in ALPHA_CODECS else 8
            expected = ((level.width + 3) // 4) * ((level.height + 3) // 4) * block_bytes
            if (fingerprint != hash_source(level.data) or source_bytes != len(level.data) or
                    offset != cursor or size != expected or cursor + size > len(cache)):
                raise ValueError(f"Invalid cached level at byte {start + index * 20}")
            resident[f"{target:04x}"] += size
            cursor += size
    if cursor != len(cache):
        raise ValueError("Unexpected bytes after cached payloads")

    candidates = defaultdict(set)
    for key, chain in original.items():
        for index, level in enumerate(chain.levels):
            identity = hash_source(level.data), chain.source_format, index, level.width, level.height, len(level.data)
            candidates[identity].add(key)
    observed = []
    for log in traces:
        raw = log.read_bytes()
        submissions = Counter()
        unique = defaultdict(set)
        for row in UPLOAD.finditer(raw.decode("utf-8-sig", errors="replace")):
            fields = [int(value, 16 if index == 1 else 10) for index, value in enumerate(row.groups()) if value is not None]
            identity = tuple(fields[:6])
            keys = candidates.get(identity, set())
            possible = any(key in recorded for key in keys)
            category = "cache_candidate" if possible else "original_only" if keys else "no_top_level_match"
            submissions[category] += 1
            unique[category].add(identity)
            if len(fields) == 10 and fields[9]:
                submissions["observed_atc_or_etc1"] += 1
        observed.append({"log": log.name, "sha256": sha256(raw).hexdigest(), "submissions": dict(submissions),
                         "distinct_uploads": {key: len(values) for key, values in unique.items()}})
    return {"cache_sha256": digest, "cache_chains": count, "cache_distinct_format_counts": dict(formats),
            "encoded_payload_bytes_by_format": dict(resident), "cache_bytes": len(cache), "trace_checks": observed,
            "scope": "Host topology check. A candidate match in a trace is not evidence of compressed GPU residency."}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cache", type=Path)
    parser.add_argument("proof", type=Path)
    parser.add_argument("--vfs", type=Path, default=ROOT / "out/fuse-private-bundle/data.vfs")
    parser.add_argument("--trace", type=Path, action="append", default=[])
    args = parser.parse_args()
    print(json.dumps(check(args.cache, args.proof, args.vfs, args.trace), indent=2))
