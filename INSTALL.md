# Installation

Builder 1.0 / Générateur 1.0

## Windows x64 and Android

1. Extract the Windows x64 ZIP to a writable folder and run `NitroKart2-Recomp-Builder.exe`. Use Windows 10 or 11 with .NET Framework 4.8.
2. Select your compatible local 1.0.5 IPA and the output folder. Click **Build Android APK 2.0**. Keep the local signing folder reported in the log to sign future updates with the same certificate.
3. Copy the generated APK to an ARM64 device running Android 8.0 or later. Open it and confirm installation. Verify the application ID `org.nitrokart2.recomp` and version `2.0`.
4. In the Android launcher, import the same IPA. To use HD, select **Import HD ZIP**, choose `NitroKart2-HD-Standard-2.0.zip` and enable HD.

Keep the signing folder privately when moving the Builder to another folder or machine. The download and build cache also holds verified tool archives and build checkpoints. Interrupted downloads resume when the source supports byte ranges. **Copy log** captures the build transcript for support.

To rebuild the Windows executable, extract the Sources ZIP in a writable folder and run `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` there. Run the resulting `NitroKart2-Recomp-Builder.exe` beside the extracted `native-kit` directory. The first APK build needs internet access for tools that are missing from the local cache.

For a signature conflict with an existing installation, keep that installation and its saves. Use a separate device for the new APK. [Android update requirements](https://developer.android.com/google/play/app-updates)

## Windows x64 et Android

1. Extrayez le ZIP Windows x64 dans un dossier accessible en écriture, puis lancez `NitroKart2-Recomp-Builder.exe`. Utilisez Windows 10 ou 11 avec .NET Framework 4.8.
2. Sélectionnez votre IPA locale 1.0.5 compatible et le dossier de destination. Cliquez sur **Générer l’APK Android 2.0**. Conservez le dossier local de signature indiqué dans le journal pour signer les mises à jour avec le même certificat.
3. Copiez l’APK généré vers un appareil ARM64 sous Android 8.0 ou ultérieur. Ouvrez-le et confirmez son installation. Vérifiez l’identifiant `org.nitrokart2.recomp` et la version `2.0`.
4. Importez la même IPA dans le lanceur Android. Pour utiliser la HD, sélectionnez **Importer le ZIP HD**, choisissez `NitroKart2-HD-Standard-2.0.zip` et activez la HD.

Gardez le dossier de signature en privé si vous déplacez le Builder. Le cache conserve les archives vérifiées des outils et les étapes validées de compilation. Les téléchargements reprennent si le serveur accepte la reprise. **Copier le journal** permet de transmettre le compte rendu de compilation pour le diagnostic.

Pour recompiler l’exécutable Windows, extrayez le ZIP Sources dans un dossier accessible en écriture, puis lancez `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` depuis ce dossier. Lancez l’EXE obtenu à côté du dossier `native-kit` extrait. La première génération de l’APK nécessite un accès à Internet pour récupérer les outils absents du cache local.

En cas de conflit de signature avec une application déjà installée, conservez cette installation et ses sauvegardes. Faites l’essai sur un autre appareil. [Conditions de mise à jour Android](https://developer.android.com/google/play/app-updates)

