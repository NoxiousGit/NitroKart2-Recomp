# Installation

Extrayez le ZIP du Builder Windows x64 dans un dossier accessible en écriture et lancez `NitroKart2-Recomp-Builder.exe` sous Windows 10 ou 11 avec .NET Framework 4.8. Sélectionnez l’IPA 1.0.5 compatible et un dossier de destination, puis générez l’APK Android 2.1. Le Builder prépare les dépendances manquantes.

Conservez la clé de signature locale du Builder pour mettre à jour une installation communautaire 2.0. Transférez l’APK sur un appareil Android ARM64 sous Android 8 ou ultérieur et installez-le. Importez la même IPA dans le lanceur. Pour le pack graphique facultatif, importez `NitroKart2-HD-Standard-2.0.zip` et activez la HD.

Pour recompiler le Builder, extrayez le ZIP Sources et lancez `powershell -NoProfile -ExecutionPolicy Bypass -File .\Build.ps1` à côté du dossier `native-kit`.
