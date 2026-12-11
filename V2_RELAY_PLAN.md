# ESP32-S3 Desktop Voice Chatbot V2 — cPanel Relay Step-by-Step Plan

Target project: `1_BLINK` (`ESP32-S3 N16R8`, 16 MB Flash, 8 MB OPI PSRAM, ESP32 Arduino Core `4.0.0`, `PartitionScheme=esp_sr_16`) + cPanel Python Flask Relay (`Passenger WSGI`)  
V1 baseline plan: [VOICE_API_PLAN.md](VOICE_API_PLAN.md) · Hardware reference: [BOARD_DETAILS.md](BOARD_DETAILS.md)

---

## Finalized V2 Design Decisions

1. **Preserve Working V1 Subsystems Untouched:**
   - **`wake_word.h`**: Keep `"Hey Jarvis, Jarvis, Hi ESP, Hi E S P"` (`ESP_SR` MultiNet7 + WakeNet9), VAD silence auto-stop, and post-speak cooldown exactly as-is.
   - **`storage_portal.h`**: Keep existing Wi-Fi NVS (`"wifi_cfg"`), Gemini/Groq API keys, model/voice/volume/wake-word settings, and `BOOT` 3-second Config Mode (`192.168.4.1`) intact.
   - **`audio_io.h` & `oled_ui.h`**: Keep INMP441 capture, MAX98357A speaker volume curve (`5%–100%`), Banglish transliteration, and paged `OledReplyViewer` intact.

2. **API Key & Backend Strategy:**
   - **Key Forwarding + `.env` Fallback:** ESP32 forwards `X-Gemini-Key` and `X-Groq-Key` from the Web Portal over HTTPS, and cPanel falls back to its `.env` values when headers are omitted.
   - **Dual Backend Mode Toggle:** Keep **V1 Direct (`Gemini + Groq TTS`)** as a selectable option in the Web Portal alongside **V2 cPanel Relay**, persisted in `"api_cfg"` (`"backend_mode"`).

3. **Zero External ESP32 MP3 Libraries:**
   - Uses **`libhelix-mp3`** (`chmorgan__esp-libhelix-mp3`, `#include <mp3dec.h>`), which is already pre-compiled and linked in ESP32 Arduino Core `4.0.0` (`esp32s3-libs`).

4. **Default Edge TTS Voices (Auto Language Detection):**
   - Bengali Unicode (`\u0980–\u09FF`) in Gemini's reply → **`bn-BD-NabanitaNeural`**
   - English / ASCII → **`en-US-AriaNeural`**

5. **Single Round-Trip HTTP Protocol (`POST /voice-relay`):**
   - **ESP32 → cPanel Request:**
     - `Content-Type: audio/wav` with raw 16 kHz mono WAV binary body (up to `~256 KB` for `8.0s` — no Base64 upload overhead)
     - Headers: `X-Relay-Token`, `X-Gemini-Key`, `X-Groq-Key`, `X-Chat-Model`, `X-Tts-Enabled`, `X-Device-Id`, `X-Clear-History`
   - **cPanel → ESP32 Response:**
     - `200 OK`, `Content-Type: audio/mpeg`
     - Headers: `X-Transcript-B64` (UTF-8 Base64), `X-Reply-B64` (UTF-8 Base64, including any `[VOL:...]` tag), `X-Tts-Voice`, `X-Relay-Timing`
     - Body: Edge TTS MP3 stream (`~15–30 KB` typical; empty body if `X-Tts-Enabled: 0`)

---

## End-to-End V2 Flow

```text
[Wake Word ("Jarvis" / "Hi ESP") OR Short BOOT Press]
   -> onVoiceTrigger()
   -> Record INMP441 (16kHz mono PCM in PSRAM, 8.0s max / VAD 1.2s silence auto-stop)
   -> Wrap 44B WAV Header in PSRAM (raw binary, no Base64)
   -> HTTPS POST https://<cpanel-domain>/voice-relay
        |-> cPanel -> Groq Whisper (whisper-large-v3-turbo) -> Transcript (<1s, 0 cPanel CPU)
        |-> cPanel -> Gemini Text (generateContent + per-device chat memory) -> Reply text
        |-> cPanel -> Edge TTS (en-US-AriaNeural or bn-BD-NabanitaNeural) -> MP3 bytes
   <- HTTP 200 (Headers: X-Transcript-B64, X-Reply-B64 | Body: MP3)
   -> Decode X-Reply-B64 immediately -> applyGeminiDeviceCommands() ([VOL:...])
   -> Show Wrapped Reply on SH1106G OLED immediately
   -> Decode MP3 via built-in libhelix-mp3 -> MAX98357A speaker (pumping OLED pages)
   -> 350ms cooldown -> Resume ESP_SR Wake Word
```

### Modular File Map (Additions for V2)

| File | Role |
| :--- | :--- |
| `cpanel_relay/app.py` | Flask relay: `/health`, `/tts-test`, `/voice-relay` (Groq Whisper → Gemini Text → Edge TTS MP3) |
| `cpanel_relay/passenger_wsgi.py` | cPanel Phusion Passenger WSGI entry point |
| `cpanel_relay/requirements.txt` | `flask`, `requests`, `edge-tts`, `python-dotenv` |
| `cpanel_relay/.env.example` | Template for `RELAY_TOKEN`, `GEMINI_API_KEY`, `GROQ_API_KEY`, voices, timeouts |
| `cpanel_relay/README_CPANEL.md` | Exact cPanel **Setup Python App** deployment & troubleshooting steps |
| `mp3_player.h` *(ESP32)* | Built-in `libhelix-mp3` (`<mp3dec.h>`) PSRAM/stream decoder → `i2sSpk` with `applySpeakerVolume()` |
| `relay_client.h` *(ESP32)* | HTTPS client for `POST /voice-relay` + `GET /tts-test`, Base64 header parser, `[VOL:...]` hook |

---

## Stage V2-0 — Plan & Project Skeleton

**Goal:** Lock in the V2 plan and verify the existing V1 firmware compiles cleanly before starting V2 changes.

### Tasks
- [x] Create [V2_RELAY_PLAN.md](V2_RELAY_PLAN.md) with finalized V2 architecture and per-stage checklist.
- [x] Create `cpanel_relay/` folder structure alongside the sketch.

### Stage V2-0 Verification
- [x] Confirm V1 sketch still compiles cleanly with `arduino-cli` (`PartitionScheme=esp_sr_16`).

---

## Stage V2-1 — cPanel Python Relay (`cpanel_relay/`)

**Goal:** Build and deploy the lightweight cPanel Python Flask service that orchestrates **Groq Whisper → Gemini Text → Edge TTS MP3** with zero local ML models on cPanel.

### Tasks
- [x] Create `cpanel_relay/requirements.txt`:
  - `flask`, `requests`, `edge-tts`, `python-dotenv`
- [x] Create `cpanel_relay/passenger_wsgi.py` exposing `application` from `app.py` for cPanel's **Setup Python App**.
- [x] Create `cpanel_relay/app.py` with:
  - **Shared-secret auth (`X-Relay-Token`)** comparing against `RELAY_TOKEN` env var (optional if unset, strongly recommended in production).
  - **`GET /health`:** Returns JSON `{ "ok": true, "service": "esp32-voice-relay", "version": "2.0" }`.
  - **`GET /tts-test`:** Generates a short sample Edge TTS MP3 (`?text=...&lang=en|bn`) and returns `Content-Type: audio/mpeg` for ESP32 MP3 playback testing before full voice integration.
  - **`POST /voice-relay`:**
    1. Validate raw WAV body (`RIFF...WAVE`, non-empty, size cap e.g. 1 MB).
    2. Forward WAV to `https://api.groq.com/openai/v1/audio/transcriptions` (`model=whisper-large-v3-turbo`, `response_format=json`). If transcript is empty/noise, return `422` (`{"error":"empty_transcript"}`).
    3. Maintain lightweight in-memory per-device multi-turn chat history (`MAX_CHAT_TURNS = 6`, 3-minute idle auto-reset, honors `X-Clear-History: 1`).
    4. Call Gemini Text-only `https://generativelanguage.googleapis.com/v1beta/models/<chat_model>:generateContent` with the exact English/Bengali `systemInstruction` and `[VOL:...]` rules.
    5. Auto-pick Edge TTS voice (`bn-BD-NabanitaNeural` if Bengali characters detected, else `en-US-AriaNeural`), run `edge_tts.Communicate(clean_text, voice)` via `asyncio.run(...)` collecting MP3 chunks in memory (`no ffmpeg` needed).
    6. Strip any `[VOL:...]` tag before sending text to Edge TTS, while keeping it in `X-Reply-B64` so ESP32 executes `[VOL:...]` locally.
    7. Return `200 OK` with `X-Transcript-B64`, `X-Reply-B64`, `X-Tts-Voice`, `X-Relay-Timing`, and raw MP3 body.
- [x] Create `cpanel_relay/.env.example` and `cpanel_relay/README_CPANEL.md` (step-by-step cPanel Python App setup, installing packages, setting `.env`, and restarting Passenger).

### Stage V2-1 Verification
- [ ] Deploy `cpanel_relay/` to cPanel and open `https://<your-domain>/health` → confirm HTTP `200` JSON.
- [ ] Test `GET https://<your-domain>/tts-test` in browser or `curl` → confirm playable MP3 downloads cleanly.
- [ ] Test `POST https://<your-domain>/voice-relay` from Windows PowerShell/Postman with a short `.wav` file → confirm `X-Transcript-B64`, `X-Reply-B64` headers and playable MP3 body (`Content-Type: audio/mpeg`).

---

## Stage V2-2 — ESP32 Built-In MP3 Decoder (`mp3_player.h`)

**Goal:** Play Edge TTS MP3 audio on the MAX98357A speaker using ESP32 Core `4.0.0`'s built-in `libhelix-mp3` (`<mp3dec.h>`) with zero third-party library installs.

### Tasks
- [x] Create `mp3_player.h`:
  - `#include <mp3dec.h>` and allocate PSRAM MP3 input buffer (`256 KB`–`512 KB`) + small PCM frame buffer (`2304` `int16_t` samples).
  - Implement `playMp3Buffer(const uint8_t *mp3Data, size_t mp3Len)`:
    - Skip optional ID3v2 header (`ID3`) if present.
    - Call `MP3InitDecoder()`, loop `MP3FindSyncWord()` + `MP3Decode()` frame-by-frame.
    - Configure `i2sSpk.configureTX(frameInfo.samprate, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)` once sample rate is detected (`24000 Hz` for Edge TTS).
    - Apply `applySpeakerVolume()` (same 50/50 audio-taper curve from `audio_io.h`), upmix mono → stereo (`[s, s]`), pump `oledReplyViewer.update()` + `yield()` during playback.
    - Always call `MP3FreeDecoder()`, flush silence, and restore `i2sSpk.configureTX(SAMPLE_RATE, ...)` (`16000 Hz`) on every exit path.
- [x] Add a temporary/diagnostic fetch helper `runRelayTtsTest()` (Serial `'p'`) to download `GET <relay_base>/tts-test` and call `playMp3Buffer()`.

### Stage V2-2 Verification
- [x] Compile cleanly with `arduino-cli` (`PartitionScheme=esp_sr_16`) with zero external MP3 library installs.
- [x] Press `'p'` in Serial Monitor → confirm ESP32 downloads `/tts-test` MP3 from cPanel and plays crisp voice through MAX98357A at the configured volume, and chimes (`'b'`) remain at normal pitch afterward.

---

## Stage V2-3 — Web Portal & NVS Config for Relay (`board_config.h`, `storage_portal.h`)

**Goal:** Add V2 Relay configuration to the existing Web Setup Page (`http://<IP>/` and `192.168.4.1`) without disturbing Wi-Fi, Gemini/Groq keys, Volume, or Wake Word settings.

### Tasks
- [x] Update `board_config.h`:
  - Add `enum BackendMode : uint8_t { BACKEND_V1_DIRECT = 0, BACKEND_V2_RELAY = 1 };`
  - Add defaults (`#define DEFAULT_BACKEND_MODE BACKEND_V2_RELAY`, `#define DEFAULT_RELAY_URL ""`) and runtime globals (`savedBackendMode`, `savedRelayUrl`, `savedRelayToken`).
- [x] Update `storage_portal.h`:
  - Persist `"backend_mode"`, `"relay_url"`, `"relay_token"` inside NVS namespace `"api_cfg"`.
  - Add Web Portal fields under a **Backend Mode (V1 Direct vs V2 cPanel Relay)** section:
    - Selector: `V2 cPanel Relay (Groq Whisper + Gemini + Edge TTS)` vs `V1 Direct (ESP32 -> Gemini + Groq TTS)`
    - Input: `cPanel Relay URL` (e.g., `https://yourdomain.com/voice-relay`)
    - Password input: `Relay Secret Token` (optional `X-Relay-Token` matching cPanel `.env`, masked once saved)
  - Expose `"backendMode"`, `"relayUrl"`, `"relayTokenSet"` in `/api/status` and `buildPortalHtml()`.

### Stage V2-3 Verification
- [ ] Compile cleanly with `arduino-cli`.
- [ ] Open `http://<IP>/`, select `V2 cPanel Relay`, save your cPanel `/voice-relay` URL and token, reboot, reload page, and confirm values persist cleanly.
- [ ] Switch back to `V1 Direct` and verify V1 still works on demand.

---

## Stage V2-4 — ESP32 Relay Client (`relay_client.h`) & `onVoiceTrigger()` Integration

**Goal:** Send raw INMP441 WAV clips to `POST /voice-relay`, display Gemini's reply on OLED immediately, execute `[VOL:...]` commands, and speak the Edge TTS MP3 reply while keeping `wake_word.h` untouched.

### Tasks
- [x] Create `relay_client.h`:
  - Derive `/tts-test` and `/health` base URLs cleanly from `savedRelayUrl`.
  - Implement `callVoiceRelay(const uint8_t *wavData, size_t wavLen, ...)`:
    - Open TLS connection (`NetworkClientSecure::useBuiltinCACertBundle()`, 28s timeout) to `savedRelayUrl` host/port (`443` or `80` if local test).
    - Stream raw binary `wavBuffer` (`wavBytes`) directly (no PSRAM Base64 encoding needed for upload!).
    - Parse HTTP response headers (`X-Reply-B64`, `X-Transcript-B64`, `X-Tts-Voice`, `X-Relay-Timing`, `Content-Length`, `Transfer-Encoding`).
    - Decode `X-Reply-B64` via `mbedtls_base64_decode()`, run `applyGeminiDeviceCommands(reply)` (`[VOL:...]`), and print `[TRANSCRIPT]` + `[RELAY REPLY]` to Serial.
    - Start `oledReplyViewer.start(reply, willSpeak)` **immediately** before downloading/playing the MP3 body.
    - Read MP3 body (handling both `Content-Length` and `chunked`) into PSRAM buffer (`max 512 KB`), call `playMp3Buffer()`, and free PSRAM buffer cleanly on all paths.
  - Implement `runVoiceToRelay(bool useVadAutoStop)`.
- [x] Update `1_BLINK.ino`:
  - Include `"mp3_player.h"` and `"relay_client.h"`.
  - In `onVoiceTrigger(bool useVadAutoStop)`: route to `runVoiceToRelay(useVadAutoStop)` when `savedBackendMode == BACKEND_V2_RELAY`, else `runVoiceToGemini(useVadAutoStop)`.
  - Hook `'p'` in Serial Monitor to `runRelayTtsTest()`, and show `MODE:V2-RELAY` / `MODE:V1-DIRECT` in `'h'` and `'s'`.

### Stage V2-4 Verification
- [ ] Say **"Jarvis"** (or **"Hi ESP"**) → ask an **English** question → verify transcript + Gemini reply print on Serial, reply displays on OLED immediately, Edge TTS `AriaNeural` speaks clearly, and `[WAKE] Resumed` activates afterward.
- [ ] Say **"Jarvis"** → ask a **Bangla** question → verify Banglish displays on OLED and `bn-BD-NabanitaNeural` speaks natural Bengali.
- [ ] Say **"Jarvis"** → *"Set speaker volume to 50 percent"* → verify `[VOL:50]` updates NVS volume before Edge TTS speaks confirmation.

---

## Stage V2-5 — Resilience, Error Protection & Full Verification

**Goal:** Make V2 rock-solid against timeouts, blank audio, cPanel/API rate limits, and multi-turn memory pressure.

### Tasks
- [x] Add automatic retry once on transient TLS/timeout (`RELAY RETRY`) and clear OLED error states (`RELAY OFFLINE`, `NO SPEECH (422)`, `QUOTA FINISHED (429)`, `RELAY ERR <code>`).
- [x] Optionally allow auto-fallback to V1 Direct if `savedRelayUrl` fails twice and `savedApiKey` is present (logged clearly on Serial).
- [x] Check PSRAM and internal Heap cleanup across all error returns (`FreeHeap`, `MinFreeHeap`, `FreePSRAM`).
- [x] Sync `X-Clear-History: 1` header when Serial `'c'` (clear chat memory) is pressed in V2 mode.

### Stage V2-5 Verification
- [ ] Run **5 back-to-back voice turns** (mixing English, Bangla, and `"increase volume"`) and confirm `FreeHeap` and `FreePSRAM` return to baseline after every turn.
- [ ] Test edge cases: wrong relay token (`401/403`), silence (`422`), unreachable URL, and `Speak Replies (TTS)` toggled OFF.
- [ ] Confirm `wake_word.h` and `BOOT` 3s Config Mode continue working seamlessly in both V2 and V1 modes.

---

## Stage V2-6 — Hybrid Bangla-First Pipeline on cPanel (Gemini Audio First → Groq Auto-Fallback)

**Goal:** Fix Bangla voice accuracy and reduce latency by sending WAV audio directly to Gemini first (`~500` RPD), then automatically falling back to Groq (`Whisper + Llama`) if Gemini returns `429` — all inside `cpanel_relay/app.py` (**zero ESP32 reflash needed**).

### Stage V2-6a — Gemini Direct Audio + Edge TTS (Primary Path)
- [x] Add `gemini_audio_reply(...)` in `cpanel_relay/app.py` to send Base64 `audio/wav` (`inlineData`) + per-device chat history directly to `gemini-3.1-flash-lite` (retrying `gemini-3.5-flash-lite` on `429`/`5xx`).
- [x] Keep `X-Reply-B64`, `[VOL:...]` tag support, and Edge TTS (`bn-BD-NabanitaNeural` / `en-US-AriaNeural`).
- [ ] **Test V2-6a:** Upload `app.py` to cPanel, Restart, ask a **Bangla** and **English** question via `"Jarvis"` → verify faster response, accurate Bangla reply, and `X-Chat-Model-Used: gemini-...` in Serial Monitor.

### Stage V2-6b — Automatic Groq Fallback (`429` / Gemini Exhausted)
- [x] Add `groq_llama_reply(...)` (`llama-3.1-8b-instant` via `https://api.groq.com/openai/v1/chat/completions`) using the same `SYSTEM_INSTRUCTION` and per-device chat history.
- [x] In `POST /voice-relay`, when Gemini returns `429` (or fails and `GROQ_API_KEY` is present), automatically run:
  `Groq Whisper (whisper-large-v3) → Groq Llama (llama-3.1-8b-instant) → Edge TTS MP3`.
- [x] Cache Gemini `429` cooldown on cPanel (e.g. `10 min` or configurable) so subsequent turns skip straight to Groq without wasting time retrying exhausted Gemini.
- [ ] **Test V2-6b:** Simulate Gemini `429` (or test with a `429`-exhausted model) → verify Serial logs `[RELAY]` switching seamlessly to `groq:llama-3.1-8b-instant` and speaker still replies via Edge TTS.

### Stage V2-6c — Speaker Volume Leveling (Optional, if Audio Still Fluctuates)
- [ ] Check hardware wiring first: MAX98357A `VIN -> 5V` and `Vol <= 50%`.
- [ ] If Edge TTS soft/loud syllables still vary, add a lightweight software RMS/peak leveler in `mp3_player.h` so quiet and loud words play at an even volume.

---

## Build Verification Command (`arduino-cli`)

```powershell
& "C:\Users\Faisal\AppData\Local\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=esp_sr_16 --build-path "C:\Users\Faisal\.gemini\antigravity\brain\e439d2bf-3805-46df-9bad-bb37c6795fd8\scratch\build_sr" "c:\Users\Faisal\OneDrive\Documents\Arduino\ESP32s3\1_BLINK"
```
