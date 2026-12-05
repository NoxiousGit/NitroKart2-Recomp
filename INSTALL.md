# Installation

[Français](INSTALL.fr.md)

## Windows x64 and Android

1. Extract the Windows x64 ZIP to a writable folder and run `NitroKart2-Recomp-Builder.exe`. Use Windows 10 or 11 with .NET Framework 4.8.
2. Select your compatible local 1.0.5 IPA and the output folder. Click **Build Android APK 2.0**. Keep the local signing folder reported in the log to sign future updates with the same certificate.
3. Copy the generated APK to an ARM64 device running Android 8.0 or later. Open it and confirm installation. Verify the application ID `org.nitrokart2.recomp` and version `2.0`.
4. In the Android launcher, import the same IPA. To use HD, select **Import HD ZIP**, choose `NitroKart2-HD-Standard-2.0.zip` and enable HD.

Keep the signing folder privately when moving the Builder to another folder or machine. The download and build cache also holds verified tool archives and build checkpoints. Interrupted downloads resume when the source supports byte ranges. **Copy log** captures the build transcript for support.

To rebuild the Windows executable, extract the Sources ZIP in a writable folder and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` there. Run the resulting `NitroKart2-Recomp-Builder.exe` beside the extracted `native-kit` directory. The first APK build needs internet access for tools that are missing from the local cache.

For a signature conflict with an existing installation, keep that installation and its saves. Use a separate device for the new APK. [Android update requirements](https://developer.android.com/google/play/app-updates)

