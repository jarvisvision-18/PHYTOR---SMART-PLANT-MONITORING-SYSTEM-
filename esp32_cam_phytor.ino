#include "esp_camera.h"          // camera driver
#include <WiFi.h>                // WiFi connection
#include <WiFiClientSecure.h>    // HTTPS client
#include <HTTPClient.h>          // HTTP requests
#include <ArduinoJson.h>         // JSON parsing (v7)
#include "base64.h"              // base64 encoder (built into ESP32 core)

const char* WIFI_SSID = "YOUR_WIFI";   // your WiFi name
const char* WIFI_PASS = "YOUR_PASS";   // your WiFi password
const char* FB_HOST = "group-32-dcecf-default-rtdb.firebaseio.com"; // database host (no https://)
const String DB = "https://YOUR-PROJECT-default-rtdb.firebaseio.com/benchtwin"; // same Firebase URL as main sketch

String cmode = "single";           // capture mode from website
double snap = 0, lastSnap = 0;   // capture request timestamp and the last one handled
bool firstRead = true;           // ignore an old request at boot
String prevMode = "single";      // to detect a switch to continuous mode
unsigned long photoIntervalMs = 300000; // photo interval in continuous mode (from the website, default 5 min)
bool takeNow = false;            // take a photo right away (first time in continuous mode)
unsigned long tPhoto = 0, tPoll = 0;   // timers

bool uploadPhoto(camera_fb_t* fb) {                         // stream the photo to Firebase without big memory copies
  WiFiClientSecure c; c.setInsecure(); c.setTimeout(15);     // HTTPS without certificate check
  if (!c.connect(FB_HOST, 443)) return false;                // open the secure connection
  const String pre = "{\"image\":\"data:image/jpeg;base64,"; // start of the JSON body
  const String suf = "\",\"ts\":{\".sv\":\"timestamp\"}}";   // end of the JSON body (server time)
  size_t b64len = 4 * ((fb->len + 2) / 3);                   // size of the base64 text
  c.print("PATCH /benchtwin/camera.json HTTP/1.1\r\nHost: " + String(FB_HOST) + "\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: " + String(pre.length() + b64len + suf.length()) + "\r\n\r\n"); // HTTP header
  c.print(pre);                                              // JSON start
  for (size_t i = 0; i < fb->len; i += 1536) {               // send the photo in 1536-byte pieces (a multiple of 3)
    size_t n = min((size_t)1536, fb->len - i);               // size of this piece
    c.print(base64::encode(fb->buf + i, n));                 // encode and send it
  }
  c.print(suf);                                              // JSON end (image and time are saved together)
  unsigned long t = millis();                                // start waiting for the answer
  while (!c.available() && millis() - t < 10000) delay(10);  // wait up to 10 s
  String status = c.readStringUntil('\n');                   // first line, e.g. HTTP/1.1 200 OK
  c.stop();                                                  // close the connection
  return status.indexOf(" 200") > 0;                         // true if OK
}

void sendPhoto() {                                           // take a photo and upload it
  esp_camera_fb_return(esp_camera_fb_get());                 // throw away one old buffered frame so the next one is fresh
  for (int tries = 0; tries < 2; tries++) {                  // up to 2 attempts
    camera_fb_t* fb = esp_camera_fb_get();                   // grab a frame
    if (!fb) { Serial.println("Camera capture failed"); delay(300); continue; } // camera problem, try again
    bool ok = uploadPhoto(fb);                               // upload it
    size_t len = fb->len;                                    // remember the size for the log
    esp_camera_fb_return(fb);                                // free the frame buffer
    Serial.printf("Photo %u bytes, upload %s, free heap %u\n", (unsigned)len, ok ? "OK" : "FAILED", ESP.getFreeHeap()); // report
    if (ok) return;                                          // done
    delay(500);                                              // short pause before the retry
  }
}

bool readControl() {                             // read capture mode and request from the website
  WiFiClientSecure c; c.setInsecure();           // HTTPS without certificate check
  HTTPClient h;                                  // HTTP helper
  h.begin(c, DB + "/control.json");              // control node URL
  bool ok = (h.GET() == 200);                    // request OK?
  if (ok) {                                      // got a reply
    JsonDocument d;                              // JSON buffer
    if (!deserializeJson(d, h.getString()) && d.is<JsonObject>()) { // valid object?
      cmode = d["cmode"] | "single";             // single or continuous
      snap = d["snap"] | 0.0;
      photoIntervalMs = max(30, (int)(d["photoInterval"] | 300)) * 1000UL; // photo interval set on the website (seconds, minimum 30)                    // capture request timestamp
    } else ok = false;                           // empty node
  }
  h.end();                                       // close connection
  return ok;                                     // true if read
}

void setup() {
  Serial.begin(115200);                          // serial monitor
  camera_config_t cfg;                           // camera settings
  cfg.ledc_channel = LEDC_CHANNEL_0;             // PWM channel for clock
  cfg.ledc_timer = LEDC_TIMER_0;                 // PWM timer for clock
  cfg.pin_d0 = 5; cfg.pin_d1 = 18; cfg.pin_d2 = 19; cfg.pin_d3 = 21; // data pins
  cfg.pin_d4 = 36; cfg.pin_d5 = 39; cfg.pin_d6 = 34; cfg.pin_d7 = 35; // data pins
  cfg.pin_xclk = 0;                              // clock pin
  cfg.pin_pclk = 22;                             // pixel clock
  cfg.pin_vsync = 25;                            // vertical sync
  cfg.pin_href = 23;                             // horizontal reference
  cfg.pin_sccb_sda = 26;                         // camera I2C data
  cfg.pin_sccb_scl = 27;                         // camera I2C clock
  cfg.pin_pwdn = 32;                             // power-down pin
  cfg.pin_reset = -1;                            // no reset pin
  cfg.xclk_freq_hz = 20000000;                   // 20 MHz camera clock
  cfg.pixel_format = PIXFORMAT_JPEG;             // output JPEG
  cfg.frame_size = FRAMESIZE_VGA;                // 640x480 photo
  cfg.jpeg_quality = 12;                         // 10 best ... 63 worst
  cfg.fb_count = 1;                              // one frame buffer
  cfg.fb_location = CAMERA_FB_IN_PSRAM;          // store frame in PSRAM
  cfg.grab_mode = CAMERA_GRAB_LATEST;            // always newest frame
  if (esp_camera_init(&cfg) != ESP_OK) { Serial.println("Camera init failed"); while (true) delay(1000); } // stop if camera missing
  WiFi.begin(WIFI_SSID, WIFI_PASS);              // connect to WiFi
  while (WiFi.status() != WL_CONNECTED) delay(500); // wait for connection
  Serial.println(WiFi.localIP());                // print IP
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) { WiFi.reconnect(); delay(2000); return; } // retry WiFi
  if (millis() - tPoll > 3000) {                 // check the website every 3 s
    tPoll = millis();                            // reset timer
    if (readControl()) {                         // read mode, capture request and interval
      if (firstRead) {                           // first successful read after boot
        lastSnap = snap; firstRead = false;      // ignore an old request
        if (cmode == "continuous") takeNow = true; // continuous mode: take a photo right away
      } else if (snap != lastSnap) {             // the request value changed
        lastSnap = snap;                         // remember it
        if (snap > 1e11) {                       // big value = Capture button on the website (a time in ms)
          Serial.println("Capture requested");   // report
          sendPhoto(); tPhoto = millis();        // take the photo
        }                                        // small values come from the DevKit and are ignored here
      }
      if (cmode == "continuous" && prevMode != "continuous") takeNow = true; // just switched to continuous: photo now
      prevMode = cmode;                          // remember the mode
    }
  }
  if (cmode == "continuous" && (takeNow || millis() - tPhoto > photoIntervalMs)) { // continuous mode: photo every interval
    takeNow = false; tPhoto = millis();          // reset timer
    Serial.printf("Interval photo (every %lu s)\n", photoIntervalMs / 1000); // report
    sendPhoto();                                 // take and upload
    tPhoto = millis();                           // count the next interval from the end of the upload
  }
}
