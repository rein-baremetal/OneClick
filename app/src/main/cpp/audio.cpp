#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <sstream>

#include "util.h"

namespace oc {

// =============================================================================== basics
void fft(std::vector<cpx>& a, bool inv) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; i++) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const double ang = 2 * 3.14159265358979323846 / len * (inv ? 1 : -1);
    const cpx wl((float)std::cos(ang), (float)std::sin(ang));
    for (size_t i = 0; i < n; i += len) {
      cpx w(1, 0);
      for (size_t j = 0; j < len / 2; j++) {
        const cpx u = a[i + j], v = a[i + j + len / 2] * w;
        a[i + j] = u + v;
        a[i + j + len / 2] = u - v;
        // recompute twiddle exactly every 64 steps to limit drift
        w = (j & 63) == 63 ? cpx((float)std::cos(ang * (j + 1)), (float)std::sin(ang * (j + 1))) : w * wl;
      }
    }
  }
  if (inv) for (auto& x : a) x /= (float)n;
}

static size_t pow2ge(size_t n) { size_t p = 1; while (p < n) p <<= 1; return p; }

Audio toMono(const Audio& a) {
  if (a.ch == 1) return a;
  Audio m; m.sr = a.sr; m.ch = 1; m.d.resize(a.frames());
  for (size_t i = 0; i < m.d.size(); i++) { float s = 0; for (int c = 0; c < a.ch; c++) s += a.d[i * a.ch + c]; m.d[i] = s / a.ch; }
  return m;
}

Audio resample(const Audio& a, int sr) {
  if (a.sr == sr) return a;
  Audio o; o.sr = sr; o.ch = a.ch;
  const size_t n = a.frames(), m = (size_t)((double)n * sr / a.sr);
  o.d.resize(m * a.ch);
  const double r = (double)a.sr / sr;
  for (size_t i = 0; i < m; i++) {
    const double p = i * r; const size_t i0 = std::min((size_t)p, n - 1), i1 = std::min(i0 + 1, n - 1); const float f = (float)(p - i0);
    // box filter when decimating
    const int k = std::max(1, (int)std::floor(r));
    for (int c = 0; c < a.ch; c++) {
      float s = 0;
      if (k > 1) { int cnt = 0; for (int j = 0; j < k; j++) { const size_t q = std::min(n - 1, (size_t)p + j); s += a.d[q * a.ch + c]; cnt++; } s /= cnt; }
      else s = a.d[i0 * a.ch + c] * (1 - f) + a.d[i1 * a.ch + c] * f;
      o.d[i * a.ch + c] = s;
    }
  }
  return o;
}

// =============================================================================== profiling
namespace {
struct Stft {
  int N, hop; std::vector<float> win;
  Stft(int n, int h) : N(n), hop(h), win(n) { for (int i = 0; i < n; i++) win[i] = 0.5f - 0.5f * std::cos(2 * kPi * i / n); }
  int frames(size_t len) const { return len < (size_t)N ? 0 : (int)((len - N) / hop) + 1; }
  void analyse(const float* x, int f, std::vector<cpx>& out) const {
    out.assign(N, cpx(0, 0));
    for (int i = 0; i < N; i++) out[i] = cpx(x[(size_t)f * hop + i] * win[i], 0);
    fft(out, false);
  }
};
}  // namespace

AudioProfile profileAudio(const Audio& in, double fps, int nFrames) {
  AudioProfile P;
  P.rmsDb.assign(nFrames, -90.f); P.beatEnv.assign(nFrames, 0.f); P.bassEnv.assign(nFrames, 0.f);
  P.pitchHz.assign(nFrames, 0.f); P.speech.assign(nFrames, 0);
  if (in.d.empty() || nFrames <= 0) return P;
  Audio m = toMono(in);
  if (m.sr > 24000) m = resample(m, 22050);
  const int sr = m.sr;
  const size_t n = m.d.size();
  std::vector<float> zc(nFrames, 0.f);
  for (int f = 0; f < nFrames; f++) {
    const size_t a = (size_t)((double)f / fps * sr), b = std::min(n, (size_t)((double)(f + 1) / fps * sr));
    if (a >= b) continue;
    double e = 0; int z = 0;
    for (size_t i = a; i < b; i++) { e += (double)m.d[i] * m.d[i]; if (i > a && (m.d[i] >= 0) != (m.d[i - 1] >= 0)) z++; }
    P.rmsDb[f] = (float)(10.0 * std::log10(e / (b - a) + 1e-9));
    zc[f] = (float)z / (float)(b - a);
  }
  // noise floor: 10th percentile of frames above digital silence
  { std::vector<float> v; for (float x : P.rmsDb) if (x > -80) v.push_back(x); if (!v.empty()) { std::sort(v.begin(), v.end()); P.noiseFloorDb = v[v.size() / 10]; } }
  // VAD: clearly above the floor, speech-like zero-crossing rate, median smoothed
  std::vector<uint8_t> raw(nFrames, 0);
  for (int f = 0; f < nFrames; f++) raw[f] = (P.rmsDb[f] > P.noiseFloorDb + 9.f && zc[f] > 0.008f && zc[f] < 0.30f) ? 1 : 0;
  int sp = 0, sil = 0;
  for (int f = 0; f < nFrames; f++) {
    int c = 0, k = 0;
    for (int j = std::max(0, f - 3); j <= std::min(nFrames - 1, f + 3); j++) { c += raw[j]; k++; }
    P.speech[f] = c * 2 > k;
    sp += P.speech[f];
    if (P.rmsDb[f] < P.noiseFloorDb + 4.f) sil++;
  }
  P.speechFrac = (float)sp / nFrames; P.silenceFrac = (float)sil / nFrames;
  // peaks
  { int last = -100; for (int f = 1; f + 1 < nFrames; f++) if (P.rmsDb[f] > P.noiseFloorDb + 22.f && P.rmsDb[f] >= P.rmsDb[f - 1] && P.rmsDb[f] > P.rmsDb[f + 1] && f - last > (int)(0.3 * fps)) { P.peaks++; last = f; } }

  // onset envelope (spectral flux) + bass energy
  const Stft S(1024, 256);
  const int nf = S.frames(n);
  std::vector<float> onset(nf, 0.f), bass(nf, 0.f), prev(513, 0.f);
  std::vector<cpx> spec;
  const int b20 = std::max(1, (int)(20.f * S.N / sr)), b90 = std::max(b20 + 1, (int)(90.f * S.N / sr));
  for (int f = 0; f < nf; f++) {
    S.analyse(m.d.data(), f, spec);
    float flux = 0, bs = 0;
    for (int k = 1; k <= 512; k++) { const float mg = std::log1p(10.f * std::abs(spec[k])); flux += std::max(0.f, mg - prev[k]); prev[k] = mg; if (k >= b20 && k <= b90) bs += std::abs(spec[k]); }
    onset[f] = flux; bass[f] = bs;
  }
  { // normalise
    float mx = 1e-6f, bm = 1e-6f; for (int f = 0; f < nf; f++) { mx = std::max(mx, onset[f]); bm = std::max(bm, bass[f]); }
    for (int f = 0; f < nf; f++) { onset[f] /= mx; bass[f] /= bm; }
  }
  const double hopSec = 256.0 / sr;
  // tempo by autocorrelation of the (mean-removed) onset envelope
  { double mean = 0; for (float x : onset) mean += x; mean /= std::max(1, nf);
    std::vector<float> o(nf); for (int i = 0; i < nf; i++) o[i] = std::max(0.f, onset[i] - (float)mean);
    const int lmin = (int)(60.0 / 190.0 / hopSec), lmax = std::min(nf / 2, (int)(60.0 / 55.0 / hopSec));
    double a0 = 1e-9; for (float x : o) a0 += (double)x * x;
    double best = 0; int bl = 0; std::vector<double> ac(lmax + 1, 0.0);
    for (int l = std::max(1, lmin); l <= lmax; l++) { double s = 0; for (int i = 0; i + l < nf; i++) s += (double)o[i] * o[i + l]; ac[l] = s / a0 * (double)nf / (nf - l); }
    for (int l = std::max(1, lmin); l <= lmax; l++) { const double bpm = 60.0 / (l * hopSec); const double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 0.8, 2)); const double sc = ac[l] * (0.6 + 0.4 * prior); if (sc > best) { best = sc; bl = l; } }
    P.beatStrength = (float)std::min(1.0, best);
    if (bl > 0) {
      P.bpm = 60.0 / (bl * hopSec);
      // phase: maximise the onset sum on a comb
      double bs = -1; int bp = 0;
      for (int ph = 0; ph < bl; ph++) { double s = 0; for (int i = ph; i < nf; i += bl) s += o[i]; if (s > bs) { bs = s; bp = ph; } }
      for (int i = bp; i < nf; i += bl) {  // snap to the strongest onset within +-bl/4
        int bi = i; for (int j = std::max(0, i - bl / 4); j <= std::min(nf - 1, i + bl / 4); j++) if (o[j] > o[bi]) bi = j;
        P.beats.push_back(bi * hopSec + 512.0 / sr * 0.5);
      }
    }
  }
  P.music = P.beatStrength > 0.28f && P.bpm >= 60 && P.silenceFrac < 0.6f;
  // per-frame beat envelope and bass
  { size_t bi = 0;
    for (int f = 0; f < nFrames; f++) {
      const double t = f / fps;
      while (bi + 1 < P.beats.size() && P.beats[bi + 1] <= t) bi++;
      if (!P.beats.empty() && P.beats[bi] <= t + 0.5 / fps) P.beatEnv[f] = (float)std::exp(-(t - P.beats[bi]) / 0.18);
      const int fi = clampi((int)(t / hopSec), 0, nf - 1); P.bassEnv[f] = bass[fi];
    } }
  // pitch: harmonic product spectrum on a 4096 window
  { const int NN = 4096; if (n > (size_t)NN) {
      std::vector<cpx> sp2; std::vector<float> mag(NN / 2);
      for (int f = 0; f < nFrames; f += 2) {
        const size_t c = (size_t)((f + 0.5) / fps * sr); if (c < NN / 2 || c + NN / 2 > n) continue;
        sp2.assign(NN, cpx(0, 0)); for (int i = 0; i < NN; i++) sp2[i] = cpx(m.d[c - NN / 2 + i] * (0.5f - 0.5f * std::cos(2 * kPi * i / NN)), 0);
        fft(sp2, false);
        for (int k = 0; k < NN / 2; k++) mag[k] = std::abs(sp2[k]);
        const int kmin = (int)(60.f * NN / sr), kmax = (int)(1000.f * NN / sr);
        float best = 0; int bk = 0; double tot = 1e-9;
        for (int k = kmin; k < kmax; k++) { float h = mag[k]; for (int q = 2; q <= 4 && k * q < NN / 2; q++) h += mag[k * q] / q; if (h > best) { best = h; bk = k; } tot += mag[k]; }
        const float rel = mag[bk] / (float)(tot / (kmax - kmin));
        if (bk > 0 && rel > 6.f && P.rmsDb[f] > std::min(P.noiseFloorDb + 10.f, -45.f)) { P.pitchHz[f] = (float)bk * sr / NN; if (f + 1 < nFrames) P.pitchHz[f + 1] = P.pitchHz[f]; }
      } } }
  return P;
}

// =============================================================================== restoration
void voiceIsolate(Audio& a, float amount) {
  if (a.d.empty() || amount <= 0.f) return;
  const Stft S(1024, 256);
  const int N = S.N, H = S.hop;
  for (int c = 0; c < a.ch; c++) {
    std::vector<float> x(a.frames()); for (size_t i = 0; i < x.size(); i++) x[i] = a.d[i * a.ch + c];
    std::vector<float> xp(N + x.size() + N, 0.f); std::copy(x.begin(), x.end(), xp.begin() + N);
    const int nf = S.frames(xp.size());
    std::vector<std::vector<cpx>> X(nf);
    std::vector<float> en(nf);
    for (int f = 0; f < nf; f++) { S.analyse(xp.data(), f, X[f]); double e = 0; for (int k = 0; k < N / 2; k++) e += std::norm(X[f][k]); en[f] = (float)e; }
    // noise profile: mean power of the quietest 12% of frames
    std::vector<int> idx(nf); for (int i = 0; i < nf; i++) idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](int p, int q) { return en[p] < en[q]; });
    const int use = std::max(3, nf * 12 / 100);
    std::vector<float> noise(N / 2 + 1, 0.f);
    for (int j = 0; j < use && j < nf; j++) for (int k = 0; k <= N / 2; k++) noise[k] += std::norm(X[idx[j]][k]) / use;
    const float alpha = 1.2f + 1.8f * amount, floorG = std::pow(10.f, (-8.f - 14.f * amount) / 20.f);
    std::vector<float> prevG(N / 2 + 1, 1.f), g(N / 2 + 1);
    std::vector<float> y(xp.size(), 0.f), wsum(xp.size(), 1e-6f);
    for (int f = 0; f < nf; f++) {
      for (int k = 0; k <= N / 2; k++) { const float p = std::norm(X[f][k]) + 1e-12f; g[k] = std::max(floorG, 1.f - alpha * noise[k] / p); g[k] = std::sqrt(g[k]); }
      for (int k = 0; k <= N / 2; k++) { const float s = (g[std::max(0, k - 1)] + g[k] + g[std::min(N / 2, k + 1)]) / 3.f; g[k] = 0.35f * prevG[k] + 0.65f * s; }
      prevG = g;
      std::vector<cpx> Y(N);
      for (int k = 0; k <= N / 2; k++) Y[k] = X[f][k] * g[k];
      for (int k = 1; k < N / 2; k++) Y[N - k] = std::conj(Y[k]);
      fft(Y, true);
      for (int i = 0; i < N; i++) { const size_t p = (size_t)f * H + i; y[p] += Y[i].real() * S.win[i]; wsum[p] += S.win[i] * S.win[i]; }
    }
    for (size_t i = 0; i < x.size(); i++) a.d[i * a.ch + c] = y[N + i] / wsum[N + i];
  }
}

void dereverb(Audio& a, float amount, float t60) {
  if (a.d.empty() || amount <= 0.f) return;
  const Stft S(1024, 256);
  const int N = S.N, H = S.hop;
  const int D = std::max(2, (int)(0.05f * a.sr / H));
  const float decay = std::exp(-13.8f * D * H / (a.sr * t60));
  for (int c = 0; c < a.ch; c++) {
    std::vector<float> x(a.frames()); for (size_t i = 0; i < x.size(); i++) x[i] = a.d[i * a.ch + c];
    std::vector<float> xp(N + x.size() + N, 0.f); std::copy(x.begin(), x.end(), xp.begin() + N);
    const int nf = S.frames(xp.size());
    std::vector<std::vector<float>> P(nf, std::vector<float>(N / 2 + 1));
    std::vector<std::vector<cpx>> X(nf);
    for (int f = 0; f < nf; f++) { S.analyse(xp.data(), f, X[f]); for (int k = 0; k <= N / 2; k++) P[f][k] = std::norm(X[f][k]); }
    std::vector<float> y(xp.size(), 0.f), ws(xp.size(), 1e-6f);
    for (int f = 0; f < nf; f++) {
      std::vector<cpx> Y(N);
      for (int k = 0; k <= N / 2; k++) {
        const float late = f >= D ? decay * P[f - D][k] : 0.f;
        const float g = std::sqrt(std::max(0.03f, 1.f - amount * 1.4f * late / (P[f][k] + 1e-12f)));
        Y[k] = X[f][k] * g;
      }
      for (int k = 1; k < N / 2; k++) Y[N - k] = std::conj(Y[k]);
      fft(Y, true);
      for (int i = 0; i < N; i++) { const size_t p = (size_t)f * H + i; y[p] += Y[i].real() * S.win[i]; ws[p] += S.win[i] * S.win[i]; }
    }
    for (size_t i = 0; i < x.size(); i++) a.d[i * a.ch + c] = y[N + i] / ws[N + i];
  }
}

namespace {
struct Biquad { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  float run(float x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return (float)y; } };
// ITU-R BS.1770 K-weighting designed for any sample rate (shelf + RLB high-pass).
void kWeight(int fs, Biquad& shelf, Biquad& hp) {
  { const double G = 3.99984385397, Q = 0.7071752369554193, fc = 1681.9744509555319;
    const double K = std::tan(3.14159265358979 * fc / fs), Vh = std::pow(10.0, G / 20.0), Vb = std::pow(Vh, 0.499666774155);
    const double a0 = 1 + K / Q + K * K;
    shelf.b0 = (Vh + Vb * K / Q + K * K) / a0; shelf.b1 = 2 * (K * K - Vh) / a0; shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
    shelf.a1 = 2 * (K * K - 1) / a0; shelf.a2 = (1 - K / Q + K * K) / a0; }
  { const double Q = 0.5003270373238773, fc = 38.13547087613982;
    const double K = std::tan(3.14159265358979 * fc / fs), a0 = 1 + K / Q + K * K;
    hp.b0 = 1; hp.b1 = -2; hp.b2 = 1; hp.a1 = 2 * (K * K - 1) / a0; hp.a2 = (1 - K / Q + K * K) / a0; }
}
}  // namespace

double measureLufs(const Audio& a) {
  const size_t n = a.frames();
  const size_t blk = (size_t)(0.4 * a.sr), step = (size_t)(0.1 * a.sr);
  if (n < blk) return -70.0;
  std::vector<std::vector<double>> sq(a.ch, std::vector<double>(n));
  for (int c = 0; c < a.ch; c++) { Biquad s, h; kWeight(a.sr, s, h); for (size_t i = 0; i < n; i++) { const float y = h.run(s.run(a.d[i * a.ch + c])); sq[c][i] = (double)y * y; } }
  std::vector<double> z;
  for (size_t s0 = 0; s0 + blk <= n; s0 += step) { double tot = 0; for (int c = 0; c < a.ch; c++) { double acc = 0; for (size_t i = s0; i < s0 + blk; i++) acc += sq[c][i]; tot += acc / blk; } z.push_back(tot); }
  auto lk = [](double v) { return -0.691 + 10.0 * std::log10(v + 1e-12); };
  double sum = 0; int cnt = 0; for (double v : z) if (lk(v) > -70.0) { sum += v; cnt++; }
  if (!cnt) return -70.0;
  const double rel = lk(sum / cnt) - 10.0;
  sum = 0; cnt = 0; for (double v : z) if (lk(v) > -70.0 && lk(v) > rel) { sum += v; cnt++; }
  return cnt ? lk(sum / cnt) : -70.0;
}

static void limit(Audio& a, float ceilLin) {
  const size_t n = a.frames(); const int L = std::max(8, a.sr / 400);  // 2.5 ms look-ahead / smoothing
  std::vector<float> pk(n), g(n), sm(n);
  for (size_t i = 0; i < n; i++) { float m = 0; for (int c = 0; c < a.ch; c++) m = std::max(m, std::fabs(a.d[i * a.ch + c])); pk[i] = m; }
  // sliding max over [i-L, i+L]
  std::deque<size_t> dq;
  for (size_t i = 0; i < n + L; i++) {
    if (i < n) { while (!dq.empty() && pk[dq.back()] <= pk[i]) dq.pop_back(); dq.push_back(i); }
    if (i >= (size_t)L) { const size_t o = i - L; while (!dq.empty() && dq.front() + L < o) dq.pop_front(); const float m = pk[dq.front()]; g[o] = m > ceilLin ? ceilLin / m : 1.f; }
  }
  double acc = 0; for (int i = -L; i <= L; i++) acc += g[clampi(i, 0, (int)n - 1)];
  for (size_t i = 0; i < n; i++) { sm[i] = (float)(acc / (2 * L + 1)); acc += g[std::min(n - 1, i + L + 1)] - g[i >= (size_t)L ? i - L : 0]; }
  for (size_t i = 0; i < n; i++) for (int c = 0; c < a.ch; c++) a.d[i * a.ch + c] *= sm[i];
}

// Spec 207: 75 Hz wind / handling-rumble high-pass, 4th order Butterworth (two biquads), run forward then backward = zero phase.
void rumbleFilter(Audio& a, float hz) {
  if (a.d.empty() || a.sr < 8000) return;
  const double w0 = 2.0 * M_PI * hz / a.sr, c = std::cos(w0), sn = std::sin(w0);
  const double Q[2] = {0.5411961, 1.3065630};
  for (int sec = 0; sec < 2; sec++) {
    const double al = sn / (2.0 * Q[sec]), a0 = 1 + al;
    const double b0 = (1 + c) / 2 / a0, b1 = -(1 + c) / a0, b2 = b0, a1 = -2 * c / a0, a2 = (1 - al) / a0;
    for (int ch = 0; ch < a.ch; ch++) for (int dir = 0; dir < 2; dir++) {
      double x1 = 0, x2 = 0, y1 = 0, y2 = 0; const long n = (long)a.frames();
      for (long k = 0; k < n; k++) {
        const long i = dir ? n - 1 - k : k; float& v = a.d[(size_t)i * a.ch + ch];
        const double x = v, y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2; x2 = x1; x1 = x; y2 = y1; y1 = y; v = (float)y;
      }
    }
  }
}

// Spec 184/72: inter-sample (true) peak in dBFS, estimated on a 4x Catmull-Rom oversampled signal.
float truePeakDb(const Audio& a) {
  float pk = 0; const long n = (long)a.frames();
  for (int ch = 0; ch < a.ch; ch++) {
    auto at = [&](long i) { i = std::max(0L, std::min(n - 1, i)); return a.d[(size_t)i * a.ch + ch]; };
    for (long i = 0; i + 1 < n; i++) {
      const float p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2); pk = std::max(pk, std::fabs(p1));
      for (int q = 1; q < 4; q++) { const float t = q * 0.25f; pk = std::max(pk, std::fabs(0.5f * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t * t * t))); }
    }
  }
  return pk > 1e-9f ? 20.f * std::log10(pk) : -180.f;
}

void normalizeLufs(Audio& a, double target, double ceilingDb) {
  const float ceilLin = (float)std::pow(10.0, ceilingDb / 20.0);
  for (int pass = 0; pass < 3; pass++) {
    const double m = measureLufs(a);
    if (m <= -69.0) return;
    const double err = target - m;
    if (std::fabs(err) < 0.15 && pass > 0) break;
    const float g = (float)std::pow(10.0, err / 20.0);
    for (auto& s : a.d) s *= g;
    limit(a, ceilLin);
  }
  for (int k = 0; k < 3; k++) {                    // true-peak ceiling: sample peaks can hide inter-sample overshoot
    const float tp = truePeakDb(a); if (tp <= (float)ceilingDb + 0.02f) break;
    limit(a, ceilLin * std::pow(10.f, ((float)ceilingDb - tp - 0.1f) / 20.f));
  }
}

void duck(Audio& mus, const Audio& voice, float depthDb) {
  Audio v = toMono(voice); if (v.sr != mus.sr) v = resample(v, mus.sr);
  const size_t n = mus.frames();
  const int w = std::max(1, mus.sr / 50);
  const float depth = std::pow(10.f, depthDb / 20.f);
  float g = 1.f; const float at = std::exp(-1.f / (0.03f * mus.sr)), rl = std::exp(-1.f / (0.4f * mus.sr));
  double acc = 0; std::vector<double> sq(v.d.size()); for (size_t i = 0; i < sq.size(); i++) sq[i] = (double)v.d[i] * v.d[i];
  for (size_t i = 0; i < n; i++) {
    if (i < sq.size()) acc += sq[i];
    if (i >= (size_t)w && i - w < sq.size()) acc -= sq[i - w];
    const float rmsDb = 10.f * std::log10((float)(acc / w) + 1e-10f);
    const float target = rmsDb > -50.f ? depth : 1.f;
    const float k = target < g ? at : rl;
    g = k * g + (1.f - k) * target;
    for (int c = 0; c < mus.ch; c++) mus.d[i * mus.ch + c] *= g;
  }
}

// =============================================================================== synthesis
static void mixAt(Audio& a, size_t at, const std::vector<float>& s, float gain) {
  for (size_t i = 0; i < s.size(); i++) { if (at + i >= a.frames()) break; for (int c = 0; c < a.ch; c++) a.d[(at + i) * a.ch + c] += s[i] * gain; }
}
void addWhoosh(Audio& a, double t, double dur, float gain, uint32_t seed) {
  const size_t n = (size_t)(dur * a.sr); std::vector<float> s(n); uint32_t r = seed * 2654435761u + 1;
  double lp1 = 0, lp2 = 0;
  for (size_t i = 0; i < n; i++) {
    r = r * 1664525u + 1013904223u; const float nz = ((r >> 8) / 8388608.f) - 1.f;
    const double u = (double)i / n, fc = 250.0 * std::pow(14.0, u);  // 250 Hz -> 3.5 kHz sweep
    const double k = 1.0 - std::exp(-2 * 3.14159265358979 * fc / a.sr);
    lp1 += k * (nz - lp1); lp2 += k * (lp1 - lp2);
    const double env = std::sin(3.14159265358979 * u); s[i] = (float)((lp1 - lp2) * 4.0 * env * env);
  }
  mixAt(a, (size_t)(t * a.sr), s, gain);
}
void addImpact(Audio& a, double t, float gain, uint32_t seed) {
  const size_t n = (size_t)(0.45 * a.sr); std::vector<float> s(n); uint32_t r = seed * 747796405u + 3; double ph = 0;
  for (size_t i = 0; i < n; i++) {
    const double u = (double)i / a.sr; const double f = 38.0 + 110.0 * std::exp(-u / 0.05); ph += 2 * 3.14159265358979 * f / a.sr;
    r = r * 1664525u + 1013904223u; const float nz = ((r >> 8) / 8388608.f) - 1.f;
    s[i] = (float)(std::sin(ph) * std::exp(-u / 0.14) + nz * 0.5 * std::exp(-u / 0.012));
  }
  mixAt(a, (size_t)(t * a.sr), s, gain);
}
void addClick(Audio& a, double t, float gain) {
  const size_t n = (size_t)(0.004 * a.sr); std::vector<float> s(n); for (size_t i = 0; i < n; i++) s[i] = (float)(std::sin(2 * 3.14159265358979 * 2400.0 * i / a.sr) * std::exp(-(double)i / (0.0008 * a.sr)));
  mixAt(a, (size_t)(t * a.sr), s, gain);
}

std::vector<float> roomImpulse(int sr, float lx, float ly, float lz, float rt60, uint32_t seed) {
  const size_t n = (size_t)(rt60 * sr * 1.05f); std::vector<float> ir(n, 0.f); uint32_t r = seed;
  auto rnd = [&]() { r = r * 1664525u + 1013904223u; return ((r >> 8) / 8388608.f) - 1.f; };
  ir[0] = 1.f;
  // early reflections: six first-order wall images
  const float dims[3] = {lx, ly, lz};
  for (int d = 0; d < 3; d++) for (int s = 0; s < 2; s++) { const size_t at = (size_t)((2.f * dims[d] * (s ? 0.65f : 0.35f)) / 343.f * sr); if (at < n) ir[at] += (s ? 0.45f : 0.55f) * (rnd() > 0 ? 1.f : -1.f); }
  // modal region (Helmholtz eigenfrequencies of a rectangular room) below 300 Hz
  for (int nx = 0; nx < 5; nx++) for (int ny = 0; ny < 5; ny++) for (int nz = 0; nz < 5; nz++) {
    if (!(nx | ny | nz)) continue;
    const float f = 171.5f * std::sqrt((nx / lx) * (nx / lx) + (ny / ly) * (ny / ly) + (nz / lz) * (nz / lz));
    if (f > 300.f) continue;
    const float ph = rnd() * 3.14159f, amp = 0.05f / (1.f + nx + ny + nz);
    for (size_t i = 0; i < n; i++) ir[i] += amp * std::sin(2 * 3.14159265f * f * i / sr + ph) * std::exp(-6.9f * i / (rt60 * sr));
  }
  // diffuse tail with frequency-dependent decay (air absorption)
  float lp = 0; const size_t t0 = (size_t)(0.012f * sr);
  for (size_t i = t0; i < n; i++) { const float u = (float)i / sr; const float k = 0.15f + 0.8f * std::exp(-u / (rt60 * 0.5f)); lp += k * (rnd() - lp); ir[i] += lp * 0.25f * std::exp(-6.9f * u / rt60) * std::min(1.f, (float)(i - t0) / (0.01f * sr)); }
  return ir;
}

void applyReverb(Audio& a, const std::vector<float>& ir, float wet) {
  if (a.d.empty() || ir.empty() || wet <= 0.f) return;
  const size_t M = ir.size(), B = 8192, F = pow2ge(B + M);
  std::vector<cpx> H(F, cpx(0, 0)); double e = 0; for (size_t i = 0; i < M; i++) { H[i] = cpx(ir[i], 0); e += (double)ir[i] * ir[i]; }
  const float norm = (float)(1.0 / std::sqrt(e + 1e-9)); fft(H, false);
  const size_t n = a.frames();
  for (int c = 0; c < a.ch; c++) {
    std::vector<float> out(n + M, 0.f);
    for (size_t s0 = 0; s0 < n; s0 += B) {
      std::vector<cpx> X(F, cpx(0, 0)); const size_t len = std::min(B, n - s0);
      for (size_t i = 0; i < len; i++) X[i] = cpx(a.d[(s0 + i) * a.ch + c], 0);
      fft(X, false); for (size_t k = 0; k < F; k++) X[k] *= H[k]; fft(X, true);
      for (size_t i = 0; i < len + M && s0 + i < out.size(); i++) out[s0 + i] += X[i].real();
    }
    for (size_t i = 0; i < n; i++) a.d[i * a.ch + c] = a.d[i * a.ch + c] * (1.f - wet) + out[i] * norm * wet * 0.5f;
  }
}

Audio dopplerBinaural(const Audio& in, const std::vector<float>& x, const std::vector<float>& size, double fps) {
  Audio mono = toMono(in), o; o.sr = mono.sr; o.ch = 2; const size_t n = mono.d.size(); o.d.assign(n * 2, 0.f);
  if (x.empty()) return o;
  auto at = [&](const std::vector<float>& v, double t) { const double p = clampf((float)(t * fps), 0.f, (float)(v.size() - 1)); const size_t i = (size_t)p; const float f = (float)(p - i); return v[i] * (1 - f) + v[std::min(v.size() - 1, i + 1)] * f; };
  for (size_t i = 0; i < n; i++) {
    const double t = (double)i / o.sr; const float X = at(x, t) * 3.f, sz = size.empty() ? 0.5f : at(size, t), Z = 1.2f + (1.f - sz) * 6.f;
    for (int e = 0; e < 2; e++) {
      const float ex = e == 0 ? -0.09f : 0.09f, d = std::sqrt((X - ex) * (X - ex) + Z * Z);
      const double pos = (double)i - d / 343.0 * o.sr;
      if (pos < 0) continue;
      const size_t i0 = (size_t)pos; const float f = (float)(pos - i0); const size_t i1 = std::min(n - 1, i0 + 1);
      o.d[i * 2 + e] = (mono.d[std::min(n - 1, i0)] * (1 - f) + mono.d[i1] * f) * std::min(2.f, 2.f / d) * (e == 0 ? std::sqrt(0.5f * (1.f - clampf(X / 3.f, -1.f, 1.f)) + 0.15f) : std::sqrt(0.5f * (1.f + clampf(X / 3.f, -1.f, 1.f)) + 0.15f));
    }
  }
  return o;
}

// =============================================================================== sync
double syncOffset(const Audio& a0, const Audio& b0, double maxSec, float* conf) {
  Audio a = resample(toMono(a0), 8000), b = resample(toMono(b0), 8000);
  const size_t lim = 8000 * 120; if (a.d.size() > lim) a.d.resize(lim); if (b.d.size() > lim) b.d.resize(lim);
  const size_t F = pow2ge(a.d.size() + b.d.size());
  std::vector<cpx> A(F, cpx(0, 0)), B(F, cpx(0, 0));
  for (size_t i = 0; i < a.d.size(); i++) A[i] = cpx(a.d[i], 0);
  for (size_t i = 0; i < b.d.size(); i++) B[i] = cpx(b.d[i], 0);
  fft(A, false); fft(B, false);
  for (size_t k = 0; k < F; k++) { cpx v = A[k] * std::conj(B[k]); const float m = std::abs(v); A[k] = m > 1e-9f ? v / (m + 1e-3f * 0.f) : cpx(0, 0); }  // PHAT weighting
  fft(A, true);
  const int ml = (int)(maxSec * 8000);
  float best = -1e30f; int bk = 0; double sum = 0; int cnt = 0;
  for (int k = -ml; k <= ml; k++) { const float v = A[(size_t)((k + (long)F) % (long)F)].real(); sum += std::fabs(v); cnt++; if (v > best) { best = v; bk = k; } }
  if (conf) *conf = (float)clampf((float)(best / (sum / std::max(1, cnt) * 12.0)), 0.f, 1.f);
  return -(double)bk / 8000.0;
}

// =============================================================================== editing helpers
void appendSegment(Audio& dst, const Audio& src, double t0, double t1, double fadeSec) {
  const size_t F = (size_t)(fadeSec * src.sr), n = src.frames();
  const size_t s0 = std::min(n, (size_t)std::max(0.0, t0 * src.sr)), s1 = std::min(n, (size_t)(t1 * src.sr) + F);
  if (dst.d.empty()) { dst.sr = src.sr; dst.ch = src.ch; }
  size_t base = dst.frames(), ov = 0;
  if (base >= F && F > 0 && dst.d.size() > 0) { base -= F; ov = F; }
  dst.d.resize((base + (s1 - s0)) * dst.ch, 0.f);
  for (size_t i = 0; i < s1 - s0; i++) for (int c = 0; c < dst.ch; c++) {
    const float v = src.d[(s0 + i) * src.ch + std::min(c, src.ch - 1)];
    float& d = dst.d[(base + i) * dst.ch + c];
    if (i < ov) { const float r = (float)(i + 1) / (ov + 1); d = d * std::sqrt(1.f - r) + v * std::sqrt(r); } else d = v;
  }
}

void changeSpeed(Audio& a, float speed) {
  if (speed <= 0.01f || std::fabs(speed - 1.f) < 1e-3f) return;
  const size_t n = a.frames(), m = (size_t)(n / speed); std::vector<float> o(m * a.ch);
  for (size_t i = 0; i < m; i++) { const double p = i * (double)speed; const size_t i0 = std::min(n - 1, (size_t)p), i1 = std::min(n - 1, i0 + 1); const float f = (float)(p - i0);
    for (int c = 0; c < a.ch; c++) o[i * a.ch + c] = a.d[i0 * a.ch + c] * (1 - f) + a.d[i1 * a.ch + c] * f; }
  a.d.swap(o);
}

// =============================================================================== captions
std::string toSrt(const std::vector<CaptionLine>& L) {
  std::string s; char b[96]; int i = 1;
  auto ts = [&](double t, char* o) { const int ms = (int)std::lround(t * 1000); snprintf(o, 32, "%02d:%02d:%02d,%03d", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000); };
  for (auto& l : L) { char a[32], c[32]; ts(l.t0, a); ts(l.t1, c); snprintf(b, sizeof b, "%d\n%s --> %s\n", i++, a, c); s += b; s += l.text + "\n\n"; }
  return s;
}
std::vector<CaptionLine> parseSrt(const std::string& s) {
  std::vector<CaptionLine> out; std::istringstream in(s); std::string line;
  while (std::getline(in, line)) {
    int h1, m1, s1, ms1, h2, m2, s2, ms2;
    if (sscanf(line.c_str(), "%d:%d:%d,%d --> %d:%d:%d,%d", &h1, &m1, &s1, &ms1, &h2, &m2, &s2, &ms2) == 8) {
      CaptionLine l; l.t0 = h1 * 3600 + m1 * 60 + s1 + ms1 / 1000.0; l.t1 = h2 * 3600 + m2 * 60 + s2 + ms2 / 1000.0;
      std::string t; while (std::getline(in, line) && !line.empty() && line != "\r") { if (!t.empty()) t += ' '; t += line; if (!t.empty() && t.back() == '\r') t.pop_back(); }
      l.text = t; out.push_back(l);
    }
  }
  return out;
}
const CaptionLine* captionAt(const std::vector<CaptionLine>& L, double t, float* progress) {
  for (auto& l : L) if (t >= l.t0 && t < l.t1) { if (progress) *progress = (float)((t - l.t0) / std::max(1e-3, l.t1 - l.t0)); return &l; }
  return nullptr;
}

#ifdef OC_WHISPER
#include "whisper.h"
bool asrAvailable() { return true; }
bool asrTranscribe(const Audio& a16, const std::string& model, std::vector<CaptionLine>& out) {
  whisper_context_params cp = whisper_context_default_params();
  whisper_context* ctx = whisper_init_from_file_with_params(model.c_str(), cp);
  if (!ctx) return false;
  whisper_full_params p = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  p.print_progress = false; p.print_realtime = false; p.print_timestamps = false; p.translate = false; p.n_threads = 2; p.language = "auto";
  const int rc = whisper_full(ctx, p, a16.d.data(), (int)a16.d.size());
  if (rc == 0) for (int i = 0; i < whisper_full_n_segments(ctx); i++) { CaptionLine l; l.t0 = whisper_full_get_segment_t0(ctx, i) / 100.0; l.t1 = whisper_full_get_segment_t1(ctx, i) / 100.0; l.text = whisper_full_get_segment_text(ctx, i); out.push_back(l); }
  whisper_free(ctx);
  return rc == 0;
}
#else
bool asrAvailable() { return false; }
bool asrTranscribe(const Audio&, const std::string&, std::vector<CaptionLine>&) { return false; }
#endif

}  // namespace oc
