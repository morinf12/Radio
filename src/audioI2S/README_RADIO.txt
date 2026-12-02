Copie reduite de ESP32-audioI2S 3.0.12 (schreibfaul1, GPL-3.0, voir LICENSE)
https://github.com/schreibfaul1/ESP32-audioI2S/tree/3.0.12

Modifications pour la radio :
- Les decodeurs Vorbis, Opus et FLAC sont retires (environ 127 Ko de flash)
  pour que le firmware Radio + Bluetooth tienne dans une partition OTA.
  Seuls leurs fichiers .h sont gardes ; codec_stubs.cpp fournit des fonctions
  vides : un flux Vorbis/Opus/FLAC est refuse ("could not be initialized").
- MP3 et AAC fonctionnent normalement.
- Audio.cpp : le destructeur arrete la tache interne "PeriodicTask", et
  stopAudioTask() la laisse se terminer d'elle-meme (avant : elle survivait
  a delete et plantait). Lignes marquees [radio].
