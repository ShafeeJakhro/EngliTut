"""
esp32_server_debug.py — EngliTut DEBUG VERSION
================================================
Same as esp32_server.py but saves the raw received WAV and the
processed 16kHz WAV to your Desktop so you can listen to them
and see exactly what Whisper is hearing.

Run this INSTEAD of esp32_server.py to diagnose the "you" issue:
    python esp32_server_debug.py

After one recording, check your Desktop for:
    debug_raw_received.wav     ← what the ESP32 sent
    debug_processed_16k.wav    ← what Whisper actually hears
Listen to both in Windows Media Player.
"""

import os
import tempfile
import shutil
import numpy as np
import scipy.io.wavfile as wav_io
from flask import Flask, request, Response
from dotenv import load_dotenv

from whisper_transcribe import transcribe_audio
from config import FS

load_dotenv()

app = Flask(__name__)

DESKTOP = os.path.join(os.path.expanduser("~"), "Desktop")

# ============================================================
# Minimal text_to_pcm_bytes — same as production
# ============================================================

def text_to_pcm_bytes(text: str) -> bytes:
    from gtts import gTTS
    from pydub import AudioSegment
    import scipy.signal as sig

    tts = gTTS(text=text, lang="en", slow=False)
    tmp_mp3 = tempfile.mktemp(suffix=".mp3")
    try:
        tts.save(tmp_mp3)
        audio       = AudioSegment.from_mp3(tmp_mp3)
        native_rate = audio.frame_rate
        audio_mono  = audio.set_channels(1).set_sample_width(2)
        samples     = np.frombuffer(audio_mono.raw_data, dtype=np.int16).astype(np.float32)
        nyquist     = native_rate / 2.0
        b, a        = sig.butter(4, 3800.0 / nyquist, btype='low')
        filtered    = sig.lfilter(b, a, samples)
        filtered    = np.clip(filtered, -32768, 32767).astype(np.int16)
        audio_f     = AudioSegment(filtered.tobytes(), frame_rate=native_rate,
                                   sample_width=2, channels=1)
        audio_8bit  = audio_f.set_frame_rate(8000).set_sample_width(1)
        return audio_8bit.raw_data
    finally:
        try: os.remove(tmp_mp3)
        except: pass


def resample_to_16k(audio, orig_rate):
    if orig_rate == 16000:
        return audio
    import scipy.signal as sig
    target_len = int(len(audio) * 16000 / orig_rate)
    return sig.resample(audio, target_len).astype(np.float32)


# ============================================================
# MAIN ENDPOINT
# ============================================================

@app.route("/api/esp32/process", methods=["POST"])
def process_audio():
    mode = request.headers.get("X-Mode", "practice").strip().lower()

    tmp_input     = tempfile.mktemp(suffix=".wav")
    tmp_processed = tempfile.mktemp(suffix=".wav")

    try:
        audio_bytes = request.get_data()
        print(f"\n[DEBUG] Received {len(audio_bytes)} bytes")

        with open(tmp_input, "wb") as f:
            f.write(audio_bytes)

        # Save raw WAV to Desktop
        raw_dest = os.path.join(DESKTOP, "debug_raw_received.wav")
        shutil.copy(tmp_input, raw_dest)
        print(f"[DEBUG] Raw WAV saved → {raw_dest}")
        print(f"[DEBUG] Open it in Windows Media Player and check if your voice is audible")

        # Load and inspect
        sample_rate, audio_data = wav_io.read(tmp_input)
        print(f"[DEBUG] WAV: {sample_rate}Hz, dtype={audio_data.dtype}, shape={audio_data.shape}")
        print(f"[DEBUG] Sample min={audio_data.min()}, max={audio_data.max()}, mean={audio_data.mean():.1f}")

        # Convert to float32
        if audio_data.dtype == np.uint8:
            audio_float = (audio_data.astype(np.float32) - 128.0) / 128.0
        elif audio_data.dtype == np.int16:
            audio_float = audio_data.astype(np.float32) / 32768.0
        else:
            audio_float = audio_data.astype(np.float32)

        print(f"[DEBUG] Float audio — min={audio_float.min():.3f}, max={audio_float.max():.3f}")
        print(f"[DEBUG] RMS level: {np.sqrt(np.mean(audio_float**2)):.4f}  (0.01+ is good, <0.001 is too quiet)")

        # Skip ALL preprocessing — send raw audio straight to Whisper
        # This tells us if the problem is in preprocessing or in the recording itself
        audio_16k = resample_to_16k(audio_float, sample_rate)

        # Normalize only
        max_val = np.max(np.abs(audio_16k)) + 1e-9
        audio_16k_norm = audio_16k / max_val * 0.98

        wav_io.write(tmp_processed, 16000, (audio_16k_norm * 32767).astype(np.int16))

        # Save processed WAV to Desktop
        proc_dest = os.path.join(DESKTOP, "debug_processed_16k.wav")
        shutil.copy(tmp_processed, proc_dest)
        print(f"[DEBUG] Processed WAV saved → {proc_dest}")
        print(f"[DEBUG] This is what Whisper hears — listen to this one carefully")

        # Transcribe with NO preprocessing (just resample + normalize)
        transcript = transcribe_audio(tmp_processed)
        print(f"[DEBUG] Whisper transcript (no preprocessing): '{transcript}'")

        if not transcript or not transcript.strip():
            msg = "I could not understand. Please speak clearly and try again."
        else:
            msg = transcript  # echo back exactly what was heard

        return Response(text_to_pcm_bytes(msg), mimetype="application/octet-stream")

    except Exception as e:
        import traceback
        print(f"[DEBUG] ERROR: {e}")
        traceback.print_exc()
        return Response(text_to_pcm_bytes("Error occurred."),
                        mimetype="application/octet-stream"), 500
    finally:
        for p in (tmp_input, tmp_processed):
            try: os.remove(p)
            except: pass


@app.route("/api/health", methods=["GET"])
def health():
    return {"status": "EngliTut debug server running", "ok": True}


if __name__ == "__main__":
    import socket
    hostname = socket.gethostname()
    try:
        local_ip = socket.gethostbyname(hostname)
    except Exception:
        local_ip = "127.0.0.1"

    print("\n" + "="*55)
    print("   EngliTut — ESP32 DEBUG Server")
    print("="*55)
    print(f"  Local IP : {local_ip}")
    print(f"  Port     : 5000")
    print(f"  Endpoint : http://{local_ip}:5000/api/esp32/process")
    print("")
    print("  After one recording, check your Desktop for:")
    print("    debug_raw_received.wav  ← what ESP32 sent")
    print("    debug_processed_16k.wav ← what Whisper hears")
    print("  Listen to BOTH and report back what you hear.")
    print("="*55 + "\n")

    app.run(host="0.0.0.0", port=5000, debug=False)
