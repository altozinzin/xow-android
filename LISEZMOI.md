# xow pour Android

Pilote de l'**adaptateur sans fil Xbox One** pour les **boîtiers Android TV**.
Il est basé sur [medusalix/xow](https://github.com/medusalix/xow).
Les manettes Xbox One (testé avec le modèle 1708) fonctionnent comme des
manettes Android natives : tous les boutons sont reconnus et les
**vibrations fonctionnent**, y compris dans Moonlight.

## À propos de ce projet

Ce dépôt est basé sur **[XOW](https://github.com/medusalix/xow)**, adapté au
boîtier Android TV **X96Q modifié**, sous **Android 10**, pour la manette
Xbox One **modèle 1708** utilisée avec l'**adaptateur sans fil (dongle)**.
L'adaptation a été réalisée avec l'aide de **Claude Opus 5.5** (Anthropic).

Testé sur un boîtier X96Q avec :
- puce Allwinner H313, Android 10, Linux 4.9, système 32 bits ;
- adaptateur `045e:02fe` ;
- manette 1708 (produit `02ea`, firmware 3.1.1221.0).

## Fonctions

- **Toutes les commandes reconnues nativement par Android** :
  - boutons A, B, X, Y, LB, RB, Affichage, Menu, Xbox ;
  - clics des sticks, croix directionnelle, deux sticks ;
  - gâchettes analogiques.

  Des fichiers de disposition (`Vendor_045e_Product_XXXX_Version_0778.kl`)
  imposent la même correspondance sur tous les boîtiers.
- **Gâchettes aussi en boutons L2/R2**, pour les applications qui ne lisent
  que des boutons. Moonlight reçoit toujours la valeur analogique.
- **Vibrations par Android** : les applications et Moonlight peuvent faire
  vibrer la manette.
- **Vibration régulière** : les motifs marche/arrêt rapides d'Android 10
  (Moonlight) deviennent une vibration continue de la bonne intensité.
- **Les quatre moteurs** (poignées et gâchettes), via l'interface de
  contrôle locale (`xowctl`).
- **Interface de contrôle** (UDP, 127.0.0.1 uniquement) :
  - liste des manettes : firmware, numéro de série, batterie ;
  - moteurs, voyant, appairage.
- **Fichier de réglages** : `/data/local/xow/xow.conf`.
- **Démarrage automatique** après le démarrage d'Android.

## Problèmes trouvés et solutions

1. **Noyau < 5.2, système 32 bits.** Les numéros des requêtes de vibration
   (`UI_BEGIN_FF_UPLOAD`) ne sont pas convertis. L'envoi échoue et Android
   attend 30 s : xow d'origine n'a jamais vibré sur ces boîtiers. xow
   réessaie avec les numéros 64 bits.
2. **Noyau < 4.15.** À la suppression d'une manette virtuelle, le noyau
   efface les effets de vibration encore détenus par Android. Cette
   opération se bloque. Sur le H313, **le boîtier entier gèle** quand on
   éteint une manette qui a vibré.

   xow joue chaque effet dès sa réception puis refuse de le garder
   (réglage `XOW_RUMBLE_PLAY_ON_UPLOAD`, actif par défaut sur Android).
   Android ne détient donc jamais d'effet. Le résultat est identique, car
   Android envoie puis joue chaque étape de vibration immédiatement.
3. **Android 10 : `stop xow` envoie SIGKILL.** Sur le H313, un redémarrage
   rapide du pilote peut bloquer l'USB jusqu'à une coupure de courant.
   Pour appliquer les réglages, il faut **redémarrer le boîtier**.
4. **Android 10 vibre à 75 % fixe.** `XOW_RUMBLE_GAIN=133` donne 100 %.

## Prérequis

- Un boîtier où `adb root` fonctionne (version userdebug), ou rooté.
- Le module `uinput` (`/dev/uinput`).
- Le firmware de l'adaptateur (`FW_ACC_00U.bin`, propriété de Microsoft).
  **Il n'est pas inclus et ne doit pas être redistribué.**
  `android\get-firmware.ps1` le télécharge depuis Windows Update et le
  vérifie.

## Compilation (Windows)

Il faut [Zig](https://ziglang.org/download/) (testé en 0.17.1) et les
sources de [libusb](https://github.com/libusb/libusb) (testé en v1.0.30) :

```powershell
cd android
.\build.ps1 -Zig C:\chemin\zig.exe -LibUsb C:\chemin\libusb
```

Le résultat est `android\out\xow`, un binaire ARMv7 statique. Pour un
système 64 bits : `-Target aarch64-linux-musl`. Sous Linux, `make`
fonctionne toujours (voir [README.upstream.md](README.upstream.md)).

## Installation sur le boîtier

```powershell
cd android
.\get-firmware.ps1                       # première installation seulement
.\install.ps1 -Device 192.168.1.33:5555 -Firmware .\FW_ACC_00U.bin
```

Le script installe xow, xowctl, le service, les dispositions de touches, le
firmware et le fichier de réglages, puis redémarre le boîtier.

Appairage : bouton de l'adaptateur, ou `adb shell xowctl pair`, puis bouton
d'appairage de la manette.

## Réglages

Le fichier `/data/local/xow/xow.conf` contient des lignes `CLÉ=valeur`.
Redémarrez le boîtier pour les appliquer. Les clés sont détaillées dans
[README.md](README.md#configuration) et dans `android/xow.conf.example`.

## Interface de contrôle

```
adb shell xowctl list
adb shell xowctl rumble all 40 40 20 20 500   # gauche droite gâchetteG gâchetteD (0-100), durée ms
adb shell xowctl stop all
adb shell xowctl led 1 blink 20
adb shell xowctl pair
```

## Limites

- Les vibrations des gâchettes ne peuvent pas venir des applications
  (Android < 12 n'expose qu'un vibreur par manette). Moonlight ne peut donc
  pas transmettre celles du PC. Seule l'interface de contrôle y accède.
- Une vibration longue unique (par exemple 5 s) va jusqu'au bout, même
  annulée. Les étapes de Moonlight durent 20 ms au plus.
- Android écrit un avertissement sans gravité à chaque étape de vibration :
  `Could not upload force feedback effect ... error 28`.
- La prise casque de la manette n'est pas prise en charge.

## Licence

GNU GPL version 2 ([LICENSE](LICENSE)).
Copyright (C) 2019 Medusalix, (C) 2026 contributeurs xow-android.
Xbox est une marque de Microsoft ; projet non affilié à Microsoft.
