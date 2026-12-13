#!/usr/bin/env python3
"""
Auto-slice & verify voice recordings for microWakeWord training.

Converts input audio (.wav, or .mp3/.m4a/.ogg/.flac if ffmpeg is installed)
to 16 kHz, 16-bit signed PCM, mono WAV clips compatible with ESP32-S3 INMP441
and microWakeWord.

Usage examples:
  # Slice your long wake-phrase recording into positive/parent clips:
  python tools/wake_dataset/slice_and_prep.py --input my_wake.wav --out tools/wake_dataset/positive/parent --prefix parent

  # Slice your child's recording later (Round 2):
  python tools/wake_dataset/slice_and_prep.py --input child_wake.wav --out tools/wake_dataset/positive/child --prefix child

  # Prepare negative audio (background noise / Bangla & English chatter) into 2.0s chunks:
  python tools/wake_dataset/slice_and_prep.py --input room_chatter.wav --out tools/wake_dataset/negative --prefix neg --mode chunk --chunk-sec 2.0

  # Verify all clips in a dataset directory:
  python tools/wake_dataset/slice_and_prep.py --verify tools/wake_dataset
"""

from __future__ import annotations

import argparse
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path
from typing import List, Tuple

TARGET_SR = 16000
TARGET_WIDTH = 2  # 16-bit PCM
TARGET_CHANNELS = 1


def convert_to_16k_mono_wav(src: Path, dst: Path) -> None:
    """Convert any audio file to 16kHz 16-bit mono PCM WAV using ffmpeg."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        raise RuntimeError(
            f"Input '{src.name}' needs conversion to 16 kHz mono 16-bit WAV, "
            "but ffmpeg was not found on PATH. Either install ffmpeg or export "
            "a 16 kHz mono 16-bit PCM WAV directly (e.g. from Audacity)."
        )
    cmd = [
        ffmpeg,
        "-y",
        "-i", str(src),
        "-ac", str(TARGET_CHANNELS),
        "-ar", str(TARGET_SR),
        "-sample_fmt", "s16",
        str(dst),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"ffmpeg conversion failed:\n{res.stderr.strip()}")


def read_wav_samples(path: Path) -> Tuple[int, List[int]]:
    """Read 16-bit mono PCM WAV into a list of int16 samples."""
    with wave.open(str(path), "rb") as wf:
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        sr = wf.getframerate()
        n = wf.getnframes()
        raw = wf.readframes(n)

    if ch != TARGET_CHANNELS or sw != TARGET_WIDTH or sr != TARGET_SR:
        raise ValueError(f"WAV format mismatch ({sr} Hz, {sw*8}-bit, {ch} ch)")

    samples = list(struct.unpack(f"<{len(raw)//2}h", raw))
    return sr, samples


def load_audio_16k(src: Path) -> List[int]:
    """Load audio as 16 kHz mono int16 samples, converting via ffmpeg if needed."""
    if src.suffix.lower() == ".wav":
        try:
            _, samples = read_wav_samples(src)
            return samples
        except ValueError:
            pass  # Fall through to ffmpeg resample

    with tempfile.TemporaryDirectory() as td:
        tmp_wav = Path(td) / "converted.wav"
        convert_to_16k_mono_wav(src, tmp_wav)
        _, samples = read_wav_samples(tmp_wav)
        return samples


def save_wav(path: Path, samples: List[int], sr: int = TARGET_SR) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    clamped = [max(-32768, min(32767, int(s))) for s in samples]
    raw = struct.pack(f"<{len(clamped)}h", *clamped)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(TARGET_CHANNELS)
        wf.setsampwidth(TARGET_WIDTH)
        wf.setframerate(sr)
        wf.writeframes(raw)


def rms(chunk: List[int]) -> float:
    if not chunk:
        return 0.0
    return math.sqrt(sum(s * s for s in chunk) / len(chunk))


def normalize_peak(samples: List[int], target_peak: int = 22000) -> List[int]:
    if not samples:
        return samples
    peak = max(abs(s) for s in samples)
    if peak < 200:
        return samples
    gain = min(target_peak / float(peak), 6.0)
    return [int(round(s * gain)) for s in samples]


def slice_by_silence(
    samples: List[int],
    sr: int,
    rms_thresh: float,
    min_clip_ms: int,
    max_clip_ms: int,
    pad_ms: int,
    hang_ms: int,
) -> List[List[int]]:
    """Split a long recording containing repeated wake phrases separated by pauses."""
    frame_len = int(sr * 0.02)  # 20 ms frame
    hang_frames = max(1, int(hang_ms / 20))
    pad_samples = int(sr * pad_ms / 1000.0)
    min_samples = int(sr * min_clip_ms / 1000.0)
    max_samples = int(sr * max_clip_ms / 1000.0)

    n_frames = len(samples) // frame_len
    if n_frames == 0:
        return []

    clips: List[List[int]] = []
    in_speech = False
    start_sample = 0
    last_loud_frame = 0

    for fi in range(n_frames):
        s0 = fi * frame_len
        s1 = s0 + frame_len
        frame_rms = rms(samples[s0:s1])

        if frame_rms >= rms_thresh:
            if not in_speech:
                in_speech = True
                start_sample = max(0, s0 - pad_samples)
            last_loud_frame = fi
        elif in_speech and (fi - last_loud_frame) >= hang_frames:
            end_sample = min(len(samples), (last_loud_frame + 1) * frame_len + pad_samples)
            seg = samples[start_sample:end_sample]
            if min_samples <= len(seg) <= max_samples:
                clips.append(seg)
            in_speech = False

    if in_speech:
        end_sample = min(len(samples), (last_loud_frame + 1) * frame_len + pad_samples)
        seg = samples[start_sample:end_sample]
        if min_samples <= len(seg) <= max_samples:
            clips.append(seg)

    return clips


def slice_fixed_chunks(samples: List[int], sr: int, chunk_sec: float) -> List[List[int]]:
    chunk_len = int(sr * chunk_sec)
    clips: List[List[int]] = []
    for s0 in range(0, len(samples) - chunk_len + 1, chunk_len):
        clips.append(samples[s0:s0 + chunk_len])
    return clips


def verify_dataset(root: Path) -> int:
    if not root.exists():
        print(f"[ERROR] Directory not found: {root}")
        return 1

    wavs = sorted(root.rglob("*.wav"))
    if not wavs:
        print(f"[WARN] No .wav files found under {root}")
        return 1

    bad = 0
    clipped = 0
    by_folder = {}
    for wp in wavs:
        rel_dir = str(wp.parent.relative_to(root))
        try:
            sr, samples = read_wav_samples(wp)
            dur = len(samples) / float(sr)
            peak = max((abs(s) for s in samples), default=0)
            r = rms(samples)
            if peak >= 32700:
                clipped += 1
            by_folder.setdefault(rel_dir, []).append((dur, r, peak))
        except Exception as exc:
            print(f"  [BAD] {wp}: {exc}")
            bad += 1

    print(f"\n=== Dataset Verification: {root} ===")
    for folder, stats in sorted(by_folder.items()):
        avg_dur = sum(x[0] for x in stats) / len(stats)
        min_dur = min(x[0] for x in stats)
        max_dur = max(x[0] for x in stats)
        avg_rms = sum(x[1] for x in stats) / len(stats)
        print(
            f"  {folder:<24} | clips={len(stats):3d} | "
            f"dur={min_dur:.2f}-{max_dur:.2f}s (avg {avg_dur:.2f}s) | avg_rms={avg_rms:.0f}"
        )
    print(f"Total WAVs: {len(wavs)} | Bad format: {bad} | Near-clipped: {clipped}")
    return 0 if bad == 0 else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="Auto-slice & verify wake-word WAV clips (16 kHz mono 16-bit PCM).")
    parser.add_argument("--input", type=Path, help="Input audio file (.wav, .mp3, .m4a, .ogg, .flac)")
    parser.add_argument("--out", type=Path, help="Output directory for sliced WAV clips")
    parser.add_argument("--prefix", default="clip", help="Filename prefix for exported clips")
    parser.add_argument("--mode", choices=["silence", "chunk"], default="silence", help="Split mode")
    parser.add_argument("--chunk-sec", type=float, default=2.0, help="Chunk length in seconds (--mode chunk)")
    parser.add_argument("--rms-thresh", type=float, default=0.0, help="Silence RMS threshold (0 = auto)")
    parser.add_argument("--min-ms", type=int, default=350, help="Minimum clip duration in ms")
    parser.add_argument("--max-ms", type=int, default=2400, help="Maximum clip duration in ms")
    parser.add_argument("--pad-ms", type=int, default=180, help="Padding kept before/after each clip in ms")
    parser.add_argument("--hang-ms", type=int, default=260, help="Silence duration that ends a clip in ms")
    parser.add_argument("--no-norm", action="store_true", help="Disable peak normalization")
    parser.add_argument("--verify", type=Path, help="Verify all .wav files under this directory")
    args = parser.parse_args()

    if args.verify:
        return verify_dataset(args.verify)

    if not args.input or not args.out:
        parser.error("Provide --input and --out (or use --verify DIR).")

    if not args.input.exists():
        print(f"[ERROR] Input file not found: {args.input}")
        return 1

    print(f"[LOAD] {args.input} ...")
    samples = load_audio_16k(args.input)
    total_sec = len(samples) / float(TARGET_SR)
    print(f"[INFO] Loaded {total_sec:.1f}s ({len(samples)} samples @ {TARGET_SR} Hz)")

    if args.mode == "chunk":
        clips = slice_fixed_chunks(samples, TARGET_SR, args.chunk_sec)
    else:
        thresh = args.rms_thresh
        if thresh <= 0:
            # Auto threshold from 20 ms frame RMS distribution
            frame_len = int(TARGET_SR * 0.02)
            frame_vals = sorted(rms(samples[i:i + frame_len]) for i in range(0, len(samples) - frame_len, frame_len))
            noise_floor = frame_vals[max(0, int(len(frame_vals) * 0.20))]
            speech_p90 = frame_vals[max(0, int(len(frame_vals) * 0.90))]
            thresh = max(350.0, noise_floor * 2.8, speech_p90 * 0.14)
            print(f"[AUTO] noise_floor={noise_floor:.0f}, speech_p90={speech_p90:.0f} -> rms_thresh={thresh:.0f}")
        clips = slice_by_silence(samples, TARGET_SR, thresh, args.min_ms, args.max_ms, args.pad_ms, args.hang_ms)

    if not clips:
        print("[WARN] No clips detected! Try lowering --rms-thresh (e.g. --rms-thresh 250).")
        return 1

    args.out.mkdir(parents=True, exist_ok=True)
    # Append cleanly without overwriting previous clips
    existing = len(list(args.out.glob(f"{args.prefix}_*.wav")))
    for idx, seg in enumerate(clips, start=existing + 1):
        if not args.no_norm and args.mode == "silence":
            seg = normalize_peak(seg)
        out_path = args.out / f"{args.prefix}_{idx:04d}.wav"
        save_wav(out_path, seg, TARGET_SR)

    durs = [len(c) / float(TARGET_SR) for c in clips]
    print(
        f"[DONE] Saved {len(clips)} clips to {args.out} "
        f"(dur {min(durs):.2f}s–{max(durs):.2f}s, avg {sum(durs)/len(durs):.2f}s)"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
