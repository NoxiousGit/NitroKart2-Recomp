"""Compile the approved Nitro Kart 2 Android launcher and its local IPA artwork."""
from hashlib import sha256
from io import BytesIO
import json
import struct
import xml.etree.ElementTree as ET
from zipfile import ZipFile
import zlib

from PIL import Image, ImageFilter

from builder_support20 import run
from ipa_vfs20 import member_data, vfs_key, vfs_members


APP_ID = "org.nitrokart2.recomp"
JAVA_PACKAGE = "org.nitrokart2.manager"
ANDROID_NS = "http://schemas.android.com/apk/res/android"
SOURCE_ICON = "33864bb54906e94a37fbcc6ab8f11af5bdd565ee745c354bf81258669cbe185d"
SIZES = {"mdpi": 48, "hdpi": 72, "xhdpi": 96, "xxhdpi": 144, "xxxhdpi": 192}
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
LEGACY_AUTHORITY = JAVA_PACKAGE + ".local-saves"
MIGRATION_PERMISSION = JAVA_PACKAGE + ".permission.MIGRATE_LOCAL_SAVES"


def android(name):
    return f"{{{ANDROID_NS}}}{name}"


def png_chunk(kind, payload):
    return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", zlib.crc32(kind + payload))


def decode_iphone_icon(data):
    """Decode Apple's raw-deflate BGRA PNG before resizing the existing icon."""
    if sha256(data).hexdigest() != SOURCE_ICON or data[:8] != PNG_SIGNATURE:
        raise ValueError("Icône iPhone inattendue")
    offset, header, pixels = 8, None, bytearray()
    while offset + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, offset)
        payload = data[offset + 8:offset + 8 + size]
        if kind == b"IHDR":
            header = payload
        elif kind == b"IDAT":
            pixels.extend(payload)
        elif kind == b"IEND":
            break
        offset += 12 + size
    if header != struct.pack(">IIBBBBB", 57, 57, 8, 6, 0, 0, 0):
        raise ValueError("Format CgBI inattendu")
    original = zlib.decompress(pixels, -zlib.MAX_WBITS)
    ordinary = PNG_SIGNATURE + png_chunk(b"IHDR", header)
    ordinary += png_chunk(b"IDAT", zlib.compress(original)) + png_chunk(b"IEND", b"")
    with Image.open(BytesIO(ordinary)) as image:
        blue, green, red, alpha = image.split()
    result = Image.merge("RGBA", (red, green, blue, alpha))
    return result if alpha.getextrema() == (255, 255) else (
        Image.frombytes("RGBa", result.size, result.tobytes()).convert("RGBA")
    )


def enhance(image, size):
    resized = image.resize(size, Image.Resampling.LANCZOS)
    luminance, cb, cr = resized.convert("YCbCr").split()
    luminance = luminance.filter(ImageFilter.UnsharpMask(radius=1.05, percent=32, threshold=5))
    result = Image.merge("YCbCr", (luminance, cb, cr)).convert("RGB")
    result.putalpha(resized.getchannel("A"))
    return result


def resources(ipa, directory):
    with ZipFile(ipa) as archive:
        if archive.getinfo("Payload/CBNK2.app/57x57.png").file_size > 64 * 1024:
            raise ValueError("Taille de l’icône iPhone inattendue")
        raw = archive.read("Payload/CBNK2.app/57x57.png")
        volume = archive.read("Payload/CBNK2.app/data.vfs")
    entries = vfs_members(volume)
    logo = member_data(volume, entries[vfs_key("data/Graphics/Menu/MainMenuLogo.png")])
    drawable = directory / "drawable-nodpi"
    drawable.mkdir(parents=True)
    with Image.open(BytesIO(logo)) as image:
        enhance(image.convert("RGBA"), (566, 346)).save(drawable / "launcher_logo.png")
    icon = decode_iphone_icon(raw)
    for density, size in SIZES.items():
        mipmap = directory / f"mipmap-{density}"
        mipmap.mkdir()
        enhance(icon, (size, size)).save(mipmap / "nitro_launcher.png")
    values = directory / "values"
    values.mkdir()
    (values / "theme.xml").write_text(
        '<resources><style name="NitroLauncherTheme" parent="@android:style/Theme.Material.NoActionBar">'
        '<item name="android:windowBackground">#110F12</item>'
        '<item name="android:colorAccent">#FFA342</item>'
        '<item name="android:navigationBarColor">#110F12</item>'
        '</style></resources>\n', encoding="utf-8")


def build_launcher(ipa, repository, src, build, sdk, jdk, platform, *, execute=run,
                   version_code=200, version_name="2.0"):
    """Compile the approved launcher, with resources generated from the local IPA."""
    classes, dex, res = [build / name for name in ("classes", "dex", "res")]
    classes.mkdir()
    dex.mkdir()
    resources(ipa, res)

    tree = ET.parse(src / "AndroidManifest.xml")
    manifest = tree.getroot()
    manifest.set("package", APP_ID)
    manifest.set(android("versionCode"), str(version_code))
    manifest.set(android("versionName"), version_name)
    application = manifest.find("application")
    application.set(android("label"), "Nitro Kart 2 Recomp")
    application.set(android("icon"), "@mipmap/nitro_launcher")
    manager = application.find("activity")
    manager.set(android("name"), JAVA_PACKAGE + ".ManagerActivity")
    manager.set(android("screenOrientation"), "sensorLandscape")
    launch_filter = manager.find("intent-filter")
    manager.remove(launch_filter)
    launcher = ET.SubElement(application, "activity", {
        android("name"): JAVA_PACKAGE + ".LauncherActivity",
        android("screenOrientation"): "sensorLandscape",
        android("theme"): "@style/NitroLauncherTheme",
        android("exported"): "true",
    })
    launcher.append(launch_filter)
    ET.SubElement(manifest, "uses-permission", {android("name"): MIGRATION_PERMISSION})
    ET.SubElement(ET.SubElement(manifest, "queries"), "provider", {
        android("authorities"): LEGACY_AUTHORITY
    })
    ET.register_namespace("android", ANDROID_NS)
    manifest_out = build / "AndroidManifest.xml"
    tree.write(manifest_out, encoding="utf-8", xml_declaration=True)

    names = ("ManagerActivity", "DisplayTrial", "GameDisplaySettings", "LanguageCatalog", "LanguageFonts",
             "LanguageNames", "LanguageGraphics", "WideMenuGraphics", "GraphicsPackStore",
             "LauncherActivity", "SaveMigration", "Living", "BaseScene", "Stage", "LocalArt")
    features = build / "BuildFeatures.java"
    features.write_text(
        "package org.nitrokart2.manager; final class BuildFeatures { "
        "static final boolean HD = true, HUD_26 = true, RELEASE_20 = true; "
        f"static final String REPOSITORY = {json.dumps(repository)}; }}\n", encoding="utf-8")
    execute(jdk / "javac.exe", "--release", "11", "-encoding", "UTF-8", "-classpath", platform,
        "-d", classes, *(src / f"{name}.java" for name in names), features)
    execute(jdk / "java.exe", "-cp", sdk / "lib/d8.jar", "com.android.tools.r8.D8", "--lib", platform,
        "--min-api", "26", "--output", dex, *sorted(classes.rglob("*.class")))
    compiled = build / "res.zip"
    base = build / "base.apk"
    execute(sdk / "aapt2.exe", "compile", "--dir", res, "-o", compiled)
    execute(sdk / "aapt2.exe", "link", "-I", platform, "--manifest", manifest_out, "-o", base, compiled)
    return base, dex / "classes.dex", classes
