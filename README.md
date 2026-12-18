# Crash Bandicoot Nitro Kart 2 Recomp · 2.1

[![Ko-fi](https://img.shields.io/badge/Ko--fi-Noxious-434B56?logo=kofi&logoColor=FF5E5B)](https://ko-fi.com/noxiousdev)

[![Android ARM64](https://img.shields.io/badge/Android-ARM64-3DDC84)](https://github.com/NoxiousGit/NitroKart2-Recomp/releases/tag/builder-1.2) [![Builder](https://img.shields.io/badge/Builder-1.2-blue)](https://github.com/NoxiousGit/NitroKart2-Recomp/releases/tag/builder-1.2)

[Français](README.fr.md) · [Windows x64](https://github.com/NoxiousGit/NitroKart2-Recomp/releases/tag/builder-1.2) · [Installation](INSTALL.md) · [Updates](UPDATE.md) · [SHA-256](SHA256SUMS.txt) · [Crédits](CREDITS.md) · [License](LICENSE)

## Native ARM64 for Android

The portable Windows x64 Builder statically recompiles your supported 1.0.5 IPA for Android ARM64 and signs the APK on your PC. Supply your own legally obtained copy. No game download, ready-made APK or personal signing material is supplied.

Builder 1.2 adds Living Launcher LL06 and centers Play among the settings where space allows. Game 2.1 retains its native engine and game logic.

## Living Launcher

Four drivers share a blue circuit. Tap a kart for a short blue boost and watch its line through the next turn.

The scene targets 60 FPS after import. On compatible screens, interaction requests up to 120 FPS, holds for three seconds, then eases back. After 30 seconds without input the target is 30 FPS. The animation stops in the background, with the screen off and during play. Android, battery saver and thermal limits can reduce the rate. Expanded fullscreen and game frame rate are separate options.

The launcher follows Android or lets you choose English, French, German, Italian or Spanish.

The 120 FPS race setting is experimental. An emulator may return early at startup.

## Installation

1. Verify the release ZIP against SHA256SUMS.txt and extract the entire archive into a writable folder.
2. Run `NitroKart2-Recomp-Builder.exe` in English or French. Choose the supported IPA 1.0.5 and a destination. Missing tools may download on first use. Allow several GB for the reusable cache.
3. Install the locally signed APK on an ARM64 Android device and import the same IPA in the launcher.
4. Import the optional HD Standard 2.0 pack separately from the project release. The community package does not include a Complete pack.

Keep a private backup of the entire signing directory and its password. Reuse the existing cache and the same key before building. Android requires the same package, a compatible signing certificate and a compatible version code. If it refuses an update, keep the installed app and its data. Do not uninstall or clear storage. This release keeps the game version, save format and HD recipe. A build signed with a different key cannot update the installed copy.

Unofficial community project. Game rights belong to their respective holders.
