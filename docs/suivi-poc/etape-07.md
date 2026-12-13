# Étape 7 — page de diagnostic

30 novembre 2026. Périmètre : ressource HTML autonome et tests de contrat de son client, conformément à D-20. L’intégration en flash et l’API HTTP relèvent du lot embarqué de l’étape 6.

## État courant

Page implémentée et testée comme composant ; test indépendant de contrat passé. Contrôle visuel navigateur non réalisé : le navigateur intégré n’a pas pu joindre le serveur local ; le contrôle Windows a ensuite été arrêté par l’outil, incapable de déterminer l’URL active avec la confiance requise. Aucun contournement n’a été tenté. Ce point et les essais sur ESP32 restent ouverts, sans revendication de recette complète.

## Réalisé

`firmware/main/web/index.html` contient CSS et JavaScript sans dépendance externe. Le client accepte le schéma JSON `1` complété du champ obligatoire `source` (`REAL` ou `SIMULATED`), ne mêle pas l’horloge navigateur à l’horloge ESP, conserve les temps 64 bits en chaînes validées par `BigInt`, limite son historique à 300 éléments et marque les valeurs invalides par des lacunes.

Une seule requête est en vol. La demande porte `cache: no-store`, expire côté navigateur après 500 ms et se reprogramme à 100 ms après succès, avec repli borné à 2 s après erreur. Les doublons et paquets anciens ne renouvellent ni l’historique ni l’âge ; un `boot_id` distinct réinitialise le domaine de séquence. L’interface affiche séparément l’état Wi-Fi, l’âge conservateur, la santé magnétique, les compteurs et la source. `SIMULATED` est visible en tête de page.

`tests/web/fixture-server.js` est un outil local facultatif : ses réponses mobiles sont expressément `SIMULATED`. Il ne représente ni le firmware, ni une connexion Wi-Fi ESP32, ni le capteur.

## Vérification de composant

Commande exécutée depuis la racine :

```powershell
node tests/web/test_monitor.js
```

Résultat attendu : `web monitor component: 10025 checks, 0 failed`.

Les cas couvrent les bornes `uint64`/signées, champ source, cohérence validité/null et temporelle, Wi-Fi, doublon, paquet ancien, retour modulo de séquence, redémarrage, accélération maintenue, corps HTTP fragmenté ou dépassant 2 048 octets et 10 000 publications pour la borne 300.

### Correction d’oracle — 30 novembre 2026

Le premier contrôle de cohérence ajoutait à tort l’interdiction de `sample_us=0`. SWR034 n’exige une cohérence d’ordre que pour les horodatages non nuls : la vue initiale `sequence=0`, avec grandeurs invalides et dates nulles, reste admise. Le test hôte antérieur annoncé à 10 025 contrôles a donc vérifié une condition trop stricte ; il n’est pas reclassé en preuve de cette condition. Le test courant remplace ce cas par une vue initiale invalide admise et conserve les rejets de publication antérieure à la mesure ou de centres temporels postérieurs à celle-ci lorsque les dates sont non nulles.

Pour une inspection locale de la fixture seulement :

```powershell
node tests/web/fixture-server.js
```

Ouvrir ensuite `http://127.0.0.1:8081/`. Le serveur fournit la page uniquement pour sa vérification indépendante future : `/api/snapshot?mode=duplicate`, `reboot`, `malformed` et `slow` exercent les transitions prévues. Toutes les réponses et l’interface portent la source `SIMULATED`. L’URL ESP32 réelle devra être vérifiée après l’intégration HTTP.

## Limites et retour arrière

Le test est un test de composant Node 16.13.1, pas une validation navigateur indépendante ni un essai Wi-Fi/capteur. Le comportement réel de rendu, les coupures, réponses lentes, la page servie en flash et le budget SDK restent à valider par le testeur puis sur la carte reconnectée. Le retour arrière consiste à retirer `firmware/main/web/`, `tests/web/` et ce compte rendu ; l’API de l’étape 6 reste alors intacte.
