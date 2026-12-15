# Instructions complémentaires de la discussion actuelle

Ces demandes complètent H01–H05. Elles sont des instructions utilisateur actuelles ; elles priment sur les propositions techniques de l’ancien assistant.

## U01 — Demande de spécification et de POC

> Rédige la spécification technique et développe un POC de banc d’essai pour un projet de locomotion VR open source, avant intégration mécanique. Architecture retenue : AS5600 I²C (angle 12 bits) vers ESP32-S3 sous ESP-IDF/FreeRTOS, mesure vitesse et sens de rotation, Wi-Fi UDP vers un PC SteamVR, avec tests latence, jitter, pertes et retour au neutre lors de perte de liaison. Le POC doit permettre aussi l'injection de données simulées sans matériel, pour qualifier la connexion et l'intégration SteamVR sous Windows et Linux/Steam Frame. Propose une architecture logicielle réaliste, vérifie les API SteamVR/OpenVR et les possibilités de pilotes virtuels, livre spécifications, sources de firmware, récepteur et éventuel pilote/bridge, instructions build/test, protocoles et critères d'acceptation. Évite toute revendication de compatibilité non testée. Privilégie la méthode la plus simple de bout en bout, et sépare les étapes de validation réseau et SteamVR. Utilise des licences open source adaptées.

## U02 — Demande documentaire et mémoire

> Parfait, nous allons reprendre du début. Avec tes nouveaux agents, en utilisant Doorstop pour réaliser le documentation et l'historique complet de la discussion d'origine, rédige moi le cahier des charges et les spécifications logicielles qui en découle.
> Je rappelle que nous sommes en embarqué. L'allocation dynamique est formellement interdite, nous devons être maître des espaces mémoires alloués et pouvoir adapter notre architecture au système.
> Cela nous permettra de faire évoluer nos choix techniques en conséquence, notamment la possibilité d'ajouter de la SDRAM à l'ESP32 que nous avons déjà choisi.
> La documentation doit être claire, lisible par une personne technique standard et direct to the point.

## U03 — Règles C

Les instructions C fournies pour le projet s’appliquent à tout futur code C : C11, types à largeur fixe, calcul sans flottants, variables locales initialisées au début des fonctions, documentation anglaise, fonctions à retour unique et modèle de statut `ret`, constantes nommées, sections et formatage prescrits. Le présent dossier n’ajoute aucun code C.

La règle générique autorisant une allocation si nécessaire n’a pas créé d’exception à U02 pour ce projet. U07 accepte ensuite la seule exception interne SDK décrite dans D-09 ; notre code propre reste sans appel d’allocateur. Le texte des règles C et la citation U02 ne sont pas réécrits rétroactivement.

## U04 — Information matérielle disponible

> J'ai uniquement l'information que c'est une Esp32 Wroom-32

Cette indication récente rouvre le choix de cible : WROOM-32 classique est distinct d’ESP32-S3. Elle ne décide pas implicitement d’acheter une autre carte. La référence complète et la mémoire réellement présente restent à confirmer.

## U05 — Conception détaillée du banc physique

Texte utilisateur, conservé tel que transmis ; `&#x20;` est l’entité d’espace présente dans la source.

> On va avancer sur la partie FW et capteur. Je veux que l'on réalise la partie conception détaillée fonction par fonction. Nous allons nous arrêter à ce qui est nécessaire pour valider les interactions entre le capteur et l'ESP32.
>
> Je vais réaliser de mon côté un module de validation physique.
>
> Ce module sera composé de :&#x20;
>
> - Une roue libre sur lequel sera collé l'aimant.
> - Le capteur en position fix devant.
> - L'esp32 branché sur le capteur.
>
> De ton côté je veux que tu réalises la conception logiciel des composants nécessaires pour valider la lecture et la visualisation des éléments qui nous serons nécessaires pour avancer sur le POC. Je veux pouvoir connecter l'ESP à mon routeur WIFI, puis accéder à son adresse IP et visualiser les retours du capteurs tel que son angle, sa vitesse, phases d'accélérations/décélérations etc.

Le message ultérieur « Reprend » demande la reprise de ce travail après interruption ; il ne change pas son périmètre. U05 demande une conception logicielle, pas l’implémentation d’un firmware ou d’une page web dans le présent lot. À la date d’U05, sa demande de Wi-Fi ne constituait pas une exception à U02. L’accord explicite U07 ci-dessous fait ensuite évoluer cette politique ; les citations U02/U05 restent inchangées.

## U06 — Question sur les composants standard

Texte utilisateur exact :

> Peut-on maitriser la mémoire alloué aux composants standards ?

### Proposition antécédente de l’assistant

L’extrait suivant provient de la réponse de l’assistant, pas d’une instruction utilisateur. Il explicite l’exception à laquelle se réfère l’accord U07. La mise en forme de la réponse est simplifiée ; les formulations sont conservées.

> Pour notre banc, je recommande une politique concrète :
> 1. Cœur capteur entièrement statique, sans allocation dynamique dans notre code.
> 2. Dépendances SDK explicitement autorisées à allouer, avec configuration figée et ressources limitées.
> 3. Budget mémoire établi par configuration et qualification : démarrage, trafic maximal prévu, client lent, connexions répétées et reconnexions Wi-Fi.
> 4. Surveillance de la fragmentation et des échecs : mémoire libre minimale, plus grand bloc disponible, traces d’allocation et traitement défini d’une allocation refusée.
> 5. Acquisition indépendante du réseau : une saturation HTTP doit entraîner un refus de service ou une perte de télémétrie maîtrisée, sans bloquer la lecture du capteur.

> Ce serait toutefois une évolution explicite de notre contrainte actuelle : « application statique et allocations SDK encadrées », au lieu de « aucune allocation dynamique dans tout l’embarqué ».

## U07 — Acceptation explicite de l’exception

Texte utilisateur exact :

> Modifie la contrainte actuelle pour autoriser cette exception.

Autorité produit : utilisateur. Date de transcription et d’acceptation consignée : 22 novembre 2026. L’antécédent est la politique proposée dans la réponse à U06, pas une autorisation générale de toute allocation. La règle courante est définie dans D-09/REQ003 ; elle permet les allocations internes SDK au démarrage et en fonctionnement, sous budget/configuration/qualification, et conserve notre code statique sans allocateur direct. La demande suivante « Reprend » poursuit ce travail après interruption et ne révoque pas l’accord. Aucun code d’implémentation n’est demandé par ce changement documentaire.

## U08 — Point d’accès, portail captif, hub et répartition des réglages

Texte utilisateur exact, 14 décembre 2026 :

> Parfait. Maintenant j'ai plusieurs sujets à traiter et tu vas rédiger la documentation doorstop associée :
>
> * Si il n'est pas connecté à un réseau, l'ESP32 va se mettre en mode access point pour permettre aux gens de le configurer depuis leur téléphone, tablette ou PC.
> * En access point il fait un captive portal qui permet au gens d'accéder directement à sa page de conf
> * On reprend la page HTTP pour en faire un vrai HUB de configuration et de tests
>    * J'aimerais un test pour savoir si un aimant est compatible. En fonction de l'utilisateur, il peut avoir besoin de mettre un aimant plus ou moins puissant. Il faut pouvoir savoir si il est compatible et si il est positionné à la bonne range.
> * J'aimerais connaitre la part de ce qui configurable entre le driver et l'ESP32
>    * La vitesse de rotation/profondeur de stick, configurable via l'ESP ?
>    * Prévoir un canal dédié à la configuration entre l'ESP et le driver pour transiter ces infos ?
>    * On stock ces infos dans l'ESP et il les pousse au driver dès que les premiers échanges se font ?

Autorité produit : utilisateur pour les quatre besoins (REQ024 à REQ027).
Les trois questions sur la répartition des réglages sont des questions, pas
des décisions : la réponse est une proposition (REQ028, D-24) en attente de
validation. Le point d’accès du PC utilisé pendant les essais de D-23 reste
un mode dégradé et n’est pas visé par cette demande.

## U09 — Transmission automatique des identifiants

Texte utilisateur exact, 14 décembre 2026 :

> Sans oublier la connexion automatique à un réseau via transmission des secrets wifi comme on peut l'avoir sur des chromescasts ou des aspirateurs connectés

Autorité produit : utilisateur pour le besoin (REQ029). La première
proposition de mécanisme (BLE Espressif) est remplacée après U10.

## U10 — Arbitrages sur la PR 2

Texte utilisateur exact, 14 décembre 2026 :

> * D-24 : Très bon premier jet. Il faudrait peut-être mieux ouvrir un lien TCP afin de garantir l'envoi et la réception des données. Je ne sais pas si on peut l'ouvrir ponctuellement à la demande de l'ESP32.
> * Point d'accès ouvert
> * Bonne proposition. Bouton resté enfoncé 10sec forcera le reset en point d'accès. Un jeu de lumière sur une led que l'on ajoutera indiquera l'état du module en tout temps et permettra le débogage. Prévoir led RGB adressable ainsi que des séquences de clignottement/couleur.
> * J'aimerais ne pas dépendre d'une application si possible et encore moins une appli tierce.
> * Alimenté en 3.3V

Autorité produit : utilisateur. Décisions : AP de mise en service ouvert
(SWR040) ; bouton maintenu 10 s pour le retour en AP (REQ031, SWR056) ;
LED RGB adressable avec séquences (REQ030, SWR054, SWR055) ; aucune
application, en particulier tierce (REQ029, SWR053) ; AS5600 alimenté en
3,3 V (SWR046, SWR047). D-24 est validée comme premier jet ; le canal de
configuration passe en TCP (SWR049). La question de l’ouverture par l’ESP32
reçoit une réponse dans la conception (§6) : possible, mais une connexion
ouverte par le driver est recommandée. L’effacement par le bouton est
interprété comme l’oubli des seuls identifiants Wi-Fi, profils conservés.

## U11 — Questions sur l’AGC, le Bluetooth et le coût du TCP

Texte utilisateur exact, 14 décembre 2026 :

> Que représente l'AGC ? Il est possible d'alimenter l'AS5600 en 5V et on obtiendrait quelque chose de mieux ?
> Si on garde le Bluetooth pour l'authentification WiFi, qu'est-ce que cela implique en terme de place dans le FW et de dev ?
> J'accepte ta proposition sur le TCP si cela ne consomme pas de ressources sur l'ESP32 qui risquerait de dégrader ses performances.

Autorité produit : utilisateur. Le canal TCP ouvert par le driver est
accepté sous condition de ne pas dégrader les performances de l’ESP32 ; la
condition est chiffrée dans la conception (§6) et devient un critère de
TST038. Le 3,3 V est conservé. Le Bluetooth reste écarté tant que
l’utilisateur ne le redemande pas ; son coût est documenté (§4).

## U12 — Validation et fusion

Texte utilisateur exact, 14 décembre 2026 :

> Et bien c'est parfait. On garde le 3.3V. On passe sur ta proposition pour le TCP et on abandonne le Bluetooth pour rester sur ta proposition.
> Fusionne

Autorité produit : utilisateur. Tranché : AS5600 en 3,3 V ; canal de
configuration TCP 8083 ouvert par le driver, sans trafic en régime établi
(SWR049) ; Bluetooth abandonné, mise en service par portail captif et WPS
(SWR052, SWR053). Fusion de la PR 2 demandée. Le reste de la table D-24 et
les points listés comme ouverts dans la conception (§10) restent à valider.


## U13 — Réglages de la vitesse et du sprint dans le hub

Texte utilisateur exact, 14 décembre 2026 :

> Dans les taches restantes, il y a quand même une partie à refaire sur la page web pour rendre les paramétrage plus user friendly :
>
> * Un bouton qui lance un enregistrement sur 10sec pour calculer la vitesse moyenne de l'utilisateur (Pour déterminer le 100% du joystick)
>    * Ou peut-être une fonction plus intelligente qui attend que la vitesse moyenne se stabilise pour l'enregistrer
> * Un bouton qui permet de setter si le driver clique ou reste appuyé pour sprinter
> * La paramétrage des hystérysis de sprint
> * Valeur de début du sprint (% par rapport à la vitesse de marche ?)

Autorité produit : utilisateur pour le besoin (REQ032). Le mécanisme
(détection de stabilisation, pourcentages de la vitesse de marche, schéma 2
du profil, client TC01 dans le driver) est une proposition (D-27, SWR058,
SWR059) à valider sur le tapis.

## U14 — Précision sur la pleine échelle

Texte utilisateur exact, 15 décembre 2026, à propos de D-27 :

> Joystick à fond c'est 100%, le sprint est forcément au dessus

Autorité produit : utilisateur. La vitesse de marche mesurée correspond au
joystick à fond ; le réglage de pleine échelle en pourcentage est retiré ;
le début du sprint est borné de 101 à 200 % (SWR059, D-27).
