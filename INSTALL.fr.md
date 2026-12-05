# Installation

[English](INSTALL.md)

## Windows x64 et Android

1. Extrayez le ZIP Windows x64 dans un dossier accessible en écriture, puis lancez `NitroKart2-Recomp-Builder.exe`. Utilisez Windows 10 ou 11 avec .NET Framework 4.8.
2. Sélectionnez votre IPA locale 1.0.5 compatible et le dossier de destination. Cliquez sur **Générer l’APK Android 2.0**. Conservez le dossier local de signature indiqué dans le journal pour signer les mises à jour avec le même certificat.
3. Copiez l’APK généré vers un appareil ARM64 sous Android 8.0 ou ultérieur. Ouvrez-le et confirmez son installation. Vérifiez l’identifiant `org.nitrokart2.recomp` et la version `2.0`.
4. Importez la même IPA dans le lanceur Android. Pour utiliser la HD, sélectionnez **Importer le ZIP HD**, choisissez `NitroKart2-HD-Standard-2.0.zip` et activez la HD.

Gardez le dossier de signature en privé si vous déplacez le Builder. Le cache conserve les archives vérifiées des outils et les étapes validées de compilation. Les téléchargements reprennent si le serveur accepte la reprise. **Copier le journal** permet de transmettre le compte rendu de compilation pour le diagnostic.

Pour recompiler l’exécutable Windows, extrayez le ZIP Sources dans un dossier accessible en écriture, puis lancez `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` depuis ce dossier. Lancez l’EXE obtenu à côté du dossier `native-kit` extrait. La première génération de l’APK nécessite un accès à Internet pour récupérer les outils absents du cache local.

En cas de conflit de signature avec une application déjà installée, conservez cette installation et ses sauvegardes. Faites l’essai sur un autre appareil. [Conditions de mise à jour Android](https://developer.android.com/google/play/app-updates)

