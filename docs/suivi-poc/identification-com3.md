# Identification de la cible COM3

Date : 23 novembre 2026. État : **silicium identifié ; carte et câblage physique non validés.**

## Résultat

La cible raccordée à COM3 est un **ESP32-D0WD-V3**, révision v3.1. C'est un ESP32 classique et non un ESP32-S3. La cible de compilation du POC est donc `esp32`.

La lecture a utilisé l'outil Espressif `esptool v5.6.0`, installé dans l'environnement local `C:/Users/{utilisateur}/Documents/Codex/work/esp-identification-venv` :

```powershell
& 'C:/Users/{utilisateur}/Documents/Codex/work/esp-identification-venv/Scripts/python.exe' -m esptool --port COM3 --no-stub chip-id
```

Extrait du résultat observé :

```text
Detecting chip type... ESP32
Connected to ESP32 on COM3:
Chip type:          ESP32-D0WD-V3 (revision v3.1)
```

La commande a réussi. `--no-stub` a empêché le chargement du stub de l'outil en RAM ; aucune mémoire flash ou eFuse n'a été écrite. La puce a ensuite été réinitialisée par RTS. L'outil indique qu'un ESP32 ne possède pas de chip ID et a lu son adresse MAC à la place.

## Brochage du banc

| Liaison | Affectation logicielle retenue | État physique |
| --- | --- | --- |
| SDA | GPIO21 ESP32 → SDA AS5600 | À relever sur la carte : exposition, sérigraphie, continuité et disponibilité |
| SCL | GPIO22 ESP32 → SCL AS5600 | À relever sur la carte : exposition, sérigraphie, continuité et disponibilité |
| Masse | GND ESP32 ↔ GND AS5600 | À vérifier hors tension avant raccordement |
| Alimentation / tirages | Domaine 3,3 V si le breakout AS5600 le permet ; tirages I²C vers 3,3 V | Référence du breakout, régulateur et résistances à vérifier ; aucun tirage 5 V vers ESP32 |

ESP-IDF configure séparément les GPIO SDA et SCL du contrôleur I²C : GPIO21 et GPIO22 sont donc une affectation logicielle valide sur l'ESP32 détecté. Cela ne permet pas de connaître la position de ces signaux sur les connecteurs de la carte.

## Limites et prochaine vérification

L'opération ne détermine pas le modèle commercial de la carte ou du module, la taille de flash, la RAM, la présence de PSRAM, ni l'état du capteur. Elle ne valide pas une transaction I²C. Avant mise sous tension du capteur, relever le modèle du breakout, la sérigraphie et les résistances ; vérifier ensuite le câblage à l'ohmmètre hors tension.

Si GPIO21 ou GPIO22 est indisponible sur la carte, une autre paire de GPIO configurable pourra être choisie à partir du relevé physique et reportée dans le profil. Aucun changement de cette nature n'est fait par ce rapport.

## Références

- [ESP-IDF v5.4.4 — I²C pour ESP32](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/peripherals/i2c.html)
- [ESP-IDF v5.4.4 — GPIO pour ESP32](https://docs.espressif.com/projects/esp-idf/en/v5.4.4/esp32/api-reference/peripherals/gpio.html)
- [Fiche ESP32-WROOM-32E/UE](https://documentation.espressif.com/esp32-wroom-32e_esp32-wroom-32ue_datasheet_en.html) : exemple de modules qui peuvent intégrer cette puce ; elle n'identifie pas le module présent.
