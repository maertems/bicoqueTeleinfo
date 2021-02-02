/*

*/

// basic
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>

#include <ESP8266httpUpdate.h>

#include <ArduinoJson.h>
#include <FS.h>

// NTP
#include <NTPClient.h>
#include <WiFiUdp.h>

// TeleInfo Lib
#include "lib/LibTeleinfo.h"
#include "lib/LibTeleinfo.cpp"
#include <SoftwareSerial.h>


// firmware version
#define SOFT_NAME "bicoqueTeleinfo"
#define SOFT_VERSION "0.1.01"
#define SOFT_DATE "2021-02-02"

#define DEBUG 1

// NTP Constant
#define NTP_SERVER "ntp.ovh.net"
#define NTP_TIME_ZONE 1         // GMT +2:00

//#define SerialData Serial2
#define SerialMon Serial 
SoftwareSerial SerialData(13, 15); // RX | TX

WiFiUDP ntpUDP;
// params WifiUDP object / ntp server / timeZone in sec / request ntp every xx milisec
NTPClient timeClient(ntpUDP, NTP_SERVER , (NTP_TIME_ZONE * 3600) , 86400000);


// Teleinfo
TInfo tinfo;

// Init
bool networkEnable      = 1;
bool internetConnection = 0;
IPAddress ip;
int wifiActivationTempo = 600; // Time to enable wifi if it s define disable
String messageToLog     = "";

// Timer variable
int timerPerHourLast     = 0;
int rebootEvry           = 2;  // hours


// Wifi AP info for configuration
const char* wifiApSsid = SOFT_NAME;


// Update info
#define BASE_URL "http://esp.bicoque.com/" SOFT_NAME "/"
#define UPDATE_URL BASE_URL "update.php"


// Web server info
ESP8266WebServer server(80);


// config default
typedef struct configWifi 
{
  String ssid;
  String password;
  boolean enable;
};
typedef struct configCloud
{
  boolean enable = 1;
  String  url;
  String  apiKey;
};
typedef struct config
{
  configWifi wifi;
  configCloud cloud;
  String softName;
  String softVersion;
  boolean checkUpdateEnable = 1;
};
config softConfig;


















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
  if (!file)
  {
    //logger("FS: opening file error");
    //-- debug
  }
  else
  {
    size_t sizeFile = file.size();
    if (sizeFile > 400 and 1 == 0)
    {
       SerialMon.println("Size of file is too clarge");
    }
    else
    {
      dataText = file.readString();
    }
  }

  file.close();
  return dataText;
}
void storageDel(String fileName)
{
  SPIFFS.remove(fileName);
}

bool storageWrite(char *fileName, String dataText)
{
  File file = SPIFFS.open(fileName, "w");
  file.println(dataText);

  file.close();

  return true;
}

bool storageAppend(String fileName, String dataText)
{
  File file = SPIFFS.open(fileName, "a");
  file.print(dataText);
  file.close();
  return true;
}

bool storageClear(char *fileName)
{
  SPIFFS.remove(fileName);
  return true;
}


String configSerialize()
{
  String dataJsonConfig;
  DynamicJsonDocument jsonConfig(1200);
  JsonObject jsonConfigWifi    = jsonConfig.createNestedObject("wifi");
  JsonObject jsonConfigCloud   = jsonConfig.createNestedObject("cloud");

  jsonConfig["checkUpdateEnable"] = softConfig.checkUpdateEnable;
  jsonConfig["softName"]          = softConfig.softName;
  jsonConfig["softVersion"]       = softConfig.softVersion;
  jsonConfigWifi["ssid"]          = softConfig.wifi.ssid;
  jsonConfigWifi["password"]      = softConfig.wifi.password;
  jsonConfigWifi["enable"]        = softConfig.wifi.enable;
  jsonConfigCloud["apiKey"]       = softConfig.cloud.apiKey;
  jsonConfigCloud["url"]          = softConfig.cloud.url;
  jsonConfigCloud["enable"]       = softConfig.cloud.enable;
  serializeJson(jsonConfig, dataJsonConfig);

  return dataJsonConfig;
}


bool configSave()
{
  String dataJsonConfig = configSerialize();
  bool fnret = storageWrite("/config.json", dataJsonConfig);

  if (DEBUG) 
  {
    SerialMon.print("write config : ");
    SerialMon.println(dataJsonConfig);
    SerialMon.print("Return of write : "); SerialMon.println(fnret);
  }

  return fnret;
}

bool configRead(config &ConfigTemp)
{
  String dataJsonConfig;
  DynamicJsonDocument jsonConfig(1200);

  dataJsonConfig = storageRead("/config.json");

  DeserializationError jsonError = deserializeJson(jsonConfig, dataJsonConfig);
  if (jsonError)
  {
    SerialMon.println("Got Error when deserialization : "); //SerialMon.println(jsonError);
    SerialMon.print(F("deserializeJson() failed: "));
    SerialMon.println(jsonError.c_str());
    return false;
    // Getting error when deserialise... I don know what to do here...
  }

  ConfigTemp.checkUpdateEnable = jsonConfig["checkUpdateEnable"];
  ConfigTemp.softName          = jsonConfig["softName"].as<String>();
  ConfigTemp.softVersion       = jsonConfig["softVersion"].as<String>();
  ConfigTemp.wifi.ssid         = jsonConfig["wifi"]["ssid"].as<String>();
  ConfigTemp.wifi.password     = jsonConfig["wifi"]["password"].as<String>();
  ConfigTemp.wifi.enable       = jsonConfig["wifi"]["enable"];
  ConfigTemp.cloud.enable      = jsonConfig["cloud"]["enable"];
  ConfigTemp.cloud.apiKey      = jsonConfig["cloud"]["apiKey"].as<String>();
  ConfigTemp.cloud.url         = jsonConfig["cloud"]["url"].as<String>();
  return true;

}

void configDump(config ConfigTemp)
{
  SerialMon.println("wifi data :");
  SerialMon.print("  - ssid : "); SerialMon.println(ConfigTemp.wifi.ssid);
  SerialMon.print("  - password : "); SerialMon.println(ConfigTemp.wifi.password);
  SerialMon.print("  - enable : "); SerialMon.println(ConfigTemp.wifi.enable);
  SerialMon.println("Cloud data :");
  SerialMon.print("  - enable : "); SerialMon.println(ConfigTemp.cloud.enable);
  SerialMon.print("  - apiKey : "); SerialMon.println(ConfigTemp.cloud.apiKey);
  SerialMon.print("  - url : "); SerialMon.println(ConfigTemp.cloud.url);
  SerialMon.println("General data :");
  SerialMon.print("  - checkUpdateEnable : "); SerialMon.println(ConfigTemp.checkUpdateEnable);
  SerialMon.print("  - softName : "); SerialMon.println(ConfigTemp.softName);
  SerialMon.print("  - softVersion : "); SerialMon.println(ConfigTemp.softVersion);
}



// ------------------------------
// Wifi
// ------------------------------
bool wifiConnectSsid(const char* ssid, const char* password)
{
  SerialMon.println(ssid);
  WiFi.begin(ssid, password);
  int c = 0;
  SerialMon.println("Waiting for Wifi to connect");
  while ( c < 80 ) {
    if (WiFi.status() == WL_CONNECTED) {
      return true;
    }
    delay(500);
    SerialMon.print(WiFi.status());
    c++;
  }
  SerialMon.println("");
  SerialMon.println("Connect timed out, opening AP");
  return false;
}
String wifiScan(void)
{
  String st;
  int n = WiFi.scanNetworks();
  SerialMon.println("scan done");
  if (n == 0)
    SerialMon.println("no networks found");
  else
  {
    SerialMon.print(n);
    SerialMon.println(" networks found");
    st = "<ol>";
    for (int i = 0; i < n; ++i)
    {
      // Print SSID and RSSI for each network found
      st += "<li>";
      st += WiFi.SSID(i);
      st += " (";
      st += WiFi.RSSI(i);
      st += ")";
      st += (WiFi.encryptionType(i) == ENC_TYPE_NONE) ? " " : "*";
      st += "</li>";
      SerialMon.print(i + 1);
      SerialMon.print(": ");
      SerialMon.print(WiFi.SSID(i));
      SerialMon.print(" (");
      SerialMon.print(WiFi.RSSI(i));
      SerialMon.print(")");
      SerialMon.println((WiFi.encryptionType(i) == ENC_TYPE_NONE) ? " " : "*");
      delay(10);
    }
    st += "</ol>";
  }
  SerialMon.println("");
  delay(100);

  return st;
}
void wifiReset()
{
  softConfig.wifi.ssid     = "";
  softConfig.wifi.password = "";
  configSave();

  WiFi.mode(WIFI_OFF);
  WiFi.disconnect();
}
int wifiPower()
{
  int dBm = WiFi.RSSI();
  int quality;
  // dBm to Quality:
  if (dBm <= -100)     { quality = 0; }
  else if (dBm >= -50) { quality = 100; }
  else                 { quality = 2 * (dBm + 100); }

  return quality;
}

void wifiDisconnect()
{
  WiFi.mode( WIFI_OFF );
}

bool wifiConnect(String ssid, String password)
{
    if ( DEBUG ) { SerialMon.println("Enter wifi config"); }

    if (DEBUG) { SerialMon.print("Wifi: Connecting to '"); SerialMon.print(ssid); SerialMon.println("'"); }

    // Unconnect from AP
    WiFi.mode(WIFI_AP);
    WiFi.disconnect();

    // Connecting to SSID
    WiFi.mode(WIFI_STA);
    WiFi.hostname(SOFT_NAME);

    bool wifiConnected = wifiConnectSsid(ssid.c_str(), password.c_str());

    if (wifiConnected)
    {
      if (DEBUG) { SerialMon.println("WiFi connected"); }
      internetConnection = 1;

      ip = WiFi.localIP();

      return true;
    }

    // Disconnecting from Standard Mode
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();

    // Connect to AP mode
    WiFi.mode(WIFI_AP);
    WiFi.hostname(SOFT_NAME);

    if (DEBUG) { SerialMon.println("Wifi config not present. set AP mode"); }
    WiFi.softAP(wifiApSsid);
    if (DEBUG) {SerialMon.println("softap"); }

    ip = WiFi.softAPIP();

    return false;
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
    SerialMon.println("Check for new update at : "); SerialMon.println(updateUrl);
    ESPhttpUpdate.rebootOnUpdate(1);
    t_httpUpdate_return ret = ESPhttpUpdate.update(updateUrl, SOFT_VERSION);
    //t_httpUpdate_return ret = ESPhttpUpdate.update(updateUrl, ESP.getSketchMD5() );

    SerialMon.print("return : "); SerialMon.println(ret);
    switch (ret) {
      case HTTP_UPDATE_FAILED:
        SerialMon.printf("HTTP_UPDATE_FAILED Error (%d): %s\n", ESPhttpUpdate.getLastError(), ESPhttpUpdate.getLastErrorString().c_str());
        break;

      case HTTP_UPDATE_NO_UPDATES:
        SerialMon.println("HTTP_UPDATE_NO_UPDATES");
        break;

      case HTTP_UPDATE_OK:
        SerialMon.println("HTTP_UPDATE_OK");
        break;

      default:
        SerialMon.print("Undefined HTTP_UPDATE Code: "); SerialMon.println(ret);
    }

}

void updateWebServerFile(String fileName)
{
    HTTPClient httpClient;
    String urlTemp = BASE_URL;
    urlTemp += fileName;

    if (DEBUG)
    {
      SerialMon.print("updateWebServerFiles : Url for external use : "); SerialMon.println(urlTemp);
    }

    httpClient.begin(urlTemp);
    int httpResponseCode = httpClient.GET();
    if (httpResponseCode > 0)
    {
      SerialMon.print("Size from file : "); SerialMon.println(httpClient.getSize());

      File file = SPIFFS.open(fileName, "w");
      int bytesWritten = httpClient.writeToStream(&file);
      file.close();
      httpClient.end();
 
      SerialMon.print("BytesWritten : "); SerialMon.println(bytesWritten);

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
  for (int i = 0; i < str.length(); i++)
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
    urlTemp       += "log.php";

    String data    = "message=";
    data          += urlencode(String(ip) + " - " + message);

    httpClientPost.begin(urlTemp);
    httpClientPost.addHeader("Content-Type", "application/x-www-form-urlencoded");
    httpClientPost.POST(data);
    httpClientPost.end();
  }
}


bool dataPut(String type, float temp, unsigned int timestamp)
{
  if (internetConnection)
  {
    if (softConfig.cloud.url != "" and softConfig.cloud.apiKey != "")
    {
      HTTPClient httpClient;
      String urlTemp = softConfig.cloud.url;
      urlTemp += "/update.php";
      String message = "secret=";
      message += softConfig.cloud.apiKey;
      message += "&type=";
      message += type;
      message += "&temp=";
      message += temp;
      message += "&timestamp=";
      message += timestamp;

      //String url = urlencode(urlTemp);

      if (DEBUG)
      {
        SerialMon.print("dataPush : Url for external use : "); SerialMon.println(urlTemp);
      }

      httpClient.begin(urlTemp);
      httpClient.addHeader("Content-Type", "application/x-www-form-urlencoded");
      httpClient.POST(message);
      httpClient.end();

      return 1;
    }
    else
    {
      if (DEBUG)
      {
        SerialMon.println("dataPush : Missing either cloud.url or cloud.apiKey");
      }
    }
  }
  else
  {
    if (DEBUG)
    {
      SerialMon.println("dataPush : No internet connection");
    }
    return 0;
  }
}



// ********************************************
// WebServer
// ********************************************
void webReboot()
{
  String message = "<!DOCTYPE HTML>";
  message += "<html>";
  message += "Rebbot in progress...<b>";
  message += "</html>\n";
  server.send(200, "text/html", message);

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
void webFsDownload()
{
  String file    = server.arg("file");

  updateWebServerFile(file);
  server.send(200, "text/html", "done");
}



void webApiConfig()
{
  String dataJsonConfig = configSerialize();
  server.send(200, "application/json", dataJsonConfig);
}

void webNotFound() {
  String message = "File Not Found\n\n";
  message += "URI: ";
  message += server.uri();
  message += "\nMethod: ";
  message += (server.method() == HTTP_GET) ? "GET" : "POST";
  message += "\nArguments: ";
  message += server.args();
  message += "\n";
  for (uint8_t i = 0; i < server.args(); i++) {
    message += " Name: " + server.argName(i) + " - Value: " + server.arg(i) + "\n";
  }
  server.send(404, "text/plain", message);
}

void webWrite()
{
  String message;

  String cloudUrl        = server.arg("cloudUrl");
  String cloudApiKey     = server.arg("cloudApiKey");
  String cloudEnable     = server.arg("cloudEnable");

  String wifiEnable      = server.arg("wifiEnable");

  String checkUpdate     = server.arg("checkUpdateEnable");


  // Global ----------  
  if (checkUpdate != "")
  {
    softConfig.checkUpdateEnable = false;
    if ( checkUpdate == "1") { softConfig.checkUpdateEnable = true; }
    configSave();
  }

  // Wifi
  if ( wifiEnable != "")
  {
    softConfig.wifi.enable = false;
    if ( wifiEnable == "1") { softConfig.wifi.enable = true; }
    configSave();
  }

  // Cloud
  if (cloudEnable != "")
  {
    softConfig.cloud.enable = false;
    if ( cloudEnable == "1") { softConfig.cloud.enable = true; }
    configSave();
  }
  if (cloudUrl != "")
  {
    softConfig.cloud.url = cloudUrl;
    configSave();
  }
  if (cloudApiKey != "")
  {
    softConfig.cloud.apiKey = cloudApiKey;
    configSave();
  }

  SerialMon.println("Write done");
  message += "Write done...\n";
  server.send(200, "text/plain", message);
}

void webWifiSetup()
{
  String wifiList = wifiScan();
  String message = "<!DOCTYPE HTML>";
  message += "<html>";

  message += SOFT_NAME;
  message += "<br><br>\n";

  message += "Please configure your Wifi : <br>\n";
  message += "<p>\n";
  message += wifiList;
  message += "</p>\n<form method='get' action='setting'><label>SSID: </label><input name='ssid' length=32><input name='pass' length=64><input type='submit'></form>\n";
  message += "</html>\n";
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
    SerialMon.print("Debug : qsid : ");SerialMon.println(qsid);
    SerialMon.print("Debug : qpass : ");SerialMon.println(qpass);
    softConfig.wifi.ssid     = qsid;
    softConfig.wifi.password = qpass;
    softConfig.wifi.enable   = 1;
    configSave();

    content = "{\"Success\":\"saved to eeprom... reset to boot into new wifi\"}";
    statusCode = 200;
  }
  else
  {
    content = "{\"Error\":\"404 not found\"}";
    statusCode = 404;
    SerialMon.println("Sending 404");
  }
  server.send(statusCode, "application/json", content);
}






//Teleinfo
/* ======================================================================
Function: ADPSCallback 
Purpose : called by library when we detected a ADPS on any phased
Input   : phase number 
            0 for ADPS (monophase)
            1 for ADIR1 triphase
            2 for ADIR2 triphase
            3 for ADIR3 triphase
Output  : - 
Comments: should have been initialised in the main sketch with a
          tinfo.attachADPSCallback(ADPSCallback())
====================================================================== */
void ADPSCallback(uint8_t phase)
{
  // n = numero de la phase 1 à 3
  if (phase == 0)
    phase = 1;
  SerialMon.print(F("ADPS:"));
  SerialMon.println('0' + phase);
}

/* ======================================================================
Function: DataCallback 
Purpose : callback when we detected new or modified data received
Input   : linked list pointer on the concerned data
          current flags value
Output  : - 
Comments: -
====================================================================== */
void DataCallback(ValueList * me, uint8_t  flags)
{

  // Nouvelle etiquette ?
  if (flags & TINFO_FLAGS_ADDED) {
    SerialMon.print(F("NEW -> "));
  }

  // Valeur de l'étiquette qui a changée ?
  if (flags & TINFO_FLAGS_UPDATED) {
    SerialMon.print(F("MAJ -> "));
  }

  // Display values
  SerialMon.print(me->name);
  SerialMon.print("=");
  SerialMon.println(me->value);
}














void setup() 
{
  // Start the Serial Monitor
  SerialMon.begin(115200);

  SerialMon.println("");
  SerialMon.print("Welcome to "); SerialMon.print(SOFT_NAME); SerialMon.print(" - "); SerialMon.println(SOFT_VERSION);


  // FileSystem
  if (SPIFFS.begin())
  {
    boolean configFileToCreate = 0;
    // check if we have et config file
    if (SPIFFS.exists("/config.json"))
    {
      SerialMon.println("Config.json found. read data");
      configRead(softConfig);

      if (softConfig.softName != SOFT_NAME)
      {
        SerialMon.println("Not the same softname");
        SerialMon.print("Name from configFile : "); SerialMon.println(softConfig.softName);
        SerialMon.print("Name from code       : "); SerialMon.println(SOFT_NAME);
        configFileToCreate = 1;
      }
      else
      {
        // For update
        /*
        if ( softConfig.softVersion < "0.1.66")
        {
          softConfig.message.enable      = 0;
          configSave();
        }
        */
      }

    }
    else
    {
      configFileToCreate = 1;
    }

    if (configFileToCreate == 1)
    {
      // No config found.
      // Start in AP mode to configure
      // debug create object here
      SerialMon.println("Config.json not found. Create one");
      SerialMon.println("Clear SPIFF before");
      SPIFFS.format();

      softConfig.wifi.enable       = 1;
      softConfig.wifi.ssid         = "";
      softConfig.wifi.password     = "";
      softConfig.cloud.enable      = 0;
      softConfig.cloud.url         = "";
      softConfig.cloud.apiKey      = "";
      softConfig.softName          = SOFT_NAME;
      softConfig.softVersion       = SOFT_VERSION;
      softConfig.checkUpdateEnable = 1;

      SerialMon.println("Config.json : load save function");
      configSave();
    }
  }


  if (DEBUG)
  {
    configDump(softConfig);
  }


  internetConnection = wifiConnect(softConfig.wifi.ssid, softConfig.wifi.password);

  if (softConfig.wifi.enable)
  {
    wifiActivationTempo = 0;
  }
  else
  {
    if (DEBUG) { SerialMon.println("Deactive wifi in 5 mins."); }
    wifiActivationTempo = 600;
  }

  SerialMon.println("End of wifi config");

  // Start the server
  server.on("/write", webWrite);
  server.on("/reboot", webReboot);

  server.on("/api/config", webApiConfig);

  server.on("/setting", webWifiWrite);
  server.on("/wifi", webWifiSetup);

  //-- debug / help programming
  server.on("/fs/dir", webFsDir);
  server.on("/fs/read", webFsRead);
  server.on("/fs/del", webFsDel);
  server.on("/fs/download", webFsDownload);

  server.serveStatic("/web/", SPIFFS, "/webserver/");

  server.serveStatic("/", SPIFFS, "/webserver/index.html");
  server.serveStatic("/config", SPIFFS, "/webserver/config.html");

  server.serveStatic("/web/bootstrap-3.4.1.min.css", SPIFFS, "/webserver/bootstrap-3.4.1.min.css");
  server.serveStatic("/web/bootstrap-3.4.1.min.js", SPIFFS, "/webserver/bootstrap-3.4.1.min.js");
  server.serveStatic("/web/fontawesome-v5.7.2-all.css", SPIFFS, "/webserver/fontawesome-v5.7.2-all.css");
  server.serveStatic("/web/highcharts.js", SPIFFS, "/webserver/highcharts.js");
  server.serveStatic("/web/jquery-3.5.1.min.js", SPIFFS, "/wevserver/jquery-3.5.1.min.js");

  server.serveStatic("/fs/config", SPIFFS, "/config.json");
  server.onNotFound(webNotFound);
  server.begin();

  if (DEBUG)
  {
    SerialMon.print("Http: Server started at http://");
    SerialMon.print(ip);
    SerialMon.println("/");
    SerialMon.print("Status : ");
    SerialMon.println(WiFi.RSSI());
  }

  delay(1000);


  if (internetConnection)
  {
    // check update
    updateCheck();

    // get time();
    timeClient.begin();

    logger("Starting bicoqueTemp");
    messageToLog = SOFT_VERSION ; messageToLog += " "; messageToLog += SOFT_DATE;
    logger(messageToLog);
  }



  //-- things to do for upgrade after internet connection TODO: what we do if we have not internet connection... Example for the first use....
  if ( softConfig.softVersion < "0.1.01")
  {
    updateWebServerFile("/webserver/bootstrap-3.4.1.min.css");
    updateWebServerFile("/webserver/bootstrap-3.4.1.min.js");
    updateWebServerFile("/webserver/fontawesome-v5.7.2-all.css");
    updateWebServerFile("/webserver/highcharts.js");
    updateWebServerFile("/webserver/jquery-3.5.1.min.js");
    updateWebServerFile("/webserver/index.html");
    updateWebServerFile("/webserver/config.html");
  }


  if (softConfig.softVersion != SOFT_VERSION)
  {
    softConfig.softVersion = SOFT_VERSION;
    configSave();
  }


  // Init teleinfo
  tinfo.init();

  // Attacher les callback dont nous avons besoin
  // pour cette demo, ADPS et TRAME modifiée
  tinfo.attachADPS(ADPSCallback);
  tinfo.attachData(DataCallback);
}







void loop() 
{
  // We check httpserver evry 1 sec
  // We check Temp every X sec

  int timeNow = timeClient.getEpochTime(); 

  if (networkEnable)
  {
    // check web client connections
    server.handleClient();
    timeClient.update();

   // Check if we have a delay on wifi to disable it
   if (wifiActivationTempo > 0 )
   {
      if (wifiActivationTempo > (millis() / 1000) )
      {
        if (softConfig.wifi.enable)
        {
          // try to reconnect evry 5 mins
	  internetConnection = wifiConnect(softConfig.wifi.ssid, softConfig.wifi.password);
 
          if (internetConnection)
          {
            wifiActivationTempo = 0;
          }
          else
          {
            wifiActivationTempo = (millis() / 1000) + 600;
          }
        }
        else
        {
          // Need to de-active wifi
          WiFi.mode(WIFI_OFF);
          WiFi.disconnect();

          wifiActivationTempo = 0;
          networkEnable       = 0;
        }
      }
   }
  }




  static char c;

  // On a reçu un caractère ?
  if ( SerialData.available() ) {
    // Le lire
    c = SerialData.read();

    // Gérer
    tinfo.process(c);

    // L'affcher dans la console
    if (c!=TINFO_STX && c!=TINFO_ETX) {
      SerialMon.print(c);
   }
  }







  if ( (timerPerHourLast + 3600) < timeNow )
  {
    updateCheck();
    timerPerHourLast = timeNow;

    if (DEBUG)
    {
      messageToLog = "Log message: for debug"; 
      logger(messageToLog);
    }

    if (rebootEvry == 0) { ESP.restart(); } else { rebootEvry--; }

  }

  delay(100);
}
