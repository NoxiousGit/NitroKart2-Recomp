"""Build a private GPU cache from independently verified local PVRTC mip chains.

Build the host decoder with a C++17 compiler. For example, from the repo in WSL:
  c++ -std=c++17 -O2 tools/decode_pvrtc.cpp android/fuse_pvrtc.cpp \
      third_party/powervr/PVRTDecompress.cpp -o out/decode_pvrtc

When running this script via Windows Python, add --decoder-wsl to run that Linux binary.
"""

import argparse
from collections import Counter, defaultdict
from contextlib import contextmanager
from dataclasses import dataclass
from hashlib import sha256
import json
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import time
from zipfile import ZipFile
import zlib

from PIL import Image, ImageChops, ImageStat

from builder_support20 import PROFILE, sha256 as file_sha256
from inventory_manager_textures import PVR2_HEADER, RESOURCE, ROOT, VOLUME_SHA256


COMPRESSONATOR = ROOT.parent / "Shared/Compressonator-4.5.52/compressonatorcli.exe"
ATC_RGB, ATC_RGBA, ATC_RGBA_EXPLICIT, ETC1_RGB = 0x8C92, 0x87EE, 0x8C93, 0x8D64
PVRTC_RGB, PVRTC_RGBA = 0x8C00, 0x8C02
GL_RGB, GL_RGBA = 0x1907, 0x1908
KTX_IDENTIFIER = bytes.fromhex("ab4b5458203131bb0d0a1a0a")
CACHE_HEADER = struct.Struct("<8s32sII")
CHAIN_RECORD = struct.Struct("<Q6I")
LEVEL_RECORD = struct.Struct("<Q3I")
LEGACY_RECORD = struct.Struct("<Q8I")
CODECS = {ATC_RGB: "ATC_RGB", ATC_RGBA: "ATC_RGBA_Interpolated",
          ATC_RGBA_EXPLICIT: "ATC_RGBA_Explicit", ETC1_RGB: "ETC_RGB"}
ALPHA_CODECS = (ATC_RGBA, ATC_RGBA_EXPLICIT)


@dataclass(frozen=True)
class Level:
    width: int
    height: int
    data: bytes

    @property
    def rgba_bytes(self):
        return self.width * self.height * 4


@dataclass(frozen=True)
class Chain:
    source_format: int
    levels: tuple[Level, ...]

    @property
    def base(self):
        return self.levels[0]


@dataclass(frozen=True)
class ConvertedLevel:
    blocks: bytes
    metrics: dict


def hash_source(data):
    value = 14695981039346656037
    for byte in data:
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return value


def sources(volume):
    if volume[:4] != b"FUFS" or sha256(volume).hexdigest() != VOLUME_SHA256:
        raise ValueError("Expected the verified local Nitro Kart 2 1.0.5 volume")
    count, = struct.unpack_from("<I", volume, 8)
    found = {}
    for offset, key, size in RESOURCE.iter_unpack(volume[12:12 + count * RESOURCE.size]):
        if not size or offset + size > len(volume):
            raise ValueError(f"Invalid resource identity {key:08x}")
        raw = memoryview(volume)[offset:offset + size]
        packed = raw[:4] == b"PLZP"
        head = (zlib.decompressobj().decompress(raw[12:], PVR2_HEADER.size) if packed
                else raw[:PVR2_HEADER.size])
        if len(head) != PVR2_HEADER.size or head[44:48] != b"PVR!":
            continue
        header, h, w, mips, flags, length, bpp, _, _, _, alpha, _, surfaces = PVR2_HEADER.unpack(head)
        if flags & 255 != 0x19:
            continue
        if (key in found or header != PVR2_HEADER.size or bpp != 4 or surfaces != 1 or
                not 1 <= min(w, h) <= max(w, h) <= 4096 or w & (w - 1) or h & (h - 1) or
                mips >= max(w, h).bit_length()):
            raise ValueError(f"Invalid PVRTC1 4 bpp header {key:08x}")
        if packed:
            expanded, compressed_bytes = struct.unpack_from("<II", raw, 4)
            if compressed_bytes != len(raw) - 12 or expanded != header + length:
                raise ValueError(f"Invalid packed bounds for resource {key:08x}")
            inflater = zlib.decompressobj()
            data = inflater.decompress(raw[12:], expanded + 1)
            if not inflater.eof or inflater.unused_data:
                raise ValueError(f"Invalid packed data for resource {key:08x}")
        else:
            data = raw
        if len(data) != header + length:
            raise ValueError(f"Invalid PVRTC payload size for resource {key:08x}")
        levels = []
        cursor = header
        for mip in range(mips + 1):
            width, height = max(1, w >> mip), max(1, h >> mip)
            level_bytes = max(8, width) * max(8, height) // 2
            levels.append(Level(width, height, bytes(data[cursor:cursor + level_bytes])))
            cursor += level_bytes
        if cursor != len(data):
            raise ValueError(f"Invalid PVRTC mip sizes for resource {key:08x}")
        found[key] = Chain(PVRTC_RGBA if alpha else PVRTC_RGB, tuple(levels))
    return found


def run(command, workdir, timeout=180):
    result = subprocess.run([str(arg) for arg in command], cwd=workdir, capture_output=True, timeout=timeout)
    if result.returncode:
        detail = (result.stderr or result.stdout).decode("utf-8", errors="replace")[-3000:]
        raise RuntimeError(f"{command[0]} exited with {result.returncode}: {detail}")
    return result.stdout


@contextmanager
def decode_worker(command, workdir):
    process = subprocess.Popen([str(arg) for arg in (*command, "--batch")], cwd=workdir,
                               stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        def decode(source_format, level):
            process.stdin.write(struct.pack("<2I", level.width, level.height))
            process.stdin.write(level.data)
            process.stdin.flush()
            raw = process.stdout.read(level.rgba_bytes)
            if len(raw) != level.rgba_bytes:
                raise ValueError("PowerVR decoder returned an incomplete RGBA8 level")
            image = Image.frombytes("RGBA", (level.width, level.height), raw)
            if source_format == PVRTC_RGB:
                image.putalpha(255)
            return image

        yield decode
        process.stdin.close()
        if process.wait(timeout=10):
            raise ValueError(process.stderr.read().decode("utf-8", errors="replace"))
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        for stream in (process.stdin, process.stdout, process.stderr):
            stream.close()


def ktx_payload(ktx, width, height, format_id):
    if len(ktx) < 68:
        raise ValueError("Truncated ATC KTX1")
    header = struct.unpack_from("<12s13I", ktx)
    base = header[6]
    # The pinned CLI marks both opaque codecs' base format as GL_RGBA.
    # RGB/alpha fidelity is tested on the actual decoded pixels below.
    if format_id not in ALPHA_CODECS and base == GL_RGBA:
        base = GL_RGB
    expected_base = GL_RGBA if format_id in ALPHA_CODECS else GL_RGB
    expected = (KTX_IDENTIFIER, 0x04030201, 0, 1, 0, format_id, expected_base, width, height, 0, 0, 1, 1)
    if (*header[:6], base, *header[7:13]) != expected:
        raise ValueError(f"Unexpected KTX1 fields for {CODECS[format_id]} {width}×{height}: {header[1:]}")
    offset = 64 + header[13]
    blocks_x, blocks_y = (width + 3) // 4, (height + 3) // 4
    expected_bytes = blocks_x * blocks_y * (16 if format_id in ALPHA_CODECS else 8)
    if len(ktx) != offset + 4 + expected_bytes or struct.unpack_from("<I", ktx, offset)[0] != expected_bytes:
        raise ValueError("Incorrect ATC level size or trailing bytes")
    return ktx[offset + 4:]


def roundtrip_batch(encoder, images, format_id, workdir, *, edge_pad=False):
    # The pinned KTX decoder's directory mode runs out of file handles around
    # the 510th input on Windows. Keep each child below the observed limit.
    result = {}
    entries = list(images.items())
    for start in range(0, len(entries), 128):
        batch = entries[start:start + 128]
        with tempfile.TemporaryDirectory(dir=workdir, prefix="batch-") as scratch:
            result.update(roundtrip_group(encoder, batch, format_id, Path(scratch), edge_pad=edge_pad))
    return result


def pad_block(image):
    width, height = image.size
    padded = Image.new(image.mode, (max(4, width), max(4, height)))
    padded.paste(image)
    if width < 4:
        padded.paste(image.crop((width - 1, 0, width, height)).resize((4 - width, height)), (width, 0))
    if height < 4:
        padded.paste(padded.crop((0, height - 1, padded.width, height)).resize((padded.width, 4 - height)),
                     (0, height))
    return padded


def roundtrip_group(encoder, images, format_id, workdir, *, edge_pad=False):
    # Same codec settings as the NitroKart3D pack builder, with each authored
    # mip encoded independently by the CLI's directory mode.
    source, compressed, decoded = (workdir / name for name in ("source", "encoded", "decoded"))
    for directory in (source, compressed, decoded):
        directory.mkdir(parents=True)
    for index, (_, image) in enumerate(images):
        encoded_image = image if format_id in ALPHA_CODECS else image.convert("RGB")
        if edge_pad:
            encoded_image = pad_block(encoded_image)
        encoded_image.save(source / f"{index:04d}.png", compress_level=1)
    options = ["-Quality", "1.0", "-NumThreads", "1", "-nomipmap", "-noprogress"]
    run([encoder, "-fd", CODECS[format_id], *options, "-ff", "PNG", "-fx", "KTX", source, compressed], workdir, 1800)
    run([encoder, "-noprogress", "-ff", "KTX", "-fx", "PNG", compressed, decoded], workdir, 1800)
    result = {}
    for index, (key, image) in enumerate(images):
        encoded_size = tuple(max(4, side) for side in image.size) if edge_pad else image.size
        blocks = ktx_payload((compressed / f"{index:04d}.ktx").read_bytes(), *encoded_size, format_id)
        with Image.open(decoded / f"{index:04d}.png") as roundtrip:
            if roundtrip.size != encoded_size:
                raise ValueError("CPU codec returned incorrect dimensions")
            visible = roundtrip.convert("RGBA").crop((0, 0, *image.size)) if edge_pad else roundtrip.convert("RGBA")
            result[key] = ConvertedLevel(blocks, compare(image, visible))
    return result


def difference(rgb_source, rgb_target, mask=None):
    error = ImageChops.difference(rgb_source, rgb_target)
    stats = ImageStat.Stat(error, mask)
    count = sum(stats.count)
    mse = sum(stats.sum2) / count if count else 0
    if mask is not None:
        error = Image.composite(error, Image.new("RGB", error.size), mask)
    return {
        "psnr_db": 10 * math.log10(255 ** 2 / mse) if mse else None,
        "max_channel_error": max(end for _, end in error.getextrema()),
    }


def compare(original, reconstructed):
    alpha = original.getchannel("A")
    decoded_alpha = reconstructed.getchannel("A")
    alpha_error = ImageChops.difference(alpha, decoded_alpha)
    endpoint_mask = alpha.point(lambda value: 255 if value in (0, 255) else 0)
    coverage = ImageChops.difference(alpha.point(lambda value: 255 if value >= 128 else 0),
                                     decoded_alpha.point(lambda value: 255 if value >= 128 else 0))
    rgb = {"visible": difference(original.convert("RGB"), reconstructed.convert("RGB"),
                                 alpha.point(lambda value: 255 if value else 0))}
    for name, gray in (("black", 0), ("white", 255)):
        background = Image.new("RGBA", original.size, (gray, gray, gray, 255))
        rgb[name] = difference(Image.alpha_composite(background, original).convert("RGB"),
                               Image.alpha_composite(background, reconstructed).convert("RGB"))
    return {"alpha_range": alpha.getextrema(), "max_alpha_error": alpha_error.getextrema()[1],
            "exact_transparency_endpoints": ImageChops.multiply(alpha_error, endpoint_mask).getextrema()[1] == 0,
            "same_half_alpha_coverage": coverage.getextrema()[1] == 0, "rgb": rgb}


def acceptable(metrics, min_psnr, max_rgb_error, max_alpha_error):
    return (metrics["max_alpha_error"] <= max_alpha_error and metrics["exact_transparency_endpoints"] and
            metrics["same_half_alpha_coverage"] and
            all((row["psnr_db"] is None or row["psnr_db"] >= min_psnr) and
                row["max_channel_error"] <= max_rgb_error for row in metrics["rgb"].values()))


def base_key(chain, fingerprints):
    base = chain.base
    return fingerprints[base], chain.source_format, base.width, base.height, len(base.data)


def cache(records, fingerprints, *, legacy=False):
    ordered = sorted(records, key=lambda chain: base_key(chain, fingerprints))
    if len({base_key(chain, fingerprints) for chain in ordered}) != len(ordered):
        raise ValueError("Ambiguous original PVRTC cache identity")
    record_size = LEGACY_RECORD.size if legacy else CHAIN_RECORD.size
    magic = b"NK2ATC1\0" if legacy else b"NK2ATC2\0"
    table = bytearray(CACHE_HEADER.pack(magic, bytes.fromhex(VOLUME_SHA256), len(ordered), record_size))
    directory = bytearray()
    payloads = []
    records_end = CACHE_HEADER.size + len(ordered) * record_size
    offset = records_end + (0 if legacy else sum(len(chain.levels) for chain in ordered) * LEVEL_RECORD.size)
    for chain in ordered:
        target, levels = records[chain]
        base_hash, src_format, width, height, src_bytes = base_key(chain, fingerprints)
        if legacy:
            if len(levels) != 1 or width != 1024 or height != 1024 or target == ETC1_RGB:
                raise ValueError("Legacy APKs require single-level 1024×1024 ATC textures")
            table.extend(LEGACY_RECORD.pack(base_hash, 0, width, height, src_format, src_bytes,
                                            target, offset, len(levels[0].blocks)))
        else:
            table.extend(CHAIN_RECORD.pack(base_hash, src_format, width, height, target,
                                           len(levels), records_end + len(directory)))
        for level, converted in zip(chain.levels, levels, strict=True):
            blocks = converted.blocks
            if not legacy:
                directory.extend(LEVEL_RECORD.pack(fingerprints[level], len(level.data), offset, len(blocks)))
            payloads.append(blocks)
            offset += len(blocks)
    return b"".join((table, directory, *payloads))


def convert(encoder, decoder_command, selected, thresholds, opaque_codec, scratch, explicit_alpha=False,
            edge_pad=False):
    images = {}
    seen = list(dict.fromkeys(selected))
    opacity = {}
    with decode_worker(decoder_command, scratch) as decode:
        for chain in seen:
            for level in chain.levels:
                identity = chain.source_format, level
                if identity not in images:
                    images[identity] = decode(*identity)
            opacity[chain] = all(images[chain.source_format, level].getchannel("A").getextrema() == (255, 255)
                                 for level in chain.levels)
    print(f"Decoded {len(images)} distinct source levels", flush=True)
    chosen, attempts = {}, defaultdict(dict)
    original_candidates = {}
    encoded_level_counts = {}
    targets = (ATC_RGB, ATC_RGBA, ATC_RGBA_EXPLICIT, ETC1_RGB) if explicit_alpha else (ATC_RGB, ATC_RGBA, ETC1_RGB)
    for target in targets:
        if (target == ATC_RGB and opaque_codec == "etc1") or (target == ETC1_RGB and opaque_codec == "atc"):
            continue
        chains = [chain for chain in seen if chain not in chosen and opacity[chain] == (target not in ALPHA_CODECS)]
        identities = dict.fromkeys((chain.source_format, level) for chain in chains for level in chain.levels)
        print(f"{CODECS[target]} on {len(identities)} distinct levels across {len(chains)} chains", flush=True)
        (scratch / CODECS[target]).mkdir()
        converted = roundtrip_batch(encoder, {identity: images[identity] for identity in identities},
                                    target, scratch / CODECS[target])
        encoded_level_counts[CODECS[target]] = len(converted)
        for chain in chains:
            levels = tuple(converted[chain.source_format, level] for level in chain.levels)
            bytes_total = sum(len(level.blocks) for level in levels)
            failed = [i for i, level in enumerate(levels) if not acceptable(level.metrics, **thresholds)]
            passes = not failed and bytes_total < sum(level.rgba_bytes for level in chain.levels)
            attempts[chain][target] = {"passes": passes, "bytes": bytes_total, "levels_rejected": failed,
                                       "quality": [level.metrics for level in levels]}
            if passes:
                chosen[chain] = (target, levels)
            elif edge_pad and failed and all(min(chain.levels[i].width, chain.levels[i].height) < 4 for i in failed):
                original_candidates.setdefault(target, {})[chain] = levels
    for target, candidates in original_candidates.items():
        chains = [chain for chain in candidates if chain not in chosen]
        if not chains:
            continue
        identities = dict.fromkeys((chain.source_format, chain.levels[i]) for chain in chains
                                   for i in attempts[chain][target]["levels_rejected"])
        directory = scratch / (CODECS[target] + "-edge-pad")
        directory.mkdir()
        converted = roundtrip_batch(encoder, {identity: images[identity] for identity in identities}, target,
                                    directory, edge_pad=True)
        encoded_level_counts[directory.name] = len(converted)
        for chain in chains:
            original = attempts[chain][target]
            levels = tuple(converted[chain.source_format, level] if i in original["levels_rejected"]
                           else candidates[chain][i] for i, level in enumerate(chain.levels))
            failed = [i for i, level in enumerate(levels) if not acceptable(level.metrics, **thresholds)]
            size = sum(len(level.blocks) for level in levels)
            passes = not failed and size < sum(level.rgba_bytes for level in chain.levels)
            original["edge_pad_retry"] = {"passes": passes, "bytes": size, "levels_rejected": failed,
                                          "quality": [level.metrics for level in levels]}
            if passes:
                chosen[chain] = (target, levels)
    return chosen, attempts, len(images), encoded_level_counts


def report_entries(selected, rejected, chosen, attempts, fingerprints):
    entries = []
    for key, chain in sorted(selected.items()):
        width, height = chain.base.width, chain.base.height
        result = chosen.get(chain)
        trial = next(iter(attempts.get(chain, {}).values()), None)
        requires_alpha = any(row["alpha_range"] != (255, 255) for row in trial["quality"]) if trial else None
        entries.append({
            "vfs_key": f"{key:08x}", "width": width, "height": height, "mip_levels": len(chain.levels),
            "source_gl_format": f"{chain.source_format:04x}",
            "requires_alpha": requires_alpha,
            "source_sha256": sha256(b"".join(level.data for level in chain.levels)).hexdigest(),
            "source_bytes": sum(len(level.data) for level in chain.levels),
            "source_levels": [{"width": level.width, "height": level.height,
                               "bytes": len(level.data), "fnv1a64": f"{fingerprints[level]:016x}"}
                              for level in chain.levels],
            "rgba8_bytes": sum(level.rgba_bytes for level in chain.levels),
            "selected_gl_format": f"{result[0]:04x}" if result else None,
            "selected_bytes": sum(len(level.blocks) for level in result[1]) if result else 0,
            "result": "accepted" if result else "ambiguous_base" if chain in rejected else "quality_or_size",
            "attempts": {CODECS[target]: data for target, data in attempts.get(chain, {}).items()},
        })
    return entries


def resource_key(argument):
    try:
        value = int(argument, 16)
    except ValueError as error:
        raise argparse.ArgumentTypeError("Expected a hexadecimal VFS key") from error
    if not 0 <= value < 1 << 32:
        raise argparse.ArgumentTypeError("VFS keys must fit uint32")
    return value


def source_volume(ipa, vfs):
    if ipa is None:
        return vfs.read_bytes(), None
    profile = dict(line.split("=", 1) for line in PROFILE.read_text(encoding="ascii").splitlines())
    digest = file_sha256(ipa)
    if digest != profile["sha256"] or ipa.stat().st_size != int(profile["size"]):
        raise ValueError("IPA differs from the verified local 1.0.5 input")
    with ZipFile(ipa) as archive:
        return archive.read("Payload/CBNK2.app/data.vfs"), digest


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    inputs = parser.add_mutually_exclusive_group()
    inputs.add_argument("--vfs", type=Path, default=ROOT / "out/fuse-private-bundle/data.vfs")
    inputs.add_argument("--ipa", type=Path, help="Read the verified volume directly from the original local IPA")
    parser.add_argument("--decoder", required=True, type=Path)
    parser.add_argument("--decoder-wsl", action="store_true")
    parser.add_argument("--encoder", type=Path, default=COMPRESSONATOR)
    parser.add_argument("--allow", action="append", type=resource_key, metavar="VFS_HEX_KEY",
                        help="Select a qualification subset; default covers every PVRTC1 4 bpp PVR")
    parser.add_argument("--opaque-codec", choices=("auto", "atc", "etc1"), default="auto",
                        help="Auto prefers ATC and tries ETC1 only for opaque chains that fail the ATC limits")
    parser.add_argument("--legacy-v1", action="store_true", help="Reproduce the single-level 0.56 experiment")
    parser.add_argument("--explicit-alpha", action="store_true",
                        help="Try ATC explicit alpha on chains that fail ATC interpolated alpha")
    parser.add_argument("--edge-pad", action="store_true",
                        help="Retry rejected sub-block mip levels with replicated edge texels outside the original image")
    parser.add_argument("--min-psnr", type=float, default=35.0)
    parser.add_argument("--max-rgb-error", type=int, default=32)
    parser.add_argument("--max-alpha-error", type=int, default=4)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    if (not math.isfinite(args.min_psnr) or args.min_psnr <= 0 or not 0 <= args.max_rgb_error <= 255 or
            not 0 <= args.max_alpha_error <= 255):
        parser.error("quality limits require positive PSNR and channel errors between 0 and 255")
    output = args.output.resolve()
    report = output.with_suffix(".json")
    if report == output:
        parser.error("--output must name a binary cache, usually pvrtc-atc.bin")
    if output.exists() or report.exists():
        parser.error("output or report already exists")
    if args.legacy_v1 and not args.allow:
        parser.error("--legacy-v1 needs a single-level --allow subset")
    if args.legacy_v1 and args.explicit_alpha:
        parser.error("--explicit-alpha requires the mip-chain cache")
    volume, ipa_digest = source_volume(args.ipa, args.vfs)
    original = sources(volume)
    del volume
    desired = set(args.allow or original)
    missing = desired - original.keys()
    if missing:
        parser.error("Unknown PVRTC resource(s): " + ", ".join(f"{key:08x}" for key in sorted(missing)))
    selected = {key: original[key] for key in sorted(desired)}
    fingerprints = {level: hash_source(level.data)
                    for level in dict.fromkeys(level for chain in original.values() for level in chain.levels)}
    base_groups = defaultdict(set)
    for chain in original.values():
        base_groups[base_key(chain, fingerprints)].add(chain)
    rejected = {chain for group in base_groups.values() if len(group) > 1 for chain in group}
    print(f"Selected {len(selected)} of {len(original)} original chains;"
          f" {sum(chain in rejected for chain in selected.values())} ambiguous bases", flush=True)
    output.parent.mkdir(parents=True, exist_ok=True)
    decoder, encoder = args.decoder.resolve(strict=True), args.encoder.resolve(strict=True)
    decoder_command = [decoder]
    if args.decoder_wsl:
        linux_decoder = run(["wsl.exe", "--exec", "wslpath", "-u", decoder], ROOT).decode("utf-8").strip()
        decoder_command = ["wsl.exe", "--exec", linux_decoder]
    thresholds = {"min_psnr": args.min_psnr, "max_rgb_error": args.max_rgb_error,
                  "max_alpha_error": args.max_alpha_error}
    started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="pvrtc-atc-", dir=output.parent) as temp:
        scratch = Path(temp)
        records, attempts, decode_count, encode_counts = convert(
            encoder, decoder_command, [chain for chain in selected.values() if chain not in rejected],
            thresholds, "atc" if args.legacy_v1 else args.opaque_codec, scratch, args.explicit_alpha, args.edge_pad)
        entries = report_entries(selected, rejected, records, attempts, fingerprints)
        packed = cache(records, fingerprints, legacy=args.legacy_v1) if records else None
        if packed:
            temporary_cache = scratch / "cache.bin"
            temporary_cache.write_bytes(packed)
            temporary_cache.rename(output)
        accepted = [entry for entry in entries if entry["result"] == "accepted"]
        proof = {"level": "Offline CPU comparison only. Adreno rendering, filtering and resident memory are separate checks.",
                 "ipa_sha256": ipa_digest, "volume_sha256": VOLUME_SHA256, "decoder_sha256": sha256(decoder.read_bytes()).hexdigest(),
                 "encoder_sha256": sha256(encoder.read_bytes()).hexdigest(), "thresholds": thresholds,
                 "cache_version": 1 if args.legacy_v1 else 2, "opaque_codec": args.opaque_codec,
                 "edge_pad": args.edge_pad,
                 "corpus_pvrtc_chains": len(original),
                 "corpus_pvrtc_levels": sum(len(chain.levels) for chain in original.values()),
                 "selected_chains": len(entries), "accepted_chains": len(accepted), "cache_chains": len(records),
                 "accepted_levels": sum(entry["mip_levels"] for entry in accepted),
                 "decoded_distinct_levels": decode_count, "encoded_distinct_levels": encode_counts,
                 "accepted_format_counts": dict(Counter(entry["selected_gl_format"] for entry in accepted)),
                 "outcomes": dict(Counter(entry["result"] for entry in entries)),
                 "logical_bytes_for_accepted_chains": {"rgba8": sum(entry["rgba8_bytes"] for entry in accepted),
                                                       "compressed": sum(entry["selected_bytes"] for entry in accepted)},
                 "elapsed_seconds": round(time.monotonic() - started, 3),
                 "cache_sha256": sha256(packed).hexdigest() if packed else None, "entries": entries}
        with report.open("x", encoding="utf-8") as stream:
            json.dump(proof, stream, indent=2, allow_nan=False)
            stream.write("\n")
    print(f"{len(accepted)}/{len(entries)} accepted across {len(records)} distinct cache chains; {report}")
    return 0 if records else 1


if __name__ == "__main__":
    raise SystemExit(main())
