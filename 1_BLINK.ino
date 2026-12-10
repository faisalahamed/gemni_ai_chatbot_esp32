/*
  ESP32-S3 N16R8 Core Development Board - Complete Hardware + Wi-Fi Portal Sketch
  Features:
    1. Wi-Fi Station + Web Configuration Portal (NVS Flash Persistent):
       - Connects to saved Wi-Fi (or optional hardcoded fallback) and displays IP on OLED
       - Automatically opens "ESP32-S3-Setup" AP at http://192.168.4.1 if unconfigured/unreachable
       - Web UI remains accessible at http://<ESP-LAN-IP>/ once connected
       - Hold BOOT button (GPIO 0) for 3 seconds (or send 'w' in Serial) to open Wi-Fi Setup AP anytime
    2. Onboard WS2812 RGB LED (GPIO 48) -> Non-blocking 3-second multi-color blink
    3. SH1106G I2C OLED (SDA=8, SCL=9 + Auto-Pin Scanner & Live Hot-Plug Recovery)
    4. INMP441 I2S Mic (WS=4, SCK=5, SD=6) -> Live listening paused by default (MIC_ALWAYS_LISTEN 0); active on demand during BOOT/Serial record-and-playback
    5. MAX98357A I2S Amp (DIN=7, BCLK=15, LRC=16, optional SD=17/3V3)
       -> Short-press BOOT button (GPIO 0) anytime to record 2.5s from Mic & play back on Speaker!
*/

#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>
#include <DNSServer.h>
#include <ESP_I2S.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>
#include <math.h>

// ==================== WIFI CONFIGURATION =================
// Optional hardcoded fallback credentials (used if no Wi-Fi is saved in NVS flash yet)
#define DEFAULT_WIFI_SSID ""
#define DEFAULT_WIFI_PASS ""

// Setup Hotspot (Access Point) settings for http://192.168.4.1
#define SETUP_AP_SSID          "ESP32-S3-Setup"
#define WIFI_CONNECT_TIMEOUT_MS 12000UL
#define DNS_PORT               53

// ==================== PIN DEFINITIONS ====================
// 1. SH1106G I2C OLED
#define DEFAULT_OLED_SDA 8
#define DEFAULT_OLED_SCL 9
#define SCREEN_WIDTH     128
#define SCREEN_HEIGHT    64
#define OLED_RESET       -1

// 2. INMP441 Microphone (I2S_NUM_0)
#define MIC_WS_PIN       4
#define MIC_SCK_PIN      5
#define MIC_SD_PIN       6

// 3. MAX98357A Amplifier (I2S_NUM_1)
#define SPK_DIN_PIN      7
#define SPK_BCLK_PIN     15
#define SPK_LRC_PIN      16
#define SPK_SD_MODE_PIN  17 // Driven HIGH: connect MAX98357A 'SD' here (or to 3V3) if clone board stays muted

// 4. Onboard Controls & RGB LED
#define BOOT_BTN_PIN     0
#ifdef RGB_BUILTIN
const uint8_t RGB_PIN = RGB_BUILTIN;
#else
const uint8_t RGB_PIN = 48;
#endif

// ==================== AUDIO SETTINGS =====================
#define SAMPLE_RATE       16000
#define REC_SECONDS       2.5f
#define MIC_ALWAYS_LISTEN 0 // Set to 1 to re-enable continuous live mic listening & VU meter
const size_t REC_SAMPLES = (size_t)(SAMPLE_RATE * REC_SECONDS);

Adafruit_SH1106G display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET, 100000UL, 100000UL);
I2SClass i2sMic(I2S_NUM_0);
I2SClass i2sSpk(I2S_NUM_1);

WebServer webServer(80);
DNSServer dnsServer;
Preferences prefs;

bool oledOk       = false;
int activeSda     = DEFAULT_OLED_SDA;
int activeScl     = DEFAULT_OLED_SCL;
uint8_t activeAddr = 0x3C;

bool micInitOk    = false;
bool micActive    = false;
bool spkInitOk    = false;
int16_t *recBuffer = nullptr;

// ==================== WIFI RUNTIME STATE =================
String savedSsid      = "";
String savedPass      = "";
String lastWifiNotice = "";
String cachedScanHtml = "";

bool wifiConnecting       = false;
bool apPortalActive       = false;
bool pendingStaSwitch     = false;
uint32_t wifiConnectStartMs = 0;
uint32_t pendingSwitchMs    = 0;
uint32_t lastWifiRetryMs    = 0;

// ==================== RGB BLINK STATE ====================
const uint8_t BRIGHTNESS = 64;
const uint32_t BLINK_MS  = 3000;

struct Color {
  uint8_t r, g, b;
  const char *name;
};

const Color COLORS[] = {
  {BRIGHTNESS, 0,          0,          "Red"    },
  {0,          BRIGHTNESS, 0,          "Green"  },
  {0,          0,          BRIGHTNESS, "Blue"   },
  {BRIGHTNESS, BRIGHTNESS, 0,          "Yellow" },
  {0,          BRIGHTNESS, BRIGHTNESS, "Cyan"   },
  {BRIGHTNESS, 0,          BRIGHTNESS, "Magenta"},
  {BRIGHTNESS, BRIGHTNESS, BRIGHTNESS, "White"  }
};
const size_t NUM_COLORS = sizeof(COLORS) / sizeof(COLORS[0]);
size_t colorIndex = 0;
bool ledIsOn = true;
uint32_t lastBlinkMs = 0;
uint32_t lastOledRetryMs = 0;

// ==================== MIC LIVE METRICS ===================
int32_t dcOffset = 0;
bool micSignalAlive = false;
const char *micChannelNote = "L";
int micLevelPct = 0;
int micPeakPct = 0;
uint32_t lastSerialLogMs = 0;

// ==================== FORWARD DECLARATIONS ===============
void drawStatusMessage(const char *title, const char *line1, const char *line2);
void playTone(float freqHz, uint32_t durationMs, int16_t amplitude = 14000);

// ==================== HTML & WIFI HELPERS ================
String htmlEscape(const String &in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    switch (c) {
      case '&':  out += "&amp;";  break;
      case '<':  out += "&lt;";   break;
      case '>':  out += "&gt;";   break;
      case '"':  out += "&quot;"; break;
      case '\'': out += "&#39;";  break;
      default:   out += c;        break;
    }
  }
  return out;
}

void loadWiFiCredentials() {
  prefs.begin("wifi_cfg", true);
  savedSsid = prefs.getString("ssid", "");
  savedPass = prefs.getString("pass", "");
  prefs.end();

  if (savedSsid.length() == 0 && strlen(DEFAULT_WIFI_SSID) > 0) {
    savedSsid = DEFAULT_WIFI_SSID;
    savedPass = DEFAULT_WIFI_PASS;
  }
}

void saveWiFiCredentials(const String &ssid, const String &pass) {
  prefs.begin("wifi_cfg", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.end();
  savedSsid = ssid;
  savedPass = pass;
}

void clearWiFiCredentials() {
  prefs.begin("wifi_cfg", false);
  prefs.clear();
  prefs.end();
  savedSsid = "";
  savedPass = "";
}

void refreshWiFiScanList() {
  Serial.println("[WiFi] Scanning nearby 2.4 GHz networks...");
  int n = WiFi.scanNetworks(false, false);
  String html = "";
  if (n <= 0) {
    html = "<div class='empty'>No 2.4 GHz networks found nearby. Click Rescan or type SSID manually.</div>";
  } else {
    for (int i = 0; i < n; i++) {
      String ssid = WiFi.SSID(i);
      if (ssid.length() == 0) continue;
      int32_t rssi = WiFi.RSSI(i);
      bool openNet = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);
      String esc = htmlEscape(ssid);
      html += "<button type='button' class='net' data-ssid=\"" + esc + "\" onclick='pickNet(this)'>";
      html += "<span>" + esc + (openNet ? " <small>(Open)</small>" : "") + "</span>";
      html += "<span class='rssi'>" + String(rssi) + " dBm</span></button>";
    }
  }
  WiFi.scanDelete();
  cachedScanHtml = html;
  Serial.printf("[WiFi] Scan complete (%d networks found).\n", n > 0 ? n : 0);
}

void startSetupPortal(const char *reasonMsg) {
  if (reasonMsg && strlen(reasonMsg) > 0) {
    lastWifiNotice = reasonMsg;
  }
  if (!apPortalActive) {
    WiFi.mode(WIFI_AP_STA);
    IPAddress apIP(192, 168, 4, 1);
    IPAddress netMsk(255, 255, 255, 0);
    WiFi.softAPConfig(apIP, apIP, netMsk);
    WiFi.softAP(SETUP_AP_SSID);
    delay(100);
    dnsServer.start(DNS_PORT, "*", apIP);
    apPortalActive = true;

    Serial.println("\n=============================================");
    Serial.printf("[WiFi] Setup Hotspot Started: %s\n", SETUP_AP_SSID);
    Serial.printf("[WiFi] Open in browser:       http://%s\n", WiFi.softAPIP().toString().c_str());
    Serial.println("=============================================\n");
  }
  if (cachedScanHtml.length() == 0) {
    refreshWiFiScanList();
  }
}

void stopSetupPortal() {
  if (!apPortalActive) return;
  dnsServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  apPortalActive = false;
  Serial.println("[WiFi] Setup Hotspot closed (Station mode active).");
}

void startStaConnection(const String &ssid, const String &pass) {
  if (ssid.length() == 0) return;

  if (apPortalActive) {
    WiFi.mode(WIFI_AP_STA);
  } else {
    WiFi.mode(WIFI_STA);
  }
  WiFi.setAutoReconnect(true);
  WiFi.disconnect(false, false);
  delay(50);

  Serial.printf("[WiFi] Connecting to SSID: \"%s\" ...\n", ssid.c_str());
  WiFi.begin(ssid.c_str(), pass.c_str());
  wifiConnecting = true;
  wifiConnectStartMs = millis();
}

String buildPortalHtml() {
  bool connected = (WiFi.status() == WL_CONNECTED);
  String currentIp = connected ? WiFi.localIP().toString()
                               : (apPortalActive ? WiFi.softAPIP().toString() : String("0.0.0.0"));

  String page;
  page.reserve(4600);
  page += "<!DOCTYPE html><html lang='en'><head><meta charset='UTF-8'>";
  page += "<meta name='viewport' content='width=device-width,initial-scale=1'>";
  page += "<title>ESP32-S3 Wi-Fi Setup</title><style>";
  page += "body{font-family:system-ui,-apple-system,sans-serif;background:#0f172a;color:#f8fafc;margin:0;padding:16px;display:flex;justify-content:center}";
  page += ".card{width:100%;max-width:420px;background:#1e293b;border:1px solid #334155;border-radius:14px;padding:20px;box-shadow:0 10px 25px rgba(0,0,0,.35)}";
  page += "h1{font-size:1.25rem;margin:0 0 4px;color:#38bdf8}p.sub{margin:0 0 14px;font-size:.85rem;color:#94a3b8}";
  page += ".status{background:#0f172a;border-radius:10px;padding:12px;margin-bottom:14px;font-size:.88rem;line-height:1.5;border:1px solid #334155}";
  page += ".ok{color:#4ade80;font-weight:600}.warn{color:#fbbf24;font-weight:600}";
  page += ".notice{background:#3b2f1e;border:1px solid #d97706;color:#fde68a;padding:9px 11px;border-radius:8px;font-size:.83rem;margin-bottom:12px}";
  page += "label{display:block;font-size:.83rem;color:#cbd5e1;margin:10px 0 4px}";
  page += "input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:10px 12px;border-radius:8px;border:1px solid #475569;background:#0f172a;color:#fff;font-size:.95rem}";
  page += ".row{display:flex;align-items:center;gap:8px;margin-top:8px;font-size:.83rem;color:#94a3b8}";
  page += ".btn{width:100%;padding:11px;border:none;border-radius:8px;font-size:.95rem;font-weight:600;cursor:pointer;margin-top:12px}";
  page += ".btn-primary{background:#0284c7;color:#fff}.btn-primary:hover{background:#0369a1}";
  page += ".btn-sec{background:#334155;color:#e2e8f0;margin-top:8px}.btn-danger{background:#7f1d1d;color:#fecaca;margin-top:8px}";
  page += ".nets{max-height:190px;overflow-y:auto;margin:8px 0 6px;display:flex;flex-direction:column;gap:6px}";
  page += ".net{display:flex;justify-content:space-between;align-items:center;width:100%;text-align:left;padding:9px 11px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#f1f5f9;cursor:pointer;font-size:.88rem}";
  page += ".net:hover{border-color:#38bdf8}.rssi{color:#94a3b8;font-size:.78rem}.empty{font-size:.83rem;color:#94a3b8;padding:8px 0}";
  page += "</style></head><body><div class='card'>";
  page += "<h1>ESP32-S3 N16R8 Wi-Fi</h1><p class='sub'>2.4 GHz Wi-Fi Configuration &amp; Device Status</p>";

  if (lastWifiNotice.length() > 0) {
    page += "<div class='notice'>" + htmlEscape(lastWifiNotice) + "</div>";
  }

  page += "<div class='status'>";
  if (connected) {
    page += "Status: <span class='ok'>Connected</span><br>";
    page += "Network: <b>" + htmlEscape(WiFi.SSID()) + "</b> (" + String(WiFi.RSSI()) + " dBm)<br>";
    page += "LAN IP: <b>" + currentIp + "</b>";
  } else if (wifiConnecting) {
    page += "Status: <span class='warn'>Connecting to " + htmlEscape(savedSsid) + "...</span><br>";
    page += "Setup IP: <b>" + currentIp + "</b>";
  } else {
    page += "Status: <span class='warn'>Setup Hotspot Mode</span><br>";
    page += "Hotspot: <b>" + String(SETUP_AP_SSID) + "</b> | IP: <b>192.168.4.1</b>";
  }
  page += "</div>";

  page += "<div style='display:flex;justify-content:space-between;align-items:center'>";
  page += "<label style='margin:0'>Nearby 2.4 GHz Networks (tap to select)</label>";
  page += "<a href='/?scan=1' style='color:#38bdf8;font-size:.82rem;text-decoration:none'>&#x21bb; Rescan</a></div>";
  page += "<div class='nets'>" + cachedScanHtml + "</div>";

  page += "<form method='POST' action='/save'>";
  page += "<label for='ssid'>Wi-Fi Name (SSID)</label>";
  page += "<input id='ssid' name='ssid' type='text' required maxlength='32' placeholder='Enter 2.4 GHz Wi-Fi SSID' value=\"" + htmlEscape(savedSsid) + "\">";
  page += "<label for='pass'>Wi-Fi Password</label>";
  page += "<input id='pass' name='pass' type='password' maxlength='64' placeholder='Leave blank if open network'>";
  page += "<label class='row'><input type='checkbox' onclick=\"var p=document.getElementById('pass');p.type=this.checked?'text':'password';\"> Show password</label>";
  page += "<button class='btn btn-primary' type='submit'>Save &amp; Connect</button></form>";

  if (savedSsid.length() > 0) {
    page += "<form method='POST' action='/clear' onsubmit=\"return confirm('Forget saved Wi-Fi credentials?');\">";
    page += "<button class='btn btn-danger' type='submit'>Forget Saved Wi-Fi</button></form>";
  }

  page += "<script>function pickNet(el){document.getElementById('ssid').value=el.dataset.ssid;document.getElementById('pass').focus();}</script>";
  page += "</div></body></html>";
  return page;
}

void setupWebServerRoutes() {
  webServer.on("/", HTTP_GET, []() {
    if (webServer.hasArg("scan") || cachedScanHtml.length() == 0) {
      refreshWiFiScanList();
    }
    webServer.send(200, "text/html", buildPortalHtml());
  });

  webServer.on("/save", HTTP_POST, []() {
    String ssid = webServer.arg("ssid");
    String pass = webServer.arg("pass");
    ssid.trim();

    if (ssid.length() == 0) {
      lastWifiNotice = "SSID cannot be empty.";
      webServer.sendHeader("Location", "/");
      webServer.send(303);
      return;
    }

    saveWiFiCredentials(ssid, pass);
    lastWifiNotice = "";

    String resp = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
    resp += "<meta http-equiv='refresh' content='10;url=/'>";
    resp += "<style>body{font-family:system-ui,sans-serif;background:#0f172a;color:#f8fafc;padding:24px;text-align:center}";
    resp += ".box{max-width:400px;margin:30px auto;background:#1e293b;padding:20px;border-radius:12px;border:1px solid #334155}</style></head>";
    resp += "<body><div class='box'><h2 style='color:#38bdf8;margin-top:0'>Connecting to Wi-Fi...</h2>";
    resp += "<p>Saved SSID: <b>" + htmlEscape(ssid) + "</b></p>";
    resp += "<p style='color:#94a3b8;font-size:.9rem'>Check the <b>ESP32-S3 OLED screen</b> (top line) for the new Wi-Fi IP address once connected!</p>";
    resp += "</div></body></html>";
    webServer.send(200, "text/html", resp);

    pendingStaSwitch = true;
    pendingSwitchMs = millis();
  });

  webServer.on("/clear", HTTP_POST, []() {
    clearWiFiCredentials();
    WiFi.disconnect(false, true);
    wifiConnecting = false;
    startSetupPortal("Saved Wi-Fi forgotten. Select a new network below.");
    webServer.sendHeader("Location", "/");
    webServer.send(303);
  });

  // Captive portal catch-all in AP mode
  webServer.onNotFound([]() {
    if (apPortalActive) {
      webServer.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/");
      webServer.send(302, "text/plain", "");
    } else {
      webServer.send(404, "text/plain", "Not Found");
    }
  });

  webServer.begin();
}

void updateWiFiManager() {
  uint32_t now = millis();

  if (apPortalActive) {
    dnsServer.processNextRequest();
  }
  webServer.handleClient();

  // Trigger new connection right after HTTP response has flushed to browser
  if (pendingStaSwitch && (now - pendingSwitchMs >= 350)) {
    pendingStaSwitch = false;
    startStaConnection(savedSsid, savedPass);
  }

  wl_status_t st = WiFi.status();

  if (wifiConnecting) {
    if (st == WL_CONNECTED) {
      wifiConnecting = false;
      lastWifiNotice = "";
      Serial.println("\n=============================================");
      Serial.printf("[WiFi] CONNECTED to \"%s\"!\n", WiFi.SSID().c_str());
      Serial.printf("[WiFi] IP Address: http://%s\n", WiFi.localIP().toString().c_str());
      Serial.println("=============================================\n");

      // Close temporary setup hotspot once router connection succeeds
      if (apPortalActive) {
        stopSetupPortal();
      }
    } else if (now - wifiConnectStartMs >= WIFI_CONNECT_TIMEOUT_MS) {
      wifiConnecting = false;
      lastWifiRetryMs = now;
      Serial.println("[WiFi] Connection timed out! Starting Setup Hotspot (192.168.4.1)...");
      startSetupPortal("Could not connect to router. Check password & confirm it is a 2.4 GHz network.");
    }
  } else if (st != WL_CONNECTED && savedSsid.length() > 0 && !apPortalActive) {
    // Periodic background reconnect if router rebooted
    if (now - lastWifiRetryMs >= 15000UL) {
      lastWifiRetryMs = now;
      startStaConnection(savedSsid, savedPass);
    }
  }
}

// ==================== I2C AUTO-SCANNER ===================
struct PinPair {
  int sda;
  int scl;
  const char *note;
};

const PinPair CANDIDATE_OLED_PINS[] = {
  {8,  9,  "SDA=8, SCL=9"},
  {9,  8,  "Swapped (SDA=9, SCL=8)"},
  {8,  3,  "Adjacent (SDA=8, SCL=3)"},
  {3,  8,  "Adjacent (SDA=3, SCL=8)"},
  {8,  18, "Adjacent (SDA=8, SCL=18)"},
  {18, 8,  "Adjacent (SDA=18, SCL=8)"},
  {9,  10, "Adjacent (SDA=9, SCL=10)"},
  {10, 9,  "Adjacent (SDA=10, SCL=9)"},
  {46, 9,  "Adjacent (SDA=46, SCL=9)"},
  {9,  46, "Adjacent (SDA=9, SCL=46)"},
  {10, 11, "Lower-left (SDA=10, SCL=11)"},
  {11, 10, "Lower-left (SDA=11, SCL=10)"},
  {21, 47, "Right header (SDA=21, SCL=47)"}
};

bool tryAutoInitOled(bool verboseLog) {
  for (const auto &pair : CANDIDATE_OLED_PINS) {
    Wire.end();
    pinMode(pair.sda, INPUT_PULLUP);
    pinMode(pair.scl, INPUT_PULLUP);
    delay(2);
    if (digitalRead(pair.sda) == LOW || digitalRead(pair.scl) == LOW) {
      if (verboseLog && pair.sda == 8 && pair.scl == 9) {
        Serial.printf("[OLED] Warning: Line held LOW (GPIO8=%s, GPIO9=%s)\n",
                      digitalRead(8) ? "HIGH" : "LOW",
                      digitalRead(9) ? "HIGH" : "LOW");
      }
      continue;
    }
    if (!Wire.begin(pair.sda, pair.scl, 100000UL)) continue;
    Wire.setTimeOut(20);

    const uint8_t addrs[] = {0x3C, 0x3D};
    for (uint8_t addr : addrs) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        if (display.begin(addr, true)) {
          activeSda  = pair.sda;
          activeScl  = pair.scl;
          activeAddr = addr;
          oledOk     = true;
          display.cp437(true);
          Serial.printf("[OLED] SH1106G FOUND & INITIALIZED at 0x%02X on %s!\n", addr, pair.note);
          return true;
        }
      }
    }
  }
  Wire.end();
  Wire.begin(DEFAULT_OLED_SDA, DEFAULT_OLED_SCL, 100000UL);
  return false;
}

// ==================== SPEAKER TONE TEST ==================
void playTone(float freqHz, uint32_t durationMs, int16_t amplitude) {
  if (!spkInitOk) return;

  const size_t totalFrames = (SAMPLE_RATE * durationMs) / 1000;
  int16_t stereoChunk[256 * 2];
  size_t frameIdx = 0;

  while (frameIdx < totalFrames) {
    size_t n = totalFrames - frameIdx;
    if (n > 256) n = 256;

    for (size_t i = 0; i < n; i++) {
      size_t t = frameIdx + i;
      float env = 1.0f;
      size_t fadeFrames = SAMPLE_RATE / 100;
      if (t < fadeFrames) env = (float)t / fadeFrames;
      else if (totalFrames - t < fadeFrames) env = (float)(totalFrames - t) / fadeFrames;

      float angle = 2.0f * (float)M_PI * freqHz * ((float)t / SAMPLE_RATE);
      int16_t s = (int16_t)(sinf(angle) * amplitude * env);
      stereoChunk[2 * i]     = s;
      stereoChunk[2 * i + 1] = s;
    }
    i2sSpk.write((const uint8_t *)stereoChunk, n * 2 * sizeof(int16_t));
    frameIdx += n;
  }

  memset(stereoChunk, 0, sizeof(stereoChunk));
  i2sSpk.write((const uint8_t *)stereoChunk, sizeof(stereoChunk));
}

void playStartupChime() {
  playTone(523.25f, 150, 15000); // C5
  playTone(659.25f, 150, 15000); // E5
  playTone(783.99f, 220, 15000); // G5
}

void drawStatusMessage(const char *title, const char *line1, const char *line2) {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.println(title);
  display.drawFastHLine(0, 10, 128, SH110X_WHITE);

  display.setTextSize(2);
  display.setCursor(0, 18);
  display.println(line1);

  display.setTextSize(1);
  display.setCursor(0, 48);
  display.println(line2);
  display.display();
}

// ==================== MIC READER =========================
bool startMicInput() {
  if (micActive) return true;
  i2sMic.setPins(MIC_SCK_PIN, MIC_WS_PIN, -1, MIC_SD_PIN);
  micInitOk = i2sMic.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  micActive = micInitOk;
  if (micActive) {
    dcOffset = 0;
  }
  return micActive;
}

void stopMicInput() {
  if (micActive) {
    i2sMic.end();
    micActive = false;
  }
  micLevelPct = 0;
  micPeakPct = 0;
}

size_t readMicSamples16(int16_t *outMono, size_t maxSamples) {
  if (!micInitOk || !micActive) return 0;

  static int32_t rawStereo[256 * 2];
  if (maxSamples > 256) maxSamples = 256;

  size_t bytesRead = i2sMic.readBytes((char *)rawStereo, maxSamples * 2 * sizeof(int32_t));
  size_t frames = bytesRead / (2 * sizeof(int32_t));
  if (frames == 0) {
    micSignalAlive = false;
    return 0;
  }

  int32_t minL = INT32_MAX, maxL = INT32_MIN;
  int32_t minR = INT32_MAX, maxR = INT32_MIN;

  for (size_t i = 0; i < frames; i++) {
    int32_t l24 = rawStereo[2 * i] >> 8;
    int32_t r24 = rawStereo[2 * i + 1] >> 8;
    if (l24 < minL) minL = l24;
    if (l24 > maxL) maxL = l24;
    if (r24 < minR) minR = r24;
    if (r24 > maxR) maxR = r24;
  }

  bool leftActive  = (maxL != minL);
  bool rightActive = (maxR != minR);
  micSignalAlive   = (leftActive || rightActive);
  bool useRight    = (!leftActive && rightActive);
  micChannelNote   = leftActive ? "L" : (rightActive ? "R!" : "--");

  int32_t peakAbs = 0;
  for (size_t i = 0; i < frames; i++) {
    int32_t s24 = (useRight ? rawStereo[2 * i + 1] : rawStereo[2 * i]) >> 8;
    dcOffset = (dcOffset * 63 + s24) / 64;
    int32_t centered = s24 - dcOffset;

    int32_t s16 = centered >> 5;
    if (s16 > 32767) s16 = 32767;
    if (s16 < -32768) s16 = -32768;
    if (outMono) outMono[i] = (int16_t)s16;

    int32_t a = abs(s16);
    if (a > peakAbs) peakAbs = a;
  }

  int pct = (peakAbs * 100) / 20000;
  if (pct > 100) pct = 100;
  micLevelPct = pct;
  if (pct > micPeakPct) micPeakPct = pct;
  else if (micPeakPct > 0) micPeakPct -= 2;
  if (micPeakPct < 0) micPeakPct = 0;

  return frames;
}

void runRecordAndPlaybackTest() {
  if (!recBuffer || !spkInitOk) {
    Serial.println("Cannot run Rec/Play: buffer or speaker I2S not ready.");
    return;
  }

  if (!micActive && !startMicInput()) {
    Serial.println("Cannot run Rec/Play: mic I2S init failed.");
    return;
  }

  Serial.println("\n>>> RECORDING 2.5 SECONDS FROM INMP441 MIC... SPEAK NOW! <<<");
  rgbLedWrite(RGB_PIN, BRIGHTNESS, 0, 0);
  playTone(880.0f, 120, 14000);
  drawStatusMessage("MIC -> SPEAKER TEST", "SPEAK NOW!", "Recording 2.5 sec...");

#if !MIC_ALWAYS_LISTEN
  int16_t warmup[256];
  for (int i = 0; i < 6; i++) {
    readMicSamples16(warmup, 256);
  }
#endif

  size_t collected = 0;
  while (collected < REC_SAMPLES) {
    size_t want = REC_SAMPLES - collected;
    if (want > 256) want = 256;
    size_t got = readMicSamples16(&recBuffer[collected], want);
    if (got == 0) break;
    collected += got;
  }

#if !MIC_ALWAYS_LISTEN
  stopMicInput();
#endif

  Serial.printf(">>> RECORDED %u samples. PLAYING BACK ON MAX98357A... <<<\n", (unsigned)collected);
  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  drawStatusMessage("MIC -> SPEAKER TEST", "PLAYING...", "Listen to speaker!");

  int16_t stereoOut[256 * 2];
  size_t played = 0;
  while (played < collected) {
    size_t n = collected - played;
    if (n > 256) n = 256;
    for (size_t i = 0; i < n; i++) {
      stereoOut[2 * i]     = recBuffer[played + i];
      stereoOut[2 * i + 1] = recBuffer[played + i];
    }
    i2sSpk.write((const uint8_t *)stereoOut, n * 2 * sizeof(int16_t));
    played += n;
  }
  memset(stereoOut, 0, sizeof(stereoOut));
  i2sSpk.write((const uint8_t *)stereoOut, sizeof(stereoOut));

  Serial.println(">>> PLAYBACK COMPLETE! <<<\n");
  lastBlinkMs = millis();
}

void drawLiveDashboard() {
  if (!oledOk) return;

  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);
  display.setTextSize(1);

  // Row 1 (y=0): Wi-Fi / Setup IP Status
  display.setCursor(0, 0);
  if (apPortalActive && WiFi.status() != WL_CONNECTED) {
    display.print("Setup: 192.168.4.1");
  } else if (WiFi.status() == WL_CONNECTED) {
    display.printf("IP:%s", WiFi.localIP().toString().c_str());
  } else if (wifiConnecting) {
    display.print("WiFi: Connecting...");
  } else {
    display.print("WiFi: Offline");
  }
  display.drawFastHLine(0, 10, 128, SH110X_WHITE);

  // Row 2 (y=14): Mic status & volume %
#if MIC_ALWAYS_LISTEN
  display.setCursor(0, 14);
  if (!micInitOk) {
    display.print("MIC: I2S INIT FAIL");
  } else if (!micSignalAlive) {
    display.print("MIC: CHECK WIRES!");
  } else {
    display.printf("MIC:OK(%s)  Vol:%3d%%", micChannelNote, micLevelPct);
  }

  // VU Bar (y=25..34, height=10)
  display.drawRect(0, 25, 128, 10, SH110X_WHITE);
  int barWidth = (micLevelPct * 124) / 100;
  if (barWidth > 0) {
    display.fillRect(2, 27, barWidth, 6, SH110X_WHITE);
  }
  int peakX = 2 + (micPeakPct * 123) / 100;
  display.drawFastVLine(peakX, 26, 8, SH110X_WHITE);
#else
  display.setCursor(0, 14);
  display.print("MIC: OFF (Standby)");
  display.setCursor(0, 27);
  display.print("Live Listen: PAUSED");
#endif

  // Row 3 (y=39): Speaker & RGB LED color
  display.setCursor(0, 39);
  display.printf("SPK:%s  LED:%s", spkInitOk ? "OK" : "ERR",
                 ledIsOn ? COLORS[colorIndex].name : "OFF");

  // Row 4 (y=53): AP Hotspot name or BOOT button guide
  display.setCursor(0, 53);
  if (apPortalActive) {
    display.printf("AP:%s", SETUP_AP_SSID);
  } else {
    display.print("BOOT:Rec | 3s:WiFi");
  }

  display.display();
}

void triggerWiFiSetupMode() {
  Serial.println("\n>>> Opening Wi-Fi Setup Hotspot (ESP32-S3-Setup @ http://192.168.4.1) <<<");
  playTone(783.99f, 90, 12000);
  playTone(1046.50f, 120, 12000);
  drawStatusMessage("WIFI SETUP PORTAL", "192.168.4.1", "Join: ESP32-S3-Setup");
  refreshWiFiScanList();
  startSetupPortal("Setup Portal opened manually. Select a 2.4 GHz Wi-Fi network.");
}

void restoreRgbState() {
  if (ledIsOn) {
    const Color &c = COLORS[colorIndex];
    rgbLedWrite(RGB_PIN, c.r, c.g, c.b);
  } else {
    rgbLedWrite(RGB_PIN, 0, 0, 0);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

  // Drive GPIO 17 HIGH so MAX98357A 'SD' pin can optionally connect here to force unmute
  pinMode(SPK_SD_MODE_PIN, OUTPUT);
  digitalWrite(SPK_SD_MODE_PIN, HIGH);

  rgbLedWrite(RGB_PIN, COLORS[0].r, COLORS[0].g, COLORS[0].b);
  lastBlinkMs = millis();

  delay(800);
  Serial.println("\n=============================================");
  Serial.println("  ESP32-S3 N16R8 Audio + OLED + Wi-Fi Portal");
  Serial.println("=============================================");

  recBuffer = (int16_t *)ps_malloc(REC_SAMPLES * sizeof(int16_t));
  if (!recBuffer) {
    recBuffer = (int16_t *)malloc(REC_SAMPLES * sizeof(int16_t));
  }

  // 1. Auto-scan & Initialize SH1106G OLED
  if (!tryAutoInitOled(true)) {
    Serial.println("[OLED] FAIL: Not responding on (8,9), (9,8), or adjacent pins! Check OLED VCC->3V3 & GND.");
  }

  // 2. Initialize INMP441 Microphone on I2S0 (only when always-listening is enabled)
#if MIC_ALWAYS_LISTEN
  if (startMicInput()) {
    int16_t dummy[256];
    for (int i = 0; i < 10; i++) readMicSamples16(dummy, 256);
  }
  Serial.printf("[MIC]  INMP441 (WS=4, SCK=5, SD=6): %s (Ch=%s)\n",
                micSignalAlive ? "PASS" : "CHECK WIRES", micChannelNote);
#else
  Serial.println("[MIC]  INMP441 (WS=4, SCK=5, SD=6): IDLE (always-listening disabled)");
#endif

  // 3. Initialize MAX98357A Speaker Amplifier on I2S1
  i2sSpk.setPins(SPK_BCLK_PIN, SPK_LRC_PIN, SPK_DIN_PIN, -1);
  spkInitOk = i2sSpk.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  Serial.printf("[SPK]  MAX98357A (DIN=7, BCLK=15, LRC=16): %s\n", spkInitOk ? "DRIVER OK" : "INIT FAIL");

  playStartupChime();

  // 4. Initialize Wi-Fi + TCP/IP Stack BEFORE starting WebServer sockets (required on ESP32 Core 4.x)
  Network.begin();
  loadWiFiCredentials();

  if (savedSsid.length() > 0) {
    drawStatusMessage("WIFI CONNECTING", "Please wait", savedSsid.c_str());
    startStaConnection(savedSsid, savedPass);
  } else {
    drawStatusMessage("WIFI SETUP MODE", "192.168.4.1", "Join: ESP32-S3-Setup");
    startSetupPortal("Welcome! Select your 2.4 GHz Wi-Fi network and enter its password.");
  }

  setupWebServerRoutes();

  Serial.println("  Controls: Short BOOT = Rec/Play | Hold BOOT 3s (or 'w') = Wi-Fi Setup AP | 'b' = Chime");
}

void loop() {
  uint32_t now = millis();

  // 1. Handle Web Portal, Captive DNS, and Non-Blocking Wi-Fi Reconnects
  updateWiFiManager();

  // 2. Serial commands: 'b' = chime, 'r' = record & play, 'w' = open Wi-Fi Setup AP
  while (Serial.available()) {
    char cmd = (char)Serial.read();
    if (cmd == 'b' || cmd == 'B') {
      Serial.println(">>> Playing Speaker Test Chime... <<<");
      playStartupChime();
    } else if (cmd == 'r' || cmd == 'R') {
      runRecordAndPlaybackTest();
      restoreRgbState();
    } else if (cmd == 'w' || cmd == 'W') {
      triggerWiFiSetupMode();
    }
  }

  // 3. Hot-plug retry for OLED every 3 seconds if disconnected at boot
  if (!oledOk && (now - lastOledRetryMs >= 3000)) {
    lastOledRetryMs = now;
    tryAutoInitOled(false);
  }

  // 4. Non-blocking 3-second multi-color RGB LED blink
  if (now - lastBlinkMs >= BLINK_MS) {
    lastBlinkMs = now;
    if (ledIsOn) {
      ledIsOn = false;
      rgbLedWrite(RGB_PIN, 0, 0, 0);
    } else {
      colorIndex = (colorIndex + 1) % NUM_COLORS;
      ledIsOn = true;
      const Color &c = COLORS[colorIndex];
      rgbLedWrite(RGB_PIN, c.r, c.g, c.b);
    }
  }

  // 5. BOOT Button (GPIO 0): Short Press (<2s) = Rec/Play | Long Hold (>=3s) = Wi-Fi Setup AP
  if (digitalRead(BOOT_BTN_PIN) == LOW) {
    delay(40);
    if (digitalRead(BOOT_BTN_PIN) == LOW) {
      uint32_t pressStart = millis();
      bool longTriggered = false;
      bool holdHintShown = false;

      while (digitalRead(BOOT_BTN_PIN) == LOW) {
        uint32_t heldMs = millis() - pressStart;
        if (heldMs >= 900 && !holdHintShown) {
          holdHintShown = true;
          drawStatusMessage("HOLD BOOT 3 SEC", "WiFi Setup", "Keep holding...");
        }
        if (heldMs >= 3000) {
          longTriggered = true;
          triggerWiFiSetupMode();
          while (digitalRead(BOOT_BTN_PIN) == LOW) delay(10);
          break;
        }
        delay(15);
      }

      if (!longTriggered) {
        runRecordAndPlaybackTest();
      }
      restoreRgbState();
    }
  }

  // 6. Read live INMP441 audio block (when enabled) & update OLED dashboard
#if MIC_ALWAYS_LISTEN
  int16_t block[256];
  readMicSamples16(block, 256);
#else
  delay(5);
#endif

  static uint32_t lastOledMs = 0;
  const uint32_t oledIntervalMs = MIC_ALWAYS_LISTEN ? 60 : 250;
  if (oledOk && (now - lastOledMs >= oledIntervalMs)) {
    lastOledMs = now;
    drawLiveDashboard();
  }

  // 7. 1-second diagnostic line
  if (now - lastSerialLogMs >= 1000) {
    lastSerialLogMs = now;
    String wifiInfo = (WiFi.status() == WL_CONNECTED)
                        ? WiFi.localIP().toString()
                        : (apPortalActive ? String("AP:192.168.4.1") : String("Connecting"));
#if MIC_ALWAYS_LISTEN
    Serial.printf("Status | WiFi:%s | OLED:%s | MIC:%s (Ch:%s, Vol:%3d%%) | SPK:%s\n",
                  wifiInfo.c_str(),
                  oledOk ? "OK" : "FAIL",
                  micSignalAlive ? "OK" : "CHECK_WIRES",
                  micChannelNote,
                  micLevelPct,
                  spkInitOk ? "OK" : "FAIL");
#else
    Serial.printf("Status | WiFi:%s | OLED:%s | MIC:IDLE | SPK:%s\n",
                  wifiInfo.c_str(),
                  oledOk ? "OK" : "FAIL",
                  spkInitOk ? "OK" : "FAIL");
#endif
  }
}
