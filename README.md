# Owon Multimeter — plugin OBS

[![Release](https://img.shields.io/badge/release-v1.0.0-blue)](https://github.com/retroredrum/Owon-OBS/releases/latest)
[![OBS 30/31/32](https://img.shields.io/badge/OBS-30%20%7C%2031%20%7C%2032-informational)](https://obsproject.com)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

Affiche en direct dans une scène OBS les mesures d'un multimètre **Owon
B35T+ / B41T+** connecté en **Bluetooth BLE**, sous la forme d'un panneau
« écran bleuté 7 segments » inspiré de l'afficheur d'origine.

![aperçu](docs/preview.png)

## Fonctionnalités

- Connexion BLE **sans privilèges root** via l'API **BlueZ D-Bus** (GIO).
- Affichage : **grande valeur + unité**, **mode** (DC / AC), **drapeaux de statut**
  (HOLD / REL / AUTO / MIN / MAX), **led de connexion**.
- **Icônes** : diode (« ▶| » + « V ») et continuité (ondes + « Ω »).
- **Alerte pile faible** : affichée uniquement si nécessaire, dans la couleur du texte.
- **Chiffres nets** (halo doux optionnel, désactivé par défaut).
- **Marge intérieure** réglable (distance entre le texte et le bord).
- Reconnexion automatique, détection « hors-ligne » (« ---- ») et « OL »
  (sondes ouvertes).
- Style personnalisable (couleurs, unité, mode, led, taille).
- Ne dépend que du **cœur de libobs** + **GIO** (déjà utilisé par OBS) :
  pas de Qt, pas de shader précompilé → compatible **OBS 30 / 31 / 32**.

## Modes gérés

V DC/mV, A DC/AC (A / mA / µA), Ω (Ω / kΩ / MΩ), diode, continuité,
capacité (nF / µF), fréquence (Hz), rapport cyclique (%), température (°C / °F),
hFE, NCV. Les unités utilisent les vrais symboles **µ**, **°** et **Ω**, et les
modes diode/continuité ont leurs **icônes** (▶| + V, ondes + Ω).

## Pré-requis

- Linux avec BlueZ (`bluetoothctl` fonctionnel).
- Un adaptateur Bluetooth **standard** (celui qui sert au casque/manette suffit).
- Le dongle USB propriétaire Owon (`TI CC2540 … /dev/ttyACM0`) **n'est pas**
  utilisé : on passe par l'adaptateur standard.

### Compilation

Il faut les en-têtes de développement d'OBS et les en-têtes SIMDe :

```sh
sudo apt install libobs-dev libsimde-dev    # obs-studio est déjà installé
```

> Si `libsimde-dev` n'est pas disponible, récupérer les en-têtes SIMDe
> (header-only) et passer `SIMDE_INC=/chemin/vers/simde`.

## Compilation & installation

### Avec Make (recommandé)

```sh
make                 # ou : make SIMDE_INC=/chemin/vers/simde
make install         # copie vers ~/.config/obs-studio/plugins/owon-multimeter
```

### Avec CMake

```sh
cmake -B build -DSIMDe_INCLUDE_DIR=/chemin/vers/simde .
cmake --build build
cmake --install build
```

Le plugin est installé dans :

```
~/.config/obs-studio/plugins/owon-multimeter/bin/64bit/owon-multimeter.so
```

## Utilisation

1. Allumer le multimètre en mode Bluetooth (il s'annonce sous le nom **BDM**).
2. Dans OBS : **Sources ▸ + ▸ Owon Multimeter**.
3. Ouvrir les **Propriétés** de la source et renseigner l'**adresse Bluetooth**
   du multimètre (ex. `00:35:FF:DB:8A:18`) ou son nom `BDM`.

Pour trouver l'adresse :

```sh
bluetoothctl --timeout 10 scan on | grep BDM
```

> L'adresse MAC est la méthode la plus fiable : une fois l'appareil connu de
> BlueZ, il se reconnecte automatiquement même quand il n'émet plus.

### Paramètres de la source

| Paramètre | Description |
|---|---|
| Meter model | `B35T+ / B41T+` |
| Bluetooth address or name | adresse MAC (recommandé) ou nom (`BDM`) |
| Refresh interval | intervalle minimal de rafraîchissement de l'affichage (ms) |
| Offline timeout | délai sans trame avant affichage « ---- » (ms) |
| Show unit / Show mode / Show connection LED | éléments affichés |
| Show low-battery warning | icône pile faible (affichée seulement si nécessaire, couleur du texte) |
| Digit glow (soft halo) | halo doux autour des chiffres (désactivé par défaut) |
| Show status flags | drapeaux HOLD / REL / AUTO / MIN / MAX |
| Internal padding, text to edge | marge intérieure : distance texte ↔ bord de l'afficheur (px) |
| Digit / Background / Label color | couleurs du panneau |
| Width / Height | taille du panneau en pixels |

## Test de la couche BLE (hors OBS)

```sh
make test
./build/owon_ble_test 00:35:FF:DB:8A:18    # ou : ./build/owon_ble_test BDM
```

Affiche les trames décodées en direct pendant 20 s.

## Niveau de pile

Le multimètre **ne transmet pas un pourcentage de charge**, mais un simple
**drapeau « pile faible »** (bit 3 du mot de statut). L'icône n'est donc
affichée **que lorsque ce drapeau est levé**, dans la couleur du texte.

## Dépannage

- **La source reste sur « ---- »** : vérifier l'adresse MAC, allumer le
  multimètre, s'assurer que `bluetoothctl` fonctionne. Les logs OBS
  (**Aide ▸ Logs**) contiennent les messages `[owon-ble]`.
- **Le nom `BDM` n'est pas trouvé** : le multimètre n'est pas forcément en train
  d'émettre (il s'endort). Utiliser l'adresse MAC.
- **Changement de version d'OBS** : aucun rebuild tant que l'ABI de `libobs`
  ne change pas (le plugin est lié à `libobs.so.30`).

## Architecture

```
src/owon_protocol.[ch]   décodage des trames 6 octets (aucune dépendance)
src/owon_ble.[ch]        client BlueZ GDBus + thread (aucune dépendance OBS)
src/owon_display.[ch]    rendu CPU 7 segments + police (aucune dépendance OBS)
src/owon_source.c        source OBS + propriétés + rendu final
src/font8x8.h            police 8x8 (domaine public)
```

Décodage des trames porté depuis
[IgrekLg/Owon-Multimeters](https://github.com/IgrekLg/Owon-Multimeters)
(caractéristique `0000fff4`, handle `0x002e`).

## Licence

Code sous licence MIT (voir `LICENSE`) sauf `src/font8x8.h` (domaine public).
