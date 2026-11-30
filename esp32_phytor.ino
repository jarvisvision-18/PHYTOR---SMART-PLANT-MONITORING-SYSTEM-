#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <DHT.h>
#include <Wire.h>
#include <Adafruit_MLX90614.h>
#include <time.h>

const char* WIFI_SSID = "GHOSTREAPER";
const char* WIFI_PASS = "12345678";
const String BASE = "https://group-32-dcecf-default-rtdb.firebaseio.com";
const String ROOT = "/benchtwin";

#define DHT_PIN   4
#define RELAY_PIN 5
#define SOIL_PIN  34
#define LDR_PIN   35
#define BATT_PIN  32
#define RED_PIN   18
#define GREEN_PIN 19
#define SDA_PIN   26
#define SCL_PIN   25
#define RELAY_ON  LOW
#define RELAY_OFF HIGH

const int SOIL_DRY = 2700;
const int SOIL_WET = 2200;
const int LDR_DARK = 3200;
const int LDR_BRIGHT = 0;
const float BATT_RATIO = 3.128;
const float BATT_MIN = 6.4;
const bool PUMP_ON_USB = false;

const float DELTA = 5;
const float WMIN = 0.35;
const float T_MIN_S = 4;
const float T_MAX_S = 12;
const float K_S = 0.25;
const unsigned long COOLDOWN = 60000;

WiFiClientSecure secureClient;
DHT dht(DHT_PIN, DHT22);
Adafruit_MLX90614 mlx;
bool mlxOk = false;
bool motorOn = false;
bool manualMotor = false;
String mode = "auto";
float Mth = 40;
float airTmax = 30;
float rhMin = 40;
unsigned long tCtl = 0, tSend = 0, tStart = 0, tStop = 0, runMs = 0, tLog = 0, tStatus = 0, tSched = 0, tPhoto = 0;
String plantName = "";
String cmode = "single";
double snap = 0, lastSnap = -1;
bool ledOff = false;
float soilPct = 0, W = 0, vbat = 0;
unsigned long pumpSecTotal = 0;
unsigned long lastPumpLog = 0;

// Intervals from website (ms)
unsigned long sensorIntervalMs = 5000;
unsigned long photoIntervalMs = 300000;

// Schedule / weather
bool schedEnabled = false;
String schedTime = "07:00";
int schedDurMin = 5;
String schedDays = "";
bool weatherSkip = false;
unsigned long lastSchedRun = 0;

void setMotor(bool on) {
  if (on && !motorOn) lastPumpLog = millis();
  if (!on && motorOn) {
    unsigned long ran = (millis() - lastPumpLog) / 1000;
    pumpSecTotal += ran;
  }
  motorOn = on;
  digitalWrite(RELAY_PIN, on ? RELAY_ON : RELAY_OFF);
  if (on) tStart = millis(); else tStop = millis();
}

int pct(int raw, int a, int b) { return constrain(map(raw, a, b, 0, 100), 0, 100); }

float waterNeed(float M, float T, float RH) {
  float dM = max(0.0f, (Mth - M) / Mth);
  float dT = constrain((T - airTmax) / 10.0f, 0.0f, 1.0f);
  float dRH = constrain((rhMin - RH) / rhMin, 0.0f, 1.0f);
  return 0.70f * dM + 0.20f * dT + 0.10f * dRH;
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, IPAddress(8, 8, 8, 8), IPAddress(1, 1, 1, 1));
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  unsigned long s = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - s < 20000) { delay(500); Serial.print("."); }
  Serial.println(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "WiFi FAILED");
  configTime(19800, 0, "pool.ntp.org", "time.nist.gov");
}

bool firebaseGet(const String& path, String& body) {
  int code = -1;
  for (int tries = 0; tries < 3 && code != 200; tries++) {
    if (tries > 0) { secureClient.stop(); delay(300); }
    HTTPClient h;
    h.setReuse(true);
    h.setConnectTimeout(5000);
    h.setTimeout(8000);
    h.begin(secureClient, BASE + ROOT + path);
    code = h.GET();
    if (code == 200) body = h.getString();
    else {
      Serial.println("GET " + path + " failed: " + String(code));
      secureClient.stop();
    }
    h.end();
  }
  return code == 200;
}

bool firebasePatch(const String& path, const String& json, const char* method = "PATCH") {
  int code = -1;
  for (int tries = 0; tries < 3 && code != 200; tries++) {
    if (tries > 0) { secureClient.stop(); delay(300); }
    HTTPClient h;
    h.setReuse(true);
    h.setConnectTimeout(5000);
    h.setTimeout(8000);
    h.begin(secureClient, BASE + ROOT + path);
    h.addHeader("Content-Type", "application/json");
    code = h.sendRequest(method, json);
    if (code != 200) {
      Serial.println("PATCH " + path + " failed: " + String(code));
      secureClient.stop();
    }
    h.end();
  }
  return code == 200;
}

void readControl() {
  String body;
  if (!firebaseGet("/control.json", body)) return;
  JsonDocument d;
  if (deserializeJson(d, body) || !d.is<JsonObject>()) return;
  mode = d["mode"] | "auto";
  manualMotor = d["motor"] | false;
  Mth = d["threshold"] | 40.0f;
  airTmax = d["tMax"] | 30.0f;
  rhMin = d["rhMin"] | 40.0f;
  plantName = d["plant"] | "";
  plantName.replace("\"", "");
  cmode = d["cmode"] | "single";
  snap = d["snap"] | 0.0;
  ledOff = d["ledOff"] | false;
  // Intervals
  int si = d["sensorInterval"] | 5;
  int pi = d["photoInterval"] | 300;
  sensorIntervalMs = max(2, si) * 1000UL;
  photoIntervalMs = max(30, pi) * 1000UL;
}

void readScheduleWeather() {
  String body;
  if (firebaseGet("/schedule.json", body)) {
    JsonDocument d;
    if (!deserializeJson(d, body) && d.is<JsonObject>()) {
      schedEnabled = d["enabled"] | false;
      schedTime = d["time"] | "07:00";
      schedDurMin = d["duration"] | 5;
      JsonArray days = d["days"];
      schedDays = "";
      for (JsonVariant v : days) { if (schedDays.length()) schedDays += ","; schedDays += v.as<String>(); }
    }
  }
  if (firebaseGet("/weather.json", body)) {
    JsonDocument d;
    if (!deserializeJson(d, body) && d.is<JsonObject>()) {
      double checked = d["checked"] | 0.0;                      // when the website last checked the forecast (ms)
      double nowMs = (double)time(nullptr) * 1000.0;               // current time from NTP (ms)
      weatherSkip = (d["skip"] | false) && checked > 0 && (nowMs - checked) < 21600000.0; // ignore a skip flag older than 6 hours
    }
  }
}

void updateLeds() {
  bool single = (cmode != "continuous");
  digitalWrite(RED_PIN, (!ledOff && single) ? HIGH : LOW);
  digitalWrite(GREEN_PIN, (!ledOff && !single) ? HIGH : LOW);
}

bool isScheduleTime() {
  if (!schedEnabled || weatherSkip) return false;
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) return false;
  char nowTime[6];
  strftime(nowTime, sizeof(nowTime), "%H:%M", &timeinfo);
  if (String(nowTime) != schedTime) return false;
  const char* dayNames[] = {"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
  String today = dayNames[timeinfo.tm_wday];
  if (schedDays.length() && schedDays.indexOf(today) < 0) return false;
  if (millis() - lastSchedRun < 70000) return false;
  return true;
}

void requestPhoto() {
  // Trigger camera by writing a new snap timestamp (camera board should poll this)
  double now = millis(); // or use server timestamp if preferred
  firebasePatch("/control.json", "{\"snap\":" + String(now, 0) + "}");
  Serial.println("Photo requested (continuous interval)");
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("=== PHYTOR + SCHEDULE + INTERVALS ===");
  pinMode(RELAY_PIN, OUTPUT);
  pinMode(RED_PIN, OUTPUT);
  pinMode(GREEN_PIN, OUTPUT);
  setMotor(false);
  dht.begin();
  Wire.begin(SDA_PIN, SCL_PIN);
  mlxOk = mlx.begin(0x5A, &Wire);
  Serial.println(mlxOk ? "MLX90614 OK" : "MLX90614 NOT FOUND");
  analogSetPinAttenuation(SOIL_PIN, ADC_11db);
  analogSetPinAttenuation(LDR_PIN, ADC_11db);
  analogSetPinAttenuation(BATT_PIN, ADC_11db);
  secureClient.setInsecure();
  connectWiFi();
}

void loop() {
  updateLeds();
  soilPct = 100 - pct(analogRead(SOIL_PIN), SOIL_WET, SOIL_DRY);
  vbat = analogReadMilliVolts(BATT_PIN) / 1000.0f * BATT_RATIO;
  int battPct = constrain((int)((vbat - 6.0f) / 2.4f * 100), 0, 100);
  bool usb = vbat < BATT_MIN;
  bool blocked = usb && !PUMP_ON_USB;
  float T = dht.readTemperature(), RH = dht.readHumidity();
  if (isnan(T)) T = 0;
  if (isnan(RH)) RH = 0;
  W = waterNeed(soilPct, T, RH);
  bool snapNow = (snap != lastSnap);
  bool evaluate = (cmode == "continuous") || snapNow;

  // Schedule check
  if (millis() - tSched > 30000) {
    tSched = millis();
    readScheduleWeather();
    if (isScheduleTime() && !blocked) {
      lastSchedRun = millis();
      runMs = (unsigned long)schedDurMin * 60000UL;
      setMotor(true);
      Serial.println("Schedule watering started");
    }
  }

  // Continuous photo interval
  if (cmode == "continuous" && millis() - tPhoto > photoIntervalMs) {
    tPhoto = millis();
    requestPhoto();
  }

  if (blocked && motorOn) setMotor(false);
  else if (mode == "manual") {
    if (!blocked && manualMotor != motorOn) setMotor(manualMotor);
  } else if (!blocked) {
    if (evaluate && !motorOn && soilPct < Mth - DELTA && W >= WMIN && millis() - tStop > COOLDOWN && !weatherSkip) {
      runMs = 1000UL * min(T_MAX_S, T_MIN_S + K_S * (Mth - soilPct));
      setMotor(true);
    }
    if (motorOn && (soilPct > Mth + DELTA || millis() - tStart > runMs)) setMotor(false);
  }

  if (WiFi.status() != WL_CONNECTED) { WiFi.disconnect(); WiFi.begin(WIFI_SSID, WIFI_PASS); delay(3000); return; }
  if (millis() - tCtl > 3000) { tCtl = millis(); readControl(); }

  if (cmode != "continuous" && millis() - tStatus > 10000) {
    tStatus = millis();
    firebasePatch("/status.json", String("{\"cmode\":\"") + cmode + "\",\"motor\":" + (motorOn ? "true" : "false") +
                  ",\"usb\":" + (usb ? "true" : "false") + ",\"vbat\":" + String(vbat, 1) + ",\"batt\":" + String(battPct) +
                  ",\"pumpSec\":" + String(pumpSecTotal) + ",\"ts\":{\".sv\":\"timestamp\"}}");
  }

  // Sensor upload uses configurable interval in continuous mode
  if ((cmode == "continuous" && millis() - tSend > sensorIntervalMs) || snapNow) {
    tSend = millis();
    int lp = 100 - pct(analogRead(LDR_PIN), LDR_BRIGHT, LDR_DARK);
    float lt = mlxOk ? mlx.readObjectTempC() : 0;
    String j = "{\"temp\":" + String(T, 1) + ",\"hum\":" + String(RH, 1) + ",\"soil\":" + String((int)soilPct) +
               ",\"light\":" + String(lp) + ",\"leafTemp\":" + String(lt, 1) + ",\"motor\":" + (motorOn ? "true" : "false") +
               ",\"W\":" + String(W, 2) + ",\"health\":" + String((int)(100 * (1 - W))) +
               ",\"vbat\":" + String(vbat, 1) + ",\"batt\":" + String(battPct) + ",\"usb\":" + (usb ? "true" : "false") +
               ",\"pumpSec\":" + String(pumpSecTotal) +
               ",\"ts\":{\".sv\":\"timestamp\"}}";
    firebasePatch("/sensors.json", j);
    if (snapNow || tLog == 0 || millis() - tLog > 300000UL) {
      tLog = millis();
      String hj = j.substring(0, j.length() - 1) + ",\"plant\":\"" + plantName + "\"}";
      firebasePatch("/history.json", hj, "POST");
    }
    if (snapNow) lastSnap = snap;
  }
  delay(100);
}
