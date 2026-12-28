/*

bicoqueTeleinfo : read the teleinfo (TIC) of a Linky meter in standard mode and
give the last frame over HTTP. Nothing is stored : values stay in RAM.

References :
https://blog.electronique-radioamateur.fr/tic-linky-en-mode-standard/
https://github.com/jbdesbas/esp8266teleinfo/blob/master/esp8266teleinfo.ino
https://jbdesbas.wordpress.com/2017/02/25/recuperer-les-informations-du-compteur-edf-avec-un-esp8266/

*/

// basic
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>

#include <ESP8266httpUpdate.h>

#include <ArduinoJson.h>
#include <FS.h>

#include "lib/tic.h"


// firmware version
#define SOFT_NAME "bicoqueTeleinfo"
#define SOFT_VERSION "0.1.13"
#define SOFT_DATE "2026-12-28"

#define DEBUG 1

// Debug traces : Serial1 (TX only, GPIO2 / D4). Serial (RX) is used by the teleinfo
#define SerialMon Serial1

// Wifi : same stack as bicoqueEVSE (list of networks, prefered one first)
#define WIFINUMBER           3         // number of wifi networks into config
#define WIFI_RETRY_INTERVAL  30000UL   // ms between 2 scans when wifi is down
#define WIFI_BOOT_WINDOW     600000UL  // ms of wifi at startup when wifi is disabled into config

// Teleinfo
#define TIC_BYTE_TIMEOUT     1000UL    // ms without any char inside a frame : frame is dropped
#define TIC_FRAME_TIMEOUT    15000UL   // ms without any good frame : error message instead of the frame
#define TIC_RX_BUFFER        1024      // uart buffer : about 1 s of data at 9600 bauds

// Update
#define UPDATE_INTERVAL      3600000UL // ms between 2 update checks


// Teleinfo
TicReceiver ticRx;                       // frame being received
char ticFrame[TIC_FRAME_MAX + 1];        // last good frame, given by /api/message
int  ticFrameLen               = 0;
int  ticFrameGroups            = 0;
bool ticFrameError             = false;  // no good frame since TIC_FRAME_TIMEOUT
unsigned long ticLastByte      = 0;
unsigned long ticLastFrame     = 0;
unsigned long ticFramesOk      = 0;
unsigned long ticFramesBad     = 0;


// Init
bool networkEnable      = 1;
bool internetConnection = 0;
IPAddress ip;

unsigned long wifiLastScan = 0;
bool wifiScanRunning       = false;
bool wifiApActive          = false;
bool wifiBootWindow        = false;

// Update check
unsigned long updateLastCheck = 0;
bool updateChecked            = false;


// Wifi AP info for configuration
const char* wifiApSsid = SOFT_NAME;


// Update info
#define BASE_URL "http://esp.bicoque.com/" SOFT_NAME "/"
#define UPDATE_URL BASE_URL "update.php"


// Web server info
ESP8266WebServer server(80);


// config default
// >>> config structs
struct configWifiList
{
  String ssid;
  String password;
};
struct configWifi
{
  boolean enable = 1;
  int prefered   = 0;   // index of the network to try first
  int nextRecord = 0;   // index used by the next network saved with /setting
  configWifiList list[WIFINUMBER];
};
struct config
{
  configWifi wifi;
  String softName;
  String softVersion;
  boolean checkUpdateEnable = 1;
};
// <<< config structs
config softConfig;


struct teleinfo
{
  String CompteurAdresseSecondaire;
  String CompteurPRM;
  String CompteurTicVersion;
  String AbonementType;
  int AbonementPuissance = 0;

  String reveleDate;
  String releveTarif;
  int releveRelais = 0;
  int releveIndexEnCours = 0;
  unsigned long releveEnergieTotal = 0;
  unsigned long releveEnergieHeurePleine = 0;
  unsigned long releveEnergieHeureCreuse = 0;

  int releveCourantPhase1 = 0;
  int releveCourantPhase2 = 0;
  int releveCourantPhase3 = 0;

  int releveTensionPhase1 = 0;
  int releveTensionPhase2 = 0;
  int releveTensionPhase3 = 0;

  int relevePuissanceTotal = 0;
  int relevePuissancePhase1 = 0;
  int relevePuissancePhase2 = 0;
  int relevePuissancePhase3 = 0;
};
teleinfo tic;




//----------------
//
//
// Functions
//
//
//----------------
// ********************************************
// SPIFFFS storage Functions
// ********************************************
String storageDir(String name)
{
    String output;
    Dir dir = SPIFFS.openDir(name);
    while (dir.next())
    {
      output += dir.fileName();
      output += " - ";
      File f = dir.openFile("r");
      output += f.size();
      output += "\n";
    }

   return output;
}
String storageRead(String fileName)
{
  String dataText;

  File file = SPIFFS.open(fileName, "r");
  if (file)
  {
    dataText = file.readString();
    file.close();
  }

  return dataText;
}
void storageDel(String fileName)
{
  SPIFFS.remove(fileName);
}

// Write into a temporary file then swap : a power loss during the write
// must not destroy the previous content.
bool storageWrite(const char *fileName, String dataText)
{
  String tmpName = String(fileName) + ".tmp";

  File file = SPIFFS.open(tmpName, "w");
  if (!file)
  {
    return false;
  }
  size_t written = file.print(dataText);
  file.close();

  if (written != dataText.length())
  {
    // Write failed (FS full ?). Keep the previous file
    SPIFFS.remove(tmpName);
    return false;
  }

  // SPIFFS can not rename over an existing file
  SPIFFS.remove(fileName);
  return SPIFFS.rename(tmpName, fileName);
}

// To call at boot, before reading fileName : finish or cancel a write interrupted by a power loss
void storageRecover(const char *fileName)
{
  String tmpName = String(fileName) + ".tmp";
  if (!SPIFFS.exists(tmpName))
  {
    return;
  }

  if (SPIFFS.exists(fileName))
  {
    // Stopped before the swap : temporary file can be incomplete, keep the previous one
    SPIFFS.remove(tmpName);
  }
  else
  {
    // Stopped between remove and rename : temporary file is complete
    SPIFFS.rename(tmpName, fileName);
  }
}


// >>> config json
void configToJson(JsonDocument &jsonConfig, config &ConfigTemp)
{
  JsonObject jsonConfigWifi    = jsonConfig.createNestedObject("wifi");
  JsonArray jsonConfigWifiList = jsonConfigWifi.createNestedArray("list");

  jsonConfig["checkUpdateEnable"] = ConfigTemp.checkUpdateEnable;
  jsonConfig["softName"]          = ConfigTemp.softName;
  jsonConfig["softVersion"]       = ConfigTemp.softVersion;
  jsonConfigWifi["enable"]        = ConfigTemp.wifi.enable;
  jsonConfigWifi["prefered"]      = ConfigTemp.wifi.prefered;
  jsonConfigWifi["nextRecord"]    = ConfigTemp.wifi.nextRecord;

  for (int i = 0; i < WIFINUMBER; i++)
  {
    JsonObject wifiInfo  = jsonConfigWifiList.createNestedObject();
    wifiInfo["ssid"]     = ConfigTemp.wifi.list[i].ssid;
    wifiInfo["password"] = ConfigTemp.wifi.list[i].password;
  }
}

// Old versions wrote booleans as 0 / 1, new ones as true / false : accept both
bool configBool(JsonVariant value, bool defaultValue)
{
  if (value.is<bool>()) { return value.as<bool>(); }
  if (value.is<int>())  { return value.as<int>() != 0; }
  return defaultValue;
}

// Return true if the file had the old format (before 0.1.13 : one network, wifi.ssid / wifi.password)
// and was converted : it has to be saved.
bool configFromJson(JsonDocument &jsonConfig, config &ConfigTemp)
{
  bool converted = false;

  ConfigTemp.checkUpdateEnable = configBool(jsonConfig["checkUpdateEnable"], true);
  ConfigTemp.softName          = jsonConfig["softName"] | "";
  ConfigTemp.softVersion       = jsonConfig["softVersion"] | "";
  ConfigTemp.wifi.enable       = configBool(jsonConfig["wifi"]["enable"], true);
  ConfigTemp.wifi.prefered     = jsonConfig["wifi"]["prefered"] | 0;
  ConfigTemp.wifi.nextRecord   = jsonConfig["wifi"]["nextRecord"] | 0;

  for (int i = 0; i < WIFINUMBER; i++)
  {
    ConfigTemp.wifi.list[i].ssid     = jsonConfig["wifi"]["list"][i]["ssid"] | "";
    ConfigTemp.wifi.list[i].password = jsonConfig["wifi"]["list"][i]["password"] | "";
  }

  if (jsonConfig["wifi"]["list"].isNull())
  {
    // Old format : the only network becomes the first one of the list
    ConfigTemp.wifi.list[0].ssid     = jsonConfig["wifi"]["ssid"] | "";
    ConfigTemp.wifi.list[0].password = jsonConfig["wifi"]["password"] | "";
    ConfigTemp.wifi.prefered         = 0;
    ConfigTemp.wifi.nextRecord       = (ConfigTemp.wifi.list[0].ssid.length() > 0) ? 1 : 0;
    converted = true;
  }

  if (ConfigTemp.wifi.prefered < 0 || ConfigTemp.wifi.prefered >= WIFINUMBER)     { ConfigTemp.wifi.prefered = 0; }
  if (ConfigTemp.wifi.nextRecord < 0 || ConfigTemp.wifi.nextRecord >= WIFINUMBER) { ConfigTemp.wifi.nextRecord = 0; }

  return converted;
}
// <<< config json

String configSerialize()
{
  String dataJsonConfig;
  DynamicJsonDocument jsonConfig(1200);

  configToJson(jsonConfig, softConfig);
  serializeJson(jsonConfig, dataJsonConfig);

  return dataJsonConfig;
}


bool configSave()
{
  String dataJsonConfig = configSerialize();
  bool fnret = storageWrite("/config.json", dataJsonConfig);

  if (DEBUG)
  {
    SerialMon.print(F("Config: write, return : ")); SerialMon.println(fnret);
  }

  return fnret;
}

// converted : set to true if the file had the old format (see configFromJson)
bool configRead(config &ConfigTemp, bool &converted)
{
  converted = false;

  String dataJsonConfig;
  DynamicJsonDocument jsonConfig(1200);

  dataJsonConfig = storageRead("/config.json");

  DeserializationError jsonError = deserializeJson(jsonConfig, dataJsonConfig);
  if (jsonError)
  {
    SerialMon.print(F("Config: deserializeJson() failed: "));
    SerialMon.println(jsonError.c_str());
    return false;
  }

  converted = configFromJson(jsonConfig, ConfigTemp);
  return true;
}

void configDump(config &ConfigTemp)
{
  SerialMon.println(F("wifi data :"));
  SerialMon.print(F("  - enable : ")); SerialMon.println(ConfigTemp.wifi.enable);
  SerialMon.print(F("  - prefered : ")); SerialMon.println(ConfigTemp.wifi.prefered);
  SerialMon.println(F("  - list : "));
  for (int i = 0; i < WIFINUMBER; i++)
  {
    SerialMon.print(F("    - ")); SerialMon.println(ConfigTemp.wifi.list[i].ssid);
  }
  SerialMon.println(F("General data :"));
  SerialMon.print(F("  - checkUpdateEnable : ")); SerialMon.println(ConfigTemp.checkUpdateEnable);
  SerialMon.print(F("  - softName : ")); SerialMon.println(ConfigTemp.softName);
  SerialMon.print(F("  - softVersion : ")); SerialMon.println(ConfigTemp.softVersion);
}



// ------------------------------
// Wifi
// ------------------------------
// Blocking : only used at boot
bool wifiConnectSsid(const char* ssid, const char* password)
{
  WiFi.begin(ssid, password);
  int c = 0;
  SerialMon.println(F("Waiting for Wifi to connect"));
  while ( c < 40 ) {
    if (WiFi.status() == WL_CONNECTED) {
      return true;
    }
    delay(500);
    SerialMon.print(WiFi.status());
    c++;
  }
  SerialMon.println("");
  SerialMon.println(F("Connect timed out"));
  return false;
}
String wifiScan(void)
{
  String st;
  int n = WiFi.scanNetworks();
  if (n == WIFI_SCAN_RUNNING)
  {
    // A background scan is running (see wifiCheck)
    return F("<p>Scan in progress, reload this page in a few seconds</p>");
  }

  if (n > 0)
  {
    st = F("<ol>");
    for (int i = 0; i < n; ++i)
    {
      // Print SSID and RSSI for each network found
      st += F("<li>");
      st += WiFi.SSID(i);
      st += F(" (");
      st += WiFi.RSSI(i);
      st += F(")");
      st += (WiFi.encryptionType(i) == ENC_TYPE_NONE) ? " " : "*";
      st += F("</li>");
    }
    st += F("</ol>");
  }
  WiFi.scanDelete();

  return st;
}

// Return true if at least one ssid is configured
bool wifiHasConfig()
{
  for (int i = 0; i < WIFINUMBER; i++)
  {
    if (softConfig.wifi.list[i].ssid.length() > 0) { return true; }
  }
  return false;
}

// Search a configured ssid into the last scan result. Prefered one first.
// Return the index into softConfig.wifi.list or -1 if nothing found
int wifiFindKnownNetwork(int networksFound)
{
  int prefered = softConfig.wifi.prefered;
  if (prefered < 0 || prefered >= WIFINUMBER) { prefered = 0; }

  for (int k = 0; k < WIFINUMBER; k++)
  {
    int i = (prefered + k) % WIFINUMBER;
    if (softConfig.wifi.list[i].ssid.length() == 0) { continue; }

    for (int j = 0; j < networksFound; j++)
    {
      if (softConfig.wifi.list[i].ssid == WiFi.SSID(j)) { return i; }
    }
  }
  return -1;
}

// Standalone mode : open the AP used to configure the wifi.
// STA stay enable to be able to scan and reconnect.
void wifiStartAp()
{
  if (wifiApActive) { return; }

  if (DEBUG) { SerialMon.println(F("Wifi: start AP mode")); }
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(wifiApSsid);
  ip = WiFi.softAPIP();
  wifiApActive = true;
}
void wifiStopAp()
{
  if (!wifiApActive) { return; }

  if (DEBUG) { SerialMon.println(F("Wifi: stop AP mode")); }
  WiFi.softAPdisconnect(true);
  wifiApActive = false;
}

// Called once from setup(). Can block (scan and connection)
void wifiSetup()
{
  if (DEBUG) { SerialMon.println(F("Enter wifi config")); }

  internetConnection = 0;
  WiFi.mode(WIFI_STA);
  WiFi.hostname(SOFT_NAME);

  if (softConfig.wifi.enable == 0)
  {
    // Enable Wifi for 10 minutes at startup.
    if (DEBUG) { SerialMon.println(F("Wifi: disabled into config, shutdown in 10 mins")); }
    wifiBootWindow = true;
  }

  if (wifiHasConfig())
  {
    int wifiFound = WiFi.scanNetworks();
    int wifiIndex = -1;
    if (wifiFound > 0) { wifiIndex = wifiFindKnownNetwork(wifiFound); }
    WiFi.scanDelete();

    if (DEBUG) { SerialMon.print(F("Wifi: networks found : ")); SerialMon.println(wifiFound); }

    if (wifiIndex >= 0)
    {
      if (DEBUG) { SerialMon.print(F("Wifi: Connecting to '")); SerialMon.print(softConfig.wifi.list[wifiIndex].ssid); SerialMon.println(F("'")); }
      internetConnection = wifiConnectSsid(softConfig.wifi.list[wifiIndex].ssid.c_str(), softConfig.wifi.list[wifiIndex].password.c_str());
    }
    else
    {
      if (DEBUG) { SerialMon.println(F("Wifi: no configured ssid found")); }
    }
  }
  else
  {
    if (DEBUG) { SerialMon.println(F("Wifi config not present")); }
  }

  if (internetConnection)
  {
    if (DEBUG) { SerialMon.println(F("WiFi connected")); }
    ip = WiFi.localIP();
  }
  else
  {
    // No wifi for now : standalone mode. wifiCheck() will retry in loop()
    wifiStartAp();
    wifiLastScan = millis();
  }
}

// Called from loop(). Never block.
// If wifi is down, scan every WIFI_RETRY_INTERVAL and reconnect as soon as a configured ssid is back.
void wifiCheck()
{
  if (!networkEnable) { return; }

  // Wifi disabled into config : it was only enable for 10 minutes at startup
  if (softConfig.wifi.enable == 0 && wifiBootWindow && millis() > WIFI_BOOT_WINDOW)
  {
    if (DEBUG) { SerialMon.println(F("Wifi: disabled into config. Shutdown")); }
    WiFi.mode(WIFI_OFF);
    WiFi.disconnect();

    wifiBootWindow     = false;
    wifiScanRunning    = false;
    wifiApActive       = false;
    internetConnection = 0;
    networkEnable      = 0;
    return;
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    if (!internetConnection)
    {
      // Wifi is back
      internetConnection = 1;
      wifiScanRunning    = false;
      wifiStopAp();
      ip = WiFi.localIP();
      if (DEBUG) { SerialMon.print(F("Wifi: connected. IP : ")); SerialMon.println(ip); }
    }
    return;
  }

  if (internetConnection)
  {
    // Wifi just lost. The SDK try to reconnect by itself, give it one interval before scanning
    internetConnection = 0;
    wifiLastScan       = millis();
    if (DEBUG) { SerialMon.println(F("Wifi: connection lost")); }
  }

  if (!wifiHasConfig())
  {
    wifiStartAp();
    return;
  }

  if (wifiScanRunning)
  {
    int wifiFound = WiFi.scanComplete();
    if (wifiFound == WIFI_SCAN_RUNNING) { return; }

    wifiScanRunning = false;
    int wifiIndex = -1;
    if (wifiFound > 0) { wifiIndex = wifiFindKnownNetwork(wifiFound); }
    WiFi.scanDelete();

    if (wifiIndex >= 0)
    {
      // A configured ssid is visible : connect to it. Result is checked on next calls
      if (DEBUG) { SerialMon.print(F("Wifi: ssid found, connecting to '")); SerialMon.print(softConfig.wifi.list[wifiIndex].ssid); SerialMon.println(F("'")); }
      WiFi.hostname(SOFT_NAME);
      WiFi.begin(softConfig.wifi.list[wifiIndex].ssid.c_str(), softConfig.wifi.list[wifiIndex].password.c_str());
    }
    return;
  }

  if ( (millis() - wifiLastScan) >= WIFI_RETRY_INTERVAL )
  {
    // Still no wifi : be sure the AP is up to be able to change config, and scan again
    wifiStartAp();

    wifiLastScan    = millis();
    wifiScanRunning = true;
    WiFi.scanNetworks(true, true);
  }
}


// --------------------------------
// Update
// --------------------------------
void updateCheck()
{
    if (softConfig.checkUpdateEnable == 0)
    {
      return;
    }

    String updateUrl = UPDATE_URL;
    SerialMon.print(F("Check for new update at : ")); SerialMon.println(updateUrl);
    ESPhttpUpdate.rebootOnUpdate(1);
    t_httpUpdate_return ret = ESPhttpUpdate.update(updateUrl, SOFT_VERSION);

    switch (ret) {
      case HTTP_UPDATE_FAILED:
        SerialMon.printf("HTTP_UPDATE_FAILED Error (%d): %s\n", ESPhttpUpdate.getLastError(), ESPhttpUpdate.getLastErrorString().c_str());
        break;

      case HTTP_UPDATE_NO_UPDATES:
        SerialMon.println(F("HTTP_UPDATE_NO_UPDATES"));
        break;

      case HTTP_UPDATE_OK:
        SerialMon.println(F("HTTP_UPDATE_OK"));
        break;

      default:
        SerialMon.print(F("Undefined HTTP_UPDATE Code: ")); SerialMon.println(ret);
    }
}



// -------------------------------
// Logger function
// -------------------------------
String urlencode(String str)
{
  String encodedString = "";
  char c;
  char code0;
  char code1;
  for (unsigned int i = 0; i < str.length(); i++)
  {
    c = str.charAt(i);
    if (c == ' ')
    {
      encodedString += '+';
    }
    else if (isalnum(c))
    {
      encodedString += c;
    }
    else
    {
      code1 = (c & 0xf) + '0';
      if ((c & 0xf) > 9)
      {
        code1 = (c & 0xf) - 10 + 'A';
      }
      c = (c >> 4) & 0xf;
      code0 = c + '0';
      if (c > 9)
      {
        code0 = c - 10 + 'A';
      }
      encodedString += '%';
      encodedString += code0;
      encodedString += code1;
    }
  }

  return encodedString;
}

void logger(String message)
{
  if (internetConnection)
  {
    HTTPClient httpClientPost;
    String urlTemp = BASE_URL;
    urlTemp       += F("log.php");

    String data    = F("message=");
    data          += urlencode(ip.toString() + " - " + message);

    httpClientPost.setTimeout(3000);
    httpClientPost.begin(urlTemp);
    httpClientPost.addHeader("Content-Type", "application/x-www-form-urlencoded");
    httpClientPost.POST(data);
    httpClientPost.end();
  }
}



// ********************************************
// Teleinfo
// ********************************************
// Called for each group of a good frame
void ticStore(const char *label, const char *value)
{
  if      (!strcmp_P(label, PSTR("ADSC")))    { tic.CompteurAdresseSecondaire = value; }
  else if (!strcmp_P(label, PSTR("PRM")))     { tic.CompteurPRM = value; }
  else if (!strcmp_P(label, PSTR("VTIC")))    { tic.CompteurTicVersion = value; }
  else if (!strcmp_P(label, PSTR("NGTF")))    { tic.AbonementType = value; }
  else if (!strcmp_P(label, PSTR("PREF")))    { tic.AbonementPuissance = atol(value); }
  else if (!strcmp_P(label, PSTR("DATE")))    { tic.reveleDate = value; }
  else if (!strcmp_P(label, PSTR("LTARF")))   { tic.releveTarif = value; }
  else if (!strcmp_P(label, PSTR("RELAIS")))  { tic.releveRelais = atol(value); }
  else if (!strcmp_P(label, PSTR("NTARF")))   { tic.releveIndexEnCours = atol(value); }
  else if (!strcmp_P(label, PSTR("EAST")))    { tic.releveEnergieTotal = atol(value); }
  else if (!strcmp_P(label, PSTR("EASF02")))  { tic.releveEnergieHeurePleine = atol(value); }
  else if (!strcmp_P(label, PSTR("EASF01")))  { tic.releveEnergieHeureCreuse = atol(value); }
  else if (!strcmp_P(label, PSTR("IRMS1")))   { tic.releveCourantPhase1 = atol(value); }
  else if (!strcmp_P(label, PSTR("IRMS2")))   { tic.releveCourantPhase2 = atol(value); }
  else if (!strcmp_P(label, PSTR("IRMS3")))   { tic.releveCourantPhase3 = atol(value); }
  else if (!strcmp_P(label, PSTR("URMS1")))   { tic.releveTensionPhase1 = atol(value); }
  else if (!strcmp_P(label, PSTR("URMS2")))   { tic.releveTensionPhase2 = atol(value); }
  else if (!strcmp_P(label, PSTR("URMS3")))   { tic.releveTensionPhase3 = atol(value); }
  else if (!strcmp_P(label, PSTR("SINSTS")))  { tic.relevePuissanceTotal = atol(value); }
  else if (!strcmp_P(label, PSTR("SINSTS1"))) { tic.relevePuissancePhase1 = atol(value); }
  else if (!strcmp_P(label, PSTR("SINSTS2"))) { tic.relevePuissancePhase2 = atol(value); }
  else if (!strcmp_P(label, PSTR("SINSTS3"))) { tic.relevePuissancePhase3 = atol(value); }
}

// Called from loop(). Never block : read what the uart already received.
// A frame is published only if it is complete and all its checksums are good.
void ticPoll()
{
  if (Serial.hasOverrun())
  {
    // Chars were lost (loop was busy too long) : nothing already received is reliable.
    // Drop everything and wait for the start of the next frame.
    while (Serial.available()) { Serial.read(); }
    ticRx.inFrame = false;
    ticRx.len     = 0;
    ticFramesBad++;
  }

  int budget = TIC_RX_BUFFER;
  while (budget-- > 0 && Serial.available())
  {
    char c = Serial.read();
    ticLastByte = millis();

    int fnret = ticFeed(&ticRx, c);
    if (fnret < 0)
    {
      ticFramesBad++;
    }
    else if (fnret == 1)
    {
      int groups = ticFrameValid(ticRx.buf, ticRx.len);
      if (groups > 0)
      {
        memcpy(ticFrame, ticRx.buf, ticRx.len);
        ticFrame[ticRx.len] = 0;
        ticFrameLen    = ticRx.len;
        ticFrameGroups = groups;
        ticFrameError  = false;
        ticLastFrame   = millis();
        ticFramesOk++;

        ticFrameDecode(ticFrame, ticFrameLen, ticStore);
      }
      else
      {
        ticFramesBad++;
      }
    }
  }

  // Meter stopped in the middle of a frame
  if (ticRx.inFrame && (millis() - ticLastByte) > TIC_BYTE_TIMEOUT)
  {
    ticRx.inFrame = false;
    ticRx.len     = 0;
    ticFramesBad++;
  }

  // No good frame for a while : do not give an old frame as a fresh one
  if (!ticFrameError && (millis() - ticLastFrame) > TIC_FRAME_TIMEOUT)
  {
    ticFrameError = true;
  }
}



// ********************************************
// WebServer
// ********************************************
void webReboot()
{
  server.send(200, "text/html", F("<!DOCTYPE HTML><html>Reboot in progress...</html>\n"));
  delay(200);

  ESP.restart();
}

void webFsDir()
{
  String directory    = server.arg("directory");

  String message = storageDir(directory);
  server.send(200, "text/html", message);
}
void webFsRead()
{
  String file    = server.arg("file");

  String message = storageRead(file);
  server.send(200, "text/html", message);
}
void webFsDel()
{
  String file    = server.arg("file");

  storageDel(file);
  server.send(200, "text/html", "done");
}


void webApiConfig()
{
  String dataJsonConfig = configSerialize();
  server.send(200, "application/json", dataJsonConfig);
}

// Raw frame, as sent by the meter (without STX / ETX)
void webApiMessage()
{
  if (ticFrameError)
  {
    server.send(200, "application/json", F("Erreur de lecteur sur le compteur"));
  }
  else if (ticFrameLen == 0)
  {
    server.send(200, "application/json", "");
  }
  else
  {
    server.send_P(200, "application/json", ticFrame, ticFrameLen);
  }
}

void webApiTeleinfo()
{
  String dataJsonConfig;
  DynamicJsonDocument jsonConfig(1200);

  jsonConfig["CompteurAdresseSecondaire"] = tic.CompteurAdresseSecondaire;
  jsonConfig["CompteurPRM"]               = tic.CompteurPRM;
  jsonConfig["CompteurTicVersion"]        = tic.CompteurTicVersion;
  jsonConfig["AbonementType"]             = tic.AbonementType;
  jsonConfig["AbonementPuissance"]        = tic.AbonementPuissance;
  jsonConfig["reveleDate"]                = tic.reveleDate;
  jsonConfig["releveTarif"]               = tic.releveTarif;
  jsonConfig["releveRelais"]              = tic.releveRelais;
  jsonConfig["releveIndexEnCours"]        = tic.releveIndexEnCours;
  jsonConfig["releveEnergieTotal"]        = tic.releveEnergieTotal;
  jsonConfig["releveEnergieHeurePleine"]  = tic.releveEnergieHeurePleine;
  jsonConfig["releveEnergieHeureCreuse"]  = tic.releveEnergieHeureCreuse;
  jsonConfig["releveCourantPhase1"]       = tic.releveCourantPhase1;
  jsonConfig["releveCourantPhase2"]       = tic.releveCourantPhase2;
  jsonConfig["releveCourantPhase3"]       = tic.releveCourantPhase3;
  jsonConfig["releveTensionPhase1"]       = tic.releveTensionPhase1;
  jsonConfig["releveTensionPhase2"]       = tic.releveTensionPhase2;
  jsonConfig["releveTensionPhase3"]       = tic.releveTensionPhase3;
  jsonConfig["relevePuissanceTotal"]      = tic.relevePuissanceTotal;
  jsonConfig["relevePuissancePhase1"]     = tic.relevePuissancePhase1;
  jsonConfig["relevePuissancePhase2"]     = tic.relevePuissancePhase2;
  jsonConfig["relevePuissancePhase3"]     = tic.relevePuissancePhase3;

  serializeJson(jsonConfig, dataJsonConfig);

  server.send(200, "application/json", dataJsonConfig);
}

// State of the module, for remote diagnostic
void webApiStatus()
{
  String dataJson;
  DynamicJsonDocument json(800);

  json["softName"]       = SOFT_NAME;
  json["version"]        = SOFT_VERSION;
  json["date"]           = SOFT_DATE;
  json["uptime"]         = millis() / 1000;
  json["resetReason"]    = ESP.getResetReason();
  json["freeHeap"]       = ESP.getFreeHeap();
  json["wifiConnected"]  = internetConnection;
  json["wifiSsid"]       = WiFi.SSID();
  json["wifiSignal"]     = WiFi.RSSI();
  json["wifiAp"]         = wifiApActive;
  json["ip"]             = ip.toString();
  json["ticError"]       = ticFrameError;
  json["ticFramesOk"]    = ticFramesOk;
  json["ticFramesBad"]   = ticFramesBad;
  json["ticFrameSize"]   = ticFrameLen;
  json["ticFrameGroups"] = ticFrameGroups;
  json["ticFrameAge"]    = (millis() - ticLastFrame) / 1000;

  serializeJson(json, dataJson);
  server.send(200, "application/json", dataJson);
}



void webNotFound() {
  String message = F("File Not Found\n\n");
  message += F("URI: ");
  message += server.uri();
  message += F("\nMethod: ");
  message += (server.method() == HTTP_GET) ? "GET" : "POST";
  message += F("\nArguments: ");
  message += server.args();
  message += "\n";
  for (uint8_t i = 0; i < server.args(); i++) {
    message += " Name: " + server.argName(i) + " - Value: " + server.arg(i) + "\n";
  }
  server.send(404, "text/plain", message);
}


void webWrite()
{
  String wifiEnable      = server.arg("wifiEnable");
  String checkUpdate     = server.arg("checkUpdateEnable");

  // Global ----------
  if (checkUpdate != "")
  {
    softConfig.checkUpdateEnable = (checkUpdate == "1");
    configSave();
  }

  // Wifi
  if ( wifiEnable != "")
  {
    softConfig.wifi.enable = (wifiEnable == "1");
    configSave();
  }

  server.send(200, "text/plain", F("Write done...\n"));
}

void webWifiSetup()
{
  String wifiList = wifiScan();
  String message = F("<!DOCTYPE HTML><html>");

  message += SOFT_NAME;
  message += F("<br><br>\n");

  message += F("Please configure your Wifi : <br>\n<p>\n");
  message += wifiList;
  message += F("</p>\n<form method='get' action='setting'><label>SSID: </label><input name='ssid' length=32><input name='pass' length=64><input type='submit'></form>\n");
  message += F("</html>\n");
  server.send(200, "text/html", message);
}

void webWifiWrite()
{
  String content;
  int statusCode;
  String qsid = server.arg("ssid");
  String qpass = server.arg("pass");
  if (qsid.length() > 0 && qpass.length() > 0)
  {
    // The new network takes the next slot of the list and becomes the prefered one
    softConfig.wifi.list[softConfig.wifi.nextRecord].ssid     = qsid;
    softConfig.wifi.list[softConfig.wifi.nextRecord].password = qpass;
    softConfig.wifi.prefered                                  = softConfig.wifi.nextRecord;
    softConfig.wifi.nextRecord++;
    if (softConfig.wifi.nextRecord >= WIFINUMBER) { softConfig.wifi.nextRecord = 0; }
    softConfig.wifi.enable   = 1;
    configSave();

    content = F("{\"Success\":\"saved... reset to boot into new wifi\"}");
    statusCode = 200;
  }
  else
  {
    content = F("{\"Error\":\"404 not found\"}");
    statusCode = 404;
  }
  server.send(statusCode, "application/json", content);
}




void setup()
{
  // Start the Serial Monitor
  SerialMon.begin(115200);

  SerialMon.println("");
  SerialMon.print(F("Welcome to ")); SerialMon.print(SOFT_NAME); SerialMon.print(F(" - ")); SerialMon.println(SOFT_VERSION);

  // Teleinfo, standard mode
  Serial.setRxBufferSize(TIC_RX_BUFFER);
  Serial.begin(9600, SERIAL_7E1);

  // FileSystem
  if (SPIFFS.begin())
  {
    boolean configFileToCreate = 0;

    // Finish or cancel a write interrupted by a power loss
    storageRecover("/config.json");

    // check if we have et config file
    if (SPIFFS.exists("/config.json"))
    {
      SerialMon.println(F("Config.json found. read data"));
      bool configConverted = false;
      configRead(softConfig, configConverted);

      if (softConfig.softName != SOFT_NAME)
      {
        SerialMon.println(F("Config.json can not be read or is not for this firmware"));
        configFileToCreate = 1;
      }
      else if (configConverted)
      {
        // File written by a version before 0.1.13 : save it with the list of networks
        SerialMon.println(F("Config.json : old wifi format converted"));
        configSave();
      }
    }
    else
    {
      configFileToCreate = 1;
    }

    if (configFileToCreate == 1)
    {
      // No usable config : write a default one. Other files are kept.
      SerialMon.println(F("Config.json not found. Create one"));

      softConfig.wifi.enable       = 1;
      softConfig.wifi.prefered     = 0;
      softConfig.wifi.nextRecord   = 0;
      for (int i = 0; i < WIFINUMBER; i++)
      {
        softConfig.wifi.list[i].ssid     = "";
        softConfig.wifi.list[i].password = "";
      }
      softConfig.softName          = SOFT_NAME;
      softConfig.softVersion       = SOFT_VERSION;
      softConfig.checkUpdateEnable = 1;

      configSave();
    }
  }


  if (DEBUG)
  {
    configDump(softConfig);
  }


  wifiSetup();

  SerialMon.println(F("End of wifi config"));

  // Start the server
  server.on("/write", webWrite);
  server.on("/reboot", webReboot);

  server.on("/api/config", webApiConfig);
  server.on("/api/message", webApiMessage);
  server.on("/api/teleinfo", webApiTeleinfo);
  server.on("/api/status", webApiStatus);

  server.on("/setting", webWifiWrite);
  server.on("/wifi", webWifiSetup);

  //-- debug / help programming
  server.on("/fs/dir", webFsDir);
  server.on("/fs/read", webFsRead);
  server.on("/fs/del", webFsDel);

  server.serveStatic("/fs/config", SPIFFS, "/config.json");
  server.onNotFound(webNotFound);
  server.begin();

  if (DEBUG)
  {
    SerialMon.print(F("Http: Server started at http://"));
    SerialMon.print(ip);
    SerialMon.println(F("/"));
  }


  if (softConfig.softVersion != SOFT_VERSION)
  {
    softConfig.softVersion = SOFT_VERSION;
    configSave();
  }

  // Chars received during the boot are not usable
  while (Serial.available()) { Serial.read(); }
  Serial.hasOverrun();
  ticLastFrame = millis();
}







void loop()
{
  if (networkEnable)
  {
    // check web client connections
    server.handleClient();
  }

  wifiCheck();

  ticPoll();

  // Update check : as soon as wifi is up, then every hour
  if (internetConnection && (!updateChecked || (millis() - updateLastCheck) >= UPDATE_INTERVAL))
  {
    bool firstCheck = !updateChecked;
    updateChecked   = true;
    updateLastCheck = millis();

    updateCheck();

    String messageToLog;
    if (firstCheck)
    {
      messageToLog  = F("Starting ");
      messageToLog += SOFT_NAME; messageToLog += " "; messageToLog += SOFT_VERSION; messageToLog += " "; messageToLog += SOFT_DATE;
      messageToLog += F(" - reset : "); messageToLog += ESP.getResetReason();
    }
    else
    {
      messageToLog  = F("Alive - uptime : "); messageToLog += millis() / 1000;
      messageToLog += F(" s - frames ok/bad : "); messageToLog += ticFramesOk; messageToLog += "/"; messageToLog += ticFramesBad;
      messageToLog += F(" - wifi : "); messageToLog += WiFi.RSSI();
    }
    logger(messageToLog);
  }
}
