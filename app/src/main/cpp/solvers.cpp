#include "solvers.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <numeric>

#include "guard.h"

namespace oc {

// ------------------------------------------------------------------------------------------------ [1]
std::vector<double> bayesPosterior(const std::vector<GaussClass>& cl, const std::vector<double>& x) {
  std::vector<double> lp(cl.size());
  for (size_t k = 0; k < cl.size(); k++) {
    double l = std::log(std::max(cl[k].prior, 1e-9));
    for (size_t i = 0; i < x.size() && i < cl[k].mu.size(); i++) { const double s = std::max(cl[k].sigma[i], 1e-6), z = (x[i] - cl[k].mu[i]) / s; l += -0.5 * z * z - std::log(s); }
    lp[k] = l;
  }
  const double mx = *std::max_element(lp.begin(), lp.end()); double sum = 0;
  for (double& v : lp) { v = std::exp(v - mx); sum += v; }
  for (double& v : lp) v /= sum;
  return lp;
}

// ------------------------------------------------------------------------------------------------ [2]
std::vector<double> nelderMead(const std::function<double(const std::vector<double>&)>& f, std::vector<double> x0, const std::vector<double>& lo, const std::vector<double>& hi, int maxIter, double* fbest) {
  const size_t n = x0.size();
  auto clampv = [&](std::vector<double>& v) { for (size_t i = 0; i < n; i++) v[i] = std::max(lo[i], std::min(hi[i], v[i])); };
  clampv(x0);
  std::vector<std::vector<double>> s(n + 1, x0); std::vector<double> fv(n + 1);
  for (size_t i = 0; i < n; i++) { s[i + 1][i] += 0.15 * (hi[i] - lo[i]) * (s[i + 1][i] + 0.15 * (hi[i] - lo[i]) > hi[i] ? -1 : 1); clampv(s[i + 1]); }
  for (size_t i = 0; i <= n; i++) fv[i] = f(s[i]);
  for (int it = 0; it < maxIter; it++) {
    std::vector<size_t> o(n + 1); std::iota(o.begin(), o.end(), 0); std::sort(o.begin(), o.end(), [&](size_t a, size_t b) { return fv[a] < fv[b]; });
    std::vector<std::vector<double>> s2(n + 1); std::vector<double> f2(n + 1); for (size_t i = 0; i <= n; i++) { s2[i] = s[o[i]]; f2[i] = fv[o[i]]; } s = s2; fv = f2;
    std::vector<double> c(n, 0.0); for (size_t i = 0; i < n; i++) for (size_t j = 0; j < n; j++) c[j] += s[i][j] / n;
    auto pt = [&](double t) { std::vector<double> p(n); for (size_t j = 0; j < n; j++) p[j] = c[j] + t * (s[n][j] - c[j]); clampv(p); return p; };
    auto xr = pt(-1.0); const double fr = f(xr);
    if (fr < fv[0]) { auto xe = pt(-2.0); const double fe = f(xe); if (fe < fr) { s[n] = xe; fv[n] = fe; } else { s[n] = xr; fv[n] = fr; } }
    else if (fr < fv[n - 1]) { s[n] = xr; fv[n] = fr; }
    else { auto xc = pt(fr < fv[n] ? -0.5 : 0.5); const double fc = f(xc); if (fc < std::min(fr, fv[n])) { s[n] = xc; fv[n] = fc; } else { for (size_t i = 1; i <= n; i++) { for (size_t j = 0; j < n; j++) s[i][j] = s[0][j] + 0.5 * (s[i][j] - s[0][j]); fv[i] = f(s[i]); } } }
  }
  size_t b = std::min_element(fv.begin(), fv.end()) - fv.begin(); if (fbest) *fbest = fv[b]; return s[b];
}

// ------------------------------------------------------------------------------------------------ [3]
std::vector<int> viterbiShotScales(const std::vector<std::array<double, 3>>& e) {
  const int T = (int)e.size(); if (!T) return {};
  // A[from][to]: repeating a scale is a jump cut (very costly); W->M, M->C, C->M, M->W rhythm is rewarded; W<->C is acceptable
  const double A[3][3] = {{-2.5, 0.0, -0.6}, {-0.2, -2.5, -0.2}, {-0.6, 0.0, -2.5}};
  std::vector<std::array<double, 3>> d(T); std::vector<std::array<int, 3>> bp(T);
  for (int s = 0; s < 3; s++) d[0][s] = e[0][s];
  for (int t = 1; t < T; t++) for (int s = 0; s < 3; s++) { double best = -1e300; int bi = 0; for (int p = 0; p < 3; p++) { const double v = d[t - 1][p] + A[p][s]; if (v > best) { best = v; bi = p; } } d[t][s] = best + e[t][s]; bp[t][s] = bi; }
  std::vector<int> path(T); int s = 0; for (int k = 1; k < 3; k++) if (d[T - 1][k] > d[T - 1][s]) s = k;
  for (int t = T - 1; t >= 0; t--) { path[t] = s; if (t) s = bp[t][s]; }
  return path;
}

// ------------------------------------------------------------------------------------------------ [4]
JlCut solveJlCut(double aheadMs, double speechDb, double musicDb) {
  // utilities on a grid; voice wants intelligibility (music well below the voice while it speaks, lead long enough to cover the onset),
  // music wants momentum (little ducking, a lead that does not cut a phrase early). Alternate best responses until neither changes.
  double lead = -150, gain = -6; const double dMin = -900, dMax = 450;
  auto uVoice = [&](double l, double g) { const double snr = speechDb - (musicDb + g); const double cover = std::min(1.0, std::max(0.0, (-l) / std::max(60.0, aheadMs))); return std::min(snr, 18.0) / 18.0 + 0.6 * cover - 0.0008 * std::fabs(std::min(0.0, l) + 400); };
  auto uMusic = [&](double l, double g) { return 1.0 + g / 24.0 - 0.0004 * std::fabs(l); };
  for (int it = 0; it < 12; it++) {
    double bl = lead, bg = gain, bu = -1e9;
    for (double l = dMin; l <= dMax; l += 30) { const double u = uVoice(l, gain) + 0.5 * uMusic(l, gain); if (u > bu) { bu = u; bl = l; } }
    double bu2 = -1e9; for (double g = -24; g <= 0; g += 1) { const double u = 0.5 * uVoice(bl, g) + uMusic(bl, g); if (u > bu2) { bu2 = u; bg = g; } }
    const bool same = std::fabs(bl - lead) < 1 && std::fabs(bg - gain) < 0.01;
    lead = bl; gain = bg;
    if (same) break;
  }
  return {lead, gain};
}

// ------------------------------------------------------------------------------------------------ [5]
void TasteLearner::update(const float x[D], float y, float lambda) {
  // diagonal recursive least squares per weight: stable, constant memory, and enough for a handful of nearly independent sliders
  float e = y; for (int i = 0; i < D; i++) e -= w[i] * x[i];
  for (int i = 0; i < D; i++) { const float xi = x[i]; const float k = p[i] * xi / (lambda + xi * p[i] * xi); w[i] += k * e; p[i] = (p[i] - k * xi * p[i]) / lambda; p[i] = std::min(p[i], 1000.f); }
}
float TasteLearner::predict(const float x[D]) const { float s = 0; for (int i = 0; i < D; i++) s += w[i] * x[i]; return s; }
std::string TasteLearner::serialize() const {
  uint8_t b[32]; std::memcpy(b, w, 32); return base64Encode(b, 32);
}
bool TasteLearner::parse(const std::string& s, TasteLearner& t) {
  std::vector<uint8_t> v; if (!base64Decode(s, v) || v.size() != 32) return false;
  std::memcpy(t.w, v.data(), 32); for (float& f : t.w) if (!(f > -100.f && f < 100.f)) f = 0.f; return true;
}

// ------------------------------------------------------------------------------------------------ [6]
float minJerk(float u) { u = u < 0.f ? 0.f : (u > 1.f ? 1.f : u); return u * u * u * (10.f + u * (-15.f + 6.f * u)); }

// ------------------------------------------------------------------------------------------------ [8]
int Ucb1::pick(double c) const {
  int best = 0; double bv = -1e300;
  for (size_t i = 0; i < n.size(); i++) { if (n[i] == 0) return (int)i; const double v = sum[i] / n[i] + c * std::sqrt(std::log((double)std::max(1, total)) / n[i]); if (v > bv) { bv = v; best = (int)i; } }
  return best;
}

// ------------------------------------------------------------------------------------------------ [9]
std::vector<double> allocateBits(const std::vector<double>& c, const std::vector<double>& ns, double total) {
  // D_i = c_i 2^(-2 R_i / n_i) -> dD/dR = -(2 ln2 / n_i) D_i = -lambda  => R_i = (n_i / 2) log2(2 ln2 c_i / (n_i lambda)); bisection on lambda hits the total
  const size_t m = c.size(); std::vector<double> R(m, 0.0); if (!m) return R;
  auto rates = [&](double lam) { double t = 0; for (size_t i = 0; i < m; i++) { R[i] = std::max(0.0, 0.5 * ns[i] * std::log2(2.0 * std::log(2.0) * c[i] / (ns[i] * lam))); t += R[i]; } return t; };
  double lo = 1e-12, hi = 1e12; for (int it = 0; it < 200; it++) { const double mid = std::sqrt(lo * hi); if (rates(mid) > total) lo = mid; else hi = mid; }
  rates(hi); return R;
}

// ------------------------------------------------------------------------------------------------ [10]
Mass dempster(const Mass& x, const Mass& y, double* conflict) {
  const double K = x.a * y.b + x.b * y.a;
  Mass r; const double n = std::max(1e-9, 1.0 - K);
  r.a = (x.a * y.a + x.a * y.th + x.th * y.a) / n; r.b = (x.b * y.b + x.b * y.th + x.th * y.b) / n; r.th = (x.th * y.th) / n;
  if (conflict) *conflict = K;
  return r;
}

// ------------------------------------------------------------------------------------------------ [13]
std::vector<int> hungarian(const std::vector<std::vector<double>>& a) {
  const int n = (int)a.size(); if (!n) return {}; const int m = (int)a[0].size();
  const double INF = std::numeric_limits<double>::infinity();
  std::vector<double> u(n + 1), v(m + 1); std::vector<int> p(m + 1), way(m + 1);
  for (int i = 1; i <= n; i++) {
    p[0] = i; int j0 = 0; std::vector<double> minv(m + 1, INF); std::vector<char> used(m + 1, false);
    do {
      used[j0] = true; const int i0 = p[j0]; double delta = INF; int j1 = 0;
      for (int j = 1; j <= m; j++) if (!used[j]) { const double cur = a[i0 - 1][j - 1] - u[i0] - v[j]; if (cur < minv[j]) { minv[j] = cur; way[j] = j0; } if (minv[j] < delta) { delta = minv[j]; j1 = j; } }
      for (int j = 0; j <= m; j++) if (used[j]) { u[p[j]] += delta; v[j] -= delta; } else minv[j] -= delta;
      j0 = j1;
    } while (p[j0] != 0);
    do { const int j1 = way[j0]; p[j0] = p[j1]; j0 = j1; } while (j0);
  }
  std::vector<int> ans(n, -1); for (int j = 1; j <= m; j++) if (p[j]) ans[p[j] - 1] = j - 1; return ans;
}

// ------------------------------------------------------------------------------------------------ [14]
double combTempoBpm(const std::vector<float>& nv, double fps) {
  if (nv.size() < 32) return 0;
  double best = 0, bs = -1;
  for (double bpm = 60; bpm <= 180; bpm += 0.5) {   // comb filter resonance: sum the novelty at multiples of the candidate period
    const double per = fps * 60.0 / bpm; double s = 0; int cnt = 0;
    for (int k = 0; k * per < (double)nv.size() - 1; k++) { const double pos = k * per; const int i = (int)pos; const double fr = pos - i; s += nv[i] * (1 - fr) + nv[std::min((size_t)i + 1, nv.size() - 1)] * fr; cnt++; }
    s /= std::max(1, cnt); const double w = std::exp(-0.5 * std::pow(std::log2(bpm / 110.0) / 0.7, 2));   // mild preference around 110 BPM, as listeners do
    if (s * w > bs) { bs = s * w; best = bpm; }
  }
  return best;
}
double snapToGrid(double t, double beat, double first, double tol, int div) {
  const double step = beat / div; const double k = std::round((t - first) / step); const double g = first + k * step;
  return std::fabs(g - t) <= tol ? g : t;
}

// ------------------------------------------------------------------------------------------------ [20]
std::vector<int> rdp(const std::vector<float>& y, float eps) {
  const int n = (int)y.size(); if (n < 3) { std::vector<int> r(n); std::iota(r.begin(), r.end(), 0); return r; }
  std::vector<char> keep(n, 0); keep[0] = keep[n - 1] = 1; std::vector<std::pair<int, int>> st{{0, n - 1}};
  while (!st.empty()) {
    auto [a, b] = st.back(); st.pop_back(); double md = 0; int mi = -1;
    for (int i = a + 1; i < b; i++) { const double t = (double)(i - a) / (b - a); const double d = std::fabs(y[i] - (y[a] + (y[b] - y[a]) * t)); if (d > md) { md = d; mi = i; } }
    if (mi >= 0 && md > eps) { keep[mi] = 1; st.push_back({a, mi}); st.push_back({mi, b}); }
  }
  std::vector<int> r; for (int i = 0; i < n; i++) if (keep[i]) r.push_back(i); return r;
}

// ------------------------------------------------------------------------------------------------ [30]
std::array<uint8_t, 32> blake3Small(const uint8_t* data, size_t n) {
  static const uint32_t IV[8] = {0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au, 0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u};
  static const uint8_t P[16] = {2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};
  uint32_t m[16] = {}; uint8_t blk[64] = {}; if (n > 64) n = 64; if (n) std::memcpy(blk, data, n);
  for (int i = 0; i < 16; i++) m[i] = (uint32_t)blk[4 * i] | (uint32_t)blk[4 * i + 1] << 8 | (uint32_t)blk[4 * i + 2] << 16 | (uint32_t)blk[4 * i + 3] << 24;
  uint32_t v[16] = {IV[0], IV[1], IV[2], IV[3], IV[4], IV[5], IV[6], IV[7], IV[0], IV[1], IV[2], IV[3], 0, 0, (uint32_t)n, 1u | 2u | 8u};   // CHUNK_START | CHUNK_END | ROOT
  auto rotr = [](uint32_t x, int k) { return x >> k | x << (32 - k); };
  auto g = [&](int a, int b, int c, int d, uint32_t x, uint32_t y) { v[a] = v[a] + v[b] + x; v[d] = rotr(v[d] ^ v[a], 16); v[c] += v[d]; v[b] = rotr(v[b] ^ v[c], 12); v[a] = v[a] + v[b] + y; v[d] = rotr(v[d] ^ v[a], 8); v[c] += v[d]; v[b] = rotr(v[b] ^ v[c], 7); };
  for (int r = 0; r < 7; r++) {
    g(0, 4, 8, 12, m[0], m[1]); g(1, 5, 9, 13, m[2], m[3]); g(2, 6, 10, 14, m[4], m[5]); g(3, 7, 11, 15, m[6], m[7]);
    g(0, 5, 10, 15, m[8], m[9]); g(1, 6, 11, 12, m[10], m[11]); g(2, 7, 8, 13, m[12], m[13]); g(3, 4, 9, 14, m[14], m[15]);
    uint32_t t[16]; for (int i = 0; i < 16; i++) t[i] = m[P[i]]; std::memcpy(m, t, sizeof m);
  }
  std::array<uint8_t, 32> out{}; for (int i = 0; i < 8; i++) { const uint32_t w = v[i] ^ v[i + 8]; for (int k = 0; k < 4; k++) out[4 * i + k] = (uint8_t)(w >> (8 * k)); }
  return out;
}
uint64_t Xoshiro256::next() {
  auto rotl = [](uint64_t x, int k) { return x << k | x >> (64 - k); };
  const uint64_t r = rotl(s[1] * 5, 7) * 9, t = s[1] << 17; s[2] ^= s[0]; s[3] ^= s[1]; s[1] ^= s[2]; s[0] ^= s[3]; s[2] ^= t; s[3] = rotl(s[3], 45); return r;
}
Xoshiro256 frameRng(uint64_t master, uint32_t scene, uint32_t frame) {
  uint8_t b[16]; std::memcpy(b, &master, 8); std::memcpy(b + 8, &scene, 4); std::memcpy(b + 12, &frame, 4);
  const auto h = blake3Small(b, 16); uint64_t w[4]; std::memcpy(w, h.data(), 32); return Xoshiro256(w[0], w[1], w[2], w[3]);
}

// ------------------------------------------------------------------------------------------------ [40]
double goldenSection(const std::function<double(double)>& f, double lo, double hi, int maxEval) {
  const double phi = 0.6180339887498949; double a = lo, b = hi, c = b - phi * (b - a), d = a + phi * (b - a), fc = f(c), fd = f(d); int ev = 2;
  while (ev < maxEval) { if (fc < fd) { b = d; d = c; fd = fc; c = b - phi * (b - a); fc = f(c); } else { a = c; c = d; fc = fd; d = a + phi * (b - a); fd = f(d); } ev++; }
  return 0.5 * (a + b);
}

// ------------------------------------------------------------------------------------------------ [46] [47] [49]
int ringDepth(double freeBytes, double slotBytes, double slope) {
  int fit = (int)std::floor(0.7 * freeBytes / std::max(1.0, slotBytes)); int depth = std::max(7, std::min(11, fit));
  if (slope > 0.05) depth = std::max(7, depth - 2);            // heating up: shallower lookahead, less work in flight
  return depth;
}
double estimateOutputBytes(double s, double vbps, double abps) { return 1.15 * s * (vbps + abps) / 8.0; }
uint64_t cacheKey(uint64_t clipHash, uint32_t a, uint32_t b, uint64_t mask) {
  uint8_t buf[28]; std::memcpy(buf, &clipHash, 8); std::memcpy(buf + 8, &a, 4); std::memcpy(buf + 12, &b, 4); std::memcpy(buf + 16, &mask, 8);
  const auto h = blake3Small(buf, 24); uint64_t k; std::memcpy(&k, h.data(), 8); return k;
}

}  // namespace oc
