#include "grade.h"
#include "colorsci.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "lut.h"
#include "util.h"

namespace oc {

Wheel polarWheel(float hueDeg, float radius, float master) {
  const float t = hueDeg * kPi / 180.f;
  Wheel w;
  w.r = radius * std::cos(t);
  w.g = radius * std::cos(t - 2.0943951f);
  w.b = radius * std::cos(t - 4.1887902f);
  w.m = master;
  return w;
}

Wheel Grade::total(int which) const {
  const Wheel *a = &base.lift, *b = &look.lift, *c = &match.lift;
  switch (which) {
    case 1: a = &base.gamma; b = &look.gamma; c = &match.gamma; break;
    case 2: a = &base.gain; b = &look.gain; c = &match.gain; break;
    case 3: a = &base.offset; b = &look.offset; c = &match.offset; break;
    default: break;
  }
  Wheel w;
  w.r = a->r + b->r + c->r;
  w.g = a->g + b->g + c->g;
  w.b = a->b + b->b + c->b;
  w.m = a->m + b->m + c->m;
  return w;
}

// ======================================================================= .cube LUT
namespace {

bool parseFloats(const char* s, float* v, int n) {
  char* e = nullptr;
  for (int i = 0; i < n; i++) {
    v[i] = std::strtof(s, &e);
    if (e == s) return false;
    s = e;
  }
  return true;
}

}  // namespace

bool CubeLut::parse(const std::string& text, std::string& err) {
  n_ = 0;
  d_.clear();
  oneD_ = false;
  title.clear();
  for (int i = 0; i < 3; i++) { dmin_[i] = 0; dmax_[i] = 1; }
  int n3 = 0, n1 = 0;
  size_t pos = 0;
  std::vector<float> data;
  bool started = false;
  while (pos < text.size()) {
    size_t e = text.find('\n', pos);
    if (e == std::string::npos) e = text.size();
    std::string line = text.substr(pos, e - pos);
    pos = e + 1;
    size_t a = line.find_first_not_of(" \t\r");
    if (a == std::string::npos) continue;
    size_t b = line.find_last_not_of(" \t\r");
    line = line.substr(a, b - a + 1);
    if (line[0] == '#') continue;
    const char c = line[0];
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) {
      if (started) continue;
      if (line.compare(0, 5, "TITLE") == 0) {
        size_t q1 = line.find('"');
        size_t q2 = line.rfind('"');
        if (q1 != std::string::npos && q2 > q1) title = line.substr(q1 + 1, q2 - q1 - 1);
      } else if (line.compare(0, 11, "DOMAIN_MIN ") == 0) {
        parseFloats(line.c_str() + 11, dmin_, 3);
      } else if (line.compare(0, 11, "DOMAIN_MAX ") == 0) {
        parseFloats(line.c_str() + 11, dmax_, 3);
      } else if (line.compare(0, 12, "LUT_3D_SIZE ") == 0) {
        n3 = std::atoi(line.c_str() + 12);
      } else if (line.compare(0, 12, "LUT_1D_SIZE ") == 0) {
        n1 = std::atoi(line.c_str() + 12);
      }
      continue;
    }
    float v[3];
    if (!parseFloats(line.c_str(), v, 3)) continue;
    started = true;
    data.push_back(v[0]);
    data.push_back(v[1]);
    data.push_back(v[2]);
  }
  if (n3 >= 2 && n3 <= 129) {
    if (data.size() != (size_t)n3 * n3 * n3 * 3) {
      err = "The .cube file has the wrong number of colour entries";
      return false;
    }
    n_ = n3;
    oneD_ = false;
  } else if (n1 >= 2 && n1 <= 65536) {
    if (data.size() != (size_t)n1 * 3) {
      err = "The .cube file has the wrong number of colour entries";
      return false;
    }
    n_ = n1;
    oneD_ = true;
  } else {
    err = "Not a valid .cube LUT (missing LUT_3D_SIZE)";
    return false;
  }
  for (int i = 0; i < 3; i++)
    if (!(dmax_[i] > dmin_[i])) { dmin_[i] = 0; dmax_[i] = 1; }
  d_.swap(data);
  return true;
}

void CubeLut::apply(float r, float g, float b, float* out) const {
  float in[3] = {r, g, b};
  float x[3];
  for (int i = 0; i < 3; i++) x[i] = clampf((in[i] - dmin_[i]) / (dmax_[i] - dmin_[i]), 0.f, 1.f);
  if (!oneD_) {
    tetra3(d_.data(), n_, x[0], x[1], x[2], out);
    return;
  }
  for (int i = 0; i < 3; i++) {
    const float f = x[i] * (float)(n_ - 1);
    int i0 = std::min((int)f, n_ - 2);
    const float fr = f - i0;
    out[i] = d_[(size_t)i0 * 3 + i] * (1.f - fr) + d_[(size_t)(i0 + 1) * 3 + i] * fr;
  }
}

// ================================================================= pipeline maths
namespace {

inline float luma709(const float* c) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

inline float satHsv(const float* c) {
  const float mx = std::max(c[0], std::max(c[1], c[2]));
  const float mn = std::min(c[0], std::min(c[1], c[2]));
  return mx > 1e-4f ? (mx - mn) / mx : 0.f;
}

float skinMask(const float* c) {
  const float mx = std::max(c[0], std::max(c[1], c[2]));
  const float mn = std::min(c[0], std::min(c[1], c[2]));
  if (mx < 0.08f) return 0.f;
  const float d = mx - mn;
  const float s = d / mx;
  if (s < 0.08f) return 0.f;
  float h;
  if (mx == c[0]) h = 60.f * std::fmod((c[1] - c[2]) / d, 6.f);
  else if (mx == c[1]) h = 60.f * ((c[2] - c[0]) / d + 2.f);
  else h = 60.f * ((c[0] - c[1]) / d + 4.f);
  if (h < 0) h += 360.f;
  if (h > 180.f) h -= 360.f;
  const float hw = 1.f - sstep(14.f, 28.f, std::fabs(h - 26.f));
  const float sw = sstep(0.10f, 0.22f, s) * (1.f - sstep(0.55f, 0.78f, s));
  const float lw = sstep(0.12f, 0.30f, mx) * (1.f - sstep(0.93f, 1.0f, mx));
  return hw * sw * lw;
}

struct LayerK {
  float bp = 0, inv = 1;
  float slope[3], off[3], L[3], pw[3];
  bool needPow[3];
  float shadows = 0, highlights = 0;
  float hi = 1, lo = 0;
  float con = 1, piv = 0.44f;
  float fade = 0;
  float sat = 1, vib = 0;
  bool identity = false;
};

LayerK makeK(const Layer& l) {
  LayerK k;
  k.bp = l.blackPt;
  k.inv = 1.f / std::max(0.2f, l.whitePt - l.blackPt);
  const float ex = std::exp2(l.exposure);
  const float wb[3] = {1.f + 0.12f * l.temp, 1.f - 0.07f * l.tint, 1.f - 0.12f * l.temp};
  const float gm[3] = {l.gain.r, l.gain.g, l.gain.b};
  const float of[3] = {l.offset.r, l.offset.g, l.offset.b};
  const float lf[3] = {l.lift.r, l.lift.g, l.lift.b};
  const float ga[3] = {l.gamma.r, l.gamma.g, l.gamma.b};
  for (int i = 0; i < 3; i++) {
    k.slope[i] = std::max(0.05f, (1.f + l.gain.m + gm[i]) * ex * wb[i]);
    k.off[i] = l.offset.m + of[i];
    k.L[i] = clampf(l.lift.m + lf[i], -0.5f, 0.5f);
    k.pw[i] = std::exp2(-2.f * clampf(l.gamma.m + ga[i], -0.9f, 0.9f));
    k.needPow[i] = std::fabs(k.pw[i] - 1.f) > 1e-4f;
  }
  k.shadows = l.shadows;
  k.highlights = l.highlights;
  k.hi = 1.f - 0.36f * clampf(l.highlightProt, 0.f, 1.f);
  k.lo = 0.04f * clampf(l.shadowProt, 0.f, 1.f);
  k.con = l.contrast;
  k.piv = clampf(l.pivot, 0.2f, 0.7f);
  k.fade = l.fade;
  k.sat = l.saturation;
  k.vib = l.vibrance;
  return k;
}

void applyLayer(const LayerK& k, float* c) {
  // 1. levels
  for (int i = 0; i < 3; i++) c[i] = (c[i] - k.bp) * k.inv;
  // 2. ASC-CDL: slope, offset, (lift), power
  for (int i = 0; i < 3; i++) {
    float v = c[i] * k.slope[i] + k.off[i];
    v = v * (1.f - k.L[i]) + k.L[i];
    if (v > 0.f && k.needPow[i]) v = std::pow(v, k.pw[i]);
    c[i] = v;
  }
  // 3. shadows / highlights (luminance moves, hue and saturation stay)
  if (k.shadows != 0.f || k.highlights != 0.f) {
    const float l = luma709(c);
    const float lc = clampf(l, 0.f, 1.f);
    const float mS = std::pow(1.f - sstep(0.f, 0.55f, lc), 1.5f);
    const float mH = std::pow(sstep(0.45f, 1.f, lc), 1.2f);
    float nl = l;
    nl += 0.35f * k.shadows * mS * (k.shadows > 0 ? (1.f - lc) : lc);
    nl += (k.highlights > 0 ? 0.30f * (1.f - lc) : 0.40f * lc) * k.highlights * mH;
    if (l > 1e-3f) {
      const float r = clampf(nl / l, 0.f, 6.f);
      for (int i = 0; i < 3; i++) c[i] *= r;
    } else {
      for (int i = 0; i < 3; i++) c[i] += nl - l;
    }
  }
  // 4. protection: soft shoulder and soft toe instead of hard clipping
  if (k.hi < 0.9999f) {
    const float w = 1.f - k.hi;
    for (int i = 0; i < 3; i++)
      if (c[i] > k.hi) c[i] = k.hi + w * std::tanh((c[i] - k.hi) / w);
  }
  if (k.lo > 0.f) {
    for (int i = 0; i < 3; i++)
      if (c[i] < k.lo) c[i] = k.lo - k.lo * std::tanh((k.lo - c[i]) / k.lo);
  }
  // 5. contrast around the pivot; 0, pivot and 1 stay fixed so it never clips by itself
  if (std::fabs(k.con - 1.f) > 1e-4f) {
    for (int i = 0; i < 3; i++) {
      const float v = clampf(c[i], 0.f, 1.f);
      if (v >= k.piv) c[i] = 1.f - (1.f - k.piv) * std::pow((1.f - v) / (1.f - k.piv), k.con);
      else c[i] = k.piv * std::pow(v / k.piv, k.con);
    }
  }
  // 6. fade (matte blacks)
  if (k.fade != 0.f)
    for (int i = 0; i < 3; i++) c[i] = k.fade + c[i] * (1.f - k.fade);
  // 7. saturation + vibrance, with a filmic roll-off of colour in the deepest shadows and highlights
  for (int i = 0; i < 3; i++) c[i] = clampf(c[i], 0.f, 1.f);
  if (k.sat != 1.f || k.vib != 0.f) {
    const float l = luma709(c);
    float sf = k.sat;
    if (k.vib != 0.f) {
      const float s = satHsv(c);
      const float skin = skinMask(c);
      sf *= 1.f + k.vib * (1.f - s) * (1.f - s) * (1.f - 0.75f * skin);
    }
    sf *= 1.f - 0.30f * sstep(0.82f, 1.f, l) - 0.25f * (1.f - sstep(0.f, 0.10f, l));
    for (int i = 0; i < 3; i++) c[i] = clampf(l + (c[i] - l) * sf, 0.f, 1.f);
  }
}

struct Pipe {
  LayerK match, base, look;
  float skin = 0, lutMix = 0;
  const CubeLut* lut = nullptr;
};

Pipe makePipe(const Grade& g, const CubeLut* lut) {
  Pipe p;
  p.match = makeK(g.match);
  p.base = makeK(g.base);
  p.look = makeK(g.look);
  p.skin = g.skinProtect;
  p.lut = (lut && lut->valid() && g.lutMix > 0.001f) ? lut : nullptr;
  p.lutMix = g.lutMix;
  return p;
}

void runPipe(const Pipe& p, const float* in, float* out) {
  float a[3] = {in[0], in[1], in[2]};
  applyLayer(p.match, a);
  applyLayer(p.base, a);
  float b[3] = {a[0], a[1], a[2]};
  applyLayer(p.look, b);
  if (p.lut) {
    float o[3];
    p.lut->apply(clampf(b[0], 0.f, 1.f), clampf(b[1], 0.f, 1.f), clampf(b[2], 0.f, 1.f), o);
    for (int i = 0; i < 3; i++) b[i] = lerpf(b[i], o[i], p.lutMix);
  }
  if (p.skin > 0.001f) {
    const float m = skinMask(a) * p.skin;
    if (m > 0.f)
      for (int i = 0; i < 3; i++) b[i] = lerpf(b[i], a[i], m);
  }
  for (int i = 0; i < 3; i++) out[i] = clampf(b[i], 0.f, 1.f);
}

}  // namespace

float skinMaskRgb(const float* rgb) { return skinMask(rgb); }

void gradeRgb(const Grade& g, const CubeLut* lut, const float* in, float* out) {
  Pipe p = makePipe(g, lut);
  if (g.otC && g.otAmt > 0.f) { float t[3]; applyTransport(g.otC, g.otAmt, in, t); runPipe(p, t, out); return; }
  runPipe(p, in, out);
}

void bakeGrade(const Grade& g, const CubeLut* lut, bool /*bt709*/, std::vector<float>& table) {
  const int N = kLatN;
  table.resize((size_t)N * N * N * 3);
  const Pipe p = makePipe(g, lut);
  parallelFor(N, 8, [&](int b0, int b1) {
    for (int bi = b0; bi < b1; bi++)
      for (int gi = 0; gi < N; gi++)
        for (int ri = 0; ri < N; ri++) {
          const float in[3] = {ri / (float)(N - 1), gi / (float)(N - 1), bi / (float)(N - 1)};
          float o[3];
          if (g.otC && g.otAmt > 0.f) { float t[3]; applyTransport(g.otC, g.otAmt, in, t); runPipe(p, t, o); } else runPipe(p, in, o);
          float* t = &table[(((size_t)bi * N + gi) * N + ri) * 3];
          t[0] = 255.f * o[0];
          t[1] = 255.f * o[1];
          t[2] = 255.f * o[2];
        }
  });
}

float gradeDistance(const Grade& a, const Grade& b) {
  if (a.otC != b.otC || a.otAmt != b.otAmt) return 1.f;   // a different scene transport always re-bakes
  auto pack = [](const Grade& g, float* v) {
    int n = 0;
    auto w = [&](const Wheel& x) { v[n++] = x.r; v[n++] = x.g; v[n++] = x.b; v[n++] = x.m; };
    auto lay = [&](const Layer& l) {
      w(l.lift); w(l.gamma); w(l.gain); w(l.offset);
      v[n++] = l.exposure * 0.2f; v[n++] = l.blackPt; v[n++] = l.whitePt;
      v[n++] = l.temp * 0.2f; v[n++] = l.tint * 0.2f;
      v[n++] = l.shadows * 0.5f; v[n++] = l.highlights * 0.5f;
      v[n++] = l.shadowProt * 0.5f; v[n++] = l.highlightProt * 0.5f;
      v[n++] = l.contrast - 1.f; v[n++] = l.saturation - 1.f; v[n++] = l.vibrance * 0.5f;
      v[n++] = l.fade;
    };
    lay(g.match); lay(g.base); lay(g.look);
    v[n++] = g.lutMix; v[n++] = g.skinProtect * 0.2f;
    return n;
  };
  float va[160], vb[160];
  const int n = pack(a, va);
  pack(b, vb);
  float m = 0;
  for (int i = 0; i < n; i++) m = std::max(m, std::fabs(va[i] - vb[i]));
  return m;
}

// ===================================================================== looks
namespace {

struct LookSpec {
  const char* name;
  Layer look;
  Effects fx;
  float skin;     // skin protection
  float enhance;  // how much of the automatic contrast / colour boost to keep
};

std::vector<LookSpec> buildLooks() {
  std::vector<LookSpec> v;
  auto add = [&](const char* name, const Layer& l, const Effects& fx, float skin, float enh) {
    v.push_back({name, l, fx, skin, enh});
  };
  { // 0 Auto
    Layer l; Effects fx; fx.sharpen = 0.22f; fx.clarity = 0.10f;
    add("Auto", l, fx, 0.f, 1.0f);
  }
  { // 1 Natural
    Layer l; l.saturation = 1.03f; Effects fx; fx.sharpen = 0.12f;
    add("Natural", l, fx, 0.f, 0.55f);
  }
  { // 2 Vivid
    Layer l; l.saturation = 1.22f; l.vibrance = 0.35f; l.contrast = 1.08f;
    Effects fx; fx.clarity = 0.20f; fx.sharpen = 0.25f;
    add("Vivid", l, fx, 0.6f, 0.6f);
  }
  { // 3 Cinematic
    Layer l; l.lift = polarWheel(195.f, 0.035f); l.gain = polarWheel(35.f, 0.040f);
    l.contrast = 1.12f; l.pivot = 0.42f; l.fade = 0.012f; l.saturation = 0.96f; l.shadowProt = 0.5f;
    Effects fx; fx.vignette = 0.22f; fx.grain = 0.05f; fx.glow = 0.07f; fx.sharpen = 0.10f;
    add("Cinematic", l, fx, 0.6f, 0.6f);
  }
  { // 4 Teal & Orange
    Layer l; l.lift = polarWheel(190.f, 0.060f); l.gamma = polarWheel(30.f, 0.012f); l.gain = polarWheel(32.f, 0.070f);
    l.saturation = 1.10f; l.contrast = 1.10f; l.highlightProt = 0.3f;
    Effects fx; fx.vignette = 0.10f; fx.grain = 0.03f; fx.sharpen = 0.12f;
    add("Teal & Orange", l, fx, 0.75f, 0.5f);
  }
  { // 5 Warm Film
    Layer l; l.lift = polarWheel(160.f, 0.012f); l.gamma = polarWheel(45.f, 0.020f); l.gain = polarWheel(50.f, 0.045f);
    l.fade = 0.03f; l.saturation = 1.04f; l.contrast = 1.05f; l.pivot = 0.45f; l.highlightProt = 0.4f;
    Effects fx; fx.grain = 0.09f; fx.glow = 0.06f; fx.vignette = 0.08f;
    add("Warm Film", l, fx, 0.3f, 0.5f);
  }
  { // 6 Cool Film
    Layer l; l.lift = polarWheel(200.f, 0.030f); l.gamma = polarWheel(160.f, 0.012f); l.gain = polarWheel(140.f, 0.020f);
    l.fade = 0.025f; l.saturation = 0.98f; l.contrast = 1.06f; l.highlightProt = 0.4f;
    Effects fx; fx.grain = 0.07f; fx.glow = 0.04f;
    add("Cool Film", l, fx, 0.4f, 0.5f);
  }
  { // 7 Bleach Bypass
    Layer l; l.saturation = 0.55f; l.contrast = 1.32f; l.pivot = 0.45f; l.highlightProt = 0.3f; l.shadowProt = 0.3f;
    Effects fx; fx.clarity = 0.35f; fx.grain = 0.06f; fx.vignette = 0.10f;
    add("Bleach Bypass", l, fx, 0.f, 0.3f);
  }
  { // 8 Faded Matte
    Layer l; l.fade = 0.07f; l.saturation = 0.88f; l.contrast = 0.96f; l.gain = polarWheel(55.f, 0.020f);
    l.lift = polarWheel(40.f, 0.010f);
    Effects fx; fx.grain = 0.04f; fx.glow = 0.04f;
    add("Faded Matte", l, fx, 0.2f, 0.3f);
  }
  { // 9 Mono
    Layer l; l.saturation = 0.f; l.contrast = 1.14f; l.fade = 0.01f;
    Effects fx; fx.grain = 0.09f; fx.vignette = 0.14f; fx.clarity = 0.15f;
    add("Mono", l, fx, 0.f, 0.5f);
  }
  return v;
}

const std::vector<LookSpec>& looks() {
  static const std::vector<LookSpec> v = buildLooks();
  return v;
}

}  // namespace

int lookCount() { return (int)looks().size(); }
const char* lookName(int idx) { return looks()[(size_t)clampi(idx, 0, lookCount() - 1)].name; }

Grade makeGrade(const FrameStats& s, int lookIdx, bool customLut, float lutMix) {
  const LookSpec& sp = looks()[(size_t)clampi(lookIdx, 0, lookCount() - 1)];
  Grade g;
  Layer& b = g.base;

  // --- levels: map the 1% / 99% luma points toward black and white, gently
  const float bp = std::min(0.10f, std::max(0.f, s.p01 - 0.015f)) * 0.75f;
  const float wpRaw = clampf(s.p99 + 0.04f, 0.82f, 1.f);
  const float wp = 1.f - 0.8f * (1.f - wpRaw);
  b.blackPt = bp;
  b.whitePt = std::max(bp + 0.5f, wp);
  const float range = b.whitePt - b.blackPt;

  // --- exposure: pull the median luma toward 0.44 using the gamma wheel master
  const float mid = clampf((s.p50 - bp) / range, 0.05f, 0.95f);
  float pw = clampf(std::log(0.44f) / std::log(mid), 0.72f, 1.35f);
  pw = std::exp(0.7f * std::log(pw));
  b.gamma.m = -std::log2(pw) / 2.f;

  // --- protection and recovery
  const float hl = clampf(0.5f * sstep(0.82f, 0.98f, s.p95) + 4.f * s.clipHi, 0.f, 0.6f);
  b.highlights = -hl;
  b.highlightProt = clampf(0.35f + 5.f * s.clipHi + 0.3f * sstep(0.85f, 0.98f, s.p99), 0.35f, 1.f);
  const float dark = clampf((0.36f - s.p50) / 0.22f, 0.f, 1.f);
  b.shadows = clampf(0.45f * dark + 1.5f * s.crush, 0.f, 0.6f);
  b.shadowProt = clampf(0.30f + 3.f * s.crush + 0.4f * dark, 0.3f, 1.f);

  // --- contrast and colour (the "enhance" part), scaled by the look
  const float spread = (s.p95 - s.p05) / range;
  const float con = clampf(1.f + (0.62f - spread) * 0.9f, 1.f, 1.22f);
  const float sd = 0.42f - s.sat;
  const float sat = clampf(sd > 0 ? 1.f + 0.9f * sd : 1.f + 0.25f * sd, 0.94f, 1.30f);
  const float vib = clampf(sd * 1.0f, 0.f, 0.5f);
  b.pivot = 0.44f;
  b.contrast = 1.f + (con - 1.f) * sp.enhance;
  b.saturation = 1.f + (sat - 1.f) * sp.enhance;
  b.vibrance = vib * sp.enhance;

  // --- colour cast: lift = shadows, gamma = mids, gain = highlights (wheel dots move opposite the cast)
  auto cl = [](float v) { return clampf(v, -0.10f, 0.10f); };
  const float st = 0.6f;
  b.lift.r = cl(-s.cast[0][0] * 1.15f * st * s.castW[0]);
  b.lift.g = cl(-s.cast[0][1] * 1.15f * st * s.castW[0]);
  b.lift.b = cl(-s.cast[0][2] * 1.15f * st * s.castW[0]);
  b.gamma.r = cl(-s.cast[1][0] * 2.0f * st * s.castW[1]);
  b.gamma.g = cl(-s.cast[1][1] * 2.0f * st * s.castW[1]);
  b.gamma.b = cl(-s.cast[1][2] * 2.0f * st * s.castW[1]);
  b.gain.r = cl(-s.cast[2][0] / 0.85f * st * s.castW[2]);
  b.gain.g = cl(-s.cast[2][1] / 0.85f * st * s.castW[2]);
  b.gain.b = cl(-s.cast[2][2] / 0.85f * st * s.castW[2]);

  g.look = sp.look;
  g.fx = sp.fx;
  g.skinProtect = sp.skin;
  g.lutMix = customLut ? clampf(lutMix, 0.f, 1.f) : 0.f;
  if (customLut) g.skinProtect = 0.f;
  return g;
}

std::string gradeLabel(const FrameStats& avg, int lookIdx, bool customLut) {
  Grade g = makeGrade(avg, lookIdx, customLut, 1.f);
  std::string t = customLut ? std::string("Custom LUT") : std::string(lookName(lookIdx));
  t += " \xC2\xB7 ";
  t += g.base.gamma.m > 0.08f ? "low-light lift" : (g.base.highlights < -0.2f ? "highlight recovery" : "balanced exposure");
  t += g.base.contrast > 1.06f ? ", contrast boost" : ", natural contrast";
  t += g.base.saturation > 1.12f ? ", colour boost" : ", natural colour";
  float mag = 0;
  for (int w = 0; w < 3; w++) {
    Wheel x = w == 0 ? g.base.lift : (w == 1 ? g.base.gamma : g.base.gain);
    mag = std::max(mag, std::max(std::fabs(x.r), std::max(std::fabs(x.g), std::fabs(x.b))));
  }
  if (mag > 0.02f) t += ", colour cast fixed";
  return t;
}

}  // namespace oc
