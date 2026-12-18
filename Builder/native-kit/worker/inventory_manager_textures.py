"""Report PVR resources from the verified volume without extracting their pixels."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import struct
import zlib

from builder_support20 import ROOT


VOLUME_SHA256 = "1cd15af34162a65b5f8635a02a11360e9cc5427a84424af36cbcc1539b20c47b"
PVR2_HEADER = struct.Struct("<13I")
RESOURCE = struct.Struct("<3I")


def inventory(volume):
    digest = hashlib.sha256(volume).hexdigest()
    if digest != VOLUME_SHA256 or volume[:4] != b"FUFS":
        raise ValueError("Expected the verified imported 1.0.5 volume")
    count, = struct.unpack_from("<I", volume, 8)
    textures = defaultdict(list)
    static_formats = Counter()
    pngs, fonts = [], []
    for offset, name, size in RESOURCE.iter_unpack(volume[12:12 + count * RESOURCE.size]):
        raw = memoryview(volume)[offset:offset + size]
        if raw[:4] == b"PLZP":
            header = zlib.decompressobj().decompress(raw[12:], PVR2_HEADER.size)
        else:
            header = raw[:PVR2_HEADER.size]
        if header[:4] in (b"\x89PNG", b"PFNT"):
            static_formats[bytes(header[:4]).decode("ascii", errors="backslashreplace")] += 1
        if header[:8] == b"\x89PNG\r\n\x1a\n" and header[8:16] == b"\x00\x00\x00\x0dIHDR":
            width, height, depth, color = struct.unpack_from(">IIBB", header, 16)
            pngs.append({"vfs_key": f"{name:08x}", "width": width, "height": height, "sample_bits": depth,
                         "color_type": color, "intrinsic_alpha_channel": color in (4, 6), "volume_bytes": size})
        if header[:4] == b"PFNT" and len(header) >= 18:
            version, = struct.unpack_from("<H", header, 4)
            glyph_count, = struct.unpack_from("<H", header, 16)
            fonts.append({"vfs_key": f"{name:08x}", "version": version, "glyph_count": glyph_count,
                          "volume_bytes": size})
        if len(header) != PVR2_HEADER.size or header[44:48] != b"PVR!":
            continue
        length, height, width, mipmaps, flags, data_bytes, bpp, _, _, _, alpha, _, surfaces = PVR2_HEADER.unpack(header)
        if length != PVR2_HEADER.size or min(width, height, data_bytes, surfaces) < 1:
            raise ValueError(f"Bad PVR v2 header at resource {name:08x}")
        kind = {0x12: "RGBA8888", 0x18: "PVRTC1_2", 0x19: "PVRTC1_4"}.get(flags & 255, f"PVR2_{flags & 255:02x}")
        levels = [(max(1, width >> level), max(1, height >> level)) for level in range(mipmaps + 1)]
        if kind.startswith("PVRTC1_"):
            block_width = 16 if kind == "PVRTC1_2" else 8
            block_bpp = 2 if kind == "PVRTC1_2" else 4
            expected = sum(max(block_width, w) * max(8, h) * block_bpp // 8 for w, h in levels) * surfaces
            if expected != data_bytes or block_bpp != bpp:
                raise ValueError(f"Unexpected PVRTC mip layout at resource {name:08x}")
        textures[kind].append({
            "vfs_key": f"{name:08x}", "width": width, "height": height, "mip_levels": len(levels),
            "surfaces": surfaces, "alpha_mask_present": bool(alpha), "source_bytes": data_bytes,
            "rgba8_bytes_if_all_levels_uploaded": sum(w * h * 4 for w, h in levels) * surfaces,
        })
    return {
        "volume_sha256": digest, "volume_entries": count, "png_entries": static_formats[r"\x89PNG"],
        "font_entries": static_formats["PFNT"],
        "scope": "Top-level VFS PVR, PNG and PFNT headers. Generated render targets and runtime allocations need a device trace.",
        "rgba8_scope": "Totals describe all logical mip levels, not GPU residency or actual upload allocation.",
        "png_resources": pngs, "font_resources": fonts,
        "formats": {kind: {
            "textures": len(rows), "source_bytes": sum(row["source_bytes"] for row in rows),
            "rgba8_bytes_if_all_levels_uploaded": sum(row["rgba8_bytes_if_all_levels_uploaded"] for row in rows),
            "resources": rows,
        } for kind, rows in sorted(textures.items())},
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vfs", type=Path, default=ROOT / "out/fuse-private-bundle/data.vfs")
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    report = inventory(args.vfs.read_bytes())
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    for kind, row in report["formats"].items():
        print(kind, row["textures"], row["source_bytes"], row["rgba8_bytes_if_all_levels_uploaded"])
