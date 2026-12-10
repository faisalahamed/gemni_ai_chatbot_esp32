#pragma once

#include <NetworkClientSecure.h>
#include "board_config.h"
#include "oled_ui.h"
#include "audio_io.h"
#include "storage_portal.h"

// ==================== CHAT HISTORY STATE =================
struct ChatTurn {
  String role; // "user" or "model"
  String text;
};

const size_t MAX_CHAT_TURNS       = 6; // Last 3 user+model exchanges
const uint32_t CHAT_IDLE_RESET_MS = 5UL * 60UL * 1000UL;
ChatTurn chatHistory[MAX_CHAT_TURNS];
size_t chatTurnCount = 0;
uint32_t lastChatMs  = 0;

inline void clearChatHistory() {
  for (size_t i = 0; i < MAX_CHAT_TURNS; i++) {
    chatHistory[i].role = "";
    chatHistory[i].text = "";
  }
  chatTurnCount = 0;
  lastChatMs    = 0;
}

inline void appendChatTurn(const String &role, const String &text) {
  String clipped = text;
  clipped.trim();
  if (clipped.length() > 280) {
    clipped = clipped.substring(0, 280);
  }
  if (chatTurnCount >= MAX_CHAT_TURNS) {
    for (size_t i = 1; i < MAX_CHAT_TURNS; i++) {
      chatHistory[i - 1] = chatHistory[i];
    }
    chatTurnCount = MAX_CHAT_TURNS - 1;
  }
  chatHistory[chatTurnCount].role = role;
  chatHistory[chatTurnCount].text = clipped;
  chatTurnCount++;
  lastChatMs = millis();
}

// ==================== ENDPOINT & JSON HELPERS ============
inline String getGeminiHost(const String &key) {
  (void)key;
  return String("generativelanguage.googleapis.com");
}

inline String getGeminiGeneratePath(const String &key, const String &model) {
  (void)key;
  return "/v1beta/models/" + model + ":generateContent";
}

String jsonUnescapeString(const String &raw) {
  String out;
  out.reserve(raw.length());
  for (size_t i = 0; i < raw.length(); i++) {
    char c = raw[i];
    if (c != '\\' || i + 1 >= raw.length()) {
      out += c;
      continue;
    }
    char next = raw[++i];
    switch (next) {
      case '"':  out += '"';  break;
      case '\\': out += '\\'; break;
      case '/':  out += '/';  break;
      case 'n':  out += '\n'; break;
      case 'r':  out += '\r'; break;
      case 't':  out += '\t'; break;
      case 'b':  out += ' ';  break;
      case 'f':  out += ' ';  break;
      case 'u':
        if (i + 4 < raw.length()) {
          char hex[5] = {raw[i + 1], raw[i + 2], raw[i + 3], raw[i + 4], '\0'};
          uint32_t cp = (uint32_t)strtoul(hex, nullptr, 16);
          i += 4;
          if (cp >= 0x20 && cp <= 0x7E) {
            out += (char)cp;
          } else if (cp == 0x2018 || cp == 0x2019) {
            out += '\'';
          } else if (cp == 0x201C || cp == 0x201D) {
            out += '"';
          } else if (cp == 0x2013 || cp == 0x2014) {
            out += '-';
          } else if (cp == 0x2026) {
            out += "...";
          } else if (cp == 0x00A0) {
            out += ' ';
          }
        }
        break;
      default:
        out += next;
        break;
    }
  }
  return out;
}

bool extractJsonStringValueAt(const String &json, int keyPos, String &outVal) {
  int colon = json.indexOf(':', keyPos);
  if (colon < 0) return false;
  int startQuote = json.indexOf('"', colon + 1);
  if (startQuote < 0) return false;

  int i = startQuote + 1;
  bool escaped = false;
  while (i < (int)json.length()) {
    char c = json[i];
    if (escaped) {
      escaped = false;
    } else if (c == '\\') {
      escaped = true;
    } else if (c == '"') {
      outVal = jsonUnescapeString(json.substring(startQuote + 1, i));
      return true;
    }
    i++;
  }
  return false;
}

bool extractGeminiReply(const String &body, String &outReply) {
  outReply = "";
  int candPos = body.indexOf("\"candidates\"");
  if (candPos < 0) return false;

  int usagePos = body.indexOf("\"usageMetadata\"", candPos);
  int searchEnd = (usagePos > candPos) ? usagePos : (int)body.length();

  int finKey = body.indexOf("\"finishReason\"", candPos);
  if (finKey >= 0 && finKey < searchEnd) {
    String finReason;
    if (extractJsonStringValueAt(body, finKey, finReason) && finReason != "STOP") {
      Serial.printf("[API] finishReason: %s\n", finReason.c_str());
    }
  }

  int searchFrom = candPos;
  while (searchFrom < searchEnd) {
    int textKey = body.indexOf("\"text\"", searchFrom);
    if (textKey < 0 || textKey >= searchEnd) break;

    // Skip thinking parts if present
    int partStart = body.lastIndexOf('{', textKey);
    if (partStart > candPos) {
      String partSlice = body.substring(partStart, textKey);
      if (partSlice.indexOf("\"thought\":true") >= 0 || partSlice.indexOf("\"thought\": true") >= 0) {
        searchFrom = textKey + 6;
        continue;
      }
    }

    String partText;
    if (extractJsonStringValueAt(body, textKey, partText)) {
      partText.trim();
      if (partText.length() > 0) {
        if (outReply.length() > 0) outReply += " ";
        outReply += partText;
      }
    }
    searchFrom = textKey + 6;
  }

  outReply.trim();
  return outReply.length() > 0;
}

String extractGeminiError(const String &body) {
  int errPos = body.indexOf("\"error\"");
  int msgKey = body.indexOf("\"message\"", errPos >= 0 ? errPos : 0);
  if (msgKey >= 0) {
    String msg;
    if (extractJsonStringValueAt(body, msgKey, msg)) {
      msg.trim();
      if (msg.length() > 140) msg = msg.substring(0, 140) + "...";
      return msg;
    }
  }
  return "";
}

// ==================== TLS STREAMING HTTP CLIENT ==========
bool writeAllTls(NetworkClientSecure &client, const uint8_t *data, size_t len) {
  size_t sent = 0;
  uint32_t lastProgressMs = millis();
  while (sent < len) {
    size_t chunk = len - sent;
    if (chunk > 4096) chunk = 4096;
    size_t w = client.write(data + sent, chunk);
    if (w > 0) {
      sent += w;
      lastProgressMs = millis();
    } else {
      if (!client.connected()) return false;
      if (millis() - lastProgressMs > 10000UL) return false;
      delay(2);
    }
  }
  return true;
}

bool readTlsLine(NetworkClientSecure &client, String &line, uint32_t timeoutMs) {
  line = "";
  uint32_t startMs = millis();
  while (millis() - startMs < timeoutMs) {
    if (client.available()) {
      int ch = client.read();
      if (ch < 0) continue;
      if (ch == '\n') {
        if (line.endsWith("\r")) line.remove(line.length() - 1);
        return true;
      }
      if (line.length() < 512) line += (char)ch;
    } else {
      if (!client.connected()) return line.length() > 0;
      delay(2);
    }
  }
  return false;
}

bool readTlsExact(NetworkClientSecure &client, size_t bytesNeeded, String *appendTo, size_t maxAppend, uint32_t timeoutMs) {
  uint8_t buf[512];
  size_t remaining = bytesNeeded;
  uint32_t lastDataMs = millis();

  while (remaining > 0) {
    int avail = client.available();
    if (avail > 0) {
      size_t toRead = remaining;
      if (toRead > sizeof(buf)) toRead = sizeof(buf);
      if (toRead > (size_t)avail) toRead = (size_t)avail;
      int n = client.read(buf, toRead);
      if (n > 0) {
        if (appendTo && appendTo->length() < maxAppend) {
          size_t room = maxAppend - appendTo->length();
          size_t take = ((size_t)n < room) ? (size_t)n : room;
          for (size_t i = 0; i < take; i++) (*appendTo) += (char)buf[i];
        }
        remaining -= (size_t)n;
        lastDataMs = millis();
      }
    } else {
      if (!client.connected()) return false;
      if (millis() - lastDataMs > timeoutMs) return false;
      delay(2);
    }
  }
  return true;
}

bool geminiHttpsPost(const String &host, const String &path, const String &apiKey,
                     const String &jsonPrefix, const uint8_t *wavData, size_t wavLen,
                     const String &jsonSuffix, int &outHttpCode, String &outBody, String &outErr) {
  outHttpCode = 0;
  outBody     = "";
  outErr      = "";

  NetworkClientSecure tlsClient;
  tlsClient.useBuiltinCACertBundle();
  tlsClient.setTimeout(20000);

  uint32_t t0 = millis();
  Serial.printf("[API] Connecting TLS to %s:443...\n", host.c_str());
  if (!tlsClient.connect(host.c_str(), 443, 15000)) {
    char errBuf[96] = {0};
    tlsClient.lastError(errBuf, sizeof(errBuf));
    outErr = (strlen(errBuf) > 0) ? String(errBuf) : String("TLS connect failed");
    return false;
  }
  uint32_t tConnect = millis() - t0;
  uint32_t tUploadStart = millis();

  size_t b64Len = (wavData && wavLen > 0) ? base64EncodedLength(wavLen) : 0;
  size_t totalBodyLen = jsonPrefix.length() + b64Len + jsonSuffix.length();

  String reqHdr;
  reqHdr.reserve(320);
  reqHdr += "POST " + path + " HTTP/1.1\r\n";
  reqHdr += "Host: " + host + "\r\n";
  reqHdr += "x-goog-api-key: " + apiKey + "\r\n";
  reqHdr += "Content-Type: application/json\r\n";
  reqHdr += "Content-Length: " + String((unsigned long)totalBodyLen) + "\r\n";
  reqHdr += "Connection: close\r\n\r\n";

  if (!writeAllTls(tlsClient, (const uint8_t *)reqHdr.c_str(), reqHdr.length()) ||
      !writeAllTls(tlsClient, (const uint8_t *)jsonPrefix.c_str(), jsonPrefix.length())) {
    tlsClient.stop();
    outErr = "Failed writing request headers";
    return false;
  }

  if (wavData && wavLen > 0) {
    struct TlsStreamCtx {
      NetworkClientSecure *client;
      bool ok;
    } sctx = {&tlsClient, true};

    auto onB64Chunk = [](const char *chunk, size_t len, void *vctx) {
      TlsStreamCtx *c = (TlsStreamCtx *)vctx;
      if (!c->ok) return;
      if (!writeAllTls(*c->client, (const uint8_t *)chunk, len)) {
        c->ok = false;
      }
    };

    size_t streamed = 0;
    if (!streamWavAsBase64(wavData, wavLen, onB64Chunk, &sctx, &streamed) || !sctx.ok) {
      tlsClient.stop();
      outErr = "Failed streaming audio payload";
      return false;
    }
  }

  if (!writeAllTls(tlsClient, (const uint8_t *)jsonSuffix.c_str(), jsonSuffix.length())) {
    tlsClient.stop();
    outErr = "Failed writing request footer";
    return false;
  }
  tlsClient.flush();
  uint32_t tUpload = millis() - tUploadStart;
  uint32_t tWaitStart = millis();

  // Read HTTP status line
  String statusLine;
  if (!readTlsLine(tlsClient, statusLine, 20000)) {
    tlsClient.stop();
    outErr = "API response timed out";
    return false;
  }
  uint32_t tTtfb = millis() - tWaitStart;
  uint32_t tReadStart = millis();

  int sp1 = statusLine.indexOf(' ');
  if (sp1 > 0) {
    outHttpCode = statusLine.substring(sp1 + 1).toInt();
  }

  bool isChunked   = false;
  long contentLen  = -1;
  String hdrLine;
  while (readTlsLine(tlsClient, hdrLine, 5000)) {
    if (hdrLine.length() == 0) break;
    String lower = hdrLine;
    lower.toLowerCase();
    if (lower.startsWith("transfer-encoding:") && lower.indexOf("chunked") >= 0) {
      isChunked = true;
    } else if (lower.startsWith("content-length:")) {
      contentLen = lower.substring(15).toInt();
    }
  }

  const size_t MAX_RESP_BYTES = 16384;
  outBody.reserve(2048);

  if (isChunked) {
    String sizeLine;
    while (readTlsLine(tlsClient, sizeLine, 10000)) {
      int semi = sizeLine.indexOf(';');
      if (semi >= 0) sizeLine = sizeLine.substring(0, semi);
      sizeLine.trim();
      if (sizeLine.length() == 0) continue;
      size_t chunkSz = (size_t)strtoul(sizeLine.c_str(), nullptr, 16);
      if (chunkSz == 0) break;
      if (!readTlsExact(tlsClient, chunkSz, &outBody, MAX_RESP_BYTES, 10000)) break;
      String crlf;
      readTlsLine(tlsClient, crlf, 2000);
    }
  } else if (contentLen > 0) {
    readTlsExact(tlsClient, (size_t)contentLen, &outBody, MAX_RESP_BYTES, 10000);
  } else {
    uint8_t buf[512];
    uint32_t lastDataMs = millis();
    while (millis() - lastDataMs < 10000UL) {
      int avail = tlsClient.available();
      if (avail > 0) {
        size_t toRead = ((size_t)avail > sizeof(buf)) ? sizeof(buf) : (size_t)avail;
        int n = tlsClient.read(buf, toRead);
        if (n > 0) {
          for (int i = 0; i < n && outBody.length() < MAX_RESP_BYTES; i++) {
            outBody += (char)buf[i];
          }
          lastDataMs = millis();
        }
      } else {
        if (!tlsClient.connected()) break;
        delay(5);
      }
    }
  }

  tlsClient.stop();
  uint32_t tRead = millis() - tReadStart;
  Serial.printf("[API] Timing: TLS=%lums | Upload=%lums | TTFB=%lums | Read=%lums | HTTP=%d | Chunked=%d | Body=%uB\n",
                (unsigned long)tConnect, (unsigned long)tUpload, (unsigned long)tTtfb,
                (unsigned long)tRead, outHttpCode, isChunked ? 1 : 0, (unsigned)outBody.length());
  return true;
}

// ==================== HIGH-LEVEL GEMINI API ==============
String buildGeminiPrefix(bool includeHistory) {
  if (chatTurnCount > 0 && lastChatMs > 0 && (millis() - lastChatMs > CHAT_IDLE_RESET_MS)) {
    clearChatHistory();
  }

  String p;
  p.reserve(768);
  p += "{\"systemInstruction\":{\"parts\":[{\"text\":\"You are a helpful desktop voice assistant. Answer directly in 1 to 3 short, clear plain-text sentences. Do not use Markdown, asterisks, bullet points, or emojis.\"}]},\"contents\":[";

  if (includeHistory) {
    for (size_t i = 0; i < chatTurnCount; i++) {
      p += "{\"role\":\"" + chatHistory[i].role + "\",\"parts\":[{\"text\":\"" + jsonEscape(chatHistory[i].text) + "\"}]},";
    }
  }
  return p;
}

String buildGeminiSuffix() {
  return "],\"generationConfig\":{\"thinkingConfig\":{\"thinkingLevel\":\"MINIMAL\"},\"maxOutputTokens\":1024,\"temperature\":0.7}}";
}

bool parseGeminiHttpResult(int httpCode, const String &body, String &outReply, String &outError) {
  if (httpCode == 200) {
    if (extractGeminiReply(body, outReply)) {
      return true;
    }
    String apiErr = extractGeminiError(body);
    outError = apiErr.length() > 0 ? apiErr : String("Empty reply in JSON");
    return false;
  }

  String apiErr = extractGeminiError(body);
  if (httpCode == 400) {
    outError = "HTTP 400 Bad Request" + (apiErr.length() ? (": " + apiErr) : "");
  } else if (httpCode == 401 || httpCode == 403) {
    outError = "HTTP " + String(httpCode) + (httpCode == 401 ? " Unauthorized" : " Forbidden") +
               (apiErr.length() ? (": " + apiErr) : "");
  } else if (httpCode == 404) {
    outError = "HTTP 404 Model/Endpoint Error" + (apiErr.length() ? (": " + apiErr) : "");
  } else if (httpCode == 429) {
    outError = "HTTP 429 Rate/Quota Limit";
  } else {
    outError = "HTTP " + String(httpCode) + (apiErr.length() ? (": " + apiErr) : "");
  }
  return false;
}

bool askGeminiText(const String &prompt, String &outReply, String &outError) {
  if (savedApiKey.length() == 0) {
    outError = "API key not set";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    outError = "Wi-Fi offline";
    return false;
  }

  String prefix = buildGeminiPrefix(false);
  prefix += "{\"role\":\"user\",\"parts\":[{\"text\":\"" + jsonEscape(prompt) + "\"}]}";
  String suffix = buildGeminiSuffix();

  int httpCode = 0;
  String body, netErr;
  String host = getGeminiHost(savedApiKey);
  String path = getGeminiGeneratePath(savedApiKey, savedChatModel);

  if (!geminiHttpsPost(host, path, savedApiKey, prefix, nullptr, 0, suffix, httpCode, body, netErr)) {
    outError = netErr;
    return false;
  }
  return parseGeminiHttpResult(httpCode, body, outReply, outError);
}

bool askGeminiVoice(const uint8_t *wavData, size_t wavLen, String &outReply, String &outError) {
  if (savedApiKey.length() == 0) {
    outError = "API key not set";
    return false;
  }
  if (WiFi.status() != WL_CONNECTED) {
    outError = "Wi-Fi offline";
    return false;
  }

  String prefix = buildGeminiPrefix(true);
  prefix += "{\"role\":\"user\",\"parts\":[{\"inlineData\":{\"mimeType\":\"audio/wav\",\"data\":\"";

  String suffix = "\"}},{\"text\":\"Listen to the user's audio and reply concisely.\"}]}";
  suffix += buildGeminiSuffix();

  int httpCode = 0;
  String body, netErr;
  String host = getGeminiHost(savedApiKey);
  String path = getGeminiGeneratePath(savedApiKey, savedChatModel);

  if (!geminiHttpsPost(host, path, savedApiKey, prefix, wavData, wavLen, suffix, httpCode, body, netErr)) {
    outError = netErr;
    return false;
  }

  if (parseGeminiHttpResult(httpCode, body, outReply, outError)) {
    appendChatTurn("user", "[Voice question]");
    appendChatTurn("model", outReply);
    return true;
  }
  return false;
}

// ==================== STAGE 3 INTERACTIVE FLOWS ==========
void runGeminiPingTest() {
  Serial.println("\n>>> STAGE 3: Gemini API Text Ping ('t') <<<");
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[API] Error: Wi-Fi is not connected.");
    drawStatusMessage("GEMINI PING", "NO WIFI", "Connect Wi-Fi first");
    delay(1200);
    return;
  }
  if (savedApiKey.length() == 0) {
    Serial.println("[API] Error: Gemini API key is not set.");
    drawStatusMessage("GEMINI PING", "NO API KEY", "Set key in Web UI");
    delay(1200);
    return;
  }

  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS / 2, BRIGHTNESS);
  drawStatusMessage("GEMINI PING", "Sending...", savedChatModel.c_str());

  uint32_t t0 = millis();
  String reply, err;
  bool ok = askGeminiText("Say hello in 5 words.", reply, err);
  uint32_t dt = millis() - t0;

  if (ok) {
    rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
    playTone(659.25f, 80, 12000);
    playTone(880.00f, 100, 12000);
    Serial.printf("[API] OK (%lu ms) | Host: %s | Model: %s\n",
                  (unsigned long)dt, getGeminiHost(savedApiKey).c_str(), savedChatModel.c_str());
    Serial.printf(">>> REPLY: %s\n\n", reply.c_str());
    oledReplyViewer.start(reply, false);
  } else {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.printf("[API] FAIL (%lu ms): %s\n\n", (unsigned long)dt, err.c_str());
    String errPreview = err.length() > 21 ? err.substring(0, 21) : err;
    drawStatusMessage("GEMINI PING ERR", "FAILED", errPreview.c_str());
    delay(2000);
  }
}

void runVoiceToGemini() {
  if (WiFi.status() != WL_CONNECTED) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.println("[API] Cannot send voice: Wi-Fi is offline.");
    drawStatusMessage("OFFLINE", "NO WIFI", "Check router/portal");
    delay(1500);
    return;
  }

  if (savedApiKey.length() == 0) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    String ipHint = "Open http://" + WiFi.localIP().toString();
    Serial.printf("[API] Cannot send voice: API key not set. %s\n", ipHint.c_str());
    drawStatusMessage("API KEY MISSING", "SET KEY", ipHint.c_str());
    delay(1800);
    return;
  }

  if (!wavBuffer || !recBuffer) {
    Serial.println("[API] Audio buffer not allocated.");
    return;
  }

  VoiceCaptureResult res;
  if (!captureVoiceClip(res, false)) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    if (res.abortedTooShort) {
      Serial.printf("[REC] Aborted: too short (%lu ms)\n", (unsigned long)res.durationMs);
      drawStatusMessage("VOICE CAPTURE", "TOO SHORT", "Speak longer");
    } else {
      Serial.printf("[REC] Aborted: no speech (peak=%ld, maxRMS=%ld)\n",
                    (long)res.peakAbs, (long)res.maxFrameRms);
      drawStatusMessage("VOICE CAPTURE", "NO SPEECH", "Try speaking louder");
    }
    delay(1200);
    return;
  }

  uint32_t pcmBytes = (uint32_t)(res.samples * sizeof(int16_t));
  size_t wavBytes   = WAV_HEADER_SIZE + pcmBytes;
  buildWavHeader(wavBuffer, pcmBytes, activeRecSampleRate);

  char sendingLine[28];
  snprintf(sendingLine, sizeof(sendingLine), "Sending %.1fs (%uKB)...",
           res.durationMs / 1000.0f, (unsigned)((wavBytes + 512) / 1024));

  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS / 2, BRIGHTNESS);
  drawStatusMessage("GEMINI AI", "Thinking...", sendingLine);
  Serial.printf("[API] Sending %.1fs WAV (%u B @ %u Hz) to %s (%s)...\n",
                res.durationMs / 1000.0f, (unsigned)wavBytes,
                (unsigned)activeRecSampleRate,
                getGeminiHost(savedApiKey).c_str(),
                savedChatModel.c_str());

  uint32_t t0 = millis();
  String reply, err;
  bool ok = askGeminiVoice(wavBuffer, wavBytes, reply, err);
  uint32_t dt = millis() - t0;

  if (ok) {
    rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
    playTone(659.25f, 80, 12000);
    playTone(880.00f, 100, 12000);

    Serial.println("=============================================");
    Serial.printf(">>> GEMINI REPLY (%lu ms, turn %u/%u):\n",
                  (unsigned long)dt, (unsigned)(chatTurnCount / 2), (unsigned)(MAX_CHAT_TURNS / 2));
    Serial.println(reply);
    Serial.printf("[MEM] Free Heap: %u B | Free PSRAM: %u B\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
    Serial.println("=============================================\n");

    oledReplyViewer.start(reply, false);
  } else {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.printf("[API] ERROR (%lu ms): %s\n", (unsigned long)dt, err.c_str());
    String errPreview = err.length() > 21 ? err.substring(0, 21) : err;
    drawStatusMessage("GEMINI ERROR", "FAILED", errPreview.c_str());
    delay(2500);
  }
}
