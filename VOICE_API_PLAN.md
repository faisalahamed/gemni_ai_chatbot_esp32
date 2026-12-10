# ESP32-S3 Desktop Voice Chatbot — Step-by-Step Plan

Target project: `1_BLINK` (`ESP32-S3 N16R8`, 16 MB Flash, 8 MB OPI PSRAM, ESP32 Arduino Core `4.0.0`)  
Base firmware: [1_BLINK.ino](1_BLINK.ino) · Hardware reference: [BOARD_DETAILS.md](BOARD_DETAILS.md)

---

## Finalized Design Decisions

1. **Best Free Long-Term API Strategy — Single Google AI Studio (Gemini) API Key (`AIza...`)**
   - Uses Google AI Studio's permanent free tier (no credit card or expiring trial required, unlike Google Cloud Speech-to-Text / Cloud TTS) and requires **only one API key**.
   - **Voice Understanding & Chat:** `gemini-2.5-flash` (default) with a Web UI model selector allowing `gemini-2.5-flash-lite` (higher free daily quota, ~1,000 RPD vs ~250–500 RPD) for heavy daily desktop chatting.
   - **Spoken Reply (TTS):** `gemini-2.5-flash-preview-tts` using the same API key, with natural prebuilt voices (`Kore`, `Puck`, `Charon`, `Zephyr`, `Aoede`), a Web UI **"Speak Replies (TTS)"** toggle, and automatic graceful fallback (if TTS returns `HTTP 429` daily limit, the full answer still displays cleanly on the OLED).
   - **Multi-Turn Chatbot Memory:** Stores the last 4–6 conversation turns in PSRAM (with inactivity auto-reset or manual clear) so follow-up questions work naturally.
   - **Zero External Libraries Required:** Uses libraries built into ESP32 Core `4.0.0` (`<NetworkClientSecure.h>` with `useBuiltinCACertBundle()`, `<HTTPClient.h>`, `<Preferences.h>`, `<ESP_I2S.h>`, `<mbedtls/base64.h>`, and `<ESP_SR.h>` in Stage 7).

2. **Trigger Evolution — `BOOT` Button Now → Offline Voice Wake-Word Later**
   - **Stages 0–6:** Short-press `BOOT` (`GPIO 0`) starts recording (up to 5s, press again to stop early). Long-hold `BOOT` (`3s`) stays reserved for opening the Setup Portal (`192.168.4.1`).
   - **Clean Trigger Hook:** Both `BOOT` and the later voice wake-word call the same `onVoiceTrigger()` entry point so Stage 7 plugs in without rewriting Stages 1–6.
   - **Stage 7 (Voice Call Wake-Up):** Offline on-device Wake Word using **`ESP_SR` (WakeNet)** built into ESP32 Core `4.0.0`. Runs 100% locally on the ESP32-S3 N16R8 with **zero API calls** while waiting, then triggers `onVoiceTrigger()` + VAD silence auto-stop when you speak the wake word.

3. **Structured Modular Code Layout (Arduino Sketch Tabs in `1_BLINK/`)**
   All files live inside `c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK\` so Arduino IDE / `arduino-cli` compiles them automatically as tabs:

   | File | Responsibility |
   | :--- | :--- |
   | `1_BLINK.ino` | Slim coordinator: `setup()`, `loop()`, state machine, `onVoiceTrigger()`, Serial commands |
   | `board_config.h` | Pin map, audio/timing constants, feature flags (`MIC_ALWAYS_LISTEN`, `WAKE_WORD_ENABLED`), RGB colors |
   | `storage_portal.h` | NVS `Preferences` (`"wifi_cfg"` + `"api_cfg"`), captive DNS, Web UI HTML & HTTP routes |
   | `audio_io.h` | INMP441 on-demand capture, silence/VAD detection, 44B WAV header + PSRAM Base64, MAX98357A chimes & 16kHz/24kHz TX |
   | `gemini_client.h` | `NetworkClientSecure::useBuiltinCACertBundle()`, Gemini audio-to-text + multi-turn history, Gemini TTS streaming Base64-to-PSRAM decoder |
   | `oled_ui.h` | SH1106G auto-pin init, standby dashboard, recording/thinking/error screens, word-wrapped paged `OledReplyViewer` |
   | `wake_word.h` *(Stage 7)* | Offline `ESP_SR` WakeNet engine (`I2S_RX_TRANSFORM_32_TO_16` on INMP441) firing `onVoiceTrigger()` |

```text
[BOOT Press OR WakeNet "Hi ESP"]
   -> onVoiceTrigger()
   -> Record INMP441 (16kHz PCM in PSRAM, early stop / VAD silence)
   -> Wrap 44B WAV Header + Base64 in PSRAM
   -> HTTPS POST #1 (gemini-2.5-flash / flash-lite)
   -> Show Wrapped Reply on SH1106G OLED immediately
   -> HTTPS POST #2 (gemini-2.5-flash-preview-tts, if enabled)
   -> Decode 24kHz PCM in PSRAM & Speak on MAX98357A
   -> Return to Standby (or resume ESP_SR WakeNet)
```

---

## Stage 0 — Structured Modular Refactor (Baseline Safety Step)

**Goal:** Split the current working [1_BLINK.ino](1_BLINK.ino) into clean modular tabs with **zero behavior change**, and verify everything still compiles and runs identically before adding API code.

### Tasks
- [x] Create `board_config.h` with pin definitions, `SAMPLE_RATE`, `REC_SECONDS`, `MIC_ALWAYS_LISTEN`, `WAKE_WORD_ENABLED`, RGB `COLORS[]`, and shared runtime state declarations.
- [x] Move Wi-Fi NVS (`"wifi_cfg"`), scan/portal HTML builder, DNS server, and `WebServer` routes into `storage_portal.h`.
- [x] Move INMP441 `startMicInput()` / `stopMicInput()` / `readMicSamples16()` and MAX98357A `playTone()` / `playStartupChime()` / `runRecordAndPlaybackTest()` into `audio_io.h`.
- [x] Move I2C OLED auto-scanner (`tryAutoInitOled`), `drawStatusMessage()`, and `drawLiveDashboard()` into `oled_ui.h`.
- [x] Slim `1_BLINK.ino` down to `#include` tabs + `setup()` + `loop()` + `onVoiceTrigger()` stub.

### Stage 0 Verification
- [x] Compile cleanly with `arduino-cli` (zero warnings/errors).
- [x] Flash and confirm Wi-Fi portal, OLED standby dashboard, RGB blink, and Serial `'r'` / `'b'` / `'w'` behave identically to the baseline sketch.

---

## Stage 1 — Web Portal & NVS Storage for Gemini API Key, Model & Voice

**Goal:** Let the user configure, view (masked), update, and clear their Google Gemini API key, chat model, TTS voice, and TTS toggle from the existing web page (`http://192.168.4.1` or `http://<ESP-LAN-IP>/`), persisted permanently in NVS flash.

### Tasks
- [x] Add a separate `Preferences` namespace `"api_cfg"` inside `storage_portal.h` (so clearing Wi-Fi does not erase the API key):
  - `"gemini_key"` (String, trimmed)
  - `"chat_model"` (String: `"gemini-2.5-flash"` default, or `"gemini-2.5-flash-lite"`)
  - `"voice_name"` (String: `"Kore"` default, plus `"Puck"`, `"Charon"`, `"Zephyr"`, `"Aoede"`)
  - `"tts_enabled"` (bool: `true` default)
- [x] Implement `loadApiConfig()`, `saveApiConfig()`, `clearApiConfig()`, and `maskApiKey()` (displays e.g. `AIza...9xQp`).
- [x] Extend `buildPortalHtml()` with a **Gemini Chatbot API** card below the Wi-Fi form:
  - Status badge (`Configured: AIza...xxxx` or `Not set`)
  - Password input `name="apikey"` with show/hide checkbox
  - Chat model selector (`gemini-2.5-flash` vs `gemini-2.5-flash-lite`)
  - Voice selector + `Speak Replies (TTS)` checkbox
  - `Save API Settings` (`POST /save-api`) and `Clear API Key` (`POST /clear-api`) routes in `setupWebServerRoutes()`
- [x] Add `API:SET` / `API:NONE` to the 1-second Serial status log and an OLED prompt if Wi-Fi is online but no API key is saved yet.

### Stage 1 Verification
- [x] Open `http://<ESP-LAN-IP>/` (or `http://192.168.4.1`), save a test API key, model, and voice.
- [x] Press `RST` on the ESP32-S3, reload the webpage, and confirm settings persist with the key masked.
- [x] Test **Clear API Key** and confirm status returns to `Not set`.

---

## Stage 2 — Voice Capture Upgrade, Silence/VAD Check & WAV + Base64 in PSRAM

**Goal:** Upgrade mic recording in `audio_io.h` to capture up to 5 seconds of clean 16 kHz audio on demand, skip empty/accidental taps, wrap with a 44-byte WAV header, and Base64-encode into PSRAM.

### Tasks
- [x] Increase `REC_SECONDS` in `board_config.h` to `5.0f` (`80,000` samples = `160 KB` allocated in PSRAM via `ps_malloc`).
- [x] Upgrade recording in `audio_io.h`:
  - Show live OLED progress (`Listening... 3.2s`) and allow pressing `BOOT` again to stop recording early.
  - Compute RMS/peak energy and sample count; abort cleanly on accidental quick taps (`< 0.4s`) or silence instead of calling the API.
  - Keep a reusable VAD helper (`isSpeechFrame` / trailing-silence counter) ready for hands-free auto-stop in Stage 7.
- [x] Implement `buildWavHeader(uint8_t *hdr44, uint32_t pcmBytes, uint32_t sampleRate)` for standard RIFF/WAVE PCM (`16000 Hz`, `16-bit`, `1` channel).
- [x] Build `[44-byte WAV header + PCM]` in PSRAM and implement `encodeWavToBase64Psram(...)` using `#include <mbedtls/base64.h>` (~215 KB output buffer in PSRAM).
- [x] Keep Serial `'r'` mapped to local mic-to-speaker loopback (`record -> play locally`) for hardware testing.

### Stage 2 Verification
- [x] Trigger a recording, speak a 3–5 second question (and test stopping early with `BOOT`).
- [x] Confirm Serial logs print sample count, WAV byte size (`44 + samples * 2`), Base64 length, `"UklGR..."` (`RIFF`) prefix, peak level, and healthy `ESP.getFreePsram()`.
- [x] Confirm Serial `'r'` still plays back your voice locally on the MAX98357A.

---

## Stage 3 — HTTPS Call 1: Send Voice to Gemini & Receive Text Reply

**Goal:** Create `gemini_client.h` to send the Base64 WAV recording over TLS to Gemini (`gemini-2.5-flash` or `gemini-2.5-flash-lite`), maintain short multi-turn context, parse the reply text, and print it to Serial.

### Tasks
- [x] Create `gemini_client.h` using ESP32 Core `4.0.0`'s built-in root CA store:
  ```cpp
  NetworkClientSecure tlsClient;
  tlsClient.useBuiltinCACertBundle();
  ```
- [x] Build the `generateContent` JSON request in PSRAM:
  - URL: `https://generativelanguage.googleapis.com/v1beta/models/<chat_model>:generateContent`
  - Headers: `x-goog-api-key: <savedApiKey>`, `Content-Type: application/json`
  - `system_instruction`: Instruct Gemini to act as a helpful desktop voice assistant and respond directly in **1–3 short plain-text sentences with no Markdown** (`*`, `#`, bullets).
  - `contents`: Include the last 4–6 text turns (user + model) stored in PSRAM plus the current `inline_data` (`mime_type: "audio/wav"`, `data: <base64>`) turn.
- [x] Set HTTPS timeouts (`20000 ms`), extract `candidates[0].content.parts[0].text`, and unescape JSON sequences (`\n`, `\"`, `\\`, `\uXXXX`).
- [x] Handle HTTP errors clearly (`400`, `401`/`403` invalid key, `429` rate limit, TLS/network failure).
- [x] Add Serial commands: `'t'` (quick text-only `"Say hello in 5 words"` API ping) and `'c'` (clear chat history).

### Stage 3 Verification
- [x] Send `'t'` in Serial Monitor (`115200` baud) → confirm HTTP `200` and printed Gemini greeting.
- [x] Speak a question via `BOOT` and a follow-up question → confirm multi-turn context works and answers print cleanly on Serial.
- [ ] Test an invalid API key → confirm clean `401`/`403` error reporting with no crash.

---

## Stage 4 — Multi-Line Word-Wrapped & Paged OLED Reply Display

**Goal:** Render Gemini's text reply cleanly on the 128×64 SH1106G OLED inside `oled_ui.h`, with automatic word wrapping and paging for longer replies.

### Tasks
- [x] Add an ASCII/CP437 sanitization helper in `oled_ui.h` to map smart quotes, em-dashes, ellipses, and unsupported UTF-8 bytes cleanly for `Adafruit_SH1106G`.
- [x] Implement a non-blocking `OledReplyViewer` for `textSize(1)` (`21` chars/line):
  - Top header (`y=0..10`): `GEMINI (1/2)` + divider line
  - Body (`y=14..48`): `4` word-wrapped lines (breaking on spaces, hard-wrapping only if a word > 21 chars)
  - Footer (`y=54`): page progress / `BOOT: Ask again`
- [x] Auto-advance pages every `~3.5s` (and let a short `BOOT` press exit back to standby or trigger a new question).
- [x] Render the text reply on the OLED **immediately after Call 1 completes**, before Call 2 (TTS) starts.

### Stage 4 Verification
- [x] Test a short 1-page reply (`<= 84` chars) and confirm clean layout and spacing.
- [x] Test a multi-page reply (`2–3` pages) and confirm clean word wrapping and page transitions (`1/3`, `2/3`, `3/3`).

---

## Stage 5 — HTTPS Call 2: Speak Reply via Gemini TTS on MAX98357A

**Goal:** Convert Gemini's text reply to speech via `gemini-3.8-flash-lite-tts` (with `gemini-2.5-flash-preview-tts` fallback) and play it on the MAX98357A while the reply text stays readable on the OLED.

### Tasks
- [x] When `tts_enabled` is `true`, send `POST https://generativelanguage.googleapis.com/v1beta/models/gemini-3.8-flash-lite-tts:generateContent` with `x-goog-api-key` and:
  - `contents[0].parts[0].text`: JSON-escaped reply text
  - `generationConfig.responseModalities`: `["AUDIO"]`
  - `generationConfig.speechConfig.voiceConfig.prebuiltVoiceConfig.voiceName`: saved voice (`"Kore"` default)
- [x] Stream-parse the HTTPS response directly into a PSRAM PCM buffer:
  - Scan incoming stream for `"data": "` (handling HTTP chunked transfer encoding if active) and feed Base64 chunks into `mbedtls_base64_decode()` inside PSRAM—never loading the whole JSON audio payload into internal SRAM.
- [x] Inspect decoded audio bytes:
  - If `"RIFF"` header is present, read sample rate from the 44-byte WAV header and skip the header; otherwise treat as raw **24,000 Hz, 16-bit signed little-endian mono PCM**.
- [x] Play via MAX98357A in `audio_io.h`:
  - Switch TX rate: `i2sSpk.configureTX(ttsSampleRate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)`.
  - Duplicate mono PCM to `[s, s]` stereo frames with fade-in/out and trailing silence, pumping `oledReplyViewer.update()` between 256-frame writes so OLED pages keep advancing while speaking.
  - Restore `i2sSpk.configureTX(SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)` (`16000 Hz`) afterward.
- [x] Graceful fallback: If TTS is disabled in Web UI or returns `HTTP 429` (daily TTS quota reached), skip playback cleanly and keep the reply on the OLED.

### Stage 5 Verification
- [x] Ask a spoken question via `BOOT` → verify OLED shows the answer right after Call 1 and speaker speaks the exact reply at natural pitch/speed.
- [x] Verify chimes/beeps afterward still play at normal 16 kHz pitch.
- [ ] Toggle **Speak Replies (TTS)** off in the Web UI and verify OLED-only mode works cleanly.

---

## Stage 6 — End-to-End Integration, Chatbot UX Polish & Resilience

**Goal:** Unify all states, LED/audio feedback, error handling, and PSRAM cleanup for reliable daily desktop use.

### Tasks
- [x] Standardize RGB LED + audio + OLED state cues:
  - **Red LED** + short high beep: Recording (`SPEAK NOW!`)
  - **Blue/Cyan LED**: Calling Gemini (`THINKING...`)
  - **Green LED**: Speaking & showing reply
  - **Yellow LED** + low tone: Error (`No Wi-Fi`, `Set API Key`, `API Error`)
- [x] Handle offline / missing-key states gracefully when `BOOT` is pressed (`Set API Key at <IP>` on OLED).
- [x] Guarantee PSRAM cleanup on every exit/error path and print `Free Heap / Free PSRAM` after every turn.
- [x] Verify all Serial commands (`'r'`, `'t'`, `'c'`, `'w'`, `'b'`) work cleanly alongside `BOOT`.

### Stage 6 Verification
- [ ] Run 5 back-to-back voice turns over Wi-Fi and confirm `Free Heap` and `Free PSRAM` return to baseline after every turn.
- [ ] Test error paths: Wi-Fi off, API key cleared, silence/short tap, and wrong API key.

---

## Stage 7 — Hands-Free Wake-Word Activation ("Voice Call" to Wake Chatbot)

**Goal:** Let the user wake the desktop chatbot by speaking a wake word (hands-free, no button press required), using offline on-device recognition so zero API quota is spent while listening locally.

### Architecture (`wake_word.h` via Built-In `ESP_SR`)
- Uses **`ESP_SR` (Espressif WakeNet)** included in ESP32 Core `4.0.0`, running 100% locally on the ESP32-S3 N16R8 (`16 MB Flash` + `8 MB OPI PSRAM`).
- **Partition Scheme Requirement:** WakeNet model weights require switching the board partition scheme to **`esp_sr_16`** (`16M Flash` with `ESP_SR` model partition) when compiling/flashing Stage 7.
- **I2S Mic Transform for `ESP_SR`:** INMP441 outputs 32-bit I2S frames; `ESP_SR` expects 16-bit 16 kHz audio, handled natively in `ESP_I2S` via:
  ```cpp
  i2sMic.configureRX(16000, I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO, I2S_RX_TRANSFORM_32_TO_16, I2S_STD_SLOT_LEFT);
  ```

### Tasks
- [x] Create `wake_word.h` wrapping `ESP_SR` (`sr_start` with custom `readMicSamples16` feed callback, supporting both WakeNet9 `"Hi ESP"` and MultiNet7 custom English phrases like `"Hey Jarvis, Jarvis"`).
- [x] Wire `SR_EVENT_WAKEWORD` / `SR_EVENT_COMMAND` to trigger `onVoiceTrigger(true)` (the exact same hook used by `BOOT` short-press, with VAD auto-stop).
- [x] Add clean audio-ownership handoff around each voice turn:
  1. Pause `ESP_SR` on wake word → play short wake chime (`playWakeChime()`) → show `"VOICE RECORDING"`.
  2. Record user's question using **VAD silence auto-stop** (stop automatically after ~1.2s of silence following speech, up to 5s max, or 3.2s no-speech timeout).
  3. Keep `ESP_SR` paused during Gemini API calls and MAX98357A speaker playback (prevents speaker audio from re-triggering the mic!).
  4. Resume `ESP_SR` wake-word listening after a 350ms post-playback cooldown.
- [x] Add **Wake Activation Mode** (`Off` / `"Hi ESP"` / `Custom English Phrase(s)`) + **Custom Wake Phrase(s)** input in the Web Portal (`wake_mode` / `wake_phrases` in `"api_cfg"`) and `WAKE_WORD_ENABLED` build flag.

### Stage 7 Verification
- [ ] Compile and flash with `PartitionScheme=esp_sr_16`.
- [ ] Confirm idle standby consumes **0** Gemini API requests (`Serial` shows `WAKE:LISTENING`).
- [ ] Speak the wake word (e.g. `"Hi ESP"`) → confirm chime plays, question records and auto-stops after you finish speaking, Gemini answers on OLED + speaker, and wake-word listening resumes cleanly afterward.

---

## Build Verification Commands (`arduino-cli`)

Use an isolated `--build-path` so compilation never collides with an open Arduino IDE build cache:

### Stages 0–6 (Standard 16 MB + OPI PSRAM)
```powershell
& "C:\Users\Faisal\AppData\Local\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi --build-path "C:\Users\Faisal\.gemini\antigravity\brain\e439d2bf-3805-46df-9bad-bb37c6795fd8\scratch\build" "c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK"
```

### Stage 7 (With `ESP_SR` WakeNet Model Partition)
```powershell
& "C:\Users\Faisal\AppData\Local\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=esp_sr_16 --build-path "C:\Users\Faisal\.gemini\antigravity\brain\e439d2bf-3805-46df-9bad-bb37c6795fd8\scratch\build_sr" "c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK"
```
