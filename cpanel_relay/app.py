import asyncio
import base64
import os
import re
import threading
import time
from datetime import datetime, timedelta, timezone
from typing import Dict, List, Tuple

import edge_tts
import requests
from flask import Flask, Response, jsonify, request

try:
    from dotenv import load_dotenv
    load_dotenv()
except ImportError:
    pass

app = Flask(__name__)

RELAY_TOKEN = os.getenv("RELAY_TOKEN", "").strip()
ENV_GEMINI_KEY = os.getenv("GEMINI_API_KEY", "").strip()
ENV_GROQ_KEY = os.getenv("GROQ_API_KEY", "").strip()

DEFAULT_CHAT_MODEL = os.getenv("DEFAULT_CHAT_MODEL", "gemini-3.1-flash-lite").strip()
FALLBACK_CHAT_MODEL = os.getenv("FALLBACK_CHAT_MODEL", "gemini-3.5-flash-lite").strip()
WHISPER_MODEL = os.getenv("WHISPER_MODEL", "whisper-large-v3").strip()
GROQ_CHAT_MODEL = os.getenv("GROQ_CHAT_MODEL", "llama-3.3-70b-versatile").strip()
GROQ_FALLBACK_MODELS = [
    m.strip()
    for m in os.getenv(
        "GROQ_FALLBACK_MODELS",
        "llama-3.3-70b-versatile,openai/gpt-oss-20b,qwen/qwen3-32b,llama-3.1-8b-instant",
    ).split(",")
    if m.strip()
]
GEMINI_429_COOLDOWN_SEC = int(os.getenv("GEMINI_429_COOLDOWN_SEC", "600"))

EDGE_VOICE_EN = os.getenv("EDGE_VOICE_EN", "en-US-AndrewNeural").strip()
EDGE_VOICE_BN = os.getenv("EDGE_VOICE_BN", "bn-BD-PradeepNeural").strip()
EDGE_VOICE_STYLE = os.getenv("EDGE_VOICE_STYLE", "hermes").strip().lower()

VOICE_STYLE_PRESETS: Dict[str, Tuple[str, str]] = {
    "normal": ("+0%", "+0Hz"),
    "hermes": ("+8%", "-3Hz"),
    "jarvis": ("-4%", "-8Hz"),
    "ultron": ("-6%", "-16Hz"),
    "robot":  ("-10%", "-24Hz"),
    "cute":   ("+4%", "+12Hz"),
}

MAX_WAV_BYTES = int(os.getenv("MAX_WAV_BYTES", "1048576"))
MAX_CHAT_TURNS = int(os.getenv("MAX_CHAT_TURNS", "6"))
CHAT_IDLE_RESET_SEC = int(os.getenv("CHAT_IDLE_RESET_SEC", "180"))

SYSTEM_INSTRUCTION = (
    "You are a helpful desktop voice assistant. "
    "Reply ONLY in English or Bengali (Bangla script), matching whichever of those two languages the user spoke; "
    "never reply in Hindi or any other language, and if unsure, reply in English. "
    "Answer directly in 1 to 3 short, clear plain-text sentences. "
    "Do not use Markdown, asterisks, bullet points, or emojis. "
    "If the user asks to change speaker volume (louder, softer, quieter, or a percentage), "
    "prefix your reply with [VOL:+15], [VOL:-15], or [VOL:N] (N from 5 to 100) followed by a short confirmation."
)

TZ_OFFSET_HOURS = float(os.getenv("TZ_OFFSET_HOURS", "6"))  # Default UTC+6 (Bangladesh)


def _build_system_instruction() -> str:
    now_local = datetime.now(timezone(timedelta(hours=TZ_OFFSET_HOURS)))
    dt_str = now_local.strftime("%A, %B %d, %Y at %I:%M %p")
    return f"{SYSTEM_INSTRUCTION} Current date and time (UTC{TZ_OFFSET_HOURS:+g}): {dt_str}."

VOL_TAG_RE = re.compile(r"\[vol:[^\]]+\]", re.IGNORECASE)
BENGALI_CHAR_RE = re.compile(r"[\u0980-\u09FF]")

# Per-device in-memory conversation store: {device_id: (last_ts, [{"role": ..., "text": ...}])}
_chat_lock = threading.Lock()
_chat_sessions: Dict[str, Tuple[float, List[Dict[str, str]]]] = {}
_gemini_429_until: Dict[str, float] = {}


def _is_gemini_cooling_down(model_name: str) -> bool:
    with _chat_lock:
        return time.time() < _gemini_429_until.get(model_name, 0.0)


def _mark_gemini_429(model_name: str) -> None:
    with _chat_lock:
        _gemini_429_until[model_name] = time.time() + GEMINI_429_COOLDOWN_SEC


def groq_llama_reply(groq_key: str, device_id: str, user_text: str, clear_history: bool) -> Tuple[int, str, str, str]:
    history = _get_device_history(device_id, clear_history)
    messages = [{"role": "system", "content": _build_system_instruction()}]
    for t in history:
        role = "assistant" if t["role"] == "model" else "user"
        messages.append({"role": role, "content": t["text"]})
    messages.append({"role": "user", "content": user_text})

    url = "https://api.groq.com/openai/v1/chat/completions"
    headers = {
        "Authorization": f"Bearer {groq_key}",
        "Content-Type": "application/json",
    }

    candidates = []
    for m in [GROQ_CHAT_MODEL] + GROQ_FALLBACK_MODELS:
        if m and m not in candidates:
            candidates.append(m)

    last_code, last_err, used = 502, "No Groq chat model succeeded", GROQ_CHAT_MODEL
    for m in candidates:
        used = m
        body = {
            "model": m,
            "messages": messages,
            "max_tokens": 256,
            "temperature": 0.7,
        }
        resp = requests.post(url, headers=headers, json=body, timeout=20)
        if resp.status_code == 200:
            data = resp.json()
            choices = data.get("choices") or []
            if choices:
                reply = ((choices[0].get("message") or {}).get("content") or "").strip()
                if reply:
                    _append_device_history(device_id, user_text, reply)
                    return 200, reply, "", used
            last_code, last_err = 502, "Empty reply text from Groq"
        else:
            last_code, last_err = resp.status_code, resp.text[:300]
            if resp.status_code not in (400, 404, 429, 500, 502, 503):
                break
    return last_code, "", last_err, used


def _b64_utf8(text: str) -> str:
    return base64.b64encode(text.encode("utf-8")).decode("ascii")


def _check_relay_auth(allow_query: bool = False) -> bool:
    if not RELAY_TOKEN:
        return True
    token = request.headers.get("X-Relay-Token", "").strip()
    if not token and allow_query:
        token = request.args.get("token", "").strip()
    return token == RELAY_TOKEN


def _has_bengali(text: str) -> bool:
    return bool(BENGALI_CHAR_RE.search(text or ""))


def _pick_edge_voice(text: str, lang_hint: str = "", voice_en: str = "", voice_bn: str = "") -> str:
    hint = (lang_hint or "").strip().lower()
    if hint == "bn" or _has_bengali(text):
        return (voice_bn or "").strip() or EDGE_VOICE_BN
    return (voice_en or "").strip() or EDGE_VOICE_EN


def _resolve_voice_style(style: str = "") -> Tuple[str, str, str]:
    key = (style or EDGE_VOICE_STYLE or "normal").strip().lower()
    if key not in VOICE_STYLE_PRESETS:
        key = "normal"
    rate, pitch = VOICE_STYLE_PRESETS[key]
    return key, rate, pitch


async def _edge_tts_bytes(text: str, voice: str, rate: str = "+0%", pitch: str = "+0Hz") -> bytes:
    communicate = edge_tts.Communicate(text, voice, rate=rate, pitch=pitch)
    chunks: List[bytes] = []
    async for msg in communicate.stream():
        if msg["type"] == "audio":
            chunks.append(msg["data"])
    return b"".join(chunks)


def synthesize_edge_tts_mp3(text: str, voice: str, style: str = "") -> bytes:
    clean = VOL_TAG_RE.sub("", text or "").strip()
    if not clean:
        return b""

    _, rate, pitch = _resolve_voice_style(style)

    # Run asyncio safely even if WSGI host already has a loop on the current thread
    try:
        asyncio.get_running_loop()
        result: List[bytes] = []
        err_box: List[BaseException] = []

        def _runner() -> None:
            try:
                result.append(asyncio.run(_edge_tts_bytes(clean, voice, rate, pitch)))
            except BaseException as exc:  # noqa: BLE001
                err_box.append(exc)

        t = threading.Thread(target=_runner, daemon=True)
        t.start()
        t.join(timeout=20)
        if err_box:
            raise err_box[0]
        return result[0] if result else b""
    except RuntimeError:
        return asyncio.run(_edge_tts_bytes(clean, voice, rate, pitch))


def groq_whisper_transcribe(wav_bytes: bytes, groq_key: str, lang_hint: str = "") -> Tuple[int, str, str]:
    url = "https://api.groq.com/openai/v1/audio/transcriptions"
    headers = {"Authorization": f"Bearer {groq_key}"}
    files = {"file": ("voice.wav", wav_bytes, "audio/wav")}
    data = {
        "model": WHISPER_MODEL,
        "response_format": "json",
        "prompt": "বাংলা এবং ইংরেজি কথোপকথন। Bengali and English voice assistant.",
    }
    if lang_hint:
        data["language"] = lang_hint

    resp = requests.post(url, headers=headers, files=files, data=data, timeout=22)
    if resp.status_code != 200:
        return resp.status_code, "", resp.text[:300]

    payload = resp.json()
    transcript = (payload.get("text") or "").strip()
    return 200, transcript, ""


def _get_device_history(device_id: str, clear_history: bool) -> List[Dict[str, str]]:
    now = time.time()
    with _chat_lock:
        if clear_history or device_id not in _chat_sessions:
            _chat_sessions[device_id] = (now, [])
            return []
        last_ts, turns = _chat_sessions[device_id]
        if now - last_ts > CHAT_IDLE_RESET_SEC:
            _chat_sessions[device_id] = (now, [])
            return []
        return list(turns)


def _append_device_history(device_id: str, user_text: str, model_text: str) -> None:
    now = time.time()
    with _chat_lock:
        _, turns = _chat_sessions.get(device_id, (now, []))
        turns.append({"role": "user", "text": user_text})
        turns.append({"role": "model", "text": model_text})
        if len(turns) > MAX_CHAT_TURNS:
            turns = turns[-MAX_CHAT_TURNS:]
        _chat_sessions[device_id] = (now, turns)


def _call_gemini_parts(model_name: str, gemini_key: str, history: List[Dict[str, str]], user_parts: List[Dict]) -> Tuple[int, str, str]:
    url = f"https://generativelanguage.googleapis.com/v1beta/models/{model_name}:generateContent"
    headers = {
        "x-goog-api-key": gemini_key,
        "Content-Type": "application/json",
    }

    contents = [
        {"role": t["role"], "parts": [{"text": t["text"]}]}
        for t in history
    ]
    contents.append({"role": "user", "parts": user_parts})

    thinking_cfg = (
        {"thinkingBudget": 0}
        if model_name.startswith("gemini-2.5")
        else {"thinkingLevel": "MINIMAL"}
    )

    body = {
        "systemInstruction": {"parts": [{"text": _build_system_instruction()}]},
        "contents": contents,
        "generationConfig": {
            "thinkingConfig": thinking_cfg,
            "maxOutputTokens": 512,
            "temperature": 0.7,
        },
    }

    resp = requests.post(url, headers=headers, json=body, timeout=24)
    if resp.status_code != 200:
        return resp.status_code, "", resp.text[:300]

    data = resp.json()
    candidates = data.get("candidates") or []
    if not candidates:
        return 502, "", "No candidates in Gemini response"

    parts = (candidates[0].get("content") or {}).get("parts") or []
    texts = [p.get("text", "") for p in parts if not p.get("thought") and p.get("text")]
    reply = "".join(texts).strip()
    if not reply:
        return 502, "", "Empty reply text from Gemini"
    return 200, reply, ""


def gemini_audio_reply(model_name: str, gemini_key: str, device_id: str, wav_bytes: bytes, clear_history: bool) -> Tuple[int, str, str, str]:
    history = _get_device_history(device_id, clear_history)
    primary = model_name or DEFAULT_CHAT_MODEL
    candidates = [primary]
    if FALLBACK_CHAT_MODEL and FALLBACK_CHAT_MODEL != primary:
        candidates.append(FALLBACK_CHAT_MODEL)

    wav_b64 = base64.b64encode(wav_bytes).decode("ascii")
    user_parts = [
        {"inlineData": {"mimeType": "audio/wav", "data": wav_b64}},
        {"text": "Listen to the user's audio and reply concisely."},
    ]

    last_code, last_err, used_model = 429, "All Gemini models in 429 cooldown", primary
    for m in candidates:
        if _is_gemini_cooling_down(m):
            continue
        used_model = m
        code, reply, err = _call_gemini_parts(m, gemini_key, history, user_parts)
        if code == 200:
            _append_device_history(device_id, "[Voice question]", reply)
            return 200, reply, "", used_model
        last_code, last_err = code, err
        if code == 429:
            _mark_gemini_429(m)
        elif code not in (500, 502, 503, 504):
            break
    return last_code, "", last_err, used_model


def gemini_text_reply(model_name: str, gemini_key: str, device_id: str, user_text: str, clear_history: bool) -> Tuple[int, str, str, str]:
    history = _get_device_history(device_id, clear_history)
    used_model = model_name or DEFAULT_CHAT_MODEL

    code, reply, err = _call_gemini_parts(used_model, gemini_key, history, [{"text": user_text}])
    if code in (429, 500, 502, 503, 504) and used_model != FALLBACK_CHAT_MODEL:
        used_model = FALLBACK_CHAT_MODEL
        code, reply, err = _call_gemini_parts(used_model, gemini_key, history, [{"text": user_text}])

    if code == 200:
        _append_device_history(device_id, user_text, reply)
    return code, reply, err, used_model


@app.route("/", methods=["GET"])
@app.route("/health", methods=["GET"])
def health():
    return jsonify({
        "ok": True,
        "service": "esp32-voice-relay",
        "version": "2.0",
        "env_gemini_set": bool(ENV_GEMINI_KEY),
        "env_groq_set": bool(ENV_GROQ_KEY),
        "auth_required": bool(RELAY_TOKEN),
    })


@app.route("/tts-test", methods=["GET"])
def tts_test():
    if not _check_relay_auth(allow_query=True):
        return jsonify({"error": "unauthorized"}), 401

    text = request.args.get("text", "Hello! Your ESP32 cPanel voice relay is working.").strip()
    lang = request.args.get("lang", "").strip()
    voice_en = request.args.get("voice_en", "").strip()
    voice_bn = request.args.get("voice_bn", "").strip()
    req_style = request.args.get("style", "").strip()
    voice = _pick_edge_voice(text, lang, voice_en, voice_bn)
    style_key, _, _ = _resolve_voice_style(req_style)

    try:
        mp3_bytes = synthesize_edge_tts_mp3(text, voice, style_key)
    except Exception as exc:  # noqa: BLE001
        return jsonify({"error": f"edge_tts_failed: {exc}"}), 502

    return Response(
        mp3_bytes,
        status=200,
        mimetype="audio/mpeg",
        headers={
            "Content-Length": str(len(mp3_bytes)),
            "X-Tts-Voice": voice,
            "X-Tts-Style": style_key,
            "X-Reply-B64": _b64_utf8(text),
        },
    )


@app.route("/voice-relay", methods=["POST"])
def voice_relay():
    t_start = time.monotonic()

    if not _check_relay_auth():
        return jsonify({"error": "unauthorized"}), 401

    wav_bytes = request.get_data() or b""
    if len(wav_bytes) < 44 or len(wav_bytes) > MAX_WAV_BYTES:
        return jsonify({"error": "invalid_wav_size", "bytes": len(wav_bytes)}), 400
    if wav_bytes[:4] != b"RIFF" or wav_bytes[8:12] != b"WAVE":
        return jsonify({"error": "invalid_wav_header"}), 400

    groq_key = (request.headers.get("X-Groq-Key") or ENV_GROQ_KEY).strip()
    gemini_key = (request.headers.get("X-Gemini-Key") or ENV_GEMINI_KEY).strip()
    if not gemini_key and not groq_key:
        return jsonify({"error": "missing_api_keys"}), 400

    chat_model = (request.headers.get("X-Chat-Model") or DEFAULT_CHAT_MODEL).strip()
    tts_enabled = request.headers.get("X-Tts-Enabled", "1").strip() != "0"
    device_id = (request.headers.get("X-Device-Id") or "esp32-default").strip()
    clear_history = request.headers.get("X-Clear-History", "0").strip() == "1"
    stt_lang = request.headers.get("X-Stt-Lang", "").strip()

    transcript = ""
    reply_text = ""
    used_model = ""
    stt_ms = 0
    gem_ms = 0
    gem_code = 0
    gem_err = ""

    # Stage V2-6a: Gemini Direct Audio first (best Bangla + English accuracy)
    if gemini_key:
        t1 = time.monotonic()
        try:
            gem_code, reply_text, gem_err, used_model = gemini_audio_reply(
                chat_model, gemini_key, device_id, wav_bytes, clear_history
            )
        except requests.RequestException as exc:
            gem_code, gem_err = 502, f"gemini_network_error: {exc}"
        gem_ms = int((time.monotonic() - t1) * 1000)

    # Stage V2-6b: Automatic Groq Whisper + Llama fallback when Gemini hits 429/unavailable
    if gem_code != 200:
        can_fallback = bool(groq_key) and (not gemini_key or gem_code in (429, 500, 502, 503, 504))
        if not can_fallback:
            return jsonify({"error": "gemini_failed", "status": gem_code, "detail": gem_err}), gem_code if gem_code in (401, 403, 429) else 502

        t0 = time.monotonic()
        try:
            stt_code, transcript, stt_err = groq_whisper_transcribe(wav_bytes, groq_key, stt_lang)
        except requests.RequestException as exc:
            return jsonify({"error": f"stt_network_error: {exc}"}), 502
        stt_ms = int((time.monotonic() - t0) * 1000)

        if stt_code != 200:
            return jsonify({"error": "stt_failed", "status": stt_code, "detail": stt_err}), stt_code if stt_code in (401, 429) else 502
        if not transcript:
            return jsonify({"error": "empty_transcript"}), 422

        t2 = time.monotonic()
        try:
            g_code, reply_text, g_err, groq_used = groq_llama_reply(groq_key, device_id, transcript, clear_history)
        except requests.RequestException as exc:
            return jsonify({"error": f"groq_llm_network_error: {exc}"}), 502
        gem_ms = int((time.monotonic() - t2) * 1000)
        if g_code != 200:
            return jsonify({"error": "groq_llm_failed", "status": g_code, "detail": g_err}), g_code if g_code in (401, 429) else 502
        used_model = f"groq:{groq_used}"

    # 3. Edge TTS MP3
    mp3_bytes = b""
    req_voice_en = request.headers.get("X-Voice-En", "").strip()
    req_voice_bn = request.headers.get("X-Voice-Bn", "").strip()
    req_style = request.headers.get("X-Voice-Style", "").strip()
    voice = _pick_edge_voice(reply_text, "", req_voice_en, req_voice_bn)
    style_key, _, _ = _resolve_voice_style(req_style)
    tts_ms = 0
    if tts_enabled:
        t2 = time.monotonic()
        try:
            mp3_bytes = synthesize_edge_tts_mp3(reply_text, voice, style_key)
        except Exception as exc:  # noqa: BLE001
            # Still return the text reply headers even if Edge TTS fails
            mp3_bytes = b""
            voice = f"error:{exc}"[:64]
        tts_ms = int((time.monotonic() - t2) * 1000)

    total_ms = int((time.monotonic() - t_start) * 1000)
    timing = f"stt={stt_ms}ms,llm={gem_ms}ms,tts={tts_ms}ms,total={total_ms}ms"

    return Response(
        mp3_bytes,
        status=200,
        mimetype="audio/mpeg",
        headers={
            "Content-Length": str(len(mp3_bytes)),
            "X-Transcript-B64": _b64_utf8(transcript),
            "X-Reply-B64": _b64_utf8(reply_text),
            "X-Chat-Model-Used": used_model,
            "X-Tts-Voice": voice,
            "X-Tts-Style": style_key,
            "X-Relay-Timing": timing,
        },
    )


if __name__ == "__main__":
    app.run(host="0.0.0.0", port=5000, debug=True)
