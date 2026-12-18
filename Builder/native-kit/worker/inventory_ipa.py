"""Record read-only IPA, Mach-O load commands and VFS index metadata."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import struct
from zipfile import ZipFile

from builder_support20 import PROFILE, ROOT, sha256


def cstring(data):
    return data.split(b"\0", 1)[0].decode("ascii")


def inspect_macho(binary):
    magic, cpu, subtype, filetype, count, size, flags = struct.unpack_from("<7I", binary)
    if (magic, cpu, subtype & 0xffffff, filetype) != (0xfeedface, 12, 6, 2):
        raise ValueError("Mach-O ARMv6 32 bits exécutable attendu.")
    end = 28 + size
    if end > len(binary):
        raise ValueError("Table des commandes tronquée.")
    result = {"format": "Mach-O 32-bit little-endian", "arch": "ARMv6", "flags": flags,
              "load_count": count, "segments": [], "dependencies": []}
    cursor = 28
    for _ in range(count):
        command, length = struct.unpack_from("<II", binary, cursor)
        if length < 8 or cursor + length > end:
            raise ValueError("Commande Mach-O hors bornes.")
        payload = binary[cursor + 8:cursor + length]
        cursor += length
        if command == 1:  # LC_SEGMENT
            name, vm, vm_size, off, file_size, max_prot, prot, sections, _ = struct.unpack_from(
                "<16s8I", payload)
            if len(payload) != 48 + 68 * sections or off + file_size > len(binary):
                raise ValueError("Segment Mach-O hors bornes.")
            segment = {"name": cstring(name), "address": vm, "virtual_size": vm_size,
                       "offset": off, "file_size": file_size, "maximum_protection": max_prot,
                       "initial_protection": prot, "sections": []}
            for offset in range(48, len(payload), 68):
                section, parent, addr, size, fileoff, align, reloff, rel_count, attrs, _, _ = (
                    struct.unpack_from("<16s16s9I", payload, offset))
                if cstring(parent) != segment["name"]:
                    raise ValueError("Identifiant de segment de section incohérent.")
                segment["sections"].append({"name": cstring(section), "address": addr, "size": size,
                                            "offset": fileoff, "align_power_of_two": align, "flags": attrs,
                                            "relocation_offset": reloff, "relocations": rel_count})
            result["segments"].append(segment)
        elif command == 2:  # LC_SYMTAB
            symoff, symbols, stroff, strsize = struct.unpack("<4I", payload)
            result["symtab"] = {"symbols": symbols, "offset": symoff, "strings_offset": stroff,
                                "strings_size": strsize}
        elif command == 0xb:  # LC_DYSYMTAB
            fields = struct.unpack("<18I", payload)
            result["dysymtab"] = {"local_symbols": fields[1], "external_defined": fields[3],
                                  "undefined_start": fields[4], "undefined": fields[5],
                                  "indirect_symbols": fields[13],
                                  "external_relocations": fields[15], "local_relocations": fields[17]}
        elif command in (0xc, 0xe, 0x80000018):  # Dylib, dyld and weak dylib
            name_offset, = struct.unpack_from("<I", payload)
            if not 12 <= name_offset < length:
                raise ValueError("Nom de dépendance Mach-O hors bornes.")
            result["dependencies"].append({"path": cstring(payload[name_offset - 8:]),
                                           "kind": {0xc: "dylib", 0xe: "dyld", 0x80000018: "weak"}[command]})
        elif command == 5:  # LC_UNIXTHREAD
            flavor, words = struct.unpack_from("<II", payload)
            if (flavor, words) == (1, 17):
                pc, cpsr = struct.unpack_from("<II", payload, 8 + 4 * 15)
                result["entry"] = {"pc": pc, "cpsr": cpsr, "thumb": bool(cpsr & 32)}
        elif command == 0x21:  # LC_ENCRYPTION_INFO
            off, size, cryptid = struct.unpack("<3I", payload)
            result["encryption_command"] = {"offset": off, "size": size, "cryptid": cryptid}
        elif command == 0x1d:  # LC_CODE_SIGNATURE
            off, size = struct.unpack("<2I", payload)
            result["signature_command"] = {"offset": off, "size": size, "authenticity_verified": False}
    if cursor != end:
        raise ValueError("Taille des commandes Mach-O incohérente.")
    return result


def inspect_vfs(stream, size):
    header = stream.read(12)
    signature, second_word, entries = struct.unpack("<4sII", header)
    if signature != b"FUFS" or not 0 < entries <= (size - 12) // 12:
        raise ValueError("En-tête FUFS invalide.")
    index_end = 12 + 12 * entries
    table = stream.read(index_end - len(header))
    previous_end = index_end
    for offset, _, length in struct.iter_unpack("<III", table):
        if offset != previous_end or offset + length > size:
            raise ValueError("Index FUFS non contigu ou hors bornes.")
        previous_end = offset + length
    if len(table) != index_end - len(header) or previous_end != size:
        raise ValueError("Index FUFS incomplet.")
    digest = hashlib.sha256(header + table)
    for data in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(data)
    return {"signature": "FUFS", "header_word_4": second_word, "entries": entries, "size": size,
            "first_payload": index_end, "sha256": digest.hexdigest(), "contiguous": True}


def inspect(ipa, census):
    profile = dict(row.split("=", 1) for row in PROFILE.read_text(encoding="ascii").splitlines())
    digest = sha256(ipa)
    if digest != profile["sha256"] or ipa.stat().st_size != int(profile["size"]):
        raise ValueError("IPA différente du profil local versionné.")
    with ZipFile(ipa) as archive:
        if archive.testzip() is not None:
            raise ValueError("Membre ZIP avec CRC invalide.")
        bundle_path = "Payload/CBNK2.app"
        info = plistlib.loads(archive.read(f"{bundle_path}/Info.plist"))
        executable = f"{bundle_path}/{info['CFBundleExecutable']}"
        binary = archive.read(executable)
        vfs = archive.getinfo(f"{bundle_path}/data.vfs")
        with archive.open(vfs) as stream:
            vfs_info = inspect_vfs(stream, vfs.file_size)
        names = [{"path": entry.filename, "size": entry.file_size, "crc32": f"{entry.CRC:08x}"}
                 for entry in archive.infolist()]
    counts = {}
    for row in census.read_text(encoding="utf-8").splitlines():
        columns = row.split("\t")
        if columns[0] == "count":
            counts[columns[1]] = int(columns[2])
    layout = inspect_macho(binary)
    return {"ipa": {"sha256": digest, "size": ipa.stat().st_size, "members": names, "zip_crc_ok": True},
            "bundle": {key: info[key] for key in ("CFBundleIdentifier", "CFBundleVersion", "MinimumOSVersion",
                                                   "DTSDKName", "UIRequiresPersistentWiFi")},
            "executable": {"member": executable, "size": len(binary),
                           "sha256": hashlib.sha256(binary).hexdigest(), **layout},
            "vfs": vfs_info, "historical_census": {"source_sha256": sha256(census), "counts": counts,
                "scope": "Ghidra analysis and P-code census. A count is neither translation nor coverage."}}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ipa", type=Path)
    parser.add_argument("--census", type=Path, default=ROOT / "analyses/static-recomp/CBNK2.census.tsv")
    args = parser.parse_args()
    print(json.dumps(inspect(args.ipa, args.census), indent=2))


if __name__ == "__main__":
    main()
