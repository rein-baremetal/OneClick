#include <cmath>
#include <cstdio>
#include <random>
#include "audio.h"
#include "audio_adv.h"
using namespace oc;
static double snr(const std::vector<float>& ref, const std::vector<float>& x) {
  double xy = 0, xx = 0; for (size_t i = 0; i < ref.size(); i++) { xy += (double)ref[i] * x[i]; xx += (double)x[i] * x[i]; }
  const double g = xy / (xx + 1e-12); double e = 0, s = 0; for (size_t i = 0; i < ref.size(); i++) { const double d = ref[i] - g * x[i]; e += d * d; s += (double)ref[i] * ref[i]; }
  return 10 * std::log10(s / (e + 1e-12));
}
int main() {
  FILE* f = fopen("/home/claude/w/speech.f32", "rb"); std::vector<float> ref(44100 * 20); size_t n = fread(ref.data(), 4, ref.size(), f); fclose(f); ref.resize(n);
  std::mt19937 rg(3); std::normal_distribution<float> nd(0, 1);
  double rms = 0; for (float v : ref) rms += v * v; rms = std::sqrt(rms / ref.size()); printf("speech rms %.1f dBFS, %zu samples\n", 20 * std::log10(rms), n);
  std::vector<float> noisy(n); float lp = 0;
  for (size_t i = 0; i < n; i++) {   // non-stationary coloured noise: quiet room -> windy street -> quieter
    const double t = (double)i / 44100; const float lvl = t < 7 ? 0.5f : (t < 14 ? 1.4f : 0.8f);
    lp = 0.97f * lp + 0.03f * nd(rg); const float w = lp * 6.f + 0.15f * nd(rg);
    noisy[i] = ref[i] + (float)rms * 0.7f * lvl * w;
  }
  auto seg = [&](const std::vector<float>& x, double t0, double t1) { std::vector<float> r2(ref.begin() + (size_t)(t0 * 44100), ref.begin() + (size_t)(t1 * 44100)), x2(x.begin() + (size_t)(t0 * 44100), x.begin() + (size_t)(t1 * 44100)); return snr(r2, x2); };
  auto line = [&](const char* nm, const std::vector<float>& x) { printf("%-20s SNR all %.2f | quiet room %.2f | windy street %.2f | quieter %.2f dB\n", nm, snr(ref, x), seg(x, 0, 7), seg(x, 7, 14), seg(x, 14, 19.9)); };
  line("noisy", noisy);
  Audio a; a.sr = 44100; a.ch = 1; a.d = noisy;
  Audio b = a; voiceIsolate(b, 0.7f); line("voiceIsolate (old)", b.d);
  Audio c = a; StudioReport R = voiceDenoise(c, 0.7f, 30); line("voiceDenoise (new)", c.d); printf("  tracked noise floor %.1f dB, wind share %.2f\n", R.noiseDb, R.windFrac);
  // wind detector on synthetic gusts
  Audio w; w.sr = 44100; w.ch = 1; w.d.assign(44100 * 4, 0.f); float l2 = 0; for (size_t i = 0; i < w.d.size(); i++) { l2 = 0.995f * l2 + 0.005f * nd(rg); const double t = (double)i / 44100; w.d[i] = (t > 1 && t < 2.5 ? 12.f : 0.f) * l2 + 0.02f * (float)std::sin(2 * M_PI * 180 * t) * (t > 2.5 ? 1 : 0); }
  auto wg = windGusts(w, 30, 120); float inG = 0, outG = 0; for (int i = 0; i < 120; i++) { if (i > 33 && i < 75) inG += wg[i]; else if (i > 80) outG += wg[i]; }
  printf("wind score inside gust %.2f/frame, tonal part %.2f/frame\n", inG / 41, outG / 39);
  // widener mono compatibility
  Audio st; st.sr = 44100; st.ch = 2; st.d.resize(44100 * 2 * 2); for (size_t i = 0; i < st.d.size() / 2; i++) { const float m = 0.3f * std::sin(2 * M_PI * 220 * i / 44100.0), s = 0.1f * nd(rg); st.d[2 * i] = m + s; st.d[2 * i + 1] = m - s; }
  auto monoE = [](const Audio& x) { double e = 0; for (size_t i = 0; i < x.d.size() / 2; i++) { const double m = 0.5 * (x.d[2 * i] + x.d[2 * i + 1]); e += m * m; } return e; };
  Audio st2 = st; widenStereo(st2, 1.6f); double side0 = 0, side1 = 0; for (size_t i = 0; i < st.d.size() / 2; i++) { side0 += std::pow(st.d[2 * i] - st.d[2 * i + 1], 2); side1 += std::pow(st2.d[2 * i] - st2.d[2 * i + 1], 2); }
  printf("widen: side energy x%.2f, mono-sum energy change %.3f dB\n", side1 / side0, 10 * std::log10(monoE(st2) / monoE(st)));
  // HPSS: tone + clicks
  Audio h; h.sr = 44100; h.ch = 1; h.d.assign(44100 * 2, 0.f); for (size_t i = 0; i < h.d.size(); i++) { h.d[i] = 0.3f * std::sin(2 * M_PI * 440 * i / 44100.0); if (i % 11025 == 0) for (int j = 0; j < 40 && i + j < h.d.size(); j++) h.d[i + j] += 0.8f * nd(rg); }
  Audio hh, pp; const float share = hpss(h, hh, pp);
  { double a2 = 0, b2 = 0; for (int c = 0; c < 2; c++) { size_t i0 = 11025 * c + 11025 * 0; for (size_t i = i0; i < i0 + 60; i++) { a2 += pp.d[i] * pp.d[i]; const double cl = h.d[i] - 0.3 * std::sin(2 * M_PI * 440 * i / 44100.0); b2 += cl * cl; } }
    printf("hpss: percussive part carries %.0f%% of the click energy; harmonic part keeps the tone (share %.3f)\n", 100 * a2 / b2, share); }
  printf("crossfade: steady %.1f ms, loud-to-quiet+spectral jump %.1f ms\n", crossfadeMs(-20, -20.5f, 0.2f, 0.21f), crossfadeMs(-8, -35, 0.1f, 0.5f));
}
