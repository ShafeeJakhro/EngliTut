# EngliTut — Config
# ==================

# Audio recording settings
FS                    = 16000   # sample rate (Hz) — Whisper works best at 16kHz
DURATION              = 10      # default recording duration (seconds)

# Audio filter settings
# ─────────────────────────────────────────────────────────────
# CRITICAL: HIGHCUT must be strictly below Nyquist (FS/2 = 8000).
# Setting HIGHCUT = 8000 (old value) caused the Butterworth filter
# to produce NaN/garbage, destroying speech before Whisper saw it.
# That is why Whisper was only transcribing "you" instead of full sentences.
# Fixed to 7000 — safely below Nyquist, keeps all speech frequencies.
# ─────────────────────────────────────────────────────────────
LOWCUT                = 80      # removes power-line hum and handling noise
HIGHCUT               = 7000    # was 8000 — fixed: must be < Nyquist (8000)
FILTER_ORDER          = 4       # was 6 — lower order = less phase distortion on short clips
NOISE_SAMPLE_DURATION = 0.3     # was 0.8 — shorter profile safer for 4s ESP32 recordings

# Whisper — handled by Groq API (see whisper_transcribe.py)
WHISPER_LANG          = "en"
WHISPER_TEMPERATURE   = 0.0
