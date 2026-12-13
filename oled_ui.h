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
  static const size_t MAX_CHARS_PER_LINE = 21;    // 128px / 6px (clean small TextSize 1)
  static const size_t LINES_PER_PAGE     = 5;     // 5 crisp lines per page
  static const size_t MAX_REPLY_LINES    = 48;
  static const uint32_t PAGE_ADVANCE_MS  = 3200UL;
  static const uint32_t FINAL_HOLD_MS    = 4500UL;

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
      lines[lineCount++] = "...";
    }
    totalPages  = (lineCount + LINES_PER_PAGE - 1) / LINES_PER_PAGE;
    pageStartMs = millis();
    drawPageAtOffset(currentPage, 0);
  }

  void setSpeaking(bool speaking) {
    speakingMode = speaking;
    pageStartMs  = millis();
    if (active) drawPageAtOffset(currentPage, 0);
  }

  void dismiss() {
    active       = false;
    speakingMode = false;
  }

  bool isActive() const {
    return active;
  }

  void drawPageContent(size_t pageIdx, int xOffset) {
    size_t startIdx = pageIdx * LINES_PER_PAGE;
    size_t linesOnPage = 0;
    for (size_t i = 0; i < LINES_PER_PAGE; i++) {
      if (startIdx + i < lineCount) linesOnPage++;
    }
    const int linePitch = 11;
    int blockH = (int)linesOnPage * linePitch;
    int usableH = (totalPages > 1) ? 56 : 64;
    int baseY = (usableH - blockH) / 2 + 1;

    display.setFont(nullptr);
    display.setTextSize(1);
    display.setTextWrap(false);
    for (size_t i = 0; i < linesOnPage; i++) {
      size_t idx = startIdx + i;
      int w = (int)lines[idx].length() * 6;
      int x = ((128 - w) / 2) + xOffset;
      display.setCursor(x, baseY + (int)(i * linePitch));
      display.print(lines[idx]);
    }
    display.setTextWrap(true);
  }

  void drawPageDots() {
    if (totalPages <= 1) return;
    const int dotStep = 8;
    int totalW = (int)(totalPages - 1) * dotStep;
    int startX = 64 - (totalW / 2);
    for (size_t p = 0; p < totalPages && p < 12; p++) {
      int cx = startX + (int)p * dotStep;
      if (p == currentPage) {
        display.fillCircle(cx, 61, 2, SH110X_WHITE);
      } else {
        display.drawPixel(cx, 61, SH110X_WHITE);
      }
    }
  }

  void drawPageAtOffset(size_t pageIdx, int xOffset) {
    if (!oledOk || !active) return;
    display.clearDisplay();
    display.setTextColor(SH110X_WHITE);
    drawPageContent(pageIdx, xOffset);
    drawPageDots();
    display.display();
  }

  void animateToPage(size_t fromPage, size_t toPage) {
    if (!oledOk || !active) return;
    // Quick 4-frame horizontal slide transition (smooth & snappy)
    const int shifts[] = {32, 64, 96, 128};
    for (int s : shifts) {
      display.clearDisplay();
      display.setTextColor(SH110X_WHITE);
      drawPageContent(fromPage, -s);
      drawPageContent(toPage, 128 - s);
      currentPage = toPage;
      drawPageDots();
      display.display();
      delay(18);
    }
  }

  void drawCurrentPage() {
    drawPageAtOffset(currentPage, 0);
  }

  void update() {
    if (!active) return;
    uint32_t elapsed = millis() - pageStartMs;

    if (currentPage + 1 < totalPages) {
      if (elapsed >= PAGE_ADVANCE_MS) {
        size_t nextPage = currentPage + 1;
        animateToPage(currentPage, nextPage);
        currentPage = nextPage;
        pageStartMs = millis();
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
    // Compact, sharp 3D Iron Man helmet with smooth left-right turn & upgraded radar HUD
    const float t = (float)nowMs / 1000.0f;
    const float yaw = sinf(t * 0.90f) * 0.42f;  // Smooth ~24 deg left-right 3D head turn
    const float cosY = cosf(yaw);
    const float sinY = sinf(yaw);
    const float cx = 64.0f;
    const float cy = 28.0f + sinf(t * 2.0f) * 1.0f;
    const float fov = 66.0f;                    // ~20% smaller for clean breathing room
    const float camZ = 68.0f;

    auto projX = [&](float x, float z) -> int {
      float rz = x * sinY + z * cosY;
      float rx = x * cosY - z * sinY;
      return (int)roundf(cx + (rx * fov) / (camZ - rz));
    };
    auto projY = [&](float x, float y, float z) -> int {
      float rz = x * sinY + z * cosY;
      return (int)roundf(cy + (y * fov) / (camZ - rz));
    };

    struct Vec3 { float x, y, z; };
    // Crisp iconic Iron Man faceplate + shallow side depth (no messy back-wire clutter)
    static const Vec3 V[] = {
      // 0-1: Helmet crown top left/right
      { -9, -22,  10}, {  9, -22,  10},
      // 2-3: Upper dome widest temple left/right
      {-16, -11,   6}, { 16, -11,   6},
      // 4-5: Cheekbone outer left/right
      {-17,   3,   8}, { 17,   3,   8},
      // 6-7: Jaw corner left/right
      {-12,  15,  10}, { 12,  15,  10},
      // 8-9: Strong square chin left/right
      { -6,  21,  13}, {  6,  21,  13},
      // 10-11: Inner brow shield left/right
      { -5, -10,  15}, {  5, -10,  15},
      // 12-13: Inner cheek plate left/right
      { -7,   9,  15}, {  7,   9,  15},
      // 14-15: Chin vent / mouth slit left/right
      { -7,  14,  15}, {  7,  14,  15},
      // 16-17: Center crown peak ridge
      {  0, -24,   9}, {  0, -10,  16},
      // 18-19: Subtle side ear-armor flare left/right
      {-19,  -3,   2}, { 19,  -3,   2}
    };
    static const uint8_t E[][2] = {
      // Outer helmet silhouette
      {0,16}, {16,1}, {0,2}, {1,3}, {2,4}, {3,5}, {4,6}, {5,7}, {6,8}, {7,9}, {8,9},
      // Side armor depth accents
      {2,18}, {18,4}, {3,19}, {19,5},
      // Iconic forehead & faceplate crest
      {0,10}, {1,11}, {10,17}, {17,11}, {2,10}, {3,11},
      // Cheekbone & sharp chin plate lines
      {4,12}, {5,13}, {12,14}, {13,15}, {14,15}, {14,8}, {15,9},
      // Classic Iron Man mouth vent slit
      {6,14}, {7,15}
    };

    for (size_t i = 0; i < sizeof(E) / sizeof(E[0]); i++) {
      const Vec3 &a = V[E[i][0]];
      const Vec3 &b = V[E[i][1]];
      display.drawLine(projX(a.x, a.z), projY(a.x, a.y, a.z),
                       projX(b.x, b.z), projY(b.x, b.y, b.z), SH110X_WHITE);
    }

    // Glowing slanted Iron Man eyes (visible whenever helmet faces forward)
    if (cosY > 0.12f) {
      uint32_t blinkPhase = nowMs % 4200UL;
      bool eyesClosed = (blinkPhase < 170UL);
      if (eyesClosed) {
        display.drawLine(projX(-14, 15), projY(-14, -3, 15),
                         projX( -5, 17), projY( -5, -2, 17), SH110X_WHITE);
        display.drawLine(projX( 14, 15), projY( 14, -3, 15),
                         projX(  5, 17), projY(  5, -2, 17), SH110X_WHITE);
      } else {
        display.fillTriangle(projX(-15, 14), projY(-15, -5, 14),
                             projX( -4, 17), projY( -4, -3, 17),
                             projX( -6, 17), projY( -6,  1, 17), SH110X_WHITE);
        display.fillTriangle(projX(-15, 14), projY(-15, -5, 14),
                             projX(-13, 14), projY(-13,  0, 14),
                             projX( -6, 17), projY( -6,  1, 17), SH110X_WHITE);
        display.fillTriangle(projX( 15, 14), projY( 15, -5, 14),
                             projX(  4, 17), projY(  4, -3, 17),
                             projX(  6, 17), projY(  6,  1, 17), SH110X_WHITE);
        display.fillTriangle(projX( 15, 14), projY( 15, -5, 14),
                             projX( 13, 14), projY( 13,  0, 14),
                             projX(  6, 17), projY(  6,  1, 17), SH110X_WHITE);
      }
    }

    // Subtle robotic corner HUD brackets
    display.drawFastHLine(1, 1, 7, SH110X_WHITE);    display.drawFastVLine(1, 1, 7, SH110X_WHITE);
    display.drawFastHLine(120, 1, 7, SH110X_WHITE);  display.drawFastVLine(126, 1, 7, SH110X_WHITE);
    display.drawFastHLine(1, 62, 7, SH110X_WHITE);   display.drawFastVLine(1, 56, 7, SH110X_WHITE);
    display.drawFastHLine(120, 62, 7, SH110X_WHITE); display.drawFastVLine(126, 56, 7, SH110X_WHITE);

    // Left HUD: Upgraded Dual-Ring Radar with Sweeping Wedge, Crosshairs & Target Blip
    const int rx = 19, ry = 24;
    display.drawCircle(rx, ry, 13, SH110X_WHITE);
    display.drawCircle(rx, ry, 7, SH110X_WHITE);
    display.drawPixel(rx, ry, SH110X_WHITE);
    // Cardinal crosshair ticks
    display.drawFastVLine(rx, ry - 15, 3, SH110X_WHITE);
    display.drawFastVLine(rx, ry + 13, 3, SH110X_WHITE);
    display.drawFastHLine(rx - 15, ry, 3, SH110X_WHITE);
    display.drawFastHLine(rx + 13, ry, 3, SH110X_WHITE);
    // Sweeping radar wedge (3 closely spaced rays for luminous beam look)
    float ra = t * 2.5f;
    for (int s = 0; s < 3; s++) {
      float a = ra - (s * 0.16f);
      display.drawLine(rx, ry,
                       rx + (int)roundf(cosf(a) * 12.0f),
                       ry + (int)roundf(sinf(a) * 12.0f), SH110X_WHITE);
    }
    // Orbiting radar blip (blinks when sweep passes)
    float blipAng = 0.9f + t * 0.25f;
    int bx = rx + (int)roundf(cosf(blipAng) * 9.5f);
    int by = ry + (int)roundf(sinf(blipAng) * 9.5f);
    display.fillCircle(bx, by, 1, SH110X_WHITE);
    // Rotating outer telemetry ticks
    for (int i = 0; i < 6; i++) {
      float a = -t * 1.4f + (i * (float)M_PI / 3.0f);
      display.drawPixel(rx + (int)roundf(cosf(a) * 15.0f),
                        ry + (int)roundf(sinf(a) * 15.0f), SH110X_WHITE);
    }
    // Pulsing horizontal signal bars below radar
    for (int b = 0; b < 3; b++) {
      int w = 5 + (int)roundf(12.0f * (0.5f + 0.5f * sinf(t * 2.6f + b * 1.4f)));
      display.fillRect(8, 43 + b * 5, w, 2, SH110X_WHITE);
    }

    // Right HUD: Live standby telemetry equalizer + pulsing core diamond
    for (int b = 0; b < 4; b++) {
      int h = 4 + (int)roundf(16.0f * (0.5f + 0.5f * sinf(t * 3.1f + b * 1.15f)));
      display.fillRect(100 + b * 6, 36 - h, 3, h, SH110X_WHITE);
    }
    int dm = 3 + (((nowMs / 500UL) % 2UL) ? 1 : 0);
    display.drawLine(111, 44 - dm, 111 + dm, 44, SH110X_WHITE);
    display.drawLine(111 + dm, 44, 111, 44 + dm, SH110X_WHITE);
    display.drawLine(111, 44 + dm, 111 - dm, 44, SH110X_WHITE);
    display.drawLine(111 - dm, 44, 111, 44 - dm, SH110X_WHITE);

    // Subtle scanning pip gliding across the bottom center
    int pipX = 46 + (int)roundf((0.5f + 0.5f * sinf(t * 1.8f)) * 36.0f);
    display.drawFastHLine(44, 60, 40, SH110X_WHITE);
    display.fillRect(pipX - 2, 59, 5, 3, SH110X_WHITE);
  }
#endif

  display.display();
}

// Iron Man animated helmet head thinking screen (128x64 OLED)
inline void drawThinkingFrame(uint32_t elapsedMs) {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SH110X_WHITE);

  const float t = (float)elapsedMs / 1000.0f;
  // Subtle vertical breathing bob (1px)
  int dy = (int)roundf(sinf(t * 3.2f) * 1.0f);
  const int cx = 64;

  // --- Outer Helmet Silhouette ---
  // Top crown & forehead crest
  display.drawLine(cx - 12, 3 + dy, cx + 12, 3 + dy, SH110X_WHITE);
  display.drawLine(cx - 12, 3 + dy, cx - 20, 12 + dy, SH110X_WHITE);
  display.drawLine(cx + 12, 3 + dy, cx + 20, 12 + dy, SH110X_WHITE);
  // Temples down to cheek edges
  display.drawLine(cx - 20, 12 + dy, cx - 22, 29 + dy, SH110X_WHITE);
  display.drawLine(cx + 20, 12 + dy, cx + 22, 29 + dy, SH110X_WHITE);
  // Cheek angles to strong Iron Man jaw
  display.drawLine(cx - 22, 29 + dy, cx - 15, 42 + dy, SH110X_WHITE);
  display.drawLine(cx + 22, 29 + dy, cx + 15, 42 + dy, SH110X_WHITE);
  // Chin bottom edge
  display.drawLine(cx - 15, 42 + dy, cx - 9, 49 + dy, SH110X_WHITE);
  display.drawLine(cx + 15, 42 + dy, cx + 9, 49 + dy, SH110X_WHITE);
  display.drawLine(cx - 9, 49 + dy, cx + 9, 49 + dy, SH110X_WHITE);

  // --- Inner Faceplate Contour Lines ---
  // Forehead brow plate
  display.drawLine(cx - 9, 4 + dy, cx - 6, 15 + dy, SH110X_WHITE);
  display.drawLine(cx + 9, 4 + dy, cx + 6, 15 + dy, SH110X_WHITE);
  display.drawLine(cx - 19, 17 + dy, cx - 6, 15 + dy, SH110X_WHITE);
  display.drawLine(cx + 19, 17 + dy, cx + 6, 15 + dy, SH110X_WHITE);
  display.drawLine(cx - 6, 15 + dy, cx + 6, 15 + dy, SH110X_WHITE);
  // Cheek ridge lines down to jaw
  display.drawLine(cx - 19, 31 + dy, cx - 10, 38 + dy, SH110X_WHITE);
  display.drawLine(cx + 19, 31 + dy, cx + 10, 38 + dy, SH110X_WHITE);
  // Mouth / chin vent slit
  display.drawLine(cx - 9, 41 + dy, cx + 9, 41 + dy, SH110X_WHITE);
  display.drawLine(cx - 7, 45 + dy, cx + 7, 45 + dy, SH110X_WHITE);

  // --- Animated Glowing Iron Man Eyes ---
  // Eyes pulse and sweep briefly like booting HUD optics
  uint32_t eyePhase = elapsedMs % 2200UL;
  bool eyeBlink = (eyePhase >= 1980UL && eyePhase < 2080UL);
  if (eyeBlink) {
    display.drawLine(cx - 17, 24 + dy, cx - 6, 25 + dy, SH110X_WHITE);
    display.drawLine(cx + 6, 25 + dy, cx + 17, 24 + dy, SH110X_WHITE);
  } else {
    // Left glowing angled eye
    display.fillTriangle(cx - 18, 22 + dy, cx - 5, 24 + dy, cx - 6, 28 + dy, SH110X_WHITE);
    display.fillTriangle(cx - 18, 22 + dy, cx - 16, 27 + dy, cx - 6, 28 + dy, SH110X_WHITE);
    // Right glowing angled eye
    display.fillTriangle(cx + 18, 22 + dy, cx + 5, 24 + dy, cx + 6, 28 + dy, SH110X_WHITE);
    display.fillTriangle(cx + 18, 22 + dy, cx + 16, 27 + dy, cx + 6, 28 + dy, SH110X_WHITE);
  }

  // Animated scanning dot gliding across brow line
  int scanX = cx - 14 + (int)roundf((0.5f + 0.5f * sinf(t * 5.0f)) * 28.0f);
  display.fillRect(scanX - 1, 13 + dy, 3, 2, SH110X_WHITE);

  // Side HUD energy bars flanking the helmet
  for (int b = 0; b < 3; b++) {
    int h = 4 + (int)roundf(10.0f * (0.5f + 0.5f * sinf(t * 8.0f + b * 1.3f)));
    display.fillRect(10 + b * 7, 27 - h / 2, 3, h, SH110X_WHITE);
    display.fillRect(115 - b * 7, 27 - h / 2, 3, h, SH110X_WHITE);
  }

  // Crisp centered THINKING... text at bottom
  int dots = (int)((elapsedMs / 350UL) % 4UL);
  char label[16];
  snprintf(label, sizeof(label), "THINKING%.*s", dots, "...");
  int tw = (int)strlen(label) * 6;
  display.setTextSize(1);
  display.setCursor(64 - (tw / 2), 55);
  display.print(label);

  display.display();
}
