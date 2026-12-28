# bicoqueTeleinfo

[English](README.md) | **Français**

Lecteur WiFi de la teleinfo (TIC) d'un compteur Linky, sur ESP8266. Le module lit les trames envoyees par le compteur et donne la derniere en HTTP. Rien n'est stocke : les valeurs restent en RAM et sont faites pour etre interrogees, par exemple par Home Assistant.

## Materiel

| Composant | Detail |
|-----------|--------|
| ESP8266 | NodeMCU |
| Compteur Linky | Teleinfo en mode **standard** (9600 bauds, 7 bits de donnees, parite paire) |
| Adaptateur TIC | Montage entre les bornes `I1` / `I2` du compteur et l'entree serie de l'ESP (non decrit ici) |

| Fonction | GPIO | Pin NodeMCU |
|----------|------|-------------|
| Entree teleinfo (RX du port serie materiel) | GPIO3 | RX |
| Traces de debug (TX de Serial1, 115200 bauds) | GPIO2 | D4 |

Le port serie materiel est utilise par la teleinfo : les traces de debug ne sortent que sur `D4`.

Seul le mode standard est gere. Un compteur en mode historique (1200 bauds) n'est pas lu.

## Fonctionnalites

- **Lecture en continu** : chaque trame du compteur est lue (une toutes les 1 a 2 s) sans bloquer le serveur web
- **Trames controlees** : une trame n'est publiee que si elle est complete et que tous ses controles sont bons
- **API HTTP** : trame brute et valeurs decodees en JSON
- **Multi-WiFi** : jusqu'a 3 reseaux WiFi configures, le prefere en premier (meme pile WiFi que [bicoqueEVSE](https://github.com/maertems/bicoqueEVSE))
- **Reconnexion WiFi** : si aucun reseau configure n'est visible (au demarrage ou apres une perte), scan toutes les 30 s et reconnexion automatique des qu'un SSID connu revient ; le point d'acces "bicoqueTeleinfo" reste ouvert en attendant
- **OTA** : mise a jour automatique du firmware depuis le serveur distant, des que le WiFi est la puis toutes les heures

## API Reference

L'ESP expose un serveur HTTP sur le **port 80**.

### Teleinfo

#### `GET /api/message`

Derniere trame valide, telle qu'envoyee par le compteur (sans les caracteres de debut et de fin). Chaque ligne est `etiquette <TAB> valeur <TAB> controle`, ou `etiquette <TAB> horodate <TAB> valeur <TAB> controle`, et se termine par CR LF.

```
ADSC	0000xxxxxxxx	?
VTIC	02	J
DATE	H250101120000		-
EAST	012345678	3
IRMS1	005	3
URMS1	230	?
SINSTS	02760	U
...
```

Si aucune trame valide n'a ete recue depuis 15 s, la reponse est le texte `Erreur de lecteur sur le compteur`. La reponse est vide jusqu'a la premiere trame apres le demarrage.

#### `GET /api/teleinfo`

Valeurs decodees de la derniere trame valide.

```json
{
  "CompteurAdresseSecondaire": "0000xxxxxxxx",
  "CompteurPRM": "xxxxxxxxxxxxxx",
  "CompteurTicVersion": "02",
  "AbonementType": "H PLEINE/CREUSE ",
  "AbonementPuissance": 12,
  "reveleDate": "H250101120000\t",
  "releveTarif": " HEURE  PLEINE  ",
  "releveRelais": 0,
  "releveIndexEnCours": 2,
  "releveEnergieTotal": 12345678,
  "releveEnergieHeurePleine": 7345678,
  "releveEnergieHeureCreuse": 5000000,
  "releveCourantPhase1": 5,
  "releveCourantPhase2": 3,
  "releveCourantPhase3": 4,
  "releveTensionPhase1": 230,
  "releveTensionPhase2": 231,
  "releveTensionPhase3": 229,
  "relevePuissanceTotal": 2760,
  "relevePuissancePhase1": 1150,
  "relevePuissancePhase2": 693,
  "relevePuissancePhase3": 916
}
```

| Champ | Etiquette teleinfo | Unite |
|-------|--------------------|-------|
| `CompteurAdresseSecondaire` | `ADSC` | |
| `CompteurPRM` | `PRM` | |
| `CompteurTicVersion` | `VTIC` | |
| `AbonementType` | `NGTF` | |
| `AbonementPuissance` | `PREF` | kVA |
| `reveleDate` | `DATE` | horodate du compteur, suivie d'une tabulation |
| `releveTarif` | `LTARF` | |
| `releveRelais` | `RELAIS` | |
| `releveIndexEnCours` | `NTARF` | |
| `releveEnergieTotal` | `EAST` | Wh |
| `releveEnergieHeurePleine` | `EASF02` | Wh |
| `releveEnergieHeureCreuse` | `EASF01` | Wh |
| `releveCourantPhase1..3` | `IRMS1..3` | A |
| `releveTensionPhase1..3` | `URMS1..3` | V |
| `relevePuissanceTotal` | `SINSTS` | VA |
| `relevePuissancePhase1..3` | `SINSTS1..3` | VA |

Les valeurs gardent la derniere lecture valide : regarder `ticError` dans `/api/status` pour savoir si elles sont fraiches.

### Etat du module

#### `GET /api/status`

```json
{
  "softName": "bicoqueTeleinfo",
  "version": "0.1.14",
  "date": "2026-12-28",
  "uptime": 86400,
  "resetReason": "Software/System restart",
  "freeHeap": 40000,
  "wifiConnected": true,
  "wifiSsid": "monReseau",
  "wifiSignal": -60,
  "wifiAp": false,
  "ip": "192.168.1.x",
  "ticError": false,
  "ticFramesOk": 50000,
  "ticFramesBad": 3,
  "ticFrameSize": 1212,
  "ticFrameGroups": 53,
  "ticFrameAge": 1
}
```

| Champ | Signification |
|-------|---------------|
| `uptime` | Secondes depuis le demarrage |
| `wifiAp` | `true` tant que le point d'acces de configuration est ouvert |
| `ticError` | `true` si aucune trame valide n'a ete recue depuis 15 s |
| `ticFramesOk` / `ticFramesBad` | Trames publiees / rejetees depuis le demarrage |
| `ticFrameSize` / `ticFrameGroups` | Taille en octets et nombre de lignes de la derniere trame valide |
| `ticFrameAge` | Secondes depuis la derniere trame valide |

#### `GET /api/config`

Configuration en JSON. Elle contient le mot de passe WiFi en clair.

### Configuration et maintenance

| Endpoint | Description |
|----------|-------------|
| `GET /wifi` | Liste des reseaux visibles et formulaire de configuration WiFi |
| `GET /setting?ssid=<ssid>&pass=<mot de passe>` | Enregistre un reseau WiFi, qui devient le reseau prefere (pris en compte apres un redemarrage, ou au prochain scan si le WiFi est absent). Avec 3 reseaux deja enregistres, le plus ancien est remplace |
| `GET /write?wifiEnable=<0/1>` | Activer/desactiver le WiFi |
| `GET /write?checkUpdateEnable=<0/1>` | Activer/desactiver la mise a jour automatique du firmware |
| `GET /reboot` | Redemarrer l'ESP8266 |
| `GET /fs/dir?directory=<chemin>` | Lister les fichiers du SPIFFS |
| `GET /fs/read?file=<chemin>` | Lire un fichier |
| `GET /fs/del?file=<chemin>` | Supprimer un fichier |
| `GET /fs/config` | Fichier `config.json` brut |

## Fonctionnement

### Teleinfo

- Le compteur envoie des trames en continu. Chacune est controlee (structure et controle de chaque ligne) avant de remplacer la precedente.
- Une trame incomplete, trop longue (plus de 2048 octets) ou abimee est rejetee et comptee dans `ticFramesBad`. Quelques trames rejetees sont normales : des caracteres sont perdus quand le module est occupe (controle de mise a jour, scan WiFi).
- Rien n'est ecrit en flash en fonctionnement.

### WiFi

- Au demarrage, le module scanne les reseaux et se connecte au reseau configure visible (le prefere en premier).
- Si aucun reseau configure n'est visible, il ouvre le point d'acces **"bicoqueTeleinfo"** (sans mot de passe) et relance un scan toutes les 30 s ; des qu'un SSID connu revient, il s'y connecte et referme le point d'acces.
- Apres une perte de WiFi : 30 s sont laissees a la reconnexion automatique, puis meme mecanisme.
- Un SSID masque n'est pas trouve par le scan.
- Si le WiFi est desactive dans la config, il reste actif 10 minutes apres le demarrage puis est coupe.

### Configuration

Stockee dans `/config.json` sur le SPIFFS : jusqu'a 3 reseaux WiFi (SSID, mot de passe), reseau prefere, WiFi actif, mise a jour automatique, nom et version du logiciel. Elle n'est ecrite que lorsqu'un reglage change ou apres un changement de version du firmware, en passant par un fichier temporaire pour qu'une coupure de courant ne la detruise pas.

Un fichier ecrit par une version anterieure a la 0.1.13 (un seul reseau) est converti au premier demarrage : son reseau devient le premier de la liste.

### Mise a jour du firmware (OTA)

- Le module interroge `http://esp.bicoque.com/bicoqueTeleinfo/update.php` avec sa version, des que le WiFi est la puis toutes les heures. Si le serveur lui propose un binaire, il le flashe et redemarre.
- `GET /reboot` force donc un controle.
- A chaque controle, une ligne est envoyee a `log.php` sur le meme serveur (demarrage avec la raison du redemarrage, puis duree de fonctionnement et compteurs de trames).

### Securite

Le firmware n'a **aucune authentification** : toute machine du reseau peut lire la configuration (mot de passe WiFi en clair), la modifier ou redemarrer le module. Le point d'acces de secours est ouvert, et la mise a jour se fait en HTTP sans verification. A n'utiliser que sur un reseau de confiance.

## Compilation

Compile avec `arduino-cli` (ou l'IDE Arduino), carte `esp8266:esp8266:nodemcuv2`.

| Parametre | Valeur |
|-----------|--------|
| Carte | NodeMCU 1.0 (ESP-12E) |
| Core Arduino ESP8266 | 2.7.4 (le code utilise des API supprimees en 3.0 : ne compile pas avec un core 3.x) |
| Taille flash | 4 Mo, dont 2 Mo pour le SPIFFS (`4M2M`, valeur par defaut) |

Bibliotheques requises :

- Core ESP8266 : `ESP8266WiFi`, `ESP8266WebServer`, `ESP8266httpUpdate`, `FS` (SPIFFS)
- `ArduinoJson` 6.x (6.21.5 ; ne pas prendre la 7.x)

```bash
arduino-cli core install esp8266:esp8266@2.7.4 \
  --additional-urls https://arduino.esp8266.com/stable/package_esp8266com_index.json
arduino-cli lib install "ArduinoJson@6.21.5"
arduino-cli compile -b esp8266:esp8266:nodemcuv2 .
```

Le sketch doit etre dans un dossier nomme `bicoqueTeleinfo`, avec le dossier `lib/`.

`lib/tic.h` ne depend pas d'Arduino : le lecteur de trames peut etre compile et teste sur un PC.

## Organisation du depot

| Chemin | Contenu |
|--------|---------|
| `bicoqueTeleinfo.ino` | Firmware (WiFi, serveur web, API, mise a jour) |
| `lib/tic.h` | Lecteur de trames teleinfo : reception, controle, decodage |
| `lib/wifi.h` | Pile WiFi (liste de reseaux, point d'acces, scan et reconnexion), commune avec [bicoqueEVSE](https://github.com/maertems/bicoqueEVSE) : le fichier doit rester identique dans chaque projet |
| `bicoqueTeleinfo.ino.nodemcu.bin` | Dernier binaire compile |

## Limites connues

- Pas d'authentification (voir Securite).
- Mode standard uniquement.
- `reveleDate` garde une tabulation finale, et les valeurs horodatees de la trame ne sont pas decodees.
- Les controles portent sur la trame entiere : une seule ligne abimee fait rejeter la trame.
- Le firmware ne compile pas avec le core ESP8266 3.x.

## Exemple d'integration

### Home Assistant (capteur REST)

```yaml
rest:
  - resource: "http://192.168.1.x/api/teleinfo"
    scan_interval: 10
    sensor:
      - name: "Linky puissance apparente"
        value_template: "{{ value_json.relevePuissanceTotal }}"
        unit_of_measurement: "VA"
        device_class: apparent_power
        state_class: measurement
      - name: "Linky energie totale"
        value_template: "{{ value_json.releveEnergieTotal }}"
        unit_of_measurement: "Wh"
        device_class: energy
        state_class: total_increasing
```

## Licence

Apache License 2.0 - voir [LICENSE](LICENSE).
