"""Package and sign an independently regenerated Nitro Kart 2 Android 2.0 build."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import shutil
from zipfile import ZipFile

from builder_support20 import package_unsigned, sha256
from release20_launcher import APP_ID, build_launcher


IPA_SHA256 = "26ec7c1d8869e64aadbf5899a663c77416164b94515a6ef7014e56a28781e4f2"
LIBRARY_SHA256 = "1143c457b197172ab461db7d410af2fe9fe96647fea7d7f069397f0b6e3485a0"
CACHE_SHA256 = "a143c28eb67d2c74dcfb5b645419f8e72be1a53de338d98d718cec5868696e93"


def package(ipa, library, cache, project, tools, windows_license, output,
            keystore, key_alias, *, execute, store_pass, jdk=None, sdk=None, platform=None):
    for file, expected in ((ipa, IPA_SHA256), (cache, CACHE_SHA256)):
        if sha256(file) != expected:
            raise ValueError(f"Unexpected packaging input: {file.name}")
    if not keystore.is_file():
        raise FileNotFoundError("The provisioned local signing key is missing")

    jdk = jdk or tools / "jdk25/bin"
    sdk = sdk or tools / "build-tools-36.0.0"
    platform = platform or tools / "platform-36.1/android.jar"
    work = output / "packaging"
    work.mkdir()
    source = work / 'launcher-source'
    shutil.copytree(project / 'manager-android', source)
    launcher = source / 'LauncherActivity.java'
    text = launcher.read_text(encoding='utf-8')
    if text.count('2.0 · ARM64') != 1:
        raise ValueError('Unexpected launcher version label')
    launcher.write_text(text.replace('2.0 · ARM64', '2.1 · ARM64'), encoding='utf-8')
    base, dex, _ = build_launcher(ipa, "", source, work, sdk, jdk, platform,
                                 execute=execute, version_code=210, version_name='2.1')
    payloads = {
        "classes.dex": dex,
        f"lib/arm64-v8a/{library.name}": library,
        f"assets/texture-cache/{CACHE_SHA256}.bin": cache,
        "assets/licenses/nitro-builder.txt": windows_license,
        "assets/licenses/powervr.txt": project / "third_party/powervr/LICENSE.md",
    }
    for language in ("fr", "de", "es", "it"):
        locale = project / "inputs/locales" / f"{language}.json"
        catalog = json.loads(locale.read_bytes())
        if set(catalog) != {str(i) for i in range(192)} or not all(
                isinstance(text, str) and text for text in catalog.values()):
            raise ValueError(f"Unexpected catalogue: {locale.name}")
        payloads[f"assets/locales/{language}.json"] = locale
    unsigned, aligned = work / "unsigned.apk", work / "aligned.apk"
    signed = output / "NitroKart2-Android.apk"
    package_unsigned(base, unsigned, payloads)

    align = sdk / "zipalign.exe"
    signer = (jdk / "java.exe", "-jar", sdk / "lib/apksigner.jar")
    execute(align, "-P", "16", "-f", "4", unsigned, aligned)
    execute(*signer, "sign", "--ks", keystore, "--ks-key-alias", key_alias,
            "--ks-pass", store_pass, "--v1-signing-enabled", "false",
            "--v4-signing-enabled", "false", "--out", signed, aligned)
    execute(*signer, "verify", "--verbose", "--print-certs", signed)
    execute(align, "-c", "-P", "16", "4", signed)
    execute(sdk / "aapt2.exe", "dump", "badging", signed)
    with ZipFile(signed) as archive:
        if archive.testzip() is not None:
            raise ValueError("APK payload integrity check failed")
    receipt = {"application_id": APP_ID, "version": "2.1", "abi": "arm64-v8a", "input_sha256": IPA_SHA256,
               "apk": signed.name, "apk_sha256": sha256(signed),
               "payload_sha256": {name: sha256(file) for name, file in payloads.items()}}
    (output / "native-receipt.json").write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
    return signed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("ipa", "library", "cache", "project", "tools", "windows_license", "output", "keystore",
                 "password_file"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--key-alias", default="portable")
    args = parser.parse_args()
    for key, value in vars(args).items():
        if isinstance(value, Path):
            setattr(args, key, value.resolve())
    args.output.mkdir(parents=True, exist_ok=False)

    def execute(*argv):
        temp = str(args.output)
        subprocess.run([str(arg) for arg in argv], cwd=args.output,
                       env={**os.environ, "TEMP": temp, "TMP": temp}, check=True)

    print(package(args.ipa, args.library, args.cache, args.project, args.tools, args.windows_license,
                  args.output, args.keystore, args.key_alias, execute=execute,
                  store_pass=f"file:{args.password_file}"))


if __name__ == "__main__":
    main()

