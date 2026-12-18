"""Compare retained classic Mach-O metadata without emitting code or a binding patch."""
import argparse
from collections import Counter, defaultdict
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
import sys
from zipfile import BadZipFile, ZipFile

from builder_support20 import ROOT, sha256
from inventory_ipa import inspect_macho

PROFILE = ROOT / "profiles/fuse-armv6-audit.json"
PARSER = (ROOT.parent / "NitroKart3D/Builder/sources/native-kit/inputs/static-recomp/"
          "macho_imports.py")
CATALOG = ROOT / "android/fuse_imports.def"


def load_parser(path, expected):
    if sha256(path) != expected:
        raise ValueError("Le parseur Mach-O diffère de la référence du Builder.")
    spec = importlib.util.spec_from_file_location("phase2_macho_imports", path)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module.ClassicImage


def catalog():
    entries = {}
    for line in CATALOG.read_text(encoding="ascii").splitlines():
        match = re.fullmatch(r'NK2_IMPORT\((\w+), (\w+), "([^"]+)", "([^"]+)"\)', line)
        if not match:
            raise ValueError(f"Entrée de runtime invalide : {line}")
        _, service, library, symbol = match.groups()
        if (library, symbol) in entries or service in entries.values():
            raise ValueError(f"Entrée de runtime en double : {line}")
        entries[library, symbol] = service
    return entries


def family(library, name):
    if name.startswith(("_OBJC_", "_objc_", "__objc_")):
        return "objc"
    if library in {"OpenGLES", "QuartzCore"}:
        return "graphics"
    if library == "AudioToolbox":
        return "audio"
    if library in {"StoreKit", "MediaPlayer"}:
        return library
    if library in {"UIKit", "Foundation", "CoreFoundation"}:
        return library
    if library in {"libstdc++.6.dylib", "libgcc_s.1.dylib"}:
        return "cxx-and-compiler"
    return "system"


def sample(path, profile, parser, services):
    with ZipFile(path) as archive:
        members = [item for item in archive.infolist() if item.filename == profile["member"]]
        if len(members) != 1 or members[0].file_size > 16 * 1024 * 1024:
            raise ValueError("Membre Mach-O absent, dupliqué ou hors taille d’audit.")
        binary = archive.read(members[0])
    digest = hashlib.sha256(binary).hexdigest()
    if digest != profile["sha256"]:
        raise ValueError(f"Empreinte inattendue pour {profile['member']}.")
    layout = inspect_macho(binary)
    image = parser(binary)
    dynamic = layout["dysymtab"]
    first = dynamic["undefined_start"]
    symbols = [image.symbol(index) for index in range(first, first + dynamic["undefined"])]
    if any(symbol.library == "self" for symbol in symbols):
        raise ValueError("Définition interne dans la tranche des imports.")
    definitions = {(symbol.library, symbol.name): symbol for symbol in symbols}
    if len(definitions) != len(symbols):
        raise ValueError("Import en double dans la table de symboles.")
    slots = defaultdict(list)
    relocations = defaultdict(list)
    addends = Counter()
    sections = Counter()
    internal_slots = internal_relocations = special_slots = 0
    for address, (section, symbol, _) in sorted(image.indirect_bindings().items()):
        sections[section.name] += 1
        if symbol is None:
            special_slots += 1
        elif symbol.library == "self":
            internal_slots += 1
        else:
            slots[symbol.library, symbol.name].append(
                {"address": address, "section": section.name, "kind": section.kind})
    for address, (symbol, addend) in sorted(image.external_bindings().items()):
        addends[addend] += 1
        if symbol.library == "self":
            internal_relocations += 1
        else:
            relocations[symbol.library, symbol.name].append({"address": address, "addend": addend})
    if (slots.keys() | relocations.keys()) - definitions.keys():
        raise ValueError("Une liaison vise un symbole hors table des imports.")
    imports = []
    for (library, name), symbol in sorted(definitions.items()):
        provider = PurePosixPath(library).name
        row = {"library": library, "provider": provider, "name": name, "family": family(provider, name),
               "weak": symbol.weak, "indirect_slots": slots[library, name],
               "relocations": relocations[library, name]}
        service = services.get((provider, name))
        if service is not None:
            row["adapter"] = service
        imports.append(row)
    objective_c = {segment["name"]: [{k: section[k] for k in ("name", "size",
                   "align_power_of_two")} for section in segment["sections"]
                   if section["name"].startswith("__objc_")] for segment in layout["segments"]}
    return {"sha256": digest, "entry": layout["entry"], "dependencies": layout["dependencies"],
            "table": dynamic, "segments": [{k: segment[k] for k in ("name", "virtual_size",
            "file_size")} for segment in layout["segments"]], "objective_c_sections": objective_c,
            "indirect_sections": dict(sections), "internal_indirect_slots": internal_slots,
            "special_indirect_slots": special_slots, "internal_relocations": internal_relocations,
            "import_relocations": sum(map(len, relocations.values())),
            "all_relocation_addends": dict(addends), "imports": imports}


def import_gate(specifications, imports):
    indexed = defaultdict(list)
    for row in imports:
        indexed[row["provider"], row["name"]].append(row)
    results = []
    for spec in specifications:
        library, separator, symbol = spec.partition(":")
        if not separator or not library or not symbol:
            raise ValueError("Format requis pour --require : BIBLIOTHÈQUE:SYMBOLE.")
        matches = indexed[library, symbol]
        adapter = matches[0].get("adapter") if len(matches) == 1 else None
        result = {"request": spec, "status": "resolved" if adapter else
                  ("missing" if not matches else "ambiguous" if len(matches) > 1 else "unsupported")}
        if adapter:
            result["adapter"] = adapter
        results.append(result)
    return results


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--previous-ipa", type=Path, required=True)
    cli.add_argument("--current-ipa", type=Path, required=True)
    cli.add_argument("--profile", type=Path, default=PROFILE)
    cli.add_argument("--require", metavar="LIB:SYMBOL", action="append", default=[],
                     help="Return exit 3 if any selected current import lacks a unique adapter.")
    args = cli.parse_args()
    try:
        profile = json.loads(args.profile.read_text(encoding="utf-8"))
        if profile["schema"] != 1:
            raise ValueError("Version de profil d’audit inconnue.")
        parser = load_parser(PARSER, profile["parser_sha256"])
        services = catalog()
        previous = sample(args.previous_ipa, profile["samples"]["3d"], parser, services)
        current = sample(args.current_ipa, profile["samples"]["2"], parser, services)
        previous_keys = {(row["library"], row["name"]) for row in previous["imports"]}
        current_keys = {(row["library"], row["name"]) for row in current["imports"]}
        added = [row for row in current["imports"] if (row["library"], row["name"]) not in previous_keys]
        removed = [row for row in previous["imports"] if (row["library"], row["name"]) not in current_keys]
        report = {"scope": "Static. An adapter in the catalog is not evidence of a guest call.",
                  "profile_sha256": sha256(args.profile), "parser_sha256": profile["parser_sha256"],
                  "catalog_sha256": sha256(CATALOG), "3d": previous, "2": current,
                  "common": len(previous_keys & current_keys), "added": added, "removed": removed,
                  "added_by_family": dict(Counter(row["family"] for row in added)),
                  "unresolved_current": sum("adapter" not in row for row in current["imports"]),
                  "selected_imports": import_gate(args.require, current["imports"])}
        print(json.dumps(report, indent=2))
        if any(row["status"] != "resolved" for row in report["selected_imports"]):
            cli.exit(3)
    except (BadZipFile, ValueError, OSError, KeyError, TypeError) as error:
        cli.exit(2, f"{error}\n")


if __name__ == "__main__":
    main()
