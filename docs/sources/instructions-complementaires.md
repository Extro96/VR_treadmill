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
