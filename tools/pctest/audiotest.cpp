#include <cstdio>
#include <cstdlib>
#include <random>
#include "../../app/src/main/cpp/audio.h"
using namespace oc;
static std::mt19937 rng(5);
static float gauss() { static std::normal_distribution<float> d(0, 1); return d(rng); }
// speech-like: harmonic bursts (syllables) with formant-ish envelope, silence between
static Audio speech(double sec, int sr, float level) {
  Audio a; a.sr = sr; a.d.assign((size_t)(sec * sr), 0.f);
  double t = 0.3;
  while (t < sec - 0.5) { const double dur = 0.25 + 0.2 * (rng() % 100) / 100.0, f0 = 110 + (rng() % 90);
    for (size_t i = (size_t)(t * sr); i < (size_t)((t + dur) * sr) && i < a.d.size(); i++) { const double u = (double)(i - (size_t)(t * sr)) / (dur * sr), env = std::sin(3.14159 * u);
      double s = 0; for (int h = 1; h < 12; h++) s += std::sin(2 * 3.14159265 * f0 * h * i / sr) / h * std::exp(-0.25 * (h - 3) * (h - 3) * 0.1); a.d[i] = (float)(s * env * level); }
    t += dur + 0.15 + 0.5 * (rng() % 100) / 100.0; }
  return a;
}
static void wr(const Audio& a, const char* fn) { FILE* f = fopen(fn, "wb"); fwrite(a.d.data(), 4, a.d.size(), f); fclose(f); }
static double snr(const Audio& clean, const Audio& x) { double s = 0, e = 0; for (size_t i = 0; i < clean.d.size() && i < x.d.size(); i++) { s += (double)clean.d[i] * clean.d[i]; const double d = x.d[i] - clean.d[i]; e += d * d; } return 10 * std::log10(s / (e + 1e-12)); }
int main() {
  const int sr = 48000;
  // 1. loudness
  Audio sp = speech(20, sr, 0.05f);
  wr(sp, "a_in.raw"); printf("1. LUFS measured before: %.2f\n", measureLufs(sp));
  normalizeLufs(sp, -14.0); wr(sp, "a_norm.raw"); printf("   after normalise (ours): %.2f LUFS\n", measureLufs(sp));
  // 2. noise reduction
  Audio clean = speech(15, sr, 0.2f), noisy = clean; for (auto& s : noisy.d) s += 0.05f * gauss();
  Audio den = noisy; voiceIsolate(den, 0.8f);
  printf("2. voice isolate SNR: %.1f dB -> %.1f dB\n", snr(clean, noisy), snr(clean, den));
  // 3. dereverb
  auto ir = roomImpulse(sr, 6, 4, 3, 0.7f); Audio wet = clean; applyReverb(wet, ir, 1.f);
  // compare energy in the gaps (should be mostly tail)
  auto gapE = [&](const Audio& a) { double e = 0; int n = 0; for (size_t i = 0; i < a.d.size(); i++) if (std::fabs(clean.d[i]) < 1e-6f) { e += a.d[i] * a.d[i]; n++; } return 10 * std::log10(e / n + 1e-12); };
  Audio dr = wet; dereverb(dr, 0.9f, 0.7f);
  printf("3. reverb tail in gaps: dry %.1f dB | wet %.1f dB | dereverbed %.1f dB\n", gapE(clean), gapE(wet), gapE(dr));
  // 4. beats + bass
  Audio mus; mus.sr = sr; mus.d.assign(sr * 20, 0.f);
  for (double t = 0.25; t < 19.5; t += 0.5) { addImpact(mus, t, 0.8f, (uint32_t)(t * 100)); addClick(mus, t + 0.25, 0.3f); }
  AudioProfile P = profileAudio(mus, 30, 600);
  printf("4. bpm %.1f (expect 120)  beat strength %.2f  music=%d  beats %zu  first beats:", P.bpm, P.beatStrength, P.music, P.beats.size());
  for (int i = 0; i < 4 && i < (int)P.beats.size(); i++) printf(" %.3f", P.beats[i]); printf("\n");
  // 5. sync
  Audio a; a.sr = sr; a.d.resize(sr * 12); for (auto& s : a.d) s = gauss() * 0.1f; for (int k = 0; k < 40; k++) addClick(a, 0.5 + k * 0.27, 0.5f);
  Audio b = a; b.d.insert(b.d.begin(), (size_t)(1.337 * sr), 0.f); for (size_t i = 0; i < b.d.size(); i++) b.d[i] = b.d[i] * 0.4f + 0.05f * gauss();  // delayed, quieter, noisier (other mic)
  float conf; const double off = syncOffset(a, b, 3.0, &conf); printf("5. sync offset %.4f s (expect 1.337)  confidence %.2f\n", off, conf);
  // 6. doppler / binaural
  Audio tone; tone.sr = sr; tone.d.resize(sr * 4); for (size_t i = 0; i < tone.d.size(); i++) tone.d[i] = 0.3f * std::sin(2 * 3.14159265 * 440 * i / sr);
  std::vector<float> xs(120), sz(120, 0.5f); for (int i = 0; i < 120; i++) xs[i] = -1.f + 2.f * i / 119.f;
  Audio st = dopplerBinaural(tone, xs, sz, 30);
  auto rmsw = [&](int ch, double t0, double t1) { double e = 0; size_t a0 = t0 * sr, a1 = t1 * sr; for (size_t i = a0; i < a1; i++) e += st.d[i * 2 + ch] * st.d[i * 2 + ch]; return std::sqrt(e / (a1 - a0)); };
  auto freq = [&](double t0) { size_t a0 = t0 * sr; int z = 0; for (size_t i = a0 + 1; i < a0 + 4800; i++) if ((st.d[i * 2] >= 0) != (st.d[(i - 1) * 2] >= 0)) z++; return z / 2.0 / 0.1; };
  printf("6. doppler: start L/R rms %.3f/%.3f (source on the left) ; end L/R %.3f/%.3f ; pitch near start %.0f Hz, mid %.0f Hz, end %.0f Hz\n", rmsw(0, 0.1, 0.3), rmsw(1, 0.1, 0.3), rmsw(0, 3.6, 3.9), rmsw(1, 3.6, 3.9), freq(0.5), freq(2.0), freq(3.3));
  // 7. VAD / pitch
  Audio s2 = speech(10, sr, 0.2f); P = profileAudio(s2, 30, 300);
  Audio t2; t2.sr = sr; t2.d.resize(sr * 5); for (size_t i = 0; i < t2.d.size(); i++) t2.d[i] = 0.3f * std::sin(2 * 3.14159265 * 220 * i / sr);
  AudioProfile Q = profileAudio(t2, 30, 150);
  printf("7. speech fraction %.2f, noise floor %.1f dB; pitch of a 220 Hz tone: %.1f Hz\n", P.speechFrac, P.noiseFloorDb, Q.pitchHz[60]);
  // 8. SRT
  std::vector<CaptionLine> L = {{0.5, 2.25, "hello world"}, {3.0, 4.5, "second line"}}; auto L2 = parseSrt(toSrt(L)); printf("8. SRT round trip: %zu lines, '%s' %.3f-%.3f\n", L2.size(), L2[0].text.c_str(), L2[0].t0, L2[0].t1);
  // 9. whoosh/room/limiter
  Audio loud = speech(5, sr, 3.0f); normalizeLufs(loud, -14, -1); float pk = 0; for (float s : loud.d) pk = std::max(pk, std::fabs(s)); printf("9. clipped-source normalise: LUFS %.2f, peak %.2f dBFS\n", measureLufs(loud), 20 * std::log10(pk));
}
