# ESP32 Internet Radio

Boîtier de radio Internet basé sur :

- **Wemos MiniKit ESP32** (ESP32-D0WDQ6, 4 MB flash)
- **Écran TFT ST7789V3** 240×280 px (SPI)
- **DAC I2S PCM5102**
- **4 boutons-poussoirs** (précédent / suivant / play-pause / stop)

Interface web en français : page principale, configuration Wi-Fi, mise à jour
OTA, page de debug. Stations Montréal préchargées.

## Câblage

### TFT ST7789V3 (SPI - HSPI)
| Signal | GPIO | Notes                                                |
|--------|------|------------------------------------------------------|
| SCL    | 32   | SPI clock                                            |
| SDA    | 21   | SPI MOSI                                             |
| RES    | 17   | Reset                                                |
| DC     | 4    | Data / Command                                       |
| CS     | 16   | Chip Select                                          |
| BLK    | 2    | Rétroéclairage PWM (strapping pin - LOW au boot)     |
| VCC    | 3V3  |                                                      |
| GND    | GND  |                                                      |

### PCM5102 (I2S DAC)
| Signal | GPIO / Pin | Notes                                          |
|--------|------------|------------------------------------------------|
| BCK    | 5          | Bit clock (strapping pin - HIGH au boot)       |
| DIN    | 23         | Données                                        |
| LCK    | 19         | LR clock                                       |
| SCK    | GND        | Forcer à GND (utilise la PLL interne)          |
| FMT / XMT / FLT / DEMP | GND | Format I2S 16-bit standard            |
| VIN    | 3V3 ou 5V  | 3V3 sur la plupart des breakouts; 5V OK si LDO embarqué |
| GND    | GND        |                                                |

### Boutons (actifs LOW, pull-up interne)
| Bouton | GPIO | Rôle                                  |
|--------|------|---------------------------------------|
| LEFT   | 27   | Canal précédent                       |
| RIGHT  | 25   | Canal suivant                         |
| ROUND  | 22   | Play / Pause                          |
| STOP   | 26   | Stop (déconnexion du flux)            |

Câblage : une borne du bouton vers le GPIO, l'autre vers GND.

Les broches sont définies dans [config.h](config.h).

## Compilation

```powershell
pio run                 # build
pio run -t upload       # flash
pio device monitor      # serial
```

## Premier démarrage

1. La radio démarre en point d'accès **`Radio`** (mot de passe `radio1234`).
2. Connectez-vous avec un téléphone ou un PC : la page captive s'ouvre.
3. Sélectionnez votre Wi-Fi domestique, entrez le mot de passe, validez.
4. La radio redémarre et se connecte. Trouvez son IP sur le routeur ou via
   mDNS (`http://radio.local`).
5. Ouvrez l'interface web pour gérer les stations et le volume.

## Contrôles

### Physiques
- **LEFT** : canal précédent
- **RIGHT** : canal suivant
- **ROUND** : play / pause (mute toggle si déjà en lecture)
- **STOP** : arrêt complet, déconnexion du flux

Le volume est géré uniquement par l'interface web.

### Affichage TFT
- En-tête « Radio » + indicateur Wi-Fi
- Carte centrale avec le numéro du canal en grand
- Trois icônes de transport (▶ PLAY, ❚❚ PAUSE, ■ STOP) - l'icône
  correspondant à l'état courant est mise en surbrillance

## Pages web

- `/`        : lecture, volume, gestion des stations, rétroéclairage
- `/wifi`    : scan Wi-Fi, connexion, nom d'hôte, redémarrage
- `/update`  : mise à jour OTA via fichier `.bin`
- `/debug`   : pavé 4 boutons virtuels (LEFT/RIGHT/ROUND/STOP) +
               état temps réel

## Notes

- Bibliothèque audio : [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S)
  (schreibfaul1).
- Le canvas d'affichage (134 KiB) est alloué en PSRAM si disponible,
  sinon le rendu se fait directement sur le panneau.

## Mode Bluetooth (enceinte)

La radio peut aussi servir d'enceinte Bluetooth (A2DP) pour un téléphone :
YouTube Music, Spotify, etc. jouent depuis l'appli du téléphone, le son sort
par le PCM5102.

- **Passer en Bluetooth** : appui long (2 s) sur **STOP**, ou bouton
  « Passer en mode Bluetooth » dans l'interface web. La radio redémarre.
- **Associer** : sur le téléphone, chercher l'appareil nommé comme le nom
  d'hôte (par défaut « Radio »). Au démarrage suivant, la radio se reconnecte
  au dernier téléphone associé.
- **Boutons en mode Bluetooth** : GAUCHE = piste précédente, DROITE = piste
  suivante, ROND = lecture / pause (appui long : une piste à la fois), STOP (court) = rappel à l'écran,
  STOP (2 s) = retour au mode radio.
- **Écran** : nom du téléphone, titre et artiste (AVRCP).
- **Une piste à la fois** : appui long (1 s) sur **ROND** active ou désactive
  ce mode (« 1 piste » en haut à droite). À la fin d'une piste, la radio met
  le téléphone en pause sur la piste suivante au lieu de continuer. ROND la
  relance.
- **En pause**, GAUCHE / DROITE changent de piste **sans relancer** la
  lecture.
- **Volume** : réglé depuis le téléphone, mémorisé entre les redémarrages.

Le Wi-Fi, l'interface web et l'OTA sont **coupés en mode Bluetooth** (pas
assez de RAM sans PSRAM pour faire tourner Wi-Fi et Bluetooth Classic avec
l'audio). Pour une mise à jour OTA, repasser d'abord en mode radio.

**Secours** : maintenir **STOP** enfoncé pendant la mise sous tension force
le mode radio.

## Compiler avec l'Arduino IDE

Le projet se compile aussi bien avec PlatformIO (`pio run`) qu'avec
l'Arduino IDE 2.x. Ouvrir **`Radio.ino`** (le dossier doit rester nommé `Radio`).

### 1. Carte ESP32

- *Fichier > Préférences > URL de gestionnaire de cartes supplémentaires* :
  `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
- *Outils > Carte > Gestionnaire de carte* : installer **esp32 par Espressif,
  version 2.0.17**. **Pas la 3.x** : ESP32-audioI2S 3.0.12 et `ledcSetup()`
  exigent le cœur 2.x.

### 2. Réglages (menu Outils)

| Réglage          | Valeur                                              |
|------------------|-----------------------------------------------------|
| Carte            | ESP32 Dev Module                                    |
| Partition Scheme | No OTA (2MB APP/2MB SPIFFS) *(voir note)*           |
| Flash Mode       | DIO                                                 |
| Flash Size       | 4MB (32Mb)                                          |
| Upload Speed     | 921600                                              |
| Core Debug Level | Warn                                                |

Note : la vraie table de partitions est le fichier **`partitions.csv`** du
projet (deux partitions OTA de 1,94 Mo, sans SPIFFS), que l'Arduino IDE utilise
automatiquement quand il est dans le dossier du croquis. Le choix « No OTA
(2MB APP) » sert seulement à ce que l'IDE accepte un programme de plus de
1,9 Mo ; l'OTA fonctionne quand même grâce à `partitions.csv`.

### 3. Bibliothèques

Par *Outils > Gérer les bibliothèques* :
- **ArduinoJson** (Benoit Blanchon), version 7.x
- **Adafruit GFX Library**
- **Adafruit ST7735 and ST7789 Library** (accepter d'installer Adafruit BusIO)

Par *Croquis > Inclure une bibliothèque > Ajouter la bibliothèque .ZIP* :
- ESP32-A2DP :
  https://github.com/pschatzmann/ESP32-A2DP/archive/refs/heads/main.zip

### 4. Mise à jour OTA depuis l'Arduino IDE

*Croquis > Exporter les binaires compilés*, puis envoyer le fichier
`build/.../Radio.ino.bin` par la page `/update` de la radio.

La version affichée est la date de compilation (`FW_VERSION` dans `config.h`),
car l'Arduino IDE n'exécute pas `version_build.py`.

## Taille du firmware et partitions

Radio + Bluetooth dépasse les 1,9 Mo d'une partition `min_spiffs`. Pour que
ça tienne :

- **`partitions.csv`** : deux partitions OTA de 1,94 Mo, pas de SPIFFS (non
  utilisé). `nvs` reste au même endroit : Wi-Fi, stations et volume sont
  conservés. **Ce changement exige un téléversement USB une seule fois**
  (`pio run -t upload`) ; ensuite l'OTA fonctionne comme avant.
- **ESP32-audioI2S 3.0.12 est copiée dans `src/audioI2S/`**, sans les
  décodeurs Vorbis, Opus et FLAC (environ 127 Ko). MP3 et AAC fonctionnent ;
  une station Vorbis/Opus/FLAC est refusée.

