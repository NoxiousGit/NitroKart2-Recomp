# Nitro Kart 2 Recomp

[English](README.md) · [Crédits et licences](CREDITS.fr.md) · [Notes de version](RELEASE-2.0.fr.md)

Nitro Kart 2 Recomp 2.0 traduit statiquement le code ARMv6 et Thumb de la version iOS compatible vers l’ARM64 natif pour Android, sans émulation CPU pendant le jeu. Il propose le plein écran élargi, le format 3:2 d’origine, jusqu’à 120 images/s selon l’appareil et le rendu ×3 avec un pack graphique facultatif. Le lanceur Android moderne gère l’archive du jeu, les packs et les réglages d’affichage, avec une traduction française améliorée.

Le jeu exécute le code natif traduit sans JIT ni interprétation du processeur d’origine. L’interpolation des animations conserve la cadence de simulation historique. Sur Galaxy S23+, deux courses mesurées avec la version personnelle 2.0 et le HD ×3 ont atteint 119,29 et 119,41 images/s en moyenne. Les résultats dépendent de l’appareil et de la charge.

![Builder Windows](images/builder-windows.png)

Téléchargez le [Builder, les sources et le HD Standard facultatif](https://github.com/NoxiousGit/NitroKart2-Recomp/releases/tag/2.0).

## Builder Windows x64 1.0

Le Builder portable compile et signe localement l’APK Android 2.0. Sélectionnez l’IPA et le dossier de destination, puis cliquez sur **Générer l’APK Android 2.0**. Le Builder prépare les outils manquants, vérifie les téléchargements conservés et garde la clé locale pour les mises à jour. Les images du lanceur sont régénérées depuis l’IPA sur le CPU, y compris sur un poste sans Vulkan.

Le Builder accepte l’IPA locale 1.0.5 compatible dont le SHA-256 est `26ec7c1d8869e64aadbf5899a663c77416164b94515a6ef7014e56a28781e4f2`. Le paquet Android est org.nitrokart2.recomp. Consultez les [instructions d’installation](INSTALL.fr.md).

## HD Standard 2.0

NitroKart2-HD-Standard-2.0.zip contient six matériaux de remplacement sous licence. Importez le ZIP directement depuis le lanceur 2.0, puis activez la HD. Les empreintes sont jointes à la release.

Le contact du projet sur GitHub est **NoxiousGit**.

