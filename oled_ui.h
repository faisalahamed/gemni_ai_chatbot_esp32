#pragma once

#include "board_config.h"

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

void drawRecordingScreen(uint32_t elapsedMs, uint32_t maxMs, int levelPct) {
  if (!oledOk) return;
  if (maxMs == 0) maxMs = 1;
  if (elapsedMs > maxMs) elapsedMs = maxMs;

  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.print("VOICE RECORDING");
  display.drawFastHLine(0, 10, 128, SH110X_WHITE);

  char timeBuf[24];
  snprintf(timeBuf, sizeof(timeBuf), "%.1fs / %.0fs", elapsedMs / 1000.0f, maxMs / 1000.0f);
  display.setTextSize(2);
  display.setCursor(0, 15);
  display.print(timeBuf);

  display.drawRect(0, 36, 128, 10, SH110X_WHITE);
  int barW = (int)(((uint64_t)elapsedMs * 124ULL) / maxMs);
  if (barW > 0) {
    display.fillRect(2, 38, barW, 6, SH110X_WHITE);
  }

  display.setTextSize(1);
  display.setCursor(0, 52);
  display.printf("BOOT:Stop | Vol:%3d%%", levelPct);
  display.display();
}

void drawConfigModeScreen() {
  if (!oledOk) return;

  bool wifiOk = (WiFi.status() == WL_CONNECTED && WiFi.localIP()[0] != 0);

  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);
  display.setTextSize(1);

  display.setCursor(0, 0);
  display.print("CONFIG: WiFi & API");
  display.drawFastHLine(0, 10, 128, SH110X_WHITE);

  display.setCursor(0, 14);
  display.printf("AP: %s", SETUP_AP_SSID);

  display.setCursor(0, 25);
  display.print("URL: 192.168.4.1");

  display.setCursor(0, 36);
  if (wifiOk) {
    display.printf("LAN: %s", WiFi.localIP().toString().c_str());
  } else if (wifiConnecting) {
    display.print("WiFi: Connecting...");
  } else {
    display.print("WiFi: Not Connected");
  }

  display.setCursor(0, 46);
  if (savedApiKey.length() > 0) {
    display.printf("API: OK (TTS:%s)", savedTtsEnabled ? "ON" : "OFF");
  } else {
    display.print("API: NOT SET");
  }

  display.setCursor(0, 56);
  if (apShutdownAtMs != 0) {
    display.print("Saved! Exiting...");
  } else if (wifiOk) {
    display.print("BOOT: Exit Config");
  } else {
    display.print("Open URL in browser");
  }

  display.display();
}

// ==================== REPLY TEXT SANITIZER & VIEWER ======
String sanitizeForOled(const String &in) {
  String out;
  out.reserve(in.length());
  bool prevSpace = false;

  for (size_t i = 0; i < in.length(); i++) {
    uint8_t b = (uint8_t)in[i];

    // Handle common UTF-8 punctuation sequences cleanly
    if (b == 0xE2 && i + 2 < in.length()) {
      uint8_t b1 = (uint8_t)in[i + 1];
      uint8_t b2 = (uint8_t)in[i + 2];
      if (b1 == 0x80) {
        if (b2 == 0x98 || b2 == 0x99) { out += '\''; prevSpace = false; i += 2; continue; }
        if (b2 == 0x9C || b2 == 0x9D) { out += '"';  prevSpace = false; i += 2; continue; }
        if (b2 == 0x93 || b2 == 0x94) { out += '-';  prevSpace = false; i += 2; continue; }
        if (b2 == 0xA6) { out += "..."; prevSpace = false; i += 2; continue; }
        if (b2 == 0xA2) { out += '-';   prevSpace = false; i += 2; continue; }
      }
    }
    if (b == 0xC2 && i + 1 < in.length() && (uint8_t)in[i + 1] == 0xA0) {
      if (!prevSpace) { out += ' '; prevSpace = true; }
      i += 1;
      continue;
    }

    if (b == '\n') {
      out += '\n';
      prevSpace = false;
      continue;
    }
    if (b == '\r' || b == '\t') {
      if (!prevSpace) { out += ' '; prevSpace = true; }
      continue;
    }
    if (b >= 0x80 || b < 0x20) {
      continue;
    }

    char c = (char)b;
    if (c == '*' || c == '`' || c == '#') {
      continue;
    }
    if (c == ' ') {
      if (!prevSpace) { out += ' '; prevSpace = true; }
    } else {
      out += c;
      prevSpace = false;
    }
  }
  out.trim();
  return out;
}

class OledReplyViewer {
public:
  static const size_t MAX_CHARS_PER_LINE = 21;
  static const size_t LINES_PER_PAGE     = 4;
  static const size_t MAX_REPLY_LINES    = 32;
  static const uint32_t PAGE_ADVANCE_MS  = 3500UL;
  static const uint32_t FINAL_HOLD_MS    = 5500UL;

  void start(const String &rawText, bool speaking = false) {
    String clean = sanitizeForOled(rawText);
    lineCount    = 0;
    currentPage  = 0;
    speakingMode = speaking;
    active       = true;

    size_t pos = 0;
    while (pos < clean.length() && lineCount < MAX_REPLY_LINES) {
      int nl = clean.indexOf('\n', pos);
      String para = (nl >= 0) ? clean.substring(pos, nl) : clean.substring(pos);
      pos = (nl >= 0) ? (size_t)(nl + 1) : clean.length();
      para.trim();
      if (para.length() == 0) continue;

      size_t p = 0;
      while (p < para.length() && lineCount < MAX_REPLY_LINES) {
        while (p < para.length() && para[p] == ' ') p++;
        if (p >= para.length()) break;

        size_t rem = para.length() - p;
        if (rem <= MAX_CHARS_PER_LINE) {
          lines[lineCount++] = para.substring(p);
          break;
        }

        int splitPos = -1;
        for (size_t k = p + MAX_CHARS_PER_LINE; k > p; k--) {
          if (para[k] == ' ') {
            splitPos = (int)k;
            break;
          }
        }

        if (splitPos > (int)p) {
          String ln = para.substring(p, splitPos);
          ln.trim();
          lines[lineCount++] = ln;
          p = (size_t)(splitPos + 1);
        } else {
          lines[lineCount++] = para.substring(p, p + MAX_CHARS_PER_LINE);
          p += MAX_CHARS_PER_LINE;
        }
      }
    }

    if (lineCount == 0) {
      lines[lineCount++] = "(Empty reply)";
    }
    totalPages  = (lineCount + LINES_PER_PAGE - 1) / LINES_PER_PAGE;
    pageStartMs = millis();
    drawCurrentPage();
  }

  void setSpeaking(bool speaking) {
    speakingMode = speaking;
    pageStartMs  = millis();
    if (active) drawCurrentPage();
  }

  void dismiss() {
    active       = false;
    speakingMode = false;
  }

  bool isActive() const {
    return active;
  }

  void drawCurrentPage() {
    if (!oledOk || !active) return;

    display.clearDisplay();
    display.setTextColor(SH110X_WHITE);
    display.setTextSize(1);

    // Header (y=0..10)
    display.setCursor(0, 0);
    if (totalPages > 1) {
      display.printf("GEMINI (%u/%u)", (unsigned)(currentPage + 1), (unsigned)totalPages);
    } else {
      display.print("GEMINI REPLY");
    }
    display.drawFastHLine(0, 10, 128, SH110X_WHITE);

    // Body: 4 wrapped lines at 9px pitch
    size_t startIdx = currentPage * LINES_PER_PAGE;
    for (size_t i = 0; i < LINES_PER_PAGE; i++) {
      size_t idx = startIdx + i;
      if (idx >= lineCount) break;
      display.setCursor(0, 14 + (int)(i * 9));
      display.print(lines[idx]);
    }

    // Thin page progress line at y=51
    int barW = (int)(((currentPage + 1) * 128) / totalPages);
    if (barW > 0) {
      display.drawFastHLine(0, 51, barW, SH110X_WHITE);
    }

    // Footer (y=55)
    display.setCursor(0, 55);
    if (speakingMode) {
      display.print("Speaking...");
    } else if (totalPages > 1 && currentPage + 1 < totalPages) {
      display.print("Next page... | BOOT");
    } else {
      display.print("BOOT: Ask again");
    }

    display.display();
  }

  void update() {
    if (!active) return;
    uint32_t elapsed = millis() - pageStartMs;

    if (currentPage + 1 < totalPages) {
      if (elapsed >= PAGE_ADVANCE_MS) {
        currentPage++;
        pageStartMs = millis();
        drawCurrentPage();
      }
    } else if (!speakingMode && elapsed >= FINAL_HOLD_MS) {
      active = false;
    }
  }

private:
  String lines[MAX_REPLY_LINES];
  size_t lineCount     = 0;
  size_t totalPages    = 1;
  size_t currentPage   = 0;
  uint32_t pageStartMs = 0;
  bool active          = false;
  bool speakingMode    = false;
};

OledReplyViewer oledReplyViewer;

void drawLiveDashboard() {
  if (!oledOk) return;

  if (apPortalActive) {
    drawConfigModeScreen();
    return;
  }

  if (oledReplyViewer.isActive()) {
    oledReplyViewer.update();
    if (oledReplyViewer.isActive()) return;
  }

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
  if (savedApiKey.length() == 0) {
    if (WiFi.status() == WL_CONNECTED) {
      display.print("Set API Key at IP!");
    } else {
      display.print("API: Not Set");
    }
  } else {
    display.printf("API:OK  TTS:%s", savedTtsEnabled ? "ON" : "OFF");
  }
#endif

  // Row 3 (y=39): Speaker status & volume
  display.setCursor(0, 39);
  display.printf("SPK:%s  VOL:%d%%", spkInitOk ? "OK" : "ERR", (int)speakerVolumePct);

  // Row 4 (y=53): BOOT button guide
  display.setCursor(0, 53);
  display.print("BOOT:Rec | 3s:Cfg");

  display.display();
}
