// Engine 2 (audio half): pure DSP on float PCM. No Android code, fully testable on a PC.
// Voice isolation, dereverb, BS.1770 loudness (-14 LUFS), ducking, procedural foley, Doppler/binaural,
// Helmholtz room impulse, beat/pitch/VAD profiling, GCC-PHAT multi-cam sync, SRT captions.
#pragma once
#include <complex>
#include <cstdint>
#include <string>
#include <vector>

namespace oc {

struct Audio {
  int sr = 48000, ch = 1;
  std::vector<float> d;  // interleaved
  size_t frames() const { return ch ? d.size() / ch : 0; }
  double seconds() const { return sr ? (double)frames() / sr : 0; }
};

using cpx = std::complex<float>;
void fft(std::vector<cpx>& a, bool inverse);  // size must be a power of two

Audio toMono(const Audio& a);
Audio resample(const Audio& a, int sr);  // linear / box, good enough for analysis

// ------------------------------------------------------------------ profiling
struct AudioProfile {
  std::vector<float> rmsDb;     // per video frame
  std::vector<float> beatEnv;   // per video frame, 1 on a beat decaying to 0
  std::vector<float> bassEnv;   // 20-90 Hz energy 0..1
  std::vector<float> pitchHz;   // dominant tonal pitch (0 = none)
  std::vector<uint8_t> speech;  // VAD per video frame
  std::vector<double> beats;    // beat times (s)
  double bpm = 0;
  float noiseFloorDb = -90;
  float speechFrac = 0, silenceFrac = 0, beatStrength = 0;
  bool music = false;
  int peaks = 0;
};
AudioProfile profileAudio(const Audio& a, double fps, int nFrames);

// ------------------------------------------------------------------ restoration / mastering
void voiceIsolate(Audio& a, float amount);   // spectral subtraction with a learned noise profile (Wiener floor)
void dereverb(Audio& a, float amount, float t60 = 0.5f);  // late-reverb suppression (Lebart model)
double measureLufs(const Audio& a);          // ITU-R BS.1770-4 integrated loudness, gated
void rumbleFilter(Audio& a, float hz = 75.f);   // zero-phase 4th-order high-pass (spec 207)
float truePeakDb(const Audio& a);                // 4x oversampled peak (spec 184)
void normalizeLufs(Audio& a, double target = -14.0, double ceilingDb = -1.0);  // gain + look-ahead limiter
void duck(Audio& music, const Audio& voice, float depthDb = -12.f);

// ------------------------------------------------------------------ synthesis
void addWhoosh(Audio& a, double t, double dur, float gain, uint32_t seed);
void addImpact(Audio& a, double t, float gain, uint32_t seed);
void addClick(Audio& a, double t, float gain);
// Helmholtz room: impulse response from box dimensions (m) and RT60 (s).
std::vector<float> roomImpulse(int sr, float lx, float ly, float lz, float rt60, uint32_t seed = 7);
void applyReverb(Audio& a, const std::vector<float>& ir, float wet);
// Doppler + binaural: mono source moving; x in [-1,1] (left-right), size 0..1 (bigger = closer), one value per video frame.
Audio dopplerBinaural(const Audio& mono, const std::vector<float>& x, const std::vector<float>& size, double fps);

// ------------------------------------------------------------------ sync
// Returns D (s) such that b(t) ~ a(t - D), i.e. b lags a by D (positive: b started later). confidence 0..1.
double syncOffset(const Audio& a, const Audio& b, double maxSec, float* confidence = nullptr);

// ------------------------------------------------------------------ editing helpers
// Copy [t0,t1) of src into dst with a short fade (crossfade handled by caller via overlap).
void appendSegment(Audio& dst, const Audio& src, double t0, double t1, double fadeSec = 0.010);
void changeSpeed(Audio& a, float speed);  // varispeed resample (pitch follows, the natural slow-mo sound)

// ------------------------------------------------------------------ captions
struct CaptionLine { double t0 = 0, t1 = 0; std::string text; };
std::string toSrt(const std::vector<CaptionLine>& lines);
std::vector<CaptionLine> parseSrt(const std::string& s);
const CaptionLine* captionAt(const std::vector<CaptionLine>& lines, double t, float* progress);
// Offline ASR (Whisper). Real implementation only when built with -DOC_WHISPER and a ggml model file is present.
bool asrAvailable();
bool asrTranscribe(const Audio& a16k, const std::string& modelPath, std::vector<CaptionLine>& out);

}  // namespace oc
