# bicoqueTeleinfo

**English** | [Français](README.fr.md)

WiFi reader for the teleinfo (TIC) output of a French Linky meter, on an ESP8266. The module reads the frames sent by the meter and gives the last one over HTTP. Nothing is stored: values stay in RAM and are meant to be polled, for example by Home Assistant.

## Hardware

| Part | Detail |
|------|--------|
| ESP8266 | NodeMCU |
| Linky meter | Teleinfo in **standard** mode (9600 baud, 7 data bits, even parity) |
| TIC adapter | Circuit between the meter `I1` / `I2` terminals and the ESP serial input (not described here) |

| Function | GPIO | NodeMCU pin |
|----------|------|-------------|
| Teleinfo input (hardware serial RX) | GPIO3 | RX |
| Debug traces (Serial1 TX, 115200 baud) | GPIO2 | D4 |

The hardware serial port is used by the teleinfo: debug traces are only available on `D4`.

Only the standard mode is supported. A meter in historic mode (1200 baud) is not read.

## Features

- **Continuous reading**: every frame of the meter is read (one every 1 to 2 s) without blocking the web server
- **Checked frames**: a frame is published only if it is complete and every checksum is good
- **HTTP API**: raw frame and decoded values as JSON
- **Multi-WiFi**: up to 3 configured WiFi networks, the preferred one first (same WiFi stack as [bicoqueEVSE](https://github.com/maertems/bicoqueEVSE))
- **WiFi reconnection**: if no configured network is visible (at boot or after a loss), a scan runs every 30 s and the module reconnects as soon as a known SSID is back; the "bicoqueTeleinfo" access point stays open meanwhile
- **OTA**: automatic firmware update from the remote server, as soon as WiFi is up then every hour

## API Reference

The ESP runs an HTTP server on **port 80**.

### Teleinfo

#### `GET /api/message`

Last good frame, exactly as sent by the meter (without the start and end characters). Each line is `label <TAB> value <TAB> checksum`, or `label <TAB> timestamp <TAB> value <TAB> checksum`, and ends with CR LF.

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

If no good frame has been received for 15 s, the answer is the text `Erreur de lecteur sur le compteur`. The answer is empty until the first frame after boot.

#### `GET /api/teleinfo`

Values decoded from the last good frame.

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

| Field | Teleinfo label | Unit |
|-------|----------------|------|
| `CompteurAdresseSecondaire` | `ADSC` | |
| `CompteurPRM` | `PRM` | |
| `CompteurTicVersion` | `VTIC` | |
| `AbonementType` | `NGTF` | |
| `AbonementPuissance` | `PREF` | kVA |
| `reveleDate` | `DATE` | meter timestamp, followed by a tab |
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

Values keep the last good reading: check `ticError` in `/api/status` to know whether they are fresh.

### Module state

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
  "wifiSsid": "myNetwork",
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

| Field | Meaning |
|-------|---------|
| `uptime` | Seconds since boot |
| `wifiAp` | `true` while the configuration access point is open |
| `ticError` | `true` when no good frame has been received for 15 s |
| `ticFramesOk` / `ticFramesBad` | Frames published / dropped since boot |
| `ticFrameSize` / `ticFrameGroups` | Size in bytes and number of lines of the last good frame |
| `ticFrameAge` | Seconds since the last good frame |

#### `GET /api/config`

Configuration as JSON. It contains the WiFi password in clear text.

### Configuration and maintenance

| Endpoint | Description |
|----------|-------------|
| `GET /wifi` | List of visible networks and WiFi configuration form |
| `GET /setting?ssid=<ssid>&pass=<password>` | Saves a WiFi network, which becomes the preferred one (used after a reboot, or at the next scan if WiFi is down). With 3 networks already saved, the oldest one is replaced |
| `GET /write?wifiEnable=<0/1>` | Enable/disable WiFi |
| `GET /write?checkUpdateEnable=<0/1>` | Enable/disable the automatic firmware update |
| `GET /reboot` | Restart the ESP8266 |
| `GET /fs/dir?directory=<path>` | List the files on SPIFFS |
| `GET /fs/read?file=<path>` | Read a file |
| `GET /fs/del?file=<path>` | Delete a file |
| `GET /fs/config` | Raw `config.json` file |

## How it works

### Teleinfo

- The meter sends frames continuously. Each one is checked (structure and checksum of every line) before replacing the previous one.
- A frame that is incomplete, too long (more than 2048 bytes) or damaged is dropped and counted in `ticFramesBad`. A few dropped frames are normal: characters are lost while the module is busy (update check, WiFi scan).
- Nothing is written to the flash while running.

### WiFi

- At boot, the module scans the networks and connects to the visible configured network (preferred one first).
- If no configured network is visible, it opens the **"bicoqueTeleinfo"** access point (no password) and scans again every 30 s; as soon as a known SSID is back, it connects to it and closes the access point.
- After a WiFi loss: 30 s are left to the automatic reconnection, then the same mechanism applies.
- A hidden SSID is not found by the scan.
- If WiFi is disabled in the configuration, it stays on for 10 minutes after boot and is then switched off.

### Configuration

Stored in `/config.json` on SPIFFS: up to 3 WiFi networks (SSID, password), preferred network, WiFi enabled, automatic update, software name and version. It is written only when a setting changes or after a firmware version change, through a temporary file so that a power cut does not destroy it.

A file written by a version before 0.1.13 (a single network) is converted at the first boot: its network becomes the first one of the list.

### Firmware update (OTA)

- The module queries `http://esp.bicoque.com/bicoqueTeleinfo/update.php` with its version, as soon as WiFi is up then every hour. If the server offers a binary, the module flashes it and restarts.
- `GET /reboot` therefore forces a check.
- At each check, a line is sent to `log.php` on the same server (start with reset reason, then uptime and frame counters).

### Security

The firmware has **no authentication**: any machine on the network can read the configuration (WiFi password in clear text), change it or restart the module. The fallback access point is open, and the update runs over HTTP without verification. Use it on a trusted network only.

## Build

Built with `arduino-cli` (or the Arduino IDE), board `esp8266:esp8266:nodemcuv2`.

| Parameter | Value |
|-----------|-------|
| Board | NodeMCU 1.0 (ESP-12E) |
| ESP8266 Arduino core | 2.7.4 (the code uses APIs removed in 3.0: it does not build with a 3.x core) |
| Flash size | 4 MB, with 2 MB for SPIFFS (`4M2M`, the default) |

Required libraries:

- ESP8266 core: `ESP8266WiFi`, `ESP8266WebServer`, `ESP8266httpUpdate`, `FS` (SPIFFS)
- `ArduinoJson` 6.x (6.21.5; do not use 7.x)

```bash
arduino-cli core install esp8266:esp8266@2.7.4 \
  --additional-urls https://arduino.esp8266.com/stable/package_esp8266com_index.json
arduino-cli lib install "ArduinoJson@6.21.5"
arduino-cli compile -b esp8266:esp8266:nodemcuv2 .
```

The sketch must be in a folder named `bicoqueTeleinfo`, with the `lib/` folder.

`lib/tic.h` has no Arduino dependency: the frame reader can be compiled and tested on a PC.

## Repository layout

| Path | Content |
|------|---------|
| `bicoqueTeleinfo.ino` | Firmware (WiFi, web server, API, update) |
| `lib/tic.h` | Teleinfo frame reader: reception, checksum, decoding |
| `lib/wifi.h` | WiFi stack (network list, access point, scan and reconnection), shared with [bicoqueEVSE](https://github.com/maertems/bicoqueEVSE): the file must stay identical in every project |
| `bicoqueTeleinfo.ino.nodemcu.bin` | Latest built binary |

## Known limits

- No authentication (see Security).
- Standard mode only.
- `reveleDate` keeps a trailing tab, and the timestamped values of the frame are not decoded.
- Checksums are checked on the whole frame: one damaged line drops the frame.
- The firmware does not build with the ESP8266 core 3.x.

## Integration example

### Home Assistant (REST sensor)

```yaml
rest:
  - resource: "http://192.168.1.x/api/teleinfo"
    scan_interval: 10
    sensor:
      - name: "Linky apparent power"
        value_template: "{{ value_json.relevePuissanceTotal }}"
        unit_of_measurement: "VA"
        device_class: apparent_power
        state_class: measurement
      - name: "Linky total energy"
        value_template: "{{ value_json.releveEnergieTotal }}"
        unit_of_measurement: "Wh"
        device_class: energy
        state_class: total_increasing
```

## License

Apache License 2.0 - see [LICENSE](LICENSE).
