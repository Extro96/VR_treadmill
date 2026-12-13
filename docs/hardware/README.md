# Cartes du projet

| Identifiant | Cible confirmée | Contrat matériel |
| --- | --- | --- |
| `treadmill-as5600-com3` | ESP32-D0WD-V3, silicium rév. 3.1, flash JEDEC 4 Mio, cible ESP-IDF `esp32`. Le modèle et la révision commerciale de la carte, le module et la référence du breakout AS5600 restent à relever. | [as5600-com3.json](as5600-com3.json) |

COM3 est le port observé sur le poste du banc. Les preuves sont dans
[l’identification de la cible](../suivi-poc/identification-com3.md), les
[décisions D-09 et D-11](../decisions.md) et le
[relevé matériel](../suivi-poc/etape-04-materiel.md). La version du SDK et
les outils sont consignés dans le [guide de build](../build.md).

Le contrat reprend le [schéma des agents](../../tools/my_agents/docs/hardware.md).
Le valider depuis la racine du projet avec
`python tools/my_agents/scripts/firmware.py validate --contract docs/hardware/as5600-com3.json`.
Créer un contrat par carte ou par révision de câblage qualifiée et conserver les preuves
correspondantes. L’identifiant de révision du contrat repose sur le silicium
mesuré sur ce banc. La révision commerciale et les marges électriques restent
à documenter. La révision 2 ajoute les preuves et limites du flash de
développement pour la configuration passive du banc sur COM3.
L’historique de récupération APP-only est disponible dans
[onboard-recovery.md](../onboard-recovery.md).

## Essais liés au banc AS5600

Le montage actuel utilise un axe sur roulement à billes à frottement élevé.
Selon l’opérateur, l’axe s’arrête net au relâchement. Pour les essais
d’estimation, le délai mesuré est celui de la détection logicielle après
le dernier mouvement observable de l’encodeur.

| Identifiant | Observation attendue |
| --- | --- |
| `I2C-READS` | Créneaux à 10 ms, comptage des erreurs et des sauts, transaction admise à 2 ms maximum en acquisition nominale. |
| `I2C-MAGNET-RECOVERY` | Invalidité et reprise sur perte puis retour de l’aimant, avec les compteurs correspondants. |
| `I2C-WAVEFORM` | Niveaux électriques et montée de SDA/SCL vérifiés sur le montage réellement utilisé. |
| `HTTP-COMPLETE-RESPONSES` | Longueurs annoncées et reçues identiques pour les trois routes et fermetures dans la limite serveur de 250 ms. |
| `HTTP-RECONNECT` | Mesures masquées en cas d’erreur et reprise automatique après retour de l’API. |
| `ACQUISITION-UNDER-HTTP-LOAD` | Comparaison des erreurs, sauts et durées I²C avec et sans rechargements et clients lents. |
