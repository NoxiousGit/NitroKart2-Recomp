# Installation

Extract the Windows x64 Builder ZIP to a writable folder and run `NitroKart2-Recomp-Builder.exe` on Windows 10 or 11 with .NET Framework 4.8. Select the compatible 1.0.5 IPA and an output directory, then build the Android 2.1 APK. Missing dependencies are prepared by the Builder.

Preserve the Builder's local signing key when upgrading a 2.0 community installation. Transfer the APK to an ARM64 Android device running Android 8 or later and install it. Import the same IPA in the launcher. To use the optional graphics pack, import `NitroKart2-HD-Standard-2.0.zip` and enable HD.

To rebuild the Builder, extract the Sources ZIP and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` beside the `native-kit` directory.
