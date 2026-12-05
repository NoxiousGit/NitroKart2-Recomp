# Nitro Kart 2 Recomp

[Français](README.fr.md) · [Credits and licences](CREDITS.md) · [Release notes](RELEASE-2.0.md)

Nitro Kart 2 Recomp 2.0 translates the supported iOS game's ARMv6 and Thumb code ahead of time to native ARM64 for Android, with no CPU emulation during gameplay. It supports expanded fullscreen and the original 3:2 layout, presentation at up to 120 FPS on compatible hardware, and ×3 rendering with an optional HD pack. The modern Android launcher manages the game archive, packs and display settings, with an improved French translation.

Gameplay runs the translated native code without a JIT or an interpreter for the original CPU. Animation interpolation preserves the original simulation timing. On a Galaxy S23+, two measured races with the personal 2.0 build and HD ×3 averaged 119.29 and 119.41 FPS. Results depend on the device and workload.

![Windows Builder](images/builder-windows.png)

Download the [Builder, sources and optional HD Standard](https://github.com/NoxiousGit/NitroKart2-Recomp/releases/tag/2.0).

## Windows x64 Builder 1.0

The portable Builder compiles and signs a local Android 2.0 APK. Select the IPA and the output folder, then choose **Build Android APK 2.0**. The Builder prepares missing tools, verifies cached downloads and keeps the signing key locally for updates. The launcher artwork is regenerated from the selected IPA on the CPU, including on systems without Vulkan.

The Builder accepts the compatible local 1.0.5 IPA with SHA-256 `26ec7c1d8869e64aadbf5899a663c77416164b94515a6ef7014e56a28781e4f2`. The Android application ID is org.nitrokart2.recomp. See [installation](INSTALL.md).

## HD Standard 2.0

NitroKart2-HD-Standard-2.0.zip is a separate pack containing six licensed material replacements. Import the ZIP directly from the 2.0 launcher and enable HD. The release includes checksums for the downloads.

Project contact on GitHub is **NoxiousGit**.

