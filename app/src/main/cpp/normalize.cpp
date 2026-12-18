#include "normalize.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "util.h"

namespace oc {

// ================================================================================================ HDR -> SDR
int hdrKindFromTransfer(int t) { return t == 7 ? HDR_HLG : (t == 6 ? HDR_PQ : HDR_NONE); }

namespace {
// ITU-R BT.2100 HLG inverse OETF: signal 0..1 -> scene linear 0..1
float hlgInv(float e) {
  const float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f;
  return e <= 0.5f ? e * e / 3.f : (std::exp((e - c) / a) + b) / 12.f;
}
// SMPTE ST 2084 EOTF: signal 0..1 -> absolute nits
float pqEotf(float e) {
  const float m1 = 0.1593017578125f, m2 = 78.84375f, c1 = 0.8359375f, c2 = 18.8515625f, c3 = 18.6875f;
  const float p = std::pow(std::max(e, 0.f), 1.f / m2);
  const float num = std::max(p - c1, 0.f), den = c2 - c3 * p;
  return 10000.f * std::pow(num / std::max(den, 1e-6f), 1.f / m1);
}
inline float oetf709(float v) { return v < 0.018f ? 4.5f * v : 1.099f * std::pow(v, 0.45f) - 0.099f; }
}  // namespace

float HdrToSdr::shoulder(float x) {
  const float k = 0.6f;       // linear below the knee, so mid-tones and skin keep their values
  if (x <= k) return x < 0.f ? 0.f : x;
  return k + (1.f - k) * (1.f - std::exp(-(x - k) / (1.f - k)));   // slope 1 at the knee, asymptote 1.0
}

HdrToSdr::HdrToSdr(int kind) : kind_(kind) {
  if (kind_ == HDR_NONE) return;
  for (int i = 0; i < 256; i++) {
    const float e = i / 255.f;
    if (kind_ == HDR_HLG) lin_[i] = hlgInv(e);              // scene light; the OOTF is applied per pixel in map()
    else lin_[i] = pqEotf(e) / 203.f;                       // display light, reference white = 1
  }
  oetf_.resize(4096);
  for (int i = 0; i < 4096; i++) oetf_[i] = (uint8_t)clampi((int)std::lround(255.f * oetf709(i / 4095.f)), 0, 255);
}

void HdrToSdr::map(float* p) const {
  if (kind_ == HDR_NONE) return;
  const int ri = clampi((int)(p[0] + 0.5f), 0, 255), gi = clampi((int)(p[1] + 0.5f), 0, 255), bi = clampi((int)(p[2] + 0.5f), 0, 255);
  float r = lin_[ri], g = lin_[gi], b = lin_[bi];
  if (kind_ == HDR_HLG) {            // OOTF with system gamma 1.2 at a 1000 nit display, expressed relative to 203 nit white
    const float ys = std::max(1e-5f, 0.2627f * r + 0.6780f * g + 0.0593f * b);
    const float s = std::pow(ys, 0.2f) * (1000.f / 203.f);
    r *= s; g *= s; b *= s;
  }
  // BT.2020 -> BT.709 primaries (linear light)
  const float R = 1.6605f * r - 0.5876f * g - 0.0728f * b;
  const float G = -0.1246f * r + 1.1329f * g - 0.0083f * b;
  const float B = -0.0182f * r - 0.1006f * g + 1.1187f * b;
  float o[3] = {std::max(R, 0.f), std::max(G, 0.f), std::max(B, 0.f)};
  const float y = 0.2126f * o[0] + 0.7152f * o[1] + 0.0722f * o[2];
  if (y > 1e-6f) { const float k = shoulder(y) / y; o[0] *= k; o[1] *= k; o[2] *= k; }
  const float m = std::max(o[0], std::max(o[1], o[2]));
  if (m > 1.f) {                      // bright saturated highlights: slide towards the neutral of the same luminance
    const float ys = 0.2126f * o[0] + 0.7152f * o[1] + 0.0722f * o[2];
    const float t = clampf((m - 1.f) / std::max(1e-4f, m - ys), 0.f, 1.f);
    for (int c = 0; c < 3; c++) o[c] = o[c] + (ys - o[c]) * t;
  }
  for (int c = 0; c < 3; c++) p[c] = (float)oetf_[clampi((int)(clampf(o[c], 0.f, 1.f) * 4095.f + 0.5f), 0, 4095)];
}

// ================================================================================================ VFR
TimeBase analyseTimestamps(std::vector<int64_t> pts, double headerFps) {
  TimeBase tb; tb.count = (int)pts.size();
  if (pts.size() < 4) { tb.nominalFps = headerFps > 1 ? headerFps : 30; tb.meanFps = tb.nominalFps; return tb; }
  std::sort(pts.begin(), pts.end());
  std::vector<int64_t> gap;
  for (size_t i = 1; i < pts.size(); i++) if (pts[i] > pts[i - 1]) gap.push_back(pts[i] - pts[i - 1]);
  if (gap.size() < 3) { tb.nominalFps = headerFps > 1 ? headerFps : 30; tb.meanFps = tb.nominalFps; return tb; }
  std::vector<int64_t> g = gap; std::sort(g.begin(), g.end());
  const double med = (double)g[g.size() / 2];
  const double span = (double)(pts.back() - pts.front());
  tb.meanFps = span > 0 ? (pts.size() - 1) * 1e6 / span : 1e6 / med;
  int off = 0, longGap = 0; double dev = 0;
  for (int64_t d : gap) {
    const double r = std::fabs((double)d - med) / med; dev += r;
    if (r > 0.15) off++;
    if ((double)d > 1.6 * med) longGap++;
  }
  tb.jitterPct = 100.0 * dev / (double)gap.size();
  tb.vfr = (off > 0.03 * gap.size()) || longGap > 0;
  // nominal constant rate: the dominant rate, snapped to a standard one when it is within 3%
  double nom = tb.vfr ? std::min(60.0, 1e6 / med) : tb.meanFps;   // VFR: the dominant rate (median gap), never above 60
  if (!tb.vfr && headerFps > 1 && std::fabs(headerFps - nom) / nom < 0.03) nom = headerFps;
  static const double std_[] = {23.976, 24, 25, 29.97, 30, 48, 50, 59.94, 60};
  { double bd = 0.03, pick = nom; for (double s : std_) { const double d = std::fabs(nom - s) / s; if (d < bd) { bd = d; pick = s; } } nom = pick; }
  tb.nominalFps = nom;
  if (tb.vfr) {   // frames the retime will repeat: expected ticks minus delivered frames
    const double ticks = span / 1e6 * nom + 1.0;
    tb.dropped = std::max(0, (int)std::lround(ticks - (double)pts.size()));
  }
  return tb;
}

namespace {

struct Owned {   // an owned I420 copy of one frame
  int w = 0, h = 0;
  std::vector<uint8_t> y, u, v;
  void copyFrom(const SrcFrame& f) {
    w = f.w; h = f.h;
    const int cw = (w + 1) / 2, ch = (h + 1) / 2;
    y.resize((size_t)w * h); u.resize((size_t)cw * ch); v.resize((size_t)cw * ch);
    for (int j = 0; j < h; j++) { const uint8_t* s = f.y.data + (size_t)j * f.y.rowStride; uint8_t* d = &y[(size_t)j * w]; if (f.y.pixStride == 1) std::memcpy(d, s, (size_t)w); else for (int i = 0; i < w; i++) d[i] = s[(size_t)i * f.y.pixStride]; }
    for (int j = 0; j < ch; j++) {
      const uint8_t* su = f.u.data + (size_t)j * f.u.rowStride; const uint8_t* sv = f.v.data + (size_t)j * f.v.rowStride;
      for (int i = 0; i < cw; i++) { u[(size_t)j * cw + i] = su[(size_t)i * f.u.pixStride]; v[(size_t)j * cw + i] = sv[(size_t)i * f.v.pixStride]; }
    }
  }
  void view(SrcFrame& f) const {
    const int cw = (w + 1) / 2;
    f.w = w; f.h = h; f.y = {y.data(), w, 1}; f.u = {u.data(), cw, 1}; f.v = {v.data(), cw, 1};
  }
};

class CfrSource : public FrameSource {
 public:
  CfrSource(FrameSource& in, double fps) : in_(in), period_(1e6 / fps) {}
  bool segmentStart() const override { return false; }
  void release() override {}
  bool sampleTimes(std::vector<int64_t>& o) override { return in_.sampleTimes(o); }

  int next(SrcFrame& f, int64_t& t) override {
    if (!haveCur_) {
      if (!pullFirst()) return ended_ ? 0 : -1;
    }
    const int64_t T = base_ + (int64_t)std::llround(tick_ * period_);
    // advance to the source frame nearest in time to the tick (ties go to the later frame)
    while (nxtValid_ && 2 * T >= curPts_ + nxtPts_) {
      cur_.copyFrom(nxtF_); curPts_ = nxtPts_; curIdx_++;
      readNext();
    }
    // past the last source frame by more than one period: the stream is over
    if (!nxtValid_ && ended_ && T > curPts_ + (int64_t)(period_ * 0.75)) return 0;
    if (!nxtValid_ && !ended_) return -1;
    cur_.view(f);
    t = (int64_t)std::llround(tick_ * period_);
    tick_++;
    return 1;
  }

  bool seek(int64_t us) override {
    in_.release();
    haveCur_ = false; nxtValid_ = false; ended_ = false; afterSeek_ = true;
    return in_.seek(base_ + us);
  }

 private:
  void readNext() {
    if (nxtValid_) in_.release();
    nxtValid_ = false;
    if (ended_) return;
    int64_t p = 0; const int r = in_.next(nxtF_, p);
    if (r == 1) {
      nxtPts_ = p; nxtValid_ = true;
      if (!afterSeek_ && (pts_.empty() || p > pts_.back())) pts_.push_back(p);
    } else if (r == 0) ended_ = true;
    else { ended_ = false; err_ = true; }
  }
  bool pullFirst() {
    int64_t p = 0; SrcFrame f; const int r = in_.next(f, p);
    if (r <= 0) { ended_ = r == 0; return false; }
    cur_.copyFrom(f); curPts_ = p; in_.release();
    if (!afterSeek_) { base_ = p; pts_.assign(1, p); curIdx_ = 0; tick_ = 0; }
    else {   // exact tick of the first retimed frame that shows this source frame, so a seek lands on the same content as pass 1
      size_t j = std::lower_bound(pts_.begin(), pts_.end(), p) - pts_.begin();
      if (j >= pts_.size()) j = pts_.empty() ? 0 : pts_.size() - 1;
      curIdx_ = (int)j;
      if (j == 0) tick_ = 0;
      else {   // smallest tick whose time passes the midpoint between the previous and this source frame (the exact rule next() uses)
        const int64_t mid2 = pts_[j - 1] + pts_[j];
        int64_t k = std::max<int64_t>(0, (int64_t)std::floor(((double)mid2 / 2.0 - (double)base_) / period_) - 2);
        while (2 * (base_ + (int64_t)std::llround(k * period_)) < mid2) k++;
        tick_ = k;
      }
      afterSeek_ = false;
    }
    haveCur_ = true;
    readNext();
    return true;
  }

  FrameSource& in_;
  double period_;
  Owned cur_;
  SrcFrame nxtF_;
  int64_t curPts_ = 0, nxtPts_ = 0, base_ = 0, tick_ = 0;
  int curIdx_ = 0;
  bool haveCur_ = false, nxtValid_ = false, ended_ = false, afterSeek_ = false, err_ = false;
  std::vector<int64_t> pts_;
};

}  // namespace

std::unique_ptr<FrameSource> makeCfrSource(FrameSource& inner, double fps) { return std::unique_ptr<FrameSource>(new CfrSource(inner, fps)); }

std::string NormalizeNote::text() const {
  std::string s;
  if (hdrConverted) s += "HDR converted to SDR";
  if (vfrRetimed) s += std::string(s.empty() ? "" : " \xc2\xb7 ") + "Variable frame rate retimed to constant";
  return s;
}

}  // namespace oc
