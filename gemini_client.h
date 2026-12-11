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
          } else if (cp >= 0x0080 && cp <= 0x07FF) {
            out += (char)(0xC0 | ((cp >> 6) & 0x1F));
            out += (char)(0x80 | (cp & 0x3F));
          } else if (cp >= 0x0800 && cp <= 0xFFFF) {
            out += (char)(0xE0 | ((cp >> 12) & 0x0F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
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
  tlsClient.setTimeout(28000);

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
  if (!readTlsLine(tlsClient, statusLine, 28000)) {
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
  p += "{\"systemInstruction\":{\"parts\":[{\"text\":\"You are a helpful desktop voice assistant. Reply ONLY in English or Bengali (Bangla script), matching whichever of those two languages the user spoke; never reply in Hindi or any other language, and if unsure, reply in English. Answer directly in 1 to 3 short, clear plain-text sentences. Do not use Markdown, asterisks, bullet points, or emojis. If the user asks to change speaker volume (louder, softer, quieter, or a percentage), prefix your reply with [VOL:+15], [VOL:-15], or [VOL:N] (N from 5 to 100) followed by a short confirmation.\"}]},\"contents\":[";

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

bool askGeminiVoiceModel(const String &modelName, const uint8_t *wavData, size_t wavLen,
                         String &outReply, String &outError) {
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
  String path = getGeminiGeneratePath(savedApiKey, modelName);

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

bool askGeminiVoice(const uint8_t *wavData, size_t wavLen, String &outReply, String &outError) {
  return askGeminiVoiceModel(savedChatModel, wavData, wavLen, outReply, outError);
}

// ==================== GEMINI TTS STREAMING (STAGE 5) =====
inline bool isBase64Char(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=';
}

uint32_t parseRateFromMimeMeta(const String &meta) {
  int rPos = meta.indexOf("rate=");
  if (rPos < 0) return 24000;
  uint32_t r = (uint32_t)meta.substring(rPos + 5).toInt();
  if (r < 8000 || r > 48000) return 24000;
  return r;
}

struct TtsStreamParser {
  enum State { SCAN_DATA, FIND_COLON, FIND_OPEN_QUOTE, DECODE_B64, DONE };

  State state = SCAN_DATA;
  char tail[7] = {0};
  size_t tailLen = 0;

  String metaSnippet;
  char b64Acc[1024];
  size_t b64AccLen = 0;

  uint8_t *pcmBuf = nullptr;
  size_t pcmCap   = 0;
  size_t pcmLen   = 0;
  uint32_t lastUiPumpMs = 0;

  void init(uint8_t *buf, size_t cap) {
    state = SCAN_DATA;
    memset(tail, 0, sizeof(tail));
    tailLen = 0;
    metaSnippet = "";
    metaSnippet.reserve(600);
    b64AccLen = 0;
    pcmBuf = buf;
    pcmCap = cap;
    pcmLen = 0;
    lastUiPumpMs = millis();
  }

  void flushB64() {
    if (b64AccLen == 0 || !pcmBuf) return;
    size_t usable = b64AccLen - (b64AccLen % 4);
    if (usable == 0) {
      b64AccLen = 0;
      return;
    }
    uint8_t tmp[768];
    size_t decodedLen = 0;
    int rc = mbedtls_base64_decode(tmp, sizeof(tmp), &decodedLen,
                                   (const unsigned char *)b64Acc, usable);
    if (rc == 0 && decodedLen > 0 && pcmLen < pcmCap) {
      size_t room = pcmCap - pcmLen;
      size_t take = (decodedLen < room) ? decodedLen : room;
      memcpy(pcmBuf + pcmLen, tmp, take);
      pcmLen += take;
    }
    b64AccLen = 0;
  }

  void feedByte(uint8_t ch) {
    if (state == DONE) return;

    if (state == SCAN_DATA) {
      if (metaSnippet.length() < 600) metaSnippet += (char)ch;
      if (tailLen < 6) {
        tail[tailLen++] = (char)ch;
      } else {
        memmove(tail, tail + 1, 5);
        tail[5] = (char)ch;
      }
      tail[tailLen] = '\0';
      if (tailLen == 6 && strcmp(tail, "\"data\"") == 0) {
        state = FIND_COLON;
      }
      return;
    }

    if (state == FIND_COLON) {
      if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') return;
      if (ch == ':') state = FIND_OPEN_QUOTE;
      else state = SCAN_DATA;
      return;
    }

    if (state == FIND_OPEN_QUOTE) {
      if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') return;
      if (ch == '"') state = DECODE_B64;
      else state = SCAN_DATA;
      return;
    }

    if (state == DECODE_B64) {
      if (ch == '"') {
        flushB64();
        state = DONE;
        return;
      }
      if (isBase64Char((char)ch)) {
        b64Acc[b64AccLen++] = (char)ch;
        if (b64AccLen >= sizeof(b64Acc)) {
          flushB64();
          uint32_t now = millis();
          if (now - lastUiPumpMs >= 100) {
            lastUiPumpMs = now;
            oledReplyViewer.update();
          }
        }
      }
    }
  }

  void feed(const uint8_t *buf, size_t n) {
    for (size_t i = 0; i < n && state != DONE; i++) {
      feedByte(buf[i]);
    }
  }
};

bool readTlsIntoParser(NetworkClientSecure &client, size_t bytesNeeded,
                       TtsStreamParser &parser, uint32_t timeoutMs) {
  uint8_t buf[512];
  size_t remaining = bytesNeeded;
  uint32_t lastDataMs = millis();

  while (remaining > 0 && parser.state != TtsStreamParser::DONE) {
    int avail = client.available();
    if (avail > 0) {
      size_t toRead = remaining;
      if (toRead > sizeof(buf)) toRead = sizeof(buf);
      if (toRead > (size_t)avail) toRead = (size_t)avail;
      int n = client.read(buf, toRead);
      if (n > 0) {
        parser.feed(buf, (size_t)n);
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

bool fetchGeminiTtsPcm(const String &model, const String &text, const String &voiceName,
                       uint8_t *pcmBuf, size_t pcmCap, size_t &outPcmLen,
                       uint32_t &outSampleRate, int &outHttpCode, String &outErr) {
  outPcmLen     = 0;
  outSampleRate = 24000;
  outHttpCode   = 0;
  outErr        = "";

  String host = getGeminiHost(savedApiKey);
  String path = getGeminiGeneratePath(savedApiKey, model);

  String body;
  body.reserve(text.length() + 260);
  body += "{\"contents\":[{\"role\":\"user\",\"parts\":[{\"text\":\"";
  body += jsonEscape(text);
  body += "\"}]}],\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],\"speechConfig\":{\"voiceConfig\":{\"prebuiltVoiceConfig\":{\"voiceName\":\"";
  body += jsonEscape(voiceName);
  body += "\"}}}}}";

  NetworkClientSecure tlsClient;
  tlsClient.useBuiltinCACertBundle();
  tlsClient.setTimeout(25000);

  uint32_t t0 = millis();
  if (!tlsClient.connect(host.c_str(), 443, 15000)) {
    char errBuf[96] = {0};
    tlsClient.lastError(errBuf, sizeof(errBuf));
    outErr = (strlen(errBuf) > 0) ? String(errBuf) : String("TTS TLS connect failed");
    return false;
  }

  String reqHdr;
  reqHdr.reserve(280);
  reqHdr += "POST " + path + " HTTP/1.1\r\n";
  reqHdr += "Host: " + host + "\r\n";
  reqHdr += "x-goog-api-key: " + savedApiKey + "\r\n";
  reqHdr += "Content-Type: application/json\r\n";
  reqHdr += "Content-Length: " + String((unsigned long)body.length()) + "\r\n";
  reqHdr += "Connection: close\r\n\r\n";

  if (!writeAllTls(tlsClient, (const uint8_t *)reqHdr.c_str(), reqHdr.length()) ||
      !writeAllTls(tlsClient, (const uint8_t *)body.c_str(), body.length())) {
    tlsClient.stop();
    outErr = "TTS write failed";
    return false;
  }
  tlsClient.flush();

  String statusLine;
  if (!readTlsLine(tlsClient, statusLine, 25000)) {
    tlsClient.stop();
    outErr = "TTS response timed out";
    return false;
  }

  int sp1 = statusLine.indexOf(' ');
  if (sp1 > 0) outHttpCode = statusLine.substring(sp1 + 1).toInt();

  bool isChunked  = false;
  long contentLen = -1;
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

  if (outHttpCode != 200) {
    String errBody;
    errBody.reserve(1024);
    if (isChunked) {
      String sizeLine;
      while (readTlsLine(tlsClient, sizeLine, 5000)) {
        int semi = sizeLine.indexOf(';');
        if (semi >= 0) sizeLine = sizeLine.substring(0, semi);
        sizeLine.trim();
        size_t chunkSz = (size_t)strtoul(sizeLine.c_str(), nullptr, 16);
        if (chunkSz == 0) break;
        if (!readTlsExact(tlsClient, chunkSz, &errBody, 4096, 5000)) break;
        String crlf;
        readTlsLine(tlsClient, crlf, 1000);
      }
    } else if (contentLen > 0) {
      readTlsExact(tlsClient, (size_t)contentLen, &errBody, 4096, 5000);
    }
    tlsClient.stop();
    String apiErr = extractGeminiError(errBody);
    outErr = "HTTP " + String(outHttpCode) + (apiErr.length() ? (": " + apiErr) : "");
    return false;
  }

  TtsStreamParser *parser = new TtsStreamParser();
  if (!parser) {
    tlsClient.stop();
    outErr = "TTS parser alloc failed";
    return false;
  }
  parser->init(pcmBuf, pcmCap);

  if (isChunked) {
    String sizeLine;
    while (parser->state != TtsStreamParser::DONE && readTlsLine(tlsClient, sizeLine, 12000)) {
      int semi = sizeLine.indexOf(';');
      if (semi >= 0) sizeLine = sizeLine.substring(0, semi);
      sizeLine.trim();
      if (sizeLine.length() == 0) continue;
      size_t chunkSz = (size_t)strtoul(sizeLine.c_str(), nullptr, 16);
      if (chunkSz == 0) break;
      if (!readTlsIntoParser(tlsClient, chunkSz, *parser, 12000)) break;
      String crlf;
      readTlsLine(tlsClient, crlf, 2000);
    }
  } else if (contentLen > 0) {
    readTlsIntoParser(tlsClient, (size_t)contentLen, *parser, 12000);
  } else {
    uint8_t buf[512];
    uint32_t lastDataMs = millis();
    while (parser->state != TtsStreamParser::DONE && (millis() - lastDataMs < 12000UL)) {
      int avail = tlsClient.available();
      if (avail > 0) {
        size_t toRead = ((size_t)avail > sizeof(buf)) ? sizeof(buf) : (size_t)avail;
        int n = tlsClient.read(buf, toRead);
        if (n > 0) {
          parser->feed(buf, (size_t)n);
          lastDataMs = millis();
        }
      } else {
        if (!tlsClient.connected()) break;
        delay(2);
      }
    }
  }

  tlsClient.stop();
  outPcmLen     = parser->pcmLen;
  outSampleRate = parseRateFromMimeMeta(parser->metaSnippet);
  uint32_t dt   = millis() - t0;
  delete parser;

  Serial.printf("[TTS] Streamed (%lums) | Rate:%uHz | Decoded:%u B\n",
                (unsigned long)dt, (unsigned)outSampleRate, (unsigned)outPcmLen);

  if (outPcmLen == 0) {
    outErr = "No audio data in TTS response";
    return false;
  }
  return true;
}

static String truncateGroqTtsInput(const String &text) {
  String t = text;
  t.trim();
  if (t.length() <= 195) return t;
  int cut = 195;
  int sp = t.lastIndexOf(' ', cut);
  if (sp >= 80) cut = sp;
  t = t.substring(0, cut);
  t.trim();
  return t;
}

bool fetchGroqTtsWav(const String &text, uint8_t *pcmBuf, size_t pcmCap,
                      size_t &outPcmLen, int &outHttpCode, String &outErr) {
  outPcmLen   = 0;
  outHttpCode = 0;
  outErr      = "";

  String input = truncateGroqTtsInput(text);
  if (input.length() == 0) {
    outErr = "Empty Groq TTS text";
    return false;
  }

  String body;
  body.reserve(input.length() + 140);
  body += "{\"model\":\"" DEFAULT_GROQ_TTS_MODEL "\",\"voice\":\"" DEFAULT_GROQ_TTS_VOICE "\",\"input\":\"";
  body += jsonEscape(input);
  body += "\",\"response_format\":\"wav\"}";

  NetworkClientSecure tlsClient;
  tlsClient.useBuiltinCACertBundle();
  tlsClient.setTimeout(25000);

  uint32_t t0 = millis();
  if (!tlsClient.connect("api.groq.com", 443, 15000)) {
    char errBuf[96] = {0};
    tlsClient.lastError(errBuf, sizeof(errBuf));
    outErr = (strlen(errBuf) > 0) ? String(errBuf) : String("Groq TLS connect failed");
    return false;
  }

  String reqHdr;
  reqHdr.reserve(300);
  reqHdr += "POST /openai/v1/audio/speech HTTP/1.1\r\n";
  reqHdr += "Host: api.groq.com\r\n";
  reqHdr += "Authorization: Bearer " + savedGroqApiKey + "\r\n";
  reqHdr += "Content-Type: application/json\r\n";
  reqHdr += "Content-Length: " + String((unsigned long)body.length()) + "\r\n";
  reqHdr += "Connection: close\r\n\r\n";

  if (!writeAllTls(tlsClient, (const uint8_t *)reqHdr.c_str(), reqHdr.length()) ||
      !writeAllTls(tlsClient, (const uint8_t *)body.c_str(), body.length())) {
    tlsClient.stop();
    outErr = "Groq TTS write failed";
    return false;
  }
  tlsClient.flush();

  String statusLine;
  if (!readTlsLine(tlsClient, statusLine, 25000)) {
    tlsClient.stop();
    outErr = "Groq TTS timed out";
    return false;
  }

  int sp1 = statusLine.indexOf(' ');
  if (sp1 > 0) outHttpCode = statusLine.substring(sp1 + 1).toInt();

  bool isChunked  = false;
  long contentLen = -1;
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

  if (outHttpCode != 200) {
    String errBody;
    errBody.reserve(1024);
    if (contentLen > 0) {
      readTlsExact(tlsClient, (size_t)contentLen, &errBody, 4096, 5000);
    }
    tlsClient.stop();
    String apiErr = extractGeminiError(errBody);
    outErr = "Groq HTTP " + String(outHttpCode) + (apiErr.length() ? (": " + apiErr) : "");
    return false;
  }

  auto readRawToBuf = [&](size_t maxBytes) -> bool {
    uint8_t buf[1024];
    size_t got = 0;
    uint32_t lastMs = millis();
    while (got < maxBytes && (millis() - lastMs < 12000UL)) {
      int avail = tlsClient.available();
      if (avail <= 0) {
        if (!tlsClient.connected()) break;
        delay(2);
        continue;
      }
      size_t want = maxBytes - got;
      if (want > sizeof(buf)) want = sizeof(buf);
      if ((size_t)avail < want) want = (size_t)avail;
      int n = tlsClient.read(buf, want);
      if (n <= 0) break;
      lastMs = millis();
      size_t space = (outPcmLen < pcmCap) ? (pcmCap - outPcmLen) : 0;
      size_t copyN = ((size_t)n < space) ? (size_t)n : space;
      if (copyN > 0) {
        memcpy(pcmBuf + outPcmLen, buf, copyN);
        outPcmLen += copyN;
      }
      got += (size_t)n;
    }
    return got > 0;
  };

  if (isChunked) {
    String sizeLine;
    while (readTlsLine(tlsClient, sizeLine, 12000)) {
      int semi = sizeLine.indexOf(';');
      if (semi >= 0) sizeLine = sizeLine.substring(0, semi);
      sizeLine.trim();
      size_t chunkSz = (size_t)strtoul(sizeLine.c_str(), nullptr, 16);
      if (chunkSz == 0) break;
      readRawToBuf(chunkSz);
      String crlf;
      readTlsLine(tlsClient, crlf, 2000);
    }
  } else {
    size_t target = (contentLen > 0) ? (size_t)contentLen : pcmCap;
    readRawToBuf(target);
  }
  tlsClient.stop();

  Serial.printf("[TTS] Groq WAV streamed (%lums) | Bytes:%u\n",
                (unsigned long)(millis() - t0), (unsigned)outPcmLen);
  if (outPcmLen <= 44) {
    outErr = "Empty Groq WAV response";
    return false;
  }
  return true;
}

bool speakGeminiReply(const String &replyText, String &outErr) {
  outErr = "";
  if (!spkInitOk || replyText.length() == 0) {
    outErr = "Speaker not ready or empty text";
    return false;
  }

  bool usePsram = psramFound() && (ESP.getFreePsram() > 1500000);
  size_t pcmCap = usePsram ? (1024UL * 1024UL) : (64UL * 1024UL);
  uint8_t *pcmBuf = usePsram ? (uint8_t *)ps_malloc(pcmCap) : (uint8_t *)malloc(pcmCap);
  if (!pcmBuf) {
    outErr = "Out of PSRAM/Heap for TTS buffer";
    return false;
  }

  size_t pcmLen = 0;
  uint32_t sampleRate = 24000;
  int httpCode = 0;
  String usedModel = DEFAULT_TTS_MODEL;

  // Remember 404/429 per boot so subsequent turns skip directly to working fallback
  static bool skipFallback25Tts = false;
  bool ok = false;

  // Commented out gemini-3.8-flash-lite-tts for now (user requested skip)
  /*
  static bool skipPrimaryTts = false;
  if (!skipPrimaryTts) {
    ok = fetchGeminiTtsPcm(usedModel, replyText, savedVoiceName,
                           pcmBuf, pcmCap, pcmLen, sampleRate, httpCode, outErr);
    if (!ok && (httpCode == 404 || httpCode == 429)) {
      skipPrimaryTts = true;
      Serial.printf("[TTS] %s returned %d -> skipping it until reboot.\n",
                    usedModel.c_str(), httpCode);
    }
  }
  */

  if (!ok && !skipFallback25Tts) {
    usedModel = "gemini-2.5-flash-preview-tts";
    ok = fetchGeminiTtsPcm(usedModel, replyText, savedVoiceName,
                           pcmBuf, pcmCap, pcmLen, sampleRate, httpCode, outErr);
    if (!ok && (httpCode == 404 || httpCode == 429)) {
      skipFallback25Tts = true;
      Serial.printf("[TTS] %s returned %d -> skipping it until reboot.\n",
                    usedModel.c_str(), httpCode);
    }
  }

  if (!ok && savedGroqApiKey.length() > 0) {
    if (outErr.length() > 0) {
      Serial.printf("[TTS] Gemini TTS unavailable (%s) -> falling back to Groq Orpheus TTS...\n",
                    outErr.c_str());
    }
    usedModel = "groq:" DEFAULT_GROQ_TTS_MODEL;
    ok = fetchGroqTtsWav(replyText, pcmBuf, pcmCap, pcmLen, httpCode, outErr);
  }

  if (!ok && outErr.length() == 0) {
    outErr = "HTTP 429 Daily TTS quota reached";
  }

  if (!ok) {
    free(pcmBuf);
    return false;
  }

  auto readLe32 = [](const uint8_t *p) -> uint32_t {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  };

  const uint8_t *audioPtr = pcmBuf;
  size_t audioBytes       = pcmLen;
  uint32_t playRate       = sampleRate;

  if (pcmLen >= 44 && memcmp(pcmBuf, "RIFF", 4) == 0 && memcmp(pcmBuf + 8, "WAVE", 4) == 0) {
    uint32_t wavRate = readLe32(pcmBuf + 24);
    if (wavRate >= 8000 && wavRate <= 48000) playRate = wavRate;

    size_t off = 12;
    bool foundData = false;
    while (off + 8 <= pcmLen) {
      uint32_t subSz = readLe32(pcmBuf + off + 4);
      size_t rem = pcmLen - (off + 8);
      if (memcmp(pcmBuf + off, "data", 4) == 0) {
        audioPtr   = pcmBuf + off + 8;
        audioBytes = (subSz <= rem) ? (size_t)subSz : rem;
        foundData  = true;
        break;
      }
      if ((size_t)subSz > rem) break;
      off += 8 + (size_t)subSz + ((size_t)subSz & 1U);
    }
    if (!foundData) {
      audioPtr   = pcmBuf + 44;
      audioBytes = pcmLen - 44;
    }
  }

  Serial.printf("[TTS] Playing %u B (%.1fs @ %u Hz, Vol:%u%%) via %s...\n",
                (unsigned)audioBytes, (audioBytes / 2.0f) / (float)playRate,
                (unsigned)playRate, (unsigned)speakerVolumePct, usedModel.c_str());

  rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
  playTtsPcm16Mono((const int16_t *)audioPtr, audioBytes / 2, playRate);

  free(pcmBuf);
  return true;
}

// ==================== STAGE 3 & 5 INTERACTIVE FLOWS ======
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

// Extensible parser for device-control tags returned by Gemini (e.g. [VOL:+15], [VOL:50])
void applyGeminiDeviceCommands(String &reply) {
  String lower = reply;
  lower.toLowerCase();

  int idx = 0;
  while (true) {
    int start = lower.indexOf("[vol:", idx);
    if (start < 0) break;
    int end = lower.indexOf(']', start);
    if (end < 0) break;

    String val = reply.substring(start + 5, end);
    val.trim();

    if (val.length() > 0) {
      int targetVol = (int)speakerVolumePct;
      if (val[0] == '+' || val[0] == '-') {
        int delta = val.substring(1).toInt();
        if (delta == 0) delta = 15;
        targetVol += (val[0] == '+') ? delta : -delta;
      } else {
        targetVol = val.toInt();
      }
      if (targetVol < 5) targetVol = 5;
      if (targetVol > 100) targetVol = 100;

      saveApiConfig(savedApiKey, savedChatModel, savedVoiceName,
                    savedTtsEnabled, (uint8_t)targetVol);
      Serial.printf("[CMD] Voice command: Speaker volume -> %u%%\n",
                    (unsigned)speakerVolumePct);
    }

    reply.remove(start, (end - start) + 1);
    lower.remove(start, (end - start) + 1);
    idx = start;
  }

  reply.trim();
}

void runVoiceToGemini(bool useVadAutoStop = false) {
  if (WiFi.status() != WL_CONNECTED) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.println("[API] Cannot send voice: Wi-Fi is offline.");
    drawStatusMessage("OFFLINE", "NO WIFI", "Hold BOOT 3s: Cfg");
    delay(1500);
    return;
  }

  if (savedApiKey.length() == 0) {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    String ipHint = "Set at " + WiFi.localIP().toString();
    Serial.printf("[API] Cannot send voice: API key not set. Open http://%s/\n",
                  WiFi.localIP().toString().c_str());
    drawStatusMessage("API KEY MISSING", "SET KEY", ipHint.c_str());
    delay(1800);
    return;
  }

  if (!wavBuffer || !recBuffer) {
    Serial.println("[API] Audio buffer not allocated.");
    return;
  }

  VoiceCaptureResult res;
  if (!captureVoiceClip(res, useVadAutoStop)) {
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
  bool ok = askGeminiVoiceModel(savedChatModel, wavBuffer, wavBytes, reply, err);
  if (!ok && WiFi.status() == WL_CONNECTED) {
    bool retryable = (err.indexOf("timed out") >= 0) ||
                     (err.indexOf("TLS") >= 0) ||
                     (err.indexOf("HTTP 429") >= 0) ||
                     (err.indexOf("HTTP 5") >= 0);
    if (retryable) {
      String retryModel = (savedChatModel != "gemini-3.5-flash-lite")
                            ? String("gemini-3.5-flash-lite")
                            : savedChatModel;
      Serial.printf("[API] Primary failed (%s) -> retrying with %s...\n",
                    err.c_str(), retryModel.c_str());
      drawStatusMessage("GEMINI AI", "Retrying...", retryModel.c_str());
      ok = askGeminiVoiceModel(retryModel, wavBuffer, wavBytes, reply, err);
    }
  }
  uint32_t dt = millis() - t0;

  if (ok) {
    applyGeminiDeviceCommands(reply);
    Serial.println("=============================================");
    Serial.printf(">>> GEMINI REPLY (%lu ms, turn %u/%u):\n",
                  (unsigned long)dt, (unsigned)(chatTurnCount / 2), (unsigned)(MAX_CHAT_TURNS / 2));
    Serial.println(reply);
    Serial.printf("[MEM] Free Heap: %u B | Free PSRAM: %u B\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
    Serial.println("=============================================\n");

    bool willSpeak = (savedTtsEnabled && spkInitOk);
    oledReplyViewer.start(reply, willSpeak);

    if (willSpeak) {
      String ttsErr;
      if (!speakGeminiReply(reply, ttsErr)) {
        if (ttsErr.startsWith("HTTP 429") || ttsErr.startsWith("Groq HTTP 429")) {
          Serial.println("[TTS] All TTS quotas finished (429) — showing reply on OLED.");
          drawStatusMessage("TTS QUOTA", "FINISHED", "Showing text reply");
          delay(1200);
        } else {
          Serial.printf("[TTS] Skipped/Fallback to OLED: %s\n", ttsErr.c_str());
        }
        rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
        playTone(659.25f, 80, 12000);
        playTone(880.00f, 100, 12000);
      }
      oledReplyViewer.setSpeaking(false);
    } else {
      rgbLedWrite(RGB_PIN, 0, BRIGHTNESS, 0);
      playTone(659.25f, 80, 12000);
      playTone(880.00f, 100, 12000);
    }

    totalVoiceTurns++;
    Serial.printf("[MEM] Turn #%lu Done -> FreeHeap:%u B (Min:%u B) | FreePSRAM:%u B\n",
                  (unsigned long)totalVoiceTurns,
                  (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)ESP.getFreePsram());
  } else {
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
    Serial.printf("[API] ERROR (%lu ms): %s\n", (unsigned long)dt, err.c_str());
    if (err.startsWith("HTTP 429")) {
      drawStatusMessage("QUOTA FINISHED", "API LIMIT", "Try again later");
    } else if (err.indexOf("timed out") >= 0) {
      drawStatusMessage("API TIMEOUT", "NO REPLY", "Try again");
    } else if (err.indexOf("TLS") >= 0 || err.indexOf("Wi-Fi") >= 0) {
      drawStatusMessage("NET ERROR", "CHECK WIFI", "Try again");
    } else {
      String errPreview = err.length() > 21 ? err.substring(0, 21) : err;
      drawStatusMessage("GEMINI ERROR", "FAILED", errPreview.c_str());
    }
    delay(2500);
  }
}

void runGeminiTtsTest() {
  Serial.println("\n>>> STAGE 5: Gemini TTS Test ('v') <<<");
  if (WiFi.status() != WL_CONNECTED || savedApiKey.length() == 0) {
    Serial.println("[TTS] Wi-Fi or API key not ready.");
    drawStatusMessage("TTS TEST", "NOT READY", "Check WiFi & API Key");
    delay(1500);
    return;
  }

  String sample = "Hello! Your ESP32 desktop voice assistant is ready.";
  oledReplyViewer.start(sample, true);
  String ttsErr;
  if (!speakGeminiReply(sample, ttsErr)) {
    Serial.printf("[TTS] FAIL: %s\n", ttsErr.c_str());
    rgbLedWrite(RGB_PIN, BRIGHTNESS, BRIGHTNESS, 0);
    playTone(330.0f, 150, 12000);
  }
  oledReplyViewer.setSpeaking(false);
  Serial.printf("[MEM] After TTS -> Free Heap: %u B | Free PSRAM: %u B\n",
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
}
