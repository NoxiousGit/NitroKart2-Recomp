"""Read-only access to the pinned game volume."""
from hashlib import sha256
import struct
import zlib

from inventory_manager_textures import RESOURCE, VOLUME_SHA256


def vfs_key(path):
    key = 0
    for byte in path.upper().encode("ascii"):
        key = (key * 67 + byte - 113) & 0xffffffff
    return key


def vfs_members(data):
    if sha256(data).hexdigest() != VOLUME_SHA256 or data[:4] != b"FUFS":
        raise ValueError("Expected the verified Nitro Kart 2 1.0.5 volume")
    count, = struct.unpack_from("<I", data, 8)
    index = memoryview(data)[12:12 + count * RESOURCE.size]
    return {key: (offset, length) for offset, key, length in RESOURCE.iter_unpack(index)}


def member_data(volume, span):
    offset,size=span
    data=volume[offset:offset+size]
    return zlib.decompress(data[12:]) if data.startswith(b"PLZP") else data
