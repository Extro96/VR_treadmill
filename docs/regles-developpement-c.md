# Règles C du projet — archive intégrale

Source : instructions utilisateur du chat du projet, reproduites ci-dessous sans réécriture du corps. Archivage : 23 novembre 2026. Le bloc archivé commence au titre « Instructions de développement C » et se termine au contrôle final ; il n’inclut pas le bloc géré des agents, maintenu séparément dans `AGENTS.md`.

**Priorité mémoire actuelle : D-09 / U07 et REQ003.** Notre code applicatif reste statique et sans appel direct à un allocateur. Les allocations internes des composants ESP-IDF standard nécessaires et inventoriés sont autorisées au démarrage et en fonctionnement, sous configuration/budget/qualification. Les API de création/destruction SDK et de métriques en lecture seule sont permises. L’ancien recours générique à `malloc`/`free` figurant dans le texte ci-dessous n’autorise donc pas l’allocation de données propres au projet. Cette note distingue la politique courante de l’archive fidèle ; elle ne modifie pas les autres règles C.

---

# Instructions de développement C

## Portée et priorité

Applique obligatoirement les règles de ce document lors de la création, de la modification ou de la revue de code C.

- Ces règles priment sur les préférences générales de style de l'agent.
- Dans un projet existant, conserve les conventions locales uniquement lorsqu'elles ne contredisent pas ce document.
- N'effectue pas de refactorisation hors du périmètre demandé.
- Utilise le standard C11.
- Utilise `clang-format` version 15 ou ultérieure lorsqu'un fichier `.clang-format` compatible est disponible.
- Avant de terminer, vérifie la compilation, les avertissements, les tests disponibles et la conformité à ce document.

## Langue et nommage

- Utilise exclusivement l'anglais dans le code : noms, commentaires et documentation.
- Utilise uniquement des lettres minuscules et des underscores pour les variables, fonctions et types.
- Utilise `_` pour séparer les mots : `force_redraw`, `process_data`.
- Un identifiant composé d'un seul mot n'a pas besoin d'underscore : `sum`, `status`, `reset`.
- N'utilise jamais un identifiant commençant par `_` ou `__`.
- Préfixe de préférence les fonctions privées `static` par `prv_`.
- Pour une fonction interne partagée entre plusieurs modules d'une bibliothèque, utilise un préfixe explicite propre à la bibliothèque, par exemple `libname_int_`.
- Écris les macros et les membres d'énumération en majuscules avec des underscores.

## Format général

- Utilise quatre espaces par niveau d'indentation.
- N'utilise jamais de tabulation.
- Place une espace entre un mot-clé et sa parenthèse ouvrante : `if (condition)`, `while (condition)`, `for (...)`.
- Ne place aucune espace entre un nom de fonction et sa parenthèse ouvrante : `sum(FIRST_VALUE, SECOND_VALUE)`.
- Place une espace de chaque côté des opérateurs binaires, de comparaison et d'affectation.
- Place une espace après chaque virgule.
- Attache toujours l'astérisque au type : `uint8_t* data`, `const void* source`, `(uint8_t*)pointer`.
- Place systématiquement l'accolade ouvrante sur la ligne suivante, pour les fonctions comme pour toutes les instructions de contrôle.
- Utilise toujours des accolades, même pour une instruction unique.
- Laisse exactement une ligne vide à la fin de chaque fichier.

```c
if (value == EXPECTED_VALUE)
{
    process_value();
}
else
{
    report_error();
}
```

## Types autorisés

- Pour les entiers, utilise exclusivement les types à largeur fixe déclarés dans `<stdint.h>`, par exemple `uint8_t`, `int16_t`, `uint32_t` et `int64_t`.
- `bool` est le seul type supplémentaire autorisé pour représenter un état logique.
- Utilise `TRUE` et `FALSE` pour les valeurs booléennes prévues par le projet.
- N'introduis pas de variables de type `char`, `short`, `int`, `long`, `size_t`, `float` ou `double`.
- Choisis explicitement une largeur adaptée pour les tailles, longueurs, index et compteurs.
- Le type `void` reste autorisé pour les fonctions sans valeur de retour et pour les pointeurs génériques.

## Variables

- Déclare toutes les variables locales au début de la fonction, avant toute instruction exécutable.
- Déclare et initialise chaque variable sur la même ligne.
- Ne déclare jamais une variable dans une boucle `for` ni au milieu d'un bloc.
- Déclare une seule variable par ligne.
- Regroupe les variables par type et ordonne-les ainsi : structures et types du projet, pointeurs, entiers de la largeur la plus grande à la plus petite, puis booléens.
- Initialise les pointeurs à `NULL` lorsqu'aucune adresse valide n'est disponible.
- Utilise `const` sur les données pointées lorsqu'une fonction ne doit pas les modifier.
- Évite les variables globales.
- Lorsqu'une variable globale est indispensable, limite-la au fichier courant avec `static` et initialise-la lors de sa déclaration.
- N'expose pas de variable globale publique dans un fichier d'en-tête.

## Pointeurs et mémoire

- Compare toujours un pointeur explicitement à `NULL` avec `==` ou `!=`.
- N'utilise jamais un pointeur comme condition implicite.
- Pour une entrée générique, utilise `void*` ou `const void*` au lieu de `uint8_t*`.
- Convertis explicitement un `void*` vers le type de pointeur utilisé par l'implémentation.
- Ne modifie pas les données reçues à travers un pointeur déclaré `const`.
- Utilise toujours des parenthèses avec `sizeof`, par exemple `sizeof(*array)`.
- N'utilise jamais de tableau à longueur variable.
- Si une taille n'est pas connue à la compilation, utilise le mécanisme d'allocation du projet ou, à défaut, `malloc` et `free`.
- Vérifie immédiatement le résultat de toute allocation.
- Libère chaque allocation sur tous les chemins applicables avant la fin de la fonction.

## Conditions et booléens

- Écris toutes les conditions de manière explicite.
- Compare chaque valeur à une constante, une autre variable ou une valeur attendue.
- Compare les booléens explicitement à `TRUE` ou `FALSE`.
- Préfère une égalité directe `==` à une logique inverse `!=` lorsque les deux formulations sont possibles.
- N'utilise pas `!value` lorsqu'une comparaison explicite peut être écrite.
- Compare les compteurs et les longueurs explicitement à zéro.

```c
if (length > BUFFER_EMPTY_LENGTH)
{
}

if (is_ready == TRUE)
{
}

if (pointer == NULL)
{
}
```

## Fonctions

### Règles communes

- Place le type de retour et le nom de la fonction sur la même ligne.
- Place l'accolade ouvrante sur la ligne suivante.
- Déclare dans un fichier d'en-tête toute fonction publique accessible depuis un autre module.
- Garde les fonctions privées dans le fichier source et déclare-les `static`.
- Toute fonction non `void` possède exactement une instruction `return`.
- Place cette instruction `return` à la toute fin de la fonction.
- Une fonction `void` ne contient normalement aucune instruction `return`.
- Préfère le pré-incrément et le pré-décrément : `++index`, `--counter`.

### Catégories de fonctions

Classe chaque fonction dans l'une des catégories suivantes :

1. fonction `void` ne renvoyant aucune valeur ;
2. getter renvoyant une donnée ;
3. fonction de statut renvoyant un état ;
4. fonction classique renvoyant un code d'erreur.

Seules les fonctions `void`, les getters et les fonctions de statut sont exemptées du modèle de code d'erreur décrit ci-dessous.

### Fonctions à code d'erreur

Pour toute fonction classique :

- Utilise un type entier signé à largeur fixe pour le code de retour, conformément aux conventions d'erreur du projet.
- Renvoie `0` lorsque l'exécution réussit.
- Renvoie un code non nul explicite lorsqu'une erreur survient.
- Déclare `ret` au début de la fonction et initialise-la à `0` sur la même ligne.
- N'utilise aucune autre variable comme valeur finale de retour.
- Utilise une unique instruction `return ret;`, tout à la fin.
- Découpe l'exécution en blocs logiques successifs.
- Fais dépendre chaque bloc logique, à l'exception de la toute première condition évaluée, d'une condition contenant explicitement `ret == 0`.
- La première condition est la seule exemptée de `ret == 0`, puisque `ret` vient nécessairement d'être initialisée à zéro.
- Dès qu'un bloc détecte une erreur, affecte le code approprié à `ret`. Les blocs suivants ne doivent alors plus s'exécuter.
- Place immédiatement avant chaque bloc logique un commentaire décrivant précisément ce que le bloc vérifie ou exécute.

Modèle obligatoire :

```c
/**
 * \brief           Process an input data buffer.
 * \param[in]       data: Pointer to the input data.
 * \param[in]       length: Input data length.
 * \return          `0` on success, an error code otherwise.
 */
int32_t process_data(const void* data, uint32_t length)
{
    const uint8_t* bytes = (const uint8_t*)data;
    int32_t ret = 0;

    /* Validate input parameters. */
    if ((data == NULL) || (length == BUFFER_EMPTY_LENGTH))
    {
        ret = ERROR_INVALID_PARAMETER;
    }

    /* Validate the input data content. */
    if ((ret == 0) && (bytes[FIRST_BYTE_INDEX] == INVALID_VALUE))
    {
        ret = ERROR_INVALID_DATA;
    }

    /* Process valid input data. */
    if (ret == 0)
    {
        process_bytes(bytes, length);
    }

    return ret;
}
```

Lorsqu'une fonction doit produire une donnée en plus du code d'erreur, renvoie cette donnée par un paramètre de sortie documenté et conserve le code d'erreur comme valeur de retour.

### Getters

- Un getter renvoie directement une donnée et n'utilise pas la variable `ret`.
- Déclare une variable locale initialisée pour porter la valeur de retour lorsque cela est nécessaire.
- Utilise une seule instruction `return`, placée à la fin.
- Ne transforme pas en getter une opération pouvant échouer de plusieurs manières ; utilise alors une fonction à code d'erreur et un paramètre de sortie.

```c
/**
 * \brief           Get the current module state.
 * \return          Current module state.
 */
uint32_t get_state(void)
{
    uint32_t state = module_state;

    return state;
}
```

### Fonctions de statut

- Une fonction de statut renvoie un état, généralement de type `bool`.
- Initialise la variable de statut lors de sa déclaration.
- Utilise une seule instruction `return`, placée à la fin.
- Écris les tests booléens de manière explicite.

```c
/**
 * \brief           Check whether the module is ready.
 * \return          `TRUE` when the module is ready, otherwise `FALSE`.
 */
bool is_module_ready(void)
{
    bool status = FALSE;

    /* Read the current module status. */
    if (module_state == MODULE_STATE_READY)
    {
        status = TRUE;
    }

    return status;
}
```

## Blocs et boucles

- Utilise des accolades pour chaque `if`, `else if`, `else`, `for`, `while`, `do while` et `switch`.
- Place `else`, `else if` et `while` d'un `do while` sur une ligne distincte, avec leur accolade ouvrante sur la ligne suivante.
- Indente chaque niveau imbriqué de quatre espaces.
- Pour une boucle vide, utilise des accolades vides sur une seule ligne :

```c
while (register_ready == FALSE)
{}
```

- Préfère les boucles dans cet ordre lorsque plusieurs formes sont équivalentes : `for`, puis `do while`, puis `while`.
- Déclare le compteur au début de la fonction et initialise-le sur sa ligne de déclaration.
- Place l'incrément dans l'expression de la boucle lorsque cela est possible.
- Réserve l'opérateur ternaire aux affectations, aux arguments de fonction et aux expressions de sélection simples.
- N'utilise pas un opérateur ternaire comme remplacement d'un bloc de contrôle exécutant des actions différentes.

## Instructions `switch`

- Indente chaque `case` et `default` d'un niveau sous le `switch`.
- Indente le contenu et le `break` d'un niveau supplémentaire.
- Ajoute toujours un cas `default`.
- Termine chaque cas par `break`, sauf lorsqu'une chute volontaire est explicitement documentée et autorisée par le projet.
- Si un cas nécessite une portée locale, ajoute un bloc avec l'accolade ouvrante sur la ligne suivant le `case` et conserve le `break` dans ce bloc.

```c
switch (state)
{
    case STATE_IDLE:
        /* Handle the idle state. */
        handle_idle();
        break;

    case STATE_ACTIVE:
        /* Handle the active state. */
        handle_active();
        break;

    default:
        /* Ignore unsupported states. */
        break;
}
```

## Structures, énumérations et typedefs

- Écris les noms de structures, d'énumérations et de typedefs en minuscules avec des underscores.
- Écris tous les membres de structure en minuscules avec des underscores.
- Écris de préférence tous les membres d'énumération en majuscules avec des underscores.
- Déclare un seul membre de structure par ligne.
- Documente chaque structure, énumération et chacun de leurs membres avec Doxygen.
- Une structure nommée sans typedef ne porte pas le suffixe `_t`.
- Un typedef anonyme de structure porte le suffixe `_t`.
- Lorsqu'une structure possède à la fois un tag et un typedef, le tag ne porte pas `_t`, mais le typedef le porte.
- Utilise le suffixe `_fn` pour les typedefs de pointeurs de fonction.
- Utilise les initialiseurs désignés C99 pour initialiser les structures.
- Ajoute une virgule après le dernier membre des initialiseurs multilignes, y compris dans les initialiseurs imbriqués.
- Une initialisation simple tenant lisiblement sur une seule ligne peut omettre la virgule finale.

```c
/**
 * \brief           Point coordinates.
 */
typedef struct point
{
    int32_t x;                                  /*!< Point X coordinate. */
    int32_t y;                                  /*!< Point Y coordinate. */
} point_t;

/**
 * \brief           Origin point coordinates.
 */
static point_t origin =
{
    .x = POINT_ORIGIN_COORDINATE,
    .y = POINT_ORIGIN_COORDINATE,
};
```

## Macros et préprocesseur

- Les nombres magiques sont strictement interdits.
- Toute valeur numérique utilisée dans le code doit avoir une signification connue, explicite et maîtrisée.
- Associe chaque valeur numérique à une macro `#define` portant un nom qui exprime sa signification métier ou technique.
- N'utilise la valeur littérale que dans la définition de la macro correspondante.
- Réutilise la même macro partout où cette signification est attendue ; ne duplique pas sa valeur littérale.
- Les seules exceptions sont les littéraux imposés par les conventions de ce document : `ret = 0`, les conditions `ret == 0` et le `while (0)` protégeant une macro multi-instructions.
- Écris les noms de macros en majuscules avec des underscores.
- Documente chaque `#define` par un commentaire placé sur la même ligne que sa définition.
- N'utilise pas de bloc Doxygen au-dessus d'un `#define`.
- Regroupe les `#define` par blocs logiques correspondant à une même fonctionnalité ou une même famille de valeurs.
- Sépare notamment les constantes d'une fonctionnalité, les délais et timeouts, les codes d'erreur et les paramètres de configuration.
- Ne disperse jamais dans un fichier des `#define` appartenant au même bloc logique.
- Identifie chaque groupe de `#define` avec une bannière explicite.
- Protège chaque paramètre de macro avec des parenthèses.
- Protège l'expression complète produite par une macro avec des parenthèses.
- Pour une macro contenant plusieurs instructions, utilise `do` / `while (0)` sans point-virgule dans la définition.
- Préfère `#if defined(NAME)` et `#if !defined(NAME)` à `#ifdef` et `#ifndef`, sauf pour les gardes d'inclusion.
- Documente les branches `#if`, `#elif`, `#else` et `#endif` dans les commentaires de fin de ligne.
- N'indente pas les directives imbriquées du préprocesseur.

```c
/* ----------------------------- BUFFER DEFINES ----------------------------- */

#define BUFFER_EMPTY_LENGTH      ((uint32_t)0) /* Empty buffer length. */
#define FIRST_BYTE_INDEX         ((uint32_t)0) /* Index of the first byte. */

/* ----------------------------- POINT DEFINES ------------------------------ */

#define POINT_ORIGIN_COORDINATE  ((int32_t)0)                    /* Coordinate value of the origin point. */
#define MIN_VALUE(x, y)          (((x) < (y)) ? (x) : (y))       /* Get the minimum value. */
#define SET_POINT(point, x_value, y_value)                       /* Set point coordinates. */ \
    do                                      \
    {                                       \
        (point)->x = (x_value);             \
        (point)->y = (y_value);             \
    } while (0)

/* ---------------------------- TIMEOUT DEFINES ----------------------------- */

#define RETRY_MAX_COUNT          ((uint32_t)3) /* Maximum retry count. */
```

## Commentaires

- Utilise uniquement des commentaires C : `/* ... */` et `/** ... */`.
- N'utilise jamais `//`.
- Réserve `/** ... */` à la documentation Doxygen.
- Écris un commentaire court sur une seule ligne : `/* Description. */`.
- Pour un commentaire multiligne, préfixe chaque ligne intérieure par ` * `.
- Chaque bloc logique d'une fonction doit obligatoirement être précédé d'un commentaire expliquant son objectif.
- Décris l'intention du bloc, pas une simple reformulation syntaxique du code.
- Dans un même bloc logique, aligne autant que possible le début des commentaires placés en fin de ligne.
- Ne détériore pas la lisibilité du code pour forcer un alignement lorsque les instructions sont longues.

```c
/* Validate the input parameters. */
if (data == NULL)
{
    ret = ERROR_INVALID_PARAMETER;
}
```

## Documentation Doxygen

- Documente avec Doxygen toutes les fonctions, y compris les fonctions `static`.
- Place la documentation complète d'une fonction avec son implémentation dans le fichier source.
- Documente également les variables, structures, énumérations et membres publics ou significatifs.
- Utilise les commandes Doxygen commençant par `\`, jamais celles commençant par `@`.
- Fournis au minimum `\brief` pour chaque fonction.
- Documente chaque paramètre avec `\param[in]`, `\param[out]` ou `\param[in,out]`.
- Place `:` entre le nom du paramètre et sa description.
- Pour toute fonction non `void`, fournis `\return`.
- Pour une valeur d'énumération, utilise `\ref` lorsque cela clarifie la documentation.
- Encadre les constantes et valeurs littérales avec des accents graves dans la documentation, par exemple `` `NULL` `` ou `` `0` ``.
- Aligne autant que possible le texte des commandes Doxygen sur la même colonne.

```c
/**
 * \brief           Process an input data buffer.
 * \param[in]       data: Pointer to the input data.
 * \param[in]       length: Input data length.
 * \return          `0` on success, an error code otherwise.
 */
int32_t process_data(const void* data, uint32_t length)
{
    int32_t ret = 0;

    /* Validate the input parameters. */
    if ((data == NULL) || (length == BUFFER_EMPTY_LENGTH))
    {
        ret = ERROR_INVALID_PARAMETER;
    }

    /* Process valid input data. */
    if (ret == 0)
    {
        ret = process_valid_data((const uint8_t*)data, length);
    }

    return ret;
}
```

## Fichiers source et en-têtes

- Ajoute à chaque fichier l'annotation Doxygen `\file` et une description `\brief`.
- Conserve la licence du projet. Lors d'un nouveau fichier, utilise la même licence que les fichiers voisins.
- Protège chaque en-tête avec une garde d'inclusion.
- Ajoute la compatibilité C++ avec `extern "C"` dans chaque en-tête C public.
- Place les inclusions en dehors du bloc `extern "C"`.
- Inclus d'abord les en-têtes de la bibliothèque standard, puis les en-têtes propres au projet.
- Dans un fichier source, inclus d'abord l'en-tête correspondant au fichier, sauf nécessité technique documentée.
- Un en-tête doit inclure exactement les dépendances nécessaires à sa compilation autonome.
- N'inclus jamais un fichier `.c`.
- N'expose dans un en-tête que l'API publique du module.
- Conserve les fonctions, types et variables privés dans le fichier source.
- Divise chaque fichier en sections homogènes : inclusions, `#define`, types, prototypes, variables et définitions de fonctions.
- Sépare obligatoirement chaque section avec une bannière nommée.
- Utilise une bannière en anglais, en majuscules, centrée et composée exclusivement de commentaires C.
- Omet une section lorsqu'elle est vide ; ne laisse pas de bannière sans contenu.
- Ne mélange jamais des éléments de catégories différentes sous une même bannière.
- Dans un fichier source, ordonne les sections ainsi : inclusions, définitions privées, types privés, prototypes privés, variables privées, définitions de fonctions privées, puis définitions de fonctions publiques.
- Dans un fichier d'en-tête, ordonne les sections ainsi : inclusions, définitions publiques, types publics, puis prototypes de fonctions publiques.
- À l'intérieur de la section des `#define`, crée les sous-groupes logiques exigés dans la section « Macros et préprocesseur ».
- Lorsque les définitions de fonctions commencent dans un fichier source, crée obligatoirement deux grandes sections distinctes, dans cet ordre : `PRIVATE FUNCTION DEFINITIONS`, puis `PUBLIC FUNCTION DEFINITIONS`.
- Place toutes les fonctions exposées par l'en-tête sous la bannière publique.
- Place toutes les fonctions `static` sous la bannière privée.

Format de bannière obligatoire :

```c
/******************************************************************************/
/*                                  DEFINES                                   */
/******************************************************************************/
```

Modèle d'en-tête :

```c
/**
 * \file            module.h
 * \brief           Module public interface.
 */

/* Project license. */

#ifndef MODULE_H
#define MODULE_H /* Module header guard. */

/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include <stdint.h>

/******************************************************************************/
/*                          PUBLIC FUNCTION PROTOTYPES                        */
/******************************************************************************/

#if defined(__cplusplus)
extern "C"
{
#endif /* defined(__cplusplus) */

int32_t module_init(void);

#if defined(__cplusplus)
}
#endif /* defined(__cplusplus) */

#endif /* MODULE_H */
```

Organisation minimale d'un fichier source :

```c
/******************************************************************************/
/*                                  INCLUDES                                  */
/******************************************************************************/

#include "module.h"

/******************************************************************************/
/*                             PRIVATE DEFINES                                */
/******************************************************************************/

/* ---------------------------- TIMEOUT DEFINES ----------------------------- */

#define MODULE_TIMEOUT_TICKS ((uint32_t)100) /* Module timeout in ticks. */

/******************************************************************************/
/*                        PRIVATE FUNCTION PROTOTYPES                         */
/******************************************************************************/

static int32_t prv_validate_data(const void* data);

/******************************************************************************/
/*                            PRIVATE VARIABLES                               */
/******************************************************************************/

static uint32_t module_state = MODULE_STATE_INITIAL;

/******************************************************************************/
/*                       PRIVATE FUNCTION DEFINITIONS                         */
/******************************************************************************/

/* Private static function definitions. */

/******************************************************************************/
/*                       PUBLIC FUNCTION DEFINITIONS                          */
/******************************************************************************/

/* Public function definitions. */
```

## Contrôle final obligatoire

Avant de livrer du code C, vérifie systématiquement les points suivants :

- toutes les variables sont déclarées et initialisées au début de la fonction ;
- aucune variable n'est déclarée dans une boucle ou après une instruction ;
- seuls les types autorisés sont utilisés dans le code interne ;
- aucun nombre magique n'est présent et chaque valeur numérique possède une macro nommée, hors exceptions explicitement autorisées ;
- chaque `#define` possède un commentaire sur sa ligne et appartient à un groupe logique clairement identifié ;
- toutes les conditions sont explicites ;
- toutes les accolades ouvrantes sont sur la ligne suivante ;
- chaque bloc logique possède un commentaire utile ;
- toute fonction classique utilise `ret`, initialise `ret` à `0`, conditionne ses blocs après le premier avec `ret == 0`, puis termine par l'unique `return ret;` ;
- les getters et fonctions de statut possèdent un seul `return`, à la fin ;
- les pointeurs génériques sont convertis explicitement ;
- les données d'entrée non modifiables sont déclarées `const` ;
- aucune fonction ou variable privée n'est exposée dans un en-tête ;
- chaque fichier est divisé en sections séparées par des bannières, et les définitions de fonctions publiques et privées sont séparées ;
- la documentation Doxygen est complète et en anglais ;
- le formatage, la compilation et les tests disponibles réussissent.
