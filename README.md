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
