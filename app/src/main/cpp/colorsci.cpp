#include "colorsci.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "guard.h"

namespace oc {

namespace {
inline float toLin(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
inline float toSrgb(float v) { return v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(std::max(v, 0.f), 1.f / 2.4f) - 0.055f; }
inline float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
}  // namespace

void srgbToOklab(const float rgb[3], float lab[3]) {
  const float r = toLin(clamp01(rgb[0])), g = toLin(clamp01(rgb[1])), b = toLin(clamp01(rgb[2]));
  const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
  const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
  const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
  lab[0] = 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s;
  lab[1] = 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s;
  lab[2] = 0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s;
}
void oklabToSrgb(const float lab[3], float rgb[3]) {
  const float l_ = lab[0] + 0.3963377774f * lab[1] + 0.2158037573f * lab[2];
  const float m_ = lab[0] - 0.1055613458f * lab[1] - 0.0638541728f * lab[2];
  const float s_ = lab[0] - 0.0894841775f * lab[1] - 1.2914855480f * lab[2];
  const float l = l_ * l_ * l_, m = m_ * m_ * m_, s = s_ * s_ * s_;
  const float r = 4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s;
  const float g = -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s;
  const float b = -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s;
  rgb[0] = toSrgb(r); rgb[1] = toSrgb(g); rgb[2] = toSrgb(b);
}
void gamutClip(float rgb[3]) {
  const float mn = std::min(rgb[0], std::min(rgb[1], rgb[2])), mx = std::max(rgb[0], std::max(rgb[1], rgb[2]));
  if (mn >= 0.f && mx <= 1.f) return;
  // bisect the chroma scale in OKLab so lightness and hue stay put
  float lab[3]; srgbToOklab(rgb, lab);
  // srgbToOklab clamps its input; recompute from the unclamped linear value instead
  (void)lab;
  const float y = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
  const float yc = clamp01(y);
  float lo = 0.f, hi = 1.f;
  for (int i = 0; i < 14; i++) {
    const float m = 0.5f * (lo + hi);
    float t[3]; for (int k = 0; k < 3; k++) t[k] = yc + (rgb[k] - y) * m;
    const float a = std::min(t[0], std::min(t[1], t[2])), b = std::max(t[0], std::max(t[1], t[2]));
    if (a >= 0.f && b <= 1.f) lo = m; else hi = m;
  }
  for (int k = 0; k < 3; k++) rgb[k] = clamp01(yc + (rgb[k] - y) * lo);
}

namespace {
float pqOetf(float nits) {   // absolute nits -> PQ signal
  const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
  const float y = std::pow(std::max(nits, 0.f) / 10000.f, m1);
  return std::pow((c1 + c2 * y) / (1.f + c3 * y), m2);
}
float pqEotf(float e) {
  const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
  const float p = std::pow(std::max(e, 0.f), 1.f / m2);
  return 10000.f * std::pow(std::max(p - c1, 0.f) / std::max(c2 - c3 * p, 1e-6f), 1.f / m1);
}
}  // namespace

void rgbToICtCp(const float rgb[3], float o[3]) {
  const float k = 203.f;   // SDR reference white in nits
  const float r = toLin(clamp01(rgb[0])) * k, g = toLin(clamp01(rgb[1])) * k, b = toLin(clamp01(rgb[2])) * k;
  // BT.709 -> BT.2020 primaries, then LMS (BT.2100)
  const float R = 0.6274f * r + 0.3293f * g + 0.0433f * b, G = 0.0691f * r + 0.9195f * g + 0.0114f * b, B = 0.0164f * r + 0.0880f * g + 0.8956f * b;
  const float L = pqOetf((1688.f * R + 2146.f * G + 262.f * B) / 4096.f), M = pqOetf((683.f * R + 2951.f * G + 462.f * B) / 4096.f), S = pqOetf((99.f * R + 309.f * G + 3688.f * B) / 4096.f);
  o[0] = 0.5f * L + 0.5f * M; o[1] = (6610.f * L - 13613.f * M + 7003.f * S) / 4096.f; o[2] = (17933.f * L - 17390.f * M - 543.f * S) / 4096.f;
}
void ictcpToRgb(const float ic[3], float rgb[3]) {
  const float I = ic[0], T = ic[1], P = ic[2];
  const float L = pqEotf(I + 0.00860904f * T + 0.11102963f * P), M = pqEotf(I - 0.00860904f * T - 0.11102963f * P), S = pqEotf(I + 0.56003134f * T - 0.32062717f * P);
  const float R = 3.4366066943f * L - 2.5064521187f * M + 0.0698454243f * S, G = -0.7913295556f * L + 1.9836004518f * M - 0.1922708962f * S, B = -0.0259498997f * L - 0.0989137147f * M + 1.1248636144f * S;
  const float r = 1.6605f * R - 0.5876f * G - 0.0728f * B, g = -0.1246f * R + 1.1329f * G - 0.0083f * B, b = -0.0182f * R - 0.1006f * G + 1.1187f * B;
  rgb[0] = toSrgb(clamp01(r / 203.f)); rgb[1] = toSrgb(clamp01(g / 203.f)); rgb[2] = toSrgb(clamp01(b / 203.f));
}

// ------------------------------------------------------------------------------------------------- Look DNA
namespace {
constexpr float kDom[3][2] = {{0.f, 1.f}, {-0.4f, 0.4f}, {-0.4f, 0.4f}};   // channel domains (L, a, b)
inline int binOf(float v, int ch) { const float t = (v - kDom[ch][0]) / (kDom[ch][1] - kDom[ch][0]); return std::max(0, std::min(127, (int)(t * 128.f))); }
}  // namespace

void OkHist::add(const uint8_t* p, int n) {
  for (int i = 0; i < n; i++) {
    const float rgb[3] = {p[i * 3] / 255.f, p[i * 3 + 1] / 255.f, p[i * 3 + 2] / 255.f}; float lab[3]; srgbToOklab(rgb, lab);
    for (int k = 0; k < 3; k++) c[k][binOf(lab[k], k)] += 1.f;
  }
}
float OkHist::total() const { float t = 0; for (int i = 0; i < 128; i++) t += c[0][i]; return t; }

bool LookDna::valid() const { return b[0] == 'O' && b[1] == 'C' && b[2] == 1 && crc32c(b, 252) == (uint32_t)(b[252] | b[253] << 8 | b[254] << 16 | (uint32_t)b[255] << 24); }

void LookDna::fromHist(const OkHist& h) {
  std::memset(b, 0, sizeof b); b[0] = 'O'; b[1] = 'C'; b[2] = 1;
  const float tot = std::max(1.f, h.total());
  for (int ch = 0; ch < 3; ch++) {
    int bin = 0; float cum = 0;
    for (int q = 0; q < kDnaQ; q++) {
      const float target = (q + 0.5f) / kDnaQ * tot;
      while (bin < 127 && cum + h.c[ch][bin] < target) { cum += h.c[ch][bin]; bin++; }
      const float within = h.c[ch][bin] > 0 ? (target - cum) / h.c[ch][bin] : 0.5f;
      const float v = kDom[ch][0] + (bin + clamp01(within)) / 128.f * (kDom[ch][1] - kDom[ch][0]);
      b[3 + ch * kDnaQ + q] = (uint8_t)std::lround(clamp01((v - kDom[ch][0]) / (kDom[ch][1] - kDom[ch][0])) * 255.f);
    }
  }
  const uint32_t c = crc32c(b, 252); b[252] = c & 255; b[253] = c >> 8 & 255; b[254] = c >> 16 & 255; b[255] = c >> 24 & 255;
}
std::string LookDna::toBase64() const { return base64Encode(b, 256); }
bool LookDna::fromBase64(const std::string& s, LookDna& o) {
  std::vector<uint8_t> v; if (!base64Decode(s, v) || v.size() != 256) return false;
  std::memcpy(o.b, v.data(), 256); return o.valid();
}
void LookDna::quantiles(float q[3][kDnaQ]) const {
  for (int ch = 0; ch < 3; ch++) for (int i = 0; i < kDnaQ; i++) q[ch][i] = kDom[ch][0] + b[3 + ch * kDnaQ + i] / 255.f * (kDom[ch][1] - kDom[ch][0]);
}

void transportCurves(const LookDna& hero, const LookDna& clip, float curves[3][33]) {
  float qh[3][kDnaQ], qc[3][kDnaQ]; hero.quantiles(qh); clip.quantiles(qc);
  for (int ch = 0; ch < 3; ch++)
    for (int i = 0; i < 33; i++) {
      const float x = kDom[ch][0] + (kDom[ch][1] - kDom[ch][0]) * i / 32.f;
      // F_clip(x): probability by interpolating the clip quantile function (monotone)
      float p;
      if (x <= qc[ch][0]) p = 0.f; else if (x >= qc[ch][kDnaQ - 1]) p = 1.f;
      else { int k = 0; while (k < kDnaQ - 2 && qc[ch][k + 1] < x) k++; const float d = qc[ch][k + 1] - qc[ch][k]; const float f = d > 1e-6f ? (x - qc[ch][k]) / d : 0.5f; p = (k + 0.5f + f) / kDnaQ; }
      // F_hero^-1(p)
      const float u = p * kDnaQ - 0.5f; const int k = std::max(0, std::min(kDnaQ - 2, (int)std::floor(u))); const float f = clamp01(u - k);
      curves[ch][i] = qh[ch][k] + (qh[ch][k + 1] - qh[ch][k]) * f;
      // outside the clip's own range keep the edge shift but fade it to nothing at the end of the domain (black stays black, white stays white)
      if (p <= 0.f) { const float shift = qh[ch][0] - qc[ch][0]; const float span = std::max(1e-4f, qc[ch][0] - kDom[ch][0]); curves[ch][i] = x + shift * clamp01((x - kDom[ch][0]) / span); }
      if (p >= 1.f) { const float shift = qh[ch][kDnaQ - 1] - qc[ch][kDnaQ - 1]; const float span = std::max(1e-4f, kDom[ch][1] - qc[ch][kDnaQ - 1]); curves[ch][i] = x + shift * clamp01((kDom[ch][1] - x) / span); }
      curves[ch][i] = std::max(kDom[ch][0], std::min(kDom[ch][1], curves[ch][i]));
    }
  for (int ch = 0; ch < 3; ch++) for (int i = 1; i < 33; i++) curves[ch][i] = std::max(curves[ch][i], curves[ch][i - 1]);   // monotone
}

void applyTransport(const float c[3][33], float amount, const float in[3], float out[3]) {
  float lab[3]; srgbToOklab(in, lab);
  float t[3];
  for (int ch = 0; ch < 3; ch++) {
    const float u = clamp01((lab[ch] - kDom[ch][0]) / (kDom[ch][1] - kDom[ch][0])) * 32.f; const int i = std::min(31, (int)u); const float f = u - i;
    t[ch] = c[ch][i] + (c[ch][i + 1] - c[ch][i]) * f;
  }
  // chroma follows the luma-dependent gain so a lightness move cannot turn colours muddy: move a/b by the transported amount
  // lightness is transported at full strength; chroma only at a third, because moving a/b is what repaints content (blue sky -> grey haze)
  const float ac = amount * 0.35f;
  float o[3] = {lab[0] + (t[0] - lab[0]) * amount, lab[1] + (t[1] - lab[1]) * ac, lab[2] + (t[2] - lab[2]) * ac};
  oklabToSrgb(o, out); gamutClip(out);
}

// ------------------------------------------------------------------------------------------------- Solver 33
namespace {
// Krystek's rational approximation of the Planckian locus in CIE 1960 (u, v)
void krystek(float T, float& u, float& v) {
  u = (0.860117757f + 1.54118254e-4f * T + 1.28641212e-7f * T * T) / (1.f + 8.42420235e-4f * T + 7.08145163e-7f * T * T);
  v = (0.317398726f + 4.22806245e-5f * T + 4.20481691e-8f * T * T) / (1.f - 2.89741816e-5f * T + 1.61456053e-7f * T * T);
}
void rgbToUv(const float rgb[3], float& u, float& v) {
  const float r = toLin(rgb[0]), g = toLin(rgb[1]), b = toLin(rgb[2]);
  const float X = 0.4124f * r + 0.3576f * g + 0.1805f * b, Y = 0.2126f * r + 0.7152f * g + 0.0722f * b, Z = 0.0193f * r + 0.1192f * g + 0.9505f * b;
  const float d = X + 15.f * Y + 3.f * Z; if (d < 1e-6f) { u = 0.198f; v = 0.312f; return; }
  u = 4.f * X / d; v = 6.f * Y / d;
}
}  // namespace

WbResult planckianWb(const float mean[3]) {
  WbResult w; float u0, v0; rgbToUv(mean, u0, v0);
  // nearest point on the locus: scan, then refine
  float bestT = 6500, bd = 1e9f, bu = 0, bv = 0;
  for (float T = 2000.f; T <= 12000.f; T += 50.f) { float u, v; krystek(T, u, v); const float d = (u - u0) * (u - u0) + (v - v0) * (v - v0); if (d < bd) { bd = d; bestT = T; bu = u; bv = v; } }
  w.kelvin = bestT;
  // tint: signed distance from the locus, positive towards green (above the locus in v), in units of 0.001 duv
  w.tint = (v0 - bv) * (u0 > bu ? 1.f : 1.f) * 1000.f;
  // gains that move the measured grey to the D65 white point (simple von-Kries in linear RGB, normalised on green)
  const float lr = std::max(1e-4f, toLin(mean[0])), lg = std::max(1e-4f, toLin(mean[1])), lb = std::max(1e-4f, toLin(mean[2]));
  w.gain[0] = lg / lr; w.gain[1] = 1.f; w.gain[2] = lg / lb;
  return w;
}

// ------------------------------------------------------------------------------------------------- Solver 34
float entropyExposure(const float h[256]) {
  double tot = 0; for (int i = 0; i < 256; i++) tot += h[i];
  if (tot < 1) return 0.f;
  // 1st / 99th percentile bounds
  int lo = 0, hi = 255; double cum = 0;
  for (int i = 0; i < 256; i++) { cum += h[i]; if (cum >= 0.01 * tot) { lo = i; break; } }
  cum = 0; for (int i = 255; i >= 0; i--) { cum += h[i]; if (cum >= 0.01 * tot) { hi = i; break; } }
  if (hi <= lo + 4) return 0.f;
  float bestEv = 0, bestH = -1;
  for (float ev = -2.f; ev <= 2.001f; ev += 0.25f) {
    // exposure change in linear light, re-binned in 8-bit sRGB; highlights beyond 255 pile into the top bin (penalised through lost entropy)
    double bins[256] = {}; const float g = std::pow(2.f, ev);
    for (int i = 0; i < 256; i++) { if (h[i] <= 0) continue; const float lin = toLin(i / 255.f) * g; const int j = std::max(0, std::min(255, (int)std::lround(toSrgb(std::min(lin, 1.f)) * 255.f))); bins[j] += h[i]; }
    double H = 0; for (int j = 0; j < 256; j++) if (bins[j] > 0) { const double p = bins[j] / tot; H -= p * std::log2(p); }
    // mid-grey placement: favour a median near 0.45 (natural skin / scene exposure) so entropy alone cannot flatten the picture
    double c2 = 0; int med = 0; for (int j = 0; j < 256; j++) { c2 += bins[j]; if (c2 >= 0.5 * tot) { med = j; break; } }
    const double pen = std::fabs(med / 255.0 - 0.45);
    const double score = H - 3.0 * pen - 0.05 * std::fabs(ev);
    if (score > bestH) { bestH = (float)score; bestEv = ev; }
  }
  return bestEv;
}

// ------------------------------------------------------------------------------------------------- Solver 36
float skinWeightOk(const float rgb[3]) {
  float lab[3]; srgbToOklab(rgb, lab);
  // population ellipse covering light to deep complexions: lightness varies a lot, chroma stays on a narrow hue band (a ~ 0.03..0.10, b ~ 0.02..0.12)
  const float mu[3] = {0.60f, 0.065f, 0.070f};
  const float dL = (lab[0] - mu[0]) / 0.20f, da = (lab[1] - mu[1]) / 0.035f, db = (lab[2] - mu[2]) / 0.040f;
  // hue band correlation: a and b rise together (orange direction)
  const float rho = 0.6f;
  const float q = (da * da - 2.f * rho * da * db + db * db) / (1.f - rho * rho) + dL * dL;
  return std::exp(-0.5f * q);
}

}  // namespace oc
