# Utiliser le banc dans le navigateur

Le projet autonome est dans `testbench/as5600_onboard/`. Il lit le capteur et calcule les mesures sur l’ESP32 classique ; le PC affiche les instantanés reçus par HTTP. La page et ses ressources sont hébergées par l’ESP32, sans accès Internet.

## Montage et accès

- AS5600 : VCC sur3,3V, GND commun, SDA surGPIO21, SCL surGPIO22, DIR surGND.
- Garder les tirages du montage qualifié ; ne pas alimenter les lignes I²C en5V.
- Ouvrir [http://192.168.1.22/](http://192.168.1.22/) sur le même réseau local. Cette adresse DHCP peut changer ; utiliser l’adresse MAC de la carte indiquée par le routeur pour la retrouver.

La lecture et l’estimation tournent nominalement à100Hz. La page reçoit au plus5instantanés par seconde et conserve un historique local borné de300points. Elle affiche angle, vitesse signée, accélération signée, phase, état magnétique, âge à la copie et compteurs d’erreur. Les valeurs sont masquées lorsque la réponse est invalide, indisponible ou trop ancienne.

Une seule session HTTP applicative est admise. Utiliser un seul onglet pendant les essais ; fermer le tableau de bord avant une campagne du collecteur réseau.

## Essai manuel

1. Roue arrêtée : attendre le remplissage des fenêtres ; vérifier angle stable, vitesse proche de0 et phase d’arrêt.
2. Tourner lentement dans un sens, puis dans l’autre : vérifier la variation d’angle et le changement de signe de vitesse. Le signe dépend de l’orientation du montage, avec DIR fixé.
3. Accélérer, maintenir puis ralentir : observer vitesse, accélération et phases. L’accélération représente la variation de vitesse signée ; la classification accélération/décélération utilise la variation du module de vitesse.
4. Immobiliser la roue : vérifier le retour à l’arrêt après filtrage et confirmation. Un déplacement ou une perte du champ magnétique peut invalider les dérivées ; la reprise saine reconstitue leurs fenêtres.

La fréquence d’affichage de5Hz et le filtrage peuvent masquer des événements brefs. Les compteurs de phase sont mis à jour dans l’acquisition et ne dépendent pas de la fréquence de la page. Cet essai ne remplace pas une nouvelle calibration physique des seuils.

## Construire sans publier les identifiants

Depuis la racine du dépôt, avec ESP-IDF6.1.1 installé aux chemins du socle :

```powershell
./testbench/as5600_onboard/build.ps1
```

Sans configuration locale, le firmware construit garde le réseau désactivé. La configuration réelle se trouve uniquement dans `work/onboard-private-network-20261208/wifi.local.defaults`, exclu du dépôt par `work/`. Ne pas partager ce fichier, ses journaux ni les binaires/ELF/configurations dérivés.

```powershell
$privatePath = "$PWD/work/onboard-private-network-20261208"
./testbench/as5600_onboard/build.ps1 -WifiLocal "$privatePath/wifi.local.defaults" *> "$privatePath/build.log"
```

Le script ne programme pas la carte. La configuration locale utilise les clés `CONFIG_ONBOARD_WIFI_SSID` et `CONFIG_ONBOARD_WIFI_PASSWORD`. Les commandes et les exemples ne contiennent aucune valeur réelle.

## Vérification et limites

Les commandes des tests développeur sont dans le [README du projet](../testbench/as5600_onboard/README.md). Pour une capture réseau, navigateur fermé, employer un nouveau dossier de résultat :

```powershell
python tests/onboard/probe_http.py --ip 192.168.1.22 --output work/qualification-reseau-nouvelle
```

Le collecteur conserve les statuts, corps bruts et erreurs avant décodage. Ses durées PC et les âges de fermeture mesurés sur l’ESP sont deux observations distinctes.

Les [résultats indépendants](onboard-validation.md), le [contrat réseau](onboard-wifi.md), la [conception embarquée](onboard-estimation.md) et la [procédure de retour APP-only](onboard-recovery.md) précisent les preuves et limites. Le réseau utilise des allocations internes SDK autorisées parD-09 ; les stockages applicatifs restent statiques. Ce lot ne qualifie ni SteamVR, ni l’endurance, ni toutes les pannes internes SDK.
