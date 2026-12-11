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
uint32_t decodeUtf8At(const String &s, size_t idx, size_t &byteLen) {
  byteLen = 1;
  if (idx >= s.length()) return 0;
  uint8_t b0 = (uint8_t)s[idx];
  if (b0 < 0x80) return b0;
  if ((b0 & 0xE0) == 0xC0 && idx + 1 < s.length()) {
    byteLen = 2;
    return ((uint32_t)(b0 & 0x1F) << 6) | ((uint32_t)((uint8_t)s[idx + 1] & 0x3F));
  }
  if ((b0 & 0xF0) == 0xE0 && idx + 2 < s.length()) {
    byteLen = 3;
    return ((uint32_t)(b0 & 0x0F) << 12) |
           ((uint32_t)((uint8_t)s[idx + 1] & 0x3F) << 6) |
           ((uint32_t)((uint8_t)s[idx + 2] & 0x3F));
  }
  if ((b0 & 0xF8) == 0xF0 && idx + 3 < s.length()) {
    byteLen = 4;
    return ((uint32_t)(b0 & 0x07) << 18) |
           ((uint32_t)((uint8_t)s[idx + 1] & 0x3F) << 12) |
           ((uint32_t)((uint8_t)s[idx + 2] & 0x3F) << 6) |
           ((uint32_t)((uint8_t)s[idx + 3] & 0x3F));
  }
  return 0;
}

inline bool isBengaliConsonant(uint32_t cp) {
  return (cp >= 0x0995 && cp <= 0x09B9) || (cp >= 0x09DC && cp <= 0x09DF);
}

inline bool isBengaliVowelSignOrHasanta(uint32_t cp) {
  return (cp >= 0x09BE && cp <= 0x09CD) || cp == 0x09D7;
}

inline bool isBengaliLetter(uint32_t cp) {
  return (cp >= 0x0985 && cp <= 0x09B9) || cp == 0x09CE || (cp >= 0x09DC && cp <= 0x09DF);
}

const char *bengaliCodepointToAscii(uint32_t cp) {
  switch (cp) {
    case 0x0964: return ".";
    case 0x0965: return "..";
    case 0x0981: return "";
    case 0x0982: return "ng";
    case 0x0983: return "h";
    case 0x0985: return "o";
    case 0x0986: return "a";
    case 0x0987: case 0x0988: return "i";
    case 0x0989: case 0x098A: return "u";
    case 0x098B: return "ri";
    case 0x098F: return "e";
    case 0x0990: return "oi";
    case 0x0993: return "o";
    case 0x0994: return "ou";
    case 0x0995: return "k";
    case 0x0996: return "kh";
    case 0x0997: return "g";
    case 0x0998: return "gh";
    case 0x0999: return "ng";
    case 0x099A: return "ch";
    case 0x099B: return "chh";
    case 0x099C: return "j";
    case 0x099D: return "jh";
    case 0x099E: return "n";
    case 0x099F: return "t";
    case 0x09A0: return "th";
    case 0x09A1: return "d";
    case 0x09A2: return "dh";
    case 0x09A3: return "n";
    case 0x09A4: return "t";
    case 0x09A5: return "th";
    case 0x09A6: return "d";
    case 0x09A7: return "dh";
    case 0x09A8: return "n";
    case 0x09AA: return "p";
    case 0x09AB: return "f";
    case 0x09AC: return "b";
    case 0x09AD: return "bh";
    case 0x09AE: return "m";
    case 0x09AF: return "j";
    case 0x09B0: return "r";
    case 0x09B2: return "l";
    case 0x09B6: case 0x09B7: return "sh";
    case 0x09B8: return "s";
    case 0x09B9: return "h";
    case 0x09BC: return "";
    case 0x09BE: return "a";
    case 0x09BF: case 0x09C0: return "i";
    case 0x09C1: case 0x09C2: return "u";
    case 0x09C3: return "ri";
    case 0x09C7: return "e";
    case 0x09C8: return "oi";
    case 0x09CB: return "o";
    case 0x09CC: return "ou";
    case 0x09CD: case 0x09D7: return "";
    case 0x09CE: return "t";
    case 0x09DC: return "r";
    case 0x09DD: return "rh";
    case 0x09DF: return "y";
    case 0x09E6: return "0";
    case 0x09E7: return "1";
    case 0x09E8: return "2";
    case 0x09E9: return "3";
    case 0x09EA: return "4";
    case 0x09EB: return "5";
    case 0x09EC: return "6";
    case 0x09ED: return "7";
    case 0x09EE: return "8";
    case 0x09EF: return "9";
    default: return "";
  }
}

String sanitizeForOled(const String &in) {
  String out;
  out.reserve(in.length() + 16);
  bool prevSpace = false;

  for (size_t i = 0; i < in.length(); i++) {
    uint8_t b = (uint8_t)in[i];

    // Handle multi-byte UTF-8 sequences (punctuation & Bengali -> Banglish)
    if (b >= 0x80) {
      size_t uLen = 1;
      uint32_t cp = decodeUtf8At(in, i, uLen);
      if (cp == 0x2018 || cp == 0x2019) { out += '\''; prevSpace = false; }
      else if (cp == 0x201C || cp == 0x201D) { out += '"'; prevSpace = false; }
      else if (cp == 0x2013 || cp == 0x2014) { out += '-'; prevSpace = false; }
      else if (cp == 0x2026) { out += "..."; prevSpace = false; }
      else if (cp == 0x2022) { out += '-'; prevSpace = false; }
      else if (cp == 0x00A0) {
        if (!prevSpace) { out += ' '; prevSpace = true; }
      } else if (cp == 0x0964 || cp == 0x0965 || (cp >= 0x0980 && cp <= 0x09FF)) {
        const char *mapped = bengaliCodepointToAscii(cp);
        out += mapped;
        if (isBengaliConsonant(cp) && i + uLen < in.length()) {
          size_t nextLen = 1;
          uint32_t nextCp = decodeUtf8At(in, i + uLen, nextLen);
          if (isBengaliLetter(nextCp) && !isBengaliVowelSignOrHasanta(nextCp)) {
            out += 'o';
          }
        }
        if (mapped[0] != '\0') prevSpace = false;
      }
      i += (uLen > 0 ? uLen - 1 : 0);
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
    if (b < 0x20) {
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

#if MIC_ALWAYS_LISTEN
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
  // Full-screen clean animated robot face (awake -> sleep after IDLE_SLEEP_TIMEOUT_MS)
  uint32_t nowMs = millis();
  bool isSleeping = (nowMs - lastActivityMs >= IDLE_SLEEP_TIMEOUT_MS);

  if (isSleeping) {
    // Peaceful closed sleeping eyes
    display.fillRoundRect(22, 26, 30, 4, 2, SH110X_WHITE);
    display.fillRoundRect(76, 26, 30, 4, 2, SH110X_WHITE);
    display.fillRect(24, 30, 26, 2, SH110X_WHITE);
    display.fillRect(78, 30, 26, 2, SH110X_WHITE);

    // Gentle breathing mouth animation
    bool breatheOpen = ((nowMs / 900UL) % 2UL) == 0;
    if (breatheOpen) {
      display.drawCircle(64, 48, 4, SH110X_WHITE);
    } else {
      display.fillRoundRect(58, 47, 12, 3, 1, SH110X_WHITE);
    }

    // Floating Zzz animation
    int zStep = (int)((nowMs / 450UL) % 4UL);
    display.setTextSize(1);
    if (zStep >= 1) {
      display.setCursor(96, 16 - (zStep * 2));
      display.print("z");
    }
    if (zStep >= 2) {
      display.setCursor(105, 11 - (zStep * 2));
      display.print("Z");
    }
    if (zStep >= 3) {
      display.setCursor(115, 6 - (zStep * 2));
      display.print("Z");
    }
  } else {
    uint32_t blinkPhase = nowMs % 3800UL;
    bool eyesClosed = (blinkPhase < 180UL);
    int glanceCycle = (int)((nowMs / 2800UL) % 4UL);
    int lookX = (glanceCycle == 1) ? -5 : ((glanceCycle == 3) ? 5 : 0);

    const int eyeW = 30;
    const int eyeH = 28;
    const int eyeY = 10;
    const int leftEyeX = 22 + lookX;
    const int rightEyeX = 76 + lookX;

    if (eyesClosed) {
      display.fillRoundRect(leftEyeX, eyeY + 13, eyeW, 4, 2, SH110X_WHITE);
      display.fillRoundRect(rightEyeX, eyeY + 13, eyeW, 4, 2, SH110X_WHITE);
    } else {
      display.fillRoundRect(leftEyeX, eyeY, eyeW, eyeH, 8, SH110X_WHITE);
      display.fillRoundRect(rightEyeX, eyeY, eyeW, eyeH, 8, SH110X_WHITE);
      int pupilXOff = (eyeW - 10) / 2 + (lookX / 2);
      display.fillRoundRect(leftEyeX + pupilXOff, eyeY + 9, 10, 10, 3, SH110X_BLACK);
      display.fillRoundRect(rightEyeX + pupilXOff, eyeY + 9, 10, 10, 3, SH110X_BLACK);
      display.fillRect(leftEyeX + pupilXOff + 2, eyeY + 11, 3, 3, SH110X_WHITE);
      display.fillRect(rightEyeX + pupilXOff + 2, eyeY + 11, 3, 3, SH110X_WHITE);
    }

    // Friendly centered robot smile
    display.fillRoundRect(52, 48, 24, 3, 1, SH110X_WHITE);
    display.fillRect(49, 45, 3, 4, SH110X_WHITE);
    display.fillRect(76, 45, 3, 4, SH110X_WHITE);
  }
#endif

  display.display();
}
