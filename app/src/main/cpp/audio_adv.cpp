#include "audio_adv.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace oc {

namespace {
inline float clampW(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
constexpr int N = 1024, H = 256, NB = N / 2 + 1;
struct Win { float w[N]; Win() { for (int i = 0; i < N; i++) w[i] = 0.5f - 0.5f * std::cos(2.f * (float)M_PI * i / N); } };
const Win& win() { static Win W; return W; }

// Forward STFT of one channel, padded by N on both sides so every sample is covered by 4 windows.
struct Spec {
  int nf = 0; size_t len = 0;
  std::vector<std::vector<cpx>> X;
};
Spec analyse(const std::vector<float>& x) {
  Spec s; s.len = x.size();
  std::vector<float> xp(N + x.size() + N, 0.f); std::copy(x.begin(), x.end(), xp.begin() + N);
  s.nf = (int)((xp.size() - N) / H) + 1; s.X.resize(s.nf);
  std::vector<cpx> buf(N);
  for (int f = 0; f < s.nf; f++) {
    for (int i = 0; i < N; i++) buf[i] = cpx(xp[(size_t)f * H + i] * win().w[i], 0.f);
    fft(buf, false); s.X[f].assign(buf.begin(), buf.begin() + NB);
  }
  return s;
}
std::vector<float> synth(const Spec& s) {
  std::vector<float> y((size_t)N + s.len + N, 0.f), ws(y.size(), 1e-6f);
  std::vector<cpx> buf(N);
  for (int f = 0; f < s.nf; f++) {
    for (int k = 0; k < NB; k++) buf[k] = s.X[f][k];
    for (int k = 1; k < N / 2; k++) buf[N - k] = std::conj(buf[k]);
    fft(buf, true);
    for (int i = 0; i < N; i++) { const size_t p = (size_t)f * H + i; if (p < y.size()) { y[p] += buf[i].real() * win().w[i]; ws[p] += win().w[i] * win().w[i]; } }
  }
  std::vector<float> out(s.len); for (size_t i = 0; i < s.len; i++) out[i] = y[N + i] / ws[N + i];
  return out;
}
std::vector<float> channel(const Audio& a, int c) { std::vector<float> x(a.frames()); for (size_t i = 0; i < x.size(); i++) x[i] = a.d[i * a.ch + c]; return x; }
void putChannel(Audio& a, int c, const std::vector<float>& x) { for (size_t i = 0; i < x.size(); i++) a.d[i * a.ch + c] = x[i]; }
}  // namespace

// ---------------------------------------------------------------------------------------------- wind
std::vector<float> windGusts(const Audio& a, double fps, int nFrames) {
  std::vector<float> w((size_t)std::max(0, nFrames), 0.f);
  if (a.d.empty() || nFrames <= 0) return w;
  const Audio m = toMono(a);
  const int sr = m.sr; const int win_ = std::max(256, (int)(sr / fps));
  std::vector<cpx> buf(N);
  for (int f = 0; f < nFrames; f++) {
    const size_t s0 = (size_t)((double)f / fps * sr); if (s0 + N > m.d.size()) break;
    double crestPk = 0, e = 0;
    for (int i = 0; i < win_ && s0 + i < m.d.size(); i++) { const double v = m.d[s0 + i]; crestPk = std::max(crestPk, std::fabs(v)); e += v * v; }
    (void)e;
    for (int i = 0; i < N; i++) buf[i] = cpx(m.d[s0 + i] * win().w[i], 0.f);
    fft(buf, false);
    double lg = 0, ar = 0, low = 0, tot = 0; int nl = 0;
    const int kLow = std::max(3, (int)(400.0 * N / sr));
    for (int k = 1; k < NB; k++) { const double p = std::norm(buf[k]) + 1e-12; tot += p; if (k <= kLow) { lg += std::log(p); ar += p; nl++; low += ((double)k * sr / N < 250.0) ? p : 0.0; } }
    const double sfm = std::exp(lg / nl) / (ar / nl);                    // Wiener entropy inside the wind band: 1 = noise-like, 0 = tonal (voiced speech has harmonics there)
    const float lowShare = (float)(low / tot); (void)crestPk;
    // wind buffeting: most of the energy below 250 Hz AND noise-like there. A deep voice is also low but tonal, so its entropy stays small.
    const float score = clampW((lowShare - 0.6f) / 0.3f) * clampW(((float)sfm - 0.12f) / 0.25f);
    w[f] = score;
  }
  return w;
}

// ---------------------------------------------------------------------------------------------- Solver 41 + Wiener
StudioReport voiceDenoise(Audio& a, float amount, double fps) {
  StudioReport R; if (a.d.empty() || amount <= 0.f) return R;
  const double vfps = fps > 1 ? fps : 30.0;
  const float hopS = (float)H / a.sr;
  const int sub = std::max(8, (int)(0.5f / hopS)), nSub = 8;                  // 8 sub-windows of 0.5 s: the floor follows a change within half a second and remembers 4 s
  const std::vector<float> wind = windGusts(a, vfps, (int)(a.seconds() * vfps) + 1);
  float windSum = 0; for (float v : wind) windSum += v; R.windFrac = wind.empty() ? 0.f : windSum / wind.size();
  const float floorG = std::pow(10.f, (-6.f - 16.f * amount) / 20.f);
  double noiseAcc = 0; long noiseN = 0;
  for (int c = 0; c < a.ch; c++) {
    Spec S = analyse(channel(a, c));
    std::vector<float> Ps(NB, 0.f), noise(NB, 1e-9f), prevGain(NB, 1.f), prevGamma(NB, 1.f), gamma(NB), g(NB), pw(NB);
    std::vector<std::vector<float>> subMin(nSub, std::vector<float>(NB, 1e30f)); std::vector<float> curMin(NB, 1e30f);
    int subCount = 0, subIdx = 0; bool init = false;
    for (int f = 0; f < S.nf; f++) {
      for (int k = 0; k < NB; k++) pw[k] = std::norm(S.X[f][k]) + 1e-12f;
      if (!init) { Ps = pw; noise = pw; init = true; }
      for (int k = 0; k < NB; k++) { Ps[k] = 0.9f * Ps[k] + 0.1f * pw[k]; curMin[k] = std::min(curMin[k], Ps[k]); }
      if (++subCount >= sub) { subMin[subIdx % nSub] = curMin; subIdx++; subCount = 0; std::fill(curMin.begin(), curMin.end(), 1e30f); }
      for (int k = 0; k < NB; k++) {
        float m = curMin[k]; for (int j = 0; j < std::min(subIdx, nSub); j++) m = std::min(m, subMin[j][k]);
        if (m < 1e29f) noise[k] = 2.3f * m;                                   // a minimum under-estimates the mean: bias compensation
      }
      const int vf = std::max(0, std::min((int)wind.size() - 1, (int)((double)f * H / a.sr * vfps) - (int)(N * vfps / a.sr)));
      const float wg = wind.empty() ? 0.f : wind[vf];
      for (int k = 0; k < NB; k++) {
        gamma[k] = pw[k] / std::max(noise[k], 1e-12f);                        // a posteriori SNR
        const float xi = 0.96f * prevGain[k] * prevGain[k] * prevGamma[k] + 0.04f * std::max(gamma[k] - 1.f, 0.f);   // decision-directed a priori SNR
        const float xe = xi * (1.f - 0.4f * amount);
        g[k] = std::sqrt(std::max(floorG, std::min(1.f, xe / (1.f + xe))));
        if (wg > 0.f) { const float hz = (float)k * a.sr / N; if (hz < 220.f) g[k] *= 1.f - 0.85f * wg * (hz < 120.f ? 1.f : (220.f - hz) / 100.f); }   // rumble filter only inside gusts
      }
      for (int k = 0; k < NB; k++) { const float s = (g[std::max(0, k - 1)] + g[k] + g[std::min(NB - 1, k + 1)]) / 3.f; g[k] = 0.3f * prevGain[k] + 0.7f * s; }
      for (int k = 0; k < NB; k++) { S.X[f][k] *= g[k]; prevGain[k] = g[k]; prevGamma[k] = gamma[k]; }
      if (f % 16 == 0) { double e = 0; for (int k = 4; k < NB; k++) e += noise[k]; noiseAcc += e / (NB - 4); noiseN++; }
    }
    putChannel(a, c, synth(S));
  }
  R.denoised = true; R.windGated = R.windFrac > 0.02f;
  R.noiseDb = noiseN ? 10.f * std::log10((float)(noiseAcc / noiseN) / (float)(N * 0.375f) + 1e-20f) : -90.f;   // mean noise floor, dBFS per sample (Hann window power 0.375)
  return R;
}

StudioReport voiceStudio(Audio& a, float amount, double fps) {
  StudioReport R = voiceDenoise(a, amount, fps);
  if (a.d.empty() || amount <= 0.f) return R;
  deEss(a, 0.5f * amount); R.deessed = true;
  multibandCompress(a, 0.6f * amount); R.compressed = true;
  return R;
}

// ---------------------------------------------------------------------------------------------- de-esser
void deEss(Audio& a, float amount) {
  if (a.d.empty() || amount <= 0.f) return;
  const int k0 = (int)(5000.0 * N / a.sr), k1 = std::min(NB - 1, (int)(9500.0 * N / a.sr)), m0 = (int)(1000.0 * N / a.sr), m1 = (int)(4000.0 * N / a.sr);
  if (k1 <= k0 + 2) return;
  for (int c = 0; c < a.ch; c++) {
    Spec S = analyse(channel(a, c)); float prev = 1.f;
    for (int f = 0; f < S.nf; f++) {
      double es = 0, em = 0; for (int k = k0; k <= k1; k++) es += std::norm(S.X[f][k]); for (int k = m0; k <= m1; k++) em += std::norm(S.X[f][k]);
      const double ratio = es / (em + 1e-12);                                   // sibilance versus voice body
      float gain = 1.f;
      if (ratio > 0.9 && es > 1e-6) gain = (float)std::max(0.35, std::pow(0.9 / ratio, 0.5 * amount * 2.0));
      gain = 0.5f * prev + 0.5f * gain; prev = gain;
      for (int k = k0; k <= k1; k++) S.X[f][k] *= gain;
    }
    putChannel(a, c, synth(S));
  }
}

// ---------------------------------------------------------------------------------------------- three band compressor
namespace {
struct Bq { float b0, b1, b2, a1, a2, z1 = 0, z2 = 0; float run(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; } };
Bq lowpass(float fc, int sr) { const float w = 2.f * (float)M_PI * fc / sr, c = std::cos(w), s = std::sin(w), al = s / (2.f * 0.70710678f), a0 = 1.f + al; return {(1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0, -2 * c / a0, (1 - al) / a0}; }
Bq highpass(float fc, int sr) { const float w = 2.f * (float)M_PI * fc / sr, c = std::cos(w), s = std::sin(w), al = s / (2.f * 0.70710678f), a0 = 1.f + al; return {(1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0, -2 * c / a0, (1 - al) / a0}; }
struct Comp {
  float thr, ratio, att, rel, makeup, env = 0.f;
  float run(float x) {
    const float ax = std::fabs(x); env = ax > env ? att * env + (1 - att) * ax : rel * env + (1 - rel) * ax;
    const float db = 20.f * std::log10(env + 1e-9f); float gdb = 0.f;
    if (db > thr) gdb = (thr - db) * (1.f - 1.f / ratio);
    return x * std::pow(10.f, (gdb + makeup) / 20.f);
  }
};
}  // namespace

void multibandCompress(Audio& a, float amount) {
  if (a.d.empty() || amount <= 0.f) return;
  for (int c = 0; c < a.ch; c++) {
    std::vector<float> x = channel(a, c), y(x.size());
    // Linkwitz-Riley 4th order = two cascaded Butterworth stages; bands: <200, 200..3000, >3000 Hz
    Bq l1a = lowpass(200, a.sr), l1b = lowpass(200, a.sr), h1a = highpass(200, a.sr), h1b = highpass(200, a.sr);
    Bq l2a = lowpass(3000, a.sr), l2b = lowpass(3000, a.sr), h2a = highpass(3000, a.sr), h2b = highpass(3000, a.sr);
    const float att = std::exp(-1.f / (0.005f * a.sr)), rel = std::exp(-1.f / (0.120f * a.sr));
    Comp lo{-26.f, 1.f + 1.5f * amount, att, rel, 0.f}, mid{-24.f, 1.f + 2.0f * amount, att, rel, 1.5f * amount}, hi{-28.f, 1.f + 1.2f * amount, att, rel, 0.f};
    for (size_t i = 0; i < x.size(); i++) {
      const float low = l1b.run(l1a.run(x[i])), rest = h1b.run(h1a.run(x[i]));
      const float midb = l2b.run(l2a.run(rest)), high = h2b.run(h2a.run(rest));
      y[i] = lo.run(low) + mid.run(midb) + hi.run(high);
    }
    putChannel(a, c, y);
  }
}

// ---------------------------------------------------------------------------------------------- phase-coherent mid/side width
void widenStereo(Audio& a, float width) {
  if (a.ch != 2 || a.d.empty() || width <= 1.001f) return;
  const size_t n = a.frames();
  // mono-compatibility guard: measure L/R correlation first; very decorrelated material is not widened further
  double sl = 0, sr_ = 0, slr = 0; for (size_t i = 0; i < n; i++) { const double l = a.d[2 * i], r = a.d[2 * i + 1]; sl += l * l; sr_ += r * r; slr += l * r; }
  const double corr = slr / (std::sqrt(sl * sr_) + 1e-12);
  const float k = corr < 0.3 ? 1.f + (width - 1.f) * 0.25f : width;
  Bq hp1 = highpass(300, a.sr), hp2 = highpass(300, a.sr);
  for (size_t i = 0; i < n; i++) {
    const float l = a.d[2 * i], r = a.d[2 * i + 1];
    const float m = 0.5f * (l + r), s = 0.5f * (l - r);
    const float sHigh = hp2.run(hp1.run(s));                                   // content above 300 Hz only: bass and vocal fundamentals stay centred
    const float s2 = s + (k - 1.f) * sHigh;
    a.d[2 * i] = m + s2; a.d[2 * i + 1] = m - s2;
  }
}

// ---------------------------------------------------------------------------------------------- HPSS
namespace {
float median9(float* v, int n) { std::nth_element(v, v + n / 2, v + n); return v[n / 2]; }
}  // namespace
float hpss(const Audio& mono, Audio& harm, Audio& perc) {
  Spec S = analyse(mono.d);
  const int nf = S.nf; std::vector<std::vector<float>> mag(nf, std::vector<float>(NB));
  for (int f = 0; f < nf; f++) for (int k = 0; k < NB; k++) mag[f][k] = std::abs(S.X[f][k]);
  Spec Sh = S, Sp = S; double eh = 0, ep = 0; const int R = 8; float buf[17];
  std::vector<std::vector<float>> Hm(nf, std::vector<float>(NB)), Pm(nf, std::vector<float>(NB));
  for (int f = 0; f < nf; f++) for (int k = 0; k < NB; k++) {
    int n = 0; for (int d = -R; d <= R; d++) buf[n++] = mag[std::max(0, std::min(nf - 1, f + d))][k]; Hm[f][k] = median9(buf, n);     // along time: harmonic ridges
    n = 0; for (int d = -R; d <= R; d++) buf[n++] = mag[f][std::max(0, std::min(NB - 1, k + d))]; Pm[f][k] = median9(buf, n);      // along frequency: percussive spikes
  }
  for (int f = 0; f < nf; f++) for (int k = 0; k < NB; k++) {
    const float h2 = Hm[f][k] * Hm[f][k], p2 = Pm[f][k] * Pm[f][k], mh = h2 / (h2 + p2 + 1e-12f);   // Wiener-style soft masks
    Sh.X[f][k] = S.X[f][k] * mh; Sp.X[f][k] = S.X[f][k] * (1.f - mh);
    eh += std::norm(Sh.X[f][k]); ep += std::norm(Sp.X[f][k]);
  }
  harm = mono; perc = mono; harm.d = synth(Sh); perc.d = synth(Sp);
  return (float)(ep / (eh + ep + 1e-12));
}

// ---------------------------------------------------------------------------------------------- Solver 15
float crossfadeMs(float rmsA, float rmsB, float fluxA, float fluxB) {
  // L = clamp(k*|RMS_A - RMS_B| + m*|SF_A - SF_B|, 6, 28) ms, the level difference in dB and flux difference in 0..1 units
  const float L = 0.6f * std::fabs(rmsA - rmsB) + 40.f * std::fabs(fluxA - fluxB) + 6.f;
  return std::max(6.f, std::min(28.f, L));
}

}  // namespace oc
