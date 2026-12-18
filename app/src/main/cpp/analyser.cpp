#include <cstdio>
#include <cstdlib>
#include "analyser.h"
#include "normalize.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

#include "colorspace.h"

namespace oc {
namespace {

using Cd = std::complex<double>;

// Gaussian low-pass with point-reflection at the ends (keeps slope, so no lag at scene edges).
void gaussSmooth(const std::vector<float>& in, float sigma, std::vector<float>& out) {
  const int n = (int)in.size();
  out = in;
  if (n < 3 || sigma < 0.3f) return;
  const int R = std::min(n - 1, (int)std::ceil(3 * sigma));
  std::vector<float> k(R + 1);
  float sum = 0;
  for (int i = 0; i <= R; i++) {
    k[i] = std::exp(-0.5f * i * i / (sigma * sigma));
    sum += (i == 0 ? 1.f : 2.f) * k[i];
  }
  for (auto& v : k) v /= sum;
  auto at = [&](int i) {
    if (i < 0) return 2.f * in[0] - in[std::min(-i, n - 1)];
    if (i >= n) return 2.f * in[n - 1] - in[std::max(2 * (n - 1) - i, 0)];
    return in[i];
  };
  for (int i = 0; i < n; i++) {
    float s = k[0] * in[i];
    for (int j = 1; j <= R; j++) s += k[j] * (at(i - j) + at(i + j));
    out[i] = s;
  }
}

// Zero-phase exponential smoothing (forward + backward), O(n).
void expSmooth(std::vector<float>& v, float tau) {
  const int n = (int)v.size();
  if (n < 2 || tau < 0.5f) return;
  const float a = 1.f - std::exp(-1.f / tau);
  float s = 0;
  const int h = std::min(n, 8);
  for (int i = 0; i < h; i++) s += v[i];
  s /= h;
  std::vector<float> f(n);
  for (int i = 0; i < n; i++) {
    s += (v[i] - s) * a;
    f[i] = s;
  }
  s = f[n - 1];
  for (int i = n - 1; i >= 0; i--) {
    s += (f[i] - s) * a;
    v[i] = s;
  }
}

float pctHist(const uint32_t* h, int bins, float total, float q) {
  float acc = 0;
  const float t = total * q;
  for (int i = 0; i < bins; i++) {
    acc += h[i];
    if (acc >= t) return (i + 0.5f) / bins;
  }
  return 1.f;
}

struct P4 {
  float x = 0, y = 0, th = 0, ls = 0;
};

void mapFromPaths(const P4& c, const P4& s, float& a, float& b, float& tx, float& ty) {
  const float r = std::exp(c.ls - s.ls), d = c.th - s.th;
  a = r * std::cos(d);
  b = r * std::sin(d);
  tx = c.x - (a * s.x - b * s.y);
  ty = c.y - (b * s.x + a * s.y);
}

float needZoom(float a, float t, float lim) {
  const float INF = 1e9f;
  if (std::fabs(a) < 1e-6f) return std::fabs(t) <= lim ? 1.f : INF;
  float z = 1.f;
  if (a > 0) {
    if (lim - t <= 0) return INF;
    z = std::max(z, a / (lim - t));
    if (lim + t < 0) return INF;
  } else {
    if (lim + t <= 0) return INF;
    z = std::max(z, -a / (lim + t));
    if (lim - t < 0) return INF;
  }
  return z;
}

// Smallest zoom >= 1 at which the (possibly cropped / off-centre) window stays inside the source.
float zoomReq(float a, float b, float tx, float ty, float W, float H, float wh, float hh, float ox, float oy) {
  float z = 1.f;
  for (int sx = -1; sx <= 1; sx += 2)
    for (int sy = -1; sy <= 1; sy += 2) {
      const float cx = sx * wh, cy = sy * hh;
      z = std::max(z, needZoom(a * cx - b * cy, tx + ox, W * 0.5f));
      z = std::max(z, needZoom(b * cx + a * cy, ty + oy, H * 0.5f));
    }
  return z;
}

}  // namespace

// ============================================================================ grid + stats
void sampleGrid(const SrcFrame& f, bool bt709, Grid& g, const HdrToSdr* hdr) {
  const int L = 112;
  if (f.w >= f.h) {
    g.w = L;
    g.h = std::max(8, (int)std::lround((double)L * f.h / f.w));
  } else {
    g.h = L;
    g.w = std::max(8, (int)std::lround((double)L * f.w / f.h));
  }
  g.rgb.resize((size_t)g.w * g.h * 3);
  for (int j = 0; j < g.h; j++) {
    const int y = clampi((int)((j + 0.5) * f.h / g.h), 0, f.h - 1);
    for (int i = 0; i < g.w; i++) {
      const int x = clampi((int)((i + 0.5) * f.w / g.w), 0, f.w - 1);
      float r, gg, b;
      if (hdr && hdr->active()) { yuvToRgb2020(pixY(f, x, y), pixU(f, x, y), pixV(f, x, y), r, gg, b); float q[3] = {r, gg, b}; hdr->map(q); r = q[0]; gg = q[1]; b = q[2]; }
      else yuvToRgb(pixY(f, x, y), pixU(f, x, y), pixV(f, x, y), bt709, r, gg, b);
      uint8_t* p = &g.rgb[((size_t)j * g.w + i) * 3];
      p[0] = (uint8_t)(r + .5f);
      p[1] = (uint8_t)(gg + .5f);
      p[2] = (uint8_t)(b + .5f);
    }
  }
}

void measureStats(const Grid& g, FrameStats& s) {
  uint32_t hist[256] = {}, hmin[256] = {};
  const int n = g.w * g.h;
  double sumY = 0, sumS = 0;
  int clipHi = 0, crush = 0, skin = 0, sky = 0, skyN = 0;
  double cs[3][3] = {};
  int cn[3] = {};
  for (int j = 0; j < g.h; j++)
    for (int i = 0; i < g.w; i++) {
      const uint8_t* p = &g.rgb[((size_t)j * g.w + i) * 3];
      const float c[3] = {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f};
      const float l = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
      hist[clampi((int)(l * 255.f + .5f), 0, 255)]++;
      sumY += l;
      const float mx = std::max(c[0], std::max(c[1], c[2])), mn = std::min(c[0], std::min(c[1], c[2]));
      hmin[(int)(mn * 255.f + .5f)]++;
      const float sat = mx > 1e-4f ? (mx - mn) / mx : 0.f;
      sumS += sat;
      if (l > 0.97f) clipHi++;
      if (l < 0.03f) crush++;
      const float sk = skinMaskRgb(c);
      if (sk > 0.3f) skin++;
      if (j < g.h * 2 / 5) {
        skyN++;
        if ((l > 0.6f && sat < 0.25f) || (c[2] > c[0] + 0.08f && c[2] > 0.45f && l > 0.4f)) sky++;
      }
      const bool skinHue = sk > 0.05f;
      if (sat < 0.22f && !skinHue && l > 0.04f && l < 0.96f) {
        const int band = l < 0.28f ? 0 : (l < 0.68f ? 1 : 2);
        const float m = (c[0] + c[1] + c[2]) / 3.f;
        for (int k = 0; k < 3; k++) cs[band][k] += c[k] - m;
        cn[band]++;
      }
    }
  const float N = (float)std::max(1, n);
  s.p01 = pctHist(hist, 256, N, 0.01f);
  s.p05 = pctHist(hist, 256, N, 0.05f);
  s.p50 = pctHist(hist, 256, N, 0.50f);
  s.p95 = pctHist(hist, 256, N, 0.95f);
  s.p99 = pctHist(hist, 256, N, 0.99f);
  s.meanY = (float)(sumY / N);
  s.sat = (float)(sumS / N);
  s.clipHi = clipHi / N;
  s.crush = crush / N;
  s.skin = skin / N;
  s.sky = skyN ? sky / (float)skyN : 0.f;
  s.dark = pctHist(hmin, 256, N, 0.05f);
  for (int b = 0; b < 3; b++) {
    float mag = 0;
    for (int k = 0; k < 3; k++) {
      s.cast[b][k] = cn[b] > 0 ? (float)(cs[b][k] / cn[b]) : 0.f;
      mag = std::max(mag, std::fabs(s.cast[b][k]));
    }
    float w = clampf(cn[b] / (0.03f * N), 0.f, 1.f);
    w *= 1.f - sstep(0.06f, 0.16f, mag);
    s.castW[b] = w;
  }
}

float estimateNoise(const SrcFrame& f) {
  if (f.w < 16 || f.h < 16) return 0.f;
  std::vector<float> r;
  r.reserve(400);
  const int cx = 20, cy = 20;
  for (int j = 0; j < cy; j++)
    for (int i = 0; i < cx; i++) {
      const int x = 4 + (int)((double)(f.w - 8) * (i + 0.5) / cx), y = 4 + (int)((double)(f.h - 8) * (j + 0.5) / cy);
      const float c = (float)pixY(f, x, y);
      const float m = 0.25f * (pixY(f, x - 3, y) + pixY(f, x + 3, y) + pixY(f, x, y - 3) + pixY(f, x, y + 3));
      r.push_back(std::fabs(c - m));
    }
  std::nth_element(r.begin(), r.begin() + r.size() / 4, r.end());
  return r[r.size() / 4] / 0.3186f / 1.118f;
}

// ================================================================================ Pass 1
Analyser::Analyser(const AnalyserCfg& cfg) : cfg_(cfg) {
  if (cfg_.srcW >= cfg_.srcH) {
    tw_ = std::min(320, cfg_.srcW);
    th_ = std::max(16, (int)std::lround((double)tw_ * cfg_.srcH / cfg_.srcW));
  } else {
    th_ = std::min(320, cfg_.srcH);
    tw_ = std::max(16, (int)std::lround((double)th_ * cfg_.srcW / cfg_.srcH));
  }
  tw_ &= ~1;
  th_ &= ~1;
  me_.init(tw_, th_);
  trk_.init(tw_, th_);
  gray_.assign((size_t)tw_ * th_, 0);
  prevGray_ = gray_;
  sceneHist_.emplace_back(3 * 128, 0.f); sceneOk_.emplace_back();
}

void Analyser::thumb(const SrcFrame& in, std::vector<uint8_t>& g) const {
  for (int ty = 0; ty < th_; ty++) {
    const int y0 = clampi((int)std::floor((ty + .5) * in.h / th_ - .5), 0, in.h - 2);
    for (int tx = 0; tx < tw_; tx++) {
      const int x0 = clampi((int)std::floor((tx + .5) * in.w / tw_ - .5), 0, in.w - 2);
      const int s = pixY(in, x0, y0) + pixY(in, x0 + 1, y0) + pixY(in, x0, y0 + 1) + pixY(in, x0 + 1, y0 + 1);
      g[(size_t)ty * tw_ + tx] = (uint8_t)((s + 2) >> 2);
    }
  }
}

namespace {
// Dominant near-horizontal edge angle (the horizon / ground line), radians; 0 when nothing stands out.
float horizonRoll(const uint8_t* g, int w, int h) {
  float bins[61] = {};
  float total = 0;
  for (int y = 2; y < h - 2; y += 2)
    for (int x = 2; x < w - 2; x += 2) {
      const float gx = (float)g[y * w + x + 1] - g[y * w + x - 1];
      const float gy = (float)g[(y + 1) * w + x] - g[(y - 1) * w + x];
      const float m = gx * gx + gy * gy;
      if (m < 400.f) continue;
      float d = std::atan2(gy, gx) * 180.f / kPi - 90.f;  // 0 when the edge is horizontal
      while (d > 90.f) d -= 180.f;
      while (d < -90.f) d += 180.f;
      total += m;
      if (std::fabs(d) < 15.f) bins[(int)((d + 15.f) * 2.f)] += m;
    }
  int bi = 0;
  float bv = 0, sum = 0;
  for (int i = 1; i < 60; i++) {
    const float v = bins[i - 1] + bins[i] + bins[i + 1];
    sum += bins[i];
    if (v > bv) {
      bv = v;
      bi = i;
    }
  }
  if (total <= 0 || bv < 0.12f * total) return 0.f;
  return ((bi * 0.5f + 0.25f) - 15.f) * kPi / 180.f;
}
}  // namespace

void Analyser::add(const SrcFrame& f, int64_t ptsUs) {
  const int idx = (int)frames_.size();
  thumb(f, gray_);
  if (forceCut_) me_.restart();
  Pass1Frame pf;
  MotionResult mr = me_.step(gray_.data());
  bool cut = false;
  if (idx > 0) {
    cut = forceCut_ || (mr.cut && sinceCut_ >= 4);
    if (mr.cut && !cut) mr.m = Sim();
  }
  forceCut_ = false;
  mr_ = mr;
  if (cut) {
    scene_++;
    sceneClip_.push_back(clipIdx_);
    sceneHist_.emplace_back(3 * 128, 0.f); sceneOk_.emplace_back();
    sinceCut_ = 0;
    pathZ_[0] = 1; pathZ_[1] = 0; pathT_[0] = pathT_[1] = 0;
    if (trackStarted_) trk_.sceneCut();
    pf.cut = 1;
    mr_.m = Sim();
  } else {
    sinceCut_++;
  }
  lastSim_ = mr_.m;
  const float sc = (float)cfg_.srcW / tw_;
  pf.tx = mr_.m.tx;
  pf.ty = mr_.m.ty;
  pf.rot = std::atan2(mr_.m.b, mr_.m.a);
  pf.lscale = std::log(std::max(0.5f, std::hypot(mr_.m.a, mr_.m.b)));
  pf.inlier = mr_.inlRatio;
  pf.energy = std::hypot(mr_.m.tx, mr_.m.ty) * (640.f / tw_);   // resolution independent: px per frame at a 640-wide reference

  // accumulate the camera path for live telemetry
  {
    Cd z(std::exp(pf.lscale) * std::cos(pf.rot), std::exp(pf.lscale) * std::sin(pf.rot)), zp(pathZ_[0], pathZ_[1]),
        tp(pathT_[0], pathT_[1]);
    Cd zn = z * zp, tn = z * tp + Cd(pf.tx, pf.ty);
    pathZ_[0] = zn.real(); pathZ_[1] = zn.imag(); pathT_[0] = tn.real(); pathT_[1] = tn.imag();
    pathX_ = (float)tn.real() * sc;
    pathY_ = (float)tn.imag() * sc;
    pathRot_ = (float)std::arg(zn);
  }

  // row-band luma profile (flicker / rolling shutter) and mean
  {
    double tot = 0;
    for (int b = 0; b < 32; b++) {
      const int y0 = b * th_ / 32, y1 = std::max(y0 + 1, (b + 1) * th_ / 32);
      double s = 0;
      for (int y = y0; y < y1; y++)
        for (int x = 0; x < tw_; x += 2) s += gray_[(size_t)y * tw_ + x];
      s /= (double)(y1 - y0) * ((tw_ + 1) / 2) * 255.0;
      pf.rowBand[b] = (float)s;
      tot += s;
    }
    pf.lumaMean = (float)(tot / 32);
  }
  // ---- Engine 1 extras: sharpness (take utility), natural motion blur share, backlight ratio
  {
    double lap = 0; int cnt = 0;
    for (int y = 1; y < th_ - 1; y += 2)
      for (int x = 1; x < tw_ - 1; x += 2) {
        const uint8_t* g = &gray_[(size_t)y * tw_ + x];
        lap += std::abs(4 * (int)g[0] - (int)g[-1] - (int)g[1] - (int)g[-tw_] - (int)g[tw_]); cnt++;
      }
    pf.sharp = cnt ? (float)(lap / cnt / 255.0) : 0.f;
    // directional gradient energy: a camera / object moving during the exposure smears edges along the motion direction,
    // so the gradient along it is weaker than across it. blurFrac = 1 - along/across for a clear motion (> 1.5 thumb px/frame).
    const float mv = std::hypot(mr_.m.tx, mr_.m.ty);
    if (mv > 1.5f) {
      const float ux = mr_.m.tx / mv, uy = mr_.m.ty / mv;
      double gp = 0, gq = 0;
      for (int y = 2; y < th_ - 2; y += 2)
        for (int x = 2; x < tw_ - 2; x += 2) {
          const float gx = ((float)gray_[(size_t)y * tw_ + x + 1] - (float)gray_[(size_t)y * tw_ + x - 1]) * 0.5f;
          const float gy = ((float)gray_[(size_t)(y + 1) * tw_ + x] - (float)gray_[(size_t)(y - 1) * tw_ + x]) * 0.5f;
          gp += std::fabs(gx * ux + gy * uy); gq += std::fabs(-gx * uy + gy * ux);
        }
      pf.blurFrac = gq > 1e-3 ? clampf((float)(1.0 - gp / gq), 0.f, 1.f) : 0.f;
    }
  }
  if (idx % 3 == 0) pf.roll = horizonRoll(gray_.data(), tw_, th_);
  else if (idx > 0) pf.roll = frames_.back().roll;

  // ---- subject tracker
  TrackSample ts;
  if (cfg_.tapX >= 0 && !trackStarted_) {
    if (ptsUs >= cfg_.tapUs) {
      trk_.start(gray_.data(), cfg_.tapX * tw_, cfg_.tapY * th_);
      trackStarted_ = true;
      ts.state = 1;
      ts.conf = 1;
      ts.x = clampf(cfg_.tapX * tw_, 0.f, (float)tw_);
      ts.y = clampf(cfg_.tapY * th_, 0.f, (float)th_);
    }
  } else if (cfg_.tapX < 0 && !trackStarted_ && idx >= 1) {
    float x = 0, y = 0, e = 0;
    if (mr_.reliable && idx < 90 && Tracker::pickMoving(prevGray_.data(), gray_.data(), tw_, th_, mr_.m, x, y, e) && e > 12.f) {
      trk_.start(gray_.data(), x, y);
      trackStarted_ = true;
      ts.state = 1; ts.conf = 1; ts.x = x; ts.y = y;
    } else if (idx == 45) {
      if (Tracker::pickTextured(gray_.data(), tw_, th_, x, y)) {
        trk_.start(gray_.data(), x, y);
        trackStarted_ = true;
        ts.state = 1; ts.conf = 1; ts.x = x; ts.y = y;
      }
    }
  } else if (trackStarted_) {
    ts = trk_.step(gray_.data(), mr_.m);
  }
  pf.track.x = ts.x / tw_;
  pf.track.y = ts.y / th_;
  pf.track.conf = ts.conf;
  pf.track.state = ts.state;

  // ---- colour statistics + per-scene fingerprint
  sampleGrid(f, cfg_.bt709, grid_, cfg_.hdr);
  measureStats(grid_, pf.stats);
  if (idx % 4 == 0) {
    noiseAcc_ += estimateNoise(f);
    noiseN_++;
  }
  pf.stats.noise = noiseN_ ? noiseAcc_ / noiseN_ : 0.f;
  {   // backlight ratio: luma of the ring around the skin region minus luma of the skin itself
    int x0 = grid_.w, y0 = grid_.h, x1 = -1, y1 = -1, ns = 0; double ys = 0;
    for (int y = 0; y < grid_.h; y++) for (int x = 0; x < grid_.w; x++) {
      const uint8_t* q = &grid_.rgb[((size_t)y * grid_.w + x) * 3]; const float rgb[3] = {q[0] / 255.f, q[1] / 255.f, q[2] / 255.f};
      if (skinMaskRgb(rgb) > 0.5f) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); ns++; ys += 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2]; }
    }
    pf.backlight = 0.f;
    if (ns > grid_.w * grid_.h / 100 && x1 > x0 && y1 > y0) {
      const int mx = (x1 - x0) / 2 + 2, my = (y1 - y0) / 2 + 2; double yr = 0; int nr = 0;
      for (int y = std::max(0, y0 - my); y <= std::min(grid_.h - 1, y1 + my); y++) for (int x = std::max(0, x0 - mx); x <= std::min(grid_.w - 1, x1 + mx); x++) {
        if (x >= x0 && x <= x1 && y >= y0 && y <= y1) continue;
        const uint8_t* q = &grid_.rgb[((size_t)y * grid_.w + x) * 3]; yr += (0.2126f * q[0] + 0.7152f * q[1] + 0.0722f * q[2]) / 255.0; nr++;
      }
      if (nr > 8) pf.backlight = clampf((float)(yr / nr - ys / ns), -1.f, 1.f);
    }
  }
  {
    auto& h = sceneHist_.back();
    const int n = grid_.w * grid_.h;
    for (int i = 0; i < n; i++)
      for (int k = 0; k < 3; k++) h[k * 128 + (grid_.rgb[(size_t)i * 3 + k] >> 1)] += 1.f;
    if (!sceneOk_.empty() && idx % 2 == 0) sceneOk_.back().add(grid_.rgb.data(), n);   // Look DNA source (every other frame is plenty)
  }
  pf.cut = cut ? 1 : 0;
  frames_.push_back(pf);
  pts_.push_back(ptsUs);
  prevGray_ = gray_;
}

// ================================================================= Summary (for the director)
void Analyser::summarise(Summary& s) {
  const int n = (int)frames_.size();
  s.frames = n;
  s.scenes = scene_ + 1;
  s.fps = cfg_.fps;
  s.durationSec = n / std::max(1.0, cfg_.fps);
  s.aspect = (float)cfg_.srcW / std::max(1, cfg_.srcH);
  if (n == 0) return;
  const float rs = 640.f / tw_;                       // thumb px -> 640-wide reference px (thresholds are resolution independent)
  const float rho = clampf(0.011f * (float)cfg_.fps, 0.2f, 0.9f);   // rolling-shutter readout fraction of a frame time
  double shake = 0, em = 0, ep = 0, skin = 0, sky = 0, haze = 0, low = 0, clip = 0, roll = 0, jello = 0, trk = 0;
  int nShake = 0, nRoll = 0, nDrift = 0;
  double drift = 0, inl = 0;
  // high-pass camera path per scene -> shake
  std::vector<int> starts{0};
  for (int i = 1; i < n; i++)
    if (frames_[i].cut) starts.push_back(i);
  starts.push_back(n);
  for (size_t sI = 0; sI + 1 < starts.size(); sI++) {
    const int a = starts[sI], b = starts[sI + 1], len = b - a;
    std::vector<float> X(len), Y(len), Xs, Ys;
    Cd t(0, 0), z(1, 0);
    for (int i = a; i < b; i++) {
      if (i > a) {
        const Cd zm(std::exp(frames_[i].lscale) * std::cos(frames_[i].rot), std::exp(frames_[i].lscale) * std::sin(frames_[i].rot));
        t = zm * t + Cd(frames_[i].tx, frames_[i].ty);
        z = zm * z;
      }
      X[i - a] = (float)t.real() * rs;
      Y[i - a] = (float)t.imag() * rs;
    }
    if (len >= 6) {
      gaussSmooth(X, (float)(0.4 * cfg_.fps), Xs);
      gaussSmooth(Y, (float)(0.4 * cfg_.fps), Ys);
      for (int i = 0; i < len; i++) {
        shake += (X[i] - Xs[i]) * (X[i] - Xs[i]) + (Y[i] - Ys[i]) * (Y[i] - Ys[i]);
        nShake++;
        if (i) { drift += std::hypot(Xs[i] - Xs[i - 1], Ys[i] - Ys[i - 1]); nDrift++; }
      }
    }
  }
  std::vector<float> band(n);
  for (int i = 0; i < n; i++) {
    const Pass1Frame& f = frames_[i];
    em += f.energy;
    ep = std::max<double>(ep, f.energy);
    skin += f.stats.skin;
    sky += f.stats.sky;
    haze += f.stats.dark;
    low += f.stats.p50 < 0.28f ? 1 : 0;
    clip += f.stats.clipHi;
    if (std::fabs(f.roll) > 1e-4f) { roll += f.roll; nRoll++; }
    trk += f.track.state == 1 ? 1 : 0;
    jello += std::fabs(f.tx * rs) * rho;   // px of top-to-bottom shear a pan this fast produces
  }
  for (int i = 0; i < n; i++) inl += frames_[i].inlier;
  s.drift = nDrift ? (float)(drift / nDrift) : 0.f;
  s.inlier = (float)(inl / n);
  s.shakePx = nShake ? (float)std::sqrt(shake / nShake) : 0.f;
  s.motionMean = (float)(em / n);
  s.motionPeak = (float)ep;
  s.skin = (float)(skin / n);
  s.sky = (float)(sky / n);
  s.haze = (float)(haze / n);
  s.lowLight = (float)(low / n);
  s.clip = (float)(clip / n);
  s.noise = frames_.back().stats.noise;
  s.horizonRoll = nRoll ? (float)(roll / nRoll) : 0.f;
  s.jello = (float)(jello / n);
  {   // Engine 1 extras summarised for the director
    double bl = 0, nb = 0, shp = 0; int cb = 0, cn = 0;
    for (int i = 0; i < n; i++) {
      const Pass1Frame& f = frames_[i]; shp += f.sharp;
      if (f.stats.skin > 0.01f) { bl += f.backlight; cb++; }
      if (f.energy > 1.5f) { nb += f.blurFrac; cn++; }
    }
    s.backlight = cb ? (float)(bl / cb) : 0.f;
    s.naturalBlur = cn ? (float)(nb / cn) : 0.f;
    s.sharpness = (float)(shp / n);
    // periodicity: normalised autocorrelation of the kinetic-energy curve, lags for 1.0 .. 4.0 Hz (walking, running, rep counting)
    s.cadence = 0.f; s.cadenceHz = 0.f;
    if (n >= (int)(3 * cfg_.fps)) {
      std::vector<float> e(n); double m = 0; for (int i = 0; i < n; i++) { e[i] = frames_[i].energy; m += e[i]; } m /= n;
      double v0 = 0; for (int i = 0; i < n; i++) { e[i] -= (float)m; v0 += (double)e[i] * e[i]; }
      if (v0 > 1e-6) {
        const int lo = std::max(2, (int)std::lround(cfg_.fps / 4.0)), hi = std::max(lo + 1, (int)std::lround(cfg_.fps / 1.0));
        float best = 0; int bl2 = 0;
        for (int L = lo; L <= hi && L < n / 2; L++) { double r = 0; for (int i = 0; i + L < n; i++) r += (double)e[i] * e[i + L]; const float rn = (float)(r / v0 * (double)n / (n - L)); if (rn > best) { best = rn; bl2 = L; } }
        s.cadence = clampf(best, 0.f, 1.f); s.cadenceHz = bl2 ? (float)(cfg_.fps / bl2) : 0.f;
      }
    }
  }
  s.trackedFrac = (float)(trk / n);
  s.subjectLocked = s.trackedFrac > 0.3f;
  // flicker: temporal pulsing of whole-frame brightness and of row bands, away from camera motion
  {
    double acc = 0;
    int cnt = 0;
    for (int i = 2; i + 2 < n; i++) {
      if (frames_[i].energy > 3.f) continue;
      const float m = 0.25f * (frames_[i - 2].lumaMean + frames_[i - 1].lumaMean + frames_[i + 1].lumaMean + frames_[i + 2].lumaMean);
      if (m < 0.05f) continue;
      double bd = 0;
      for (int k = 0; k < 32; k++) {
        const float r = 0.25f * (frames_[i - 2].rowBand[k] + frames_[i - 1].rowBand[k] + frames_[i + 1].rowBand[k] + frames_[i + 2].rowBand[k]);
        bd += std::fabs(frames_[i].rowBand[k] - r) / std::max(0.05f, r);
      }
      acc += std::fabs(frames_[i].lumaMean - m) / m * 4.0 + bd / 32.0;
      cnt++;
    }
    s.flicker = cnt ? (float)(acc / cnt) : 0.f;
  }
}

// ================================================================== Engine 2: global solver
void Analyser::solve(Plan& plan, const FxParams& fxIn) {
  const FxParams fx = fxIn;  // by value: callers may pass plan.fx itself, which the reset below would wipe
  const int n = (int)frames_.size();
  plan = Plan();
  plan.W = cfg_.srcW;
  plan.H = cfg_.srcH;
  plan.fps = cfg_.fps;
  plan.fx = fx;
  plan.f.resize(n);
  if (n == 0) return;
  const float sc = (float)cfg_.srcW / tw_;
  const float W = (float)cfg_.srcW, H = (float)cfg_.srcH;
  const double fps = std::max(1.0, cfg_.fps);

  std::vector<int> starts{0};
  for (int i = 1; i < n; i++)
    if (frames_[i].cut) starts.push_back(i);
  starts.push_back(n);
  const int nScenes = (int)starts.size() - 1;
  plan.scenes.resize(nScenes);

  const bool reframe = fx.reframeAspect > 0.f;
  const float cropW = reframe ? std::min(W, H * fx.reframeAspect) : W;
  const float wh = cropW * 0.5f, hh = H * 0.5f;
  const float zmax = fx.on(F_DRONE) ? 1.22f : 1.14f;

  double sumB = 0, sumA = 0;
  int nB = 0;

  // ---- tracker path (non-causal light smoothing inside locked runs)
  std::vector<float> tx(n), ty(n);
  for (int i = 0; i < n; i++) { tx[i] = frames_[i].track.x; ty[i] = frames_[i].track.y; }
  {
    int i = 0;
    while (i < n) {
      if (frames_[i].track.state != 1) { i++; continue; }
      int j = i;
      while (j < n && frames_[j].track.state == 1 && (j == i || !frames_[j].cut)) j++;
      std::vector<float> a(tx.begin() + i, tx.begin() + j), b(ty.begin() + i, ty.begin() + j), as, bs;
      gaussSmooth(a, 1.5f, as);
      gaussSmooth(b, 1.5f, bs);
      for (int k = i; k < j; k++) { tx[k] = as[k - i]; ty[k] = bs[k - i]; }
      i = j;
    }
  }

  for (int si = 0; si < nScenes; si++) {
    const int a = starts[si], b = starts[si + 1], len = b - a;
    SceneInfo& sceneInfo = plan.scenes[si];
    sceneInfo.start = a;
    sceneInfo.end = b;

    // ---- raw camera path
    std::vector<P4> raw(len), sm(len);
    Cd t(0, 0), z(1, 0);
    for (int i = a; i < b; i++) {
      if (i > a) {
        const Cd zm(std::exp(frames_[i].lscale) * std::cos(frames_[i].rot), std::exp(frames_[i].lscale) * std::sin(frames_[i].rot));
        t = zm * t + Cd(frames_[i].tx, frames_[i].ty);
        z = zm * z;
      }
      raw[i - a] = {(float)t.real() * sc, (float)t.imag() * sc, (float)std::arg(z), (float)std::log(std::abs(z))};
    }
    // ---- non-causal smoothing (Gaussian), stronger for the virtual drone
    sm = raw;
    const float feel = clampf(fx.stabFeel, 0.25f, 1.f);   // < 1: shorter smoothing window keeps natural handheld float
    float sT = (float)(0.40 * fps) * feel, sR = (float)(0.60 * fps) * feel, sS = (float)(0.80 * fps) * feel;
    if (fx.on(F_DRONE)) { sT *= 2.6f; sR *= 2.2f; sS *= 2.0f; }
    if (len >= 6 && cfg_.stabilise) {
      std::vector<float> c[4], o[4];
      for (int k = 0; k < 4; k++) c[k].resize(len);
      for (int i = 0; i < len; i++) { c[0][i] = raw[i].x; c[1][i] = raw[i].y; c[2][i] = raw[i].th; c[3][i] = raw[i].ls; }
      gaussSmooth(c[0], sT, o[0]); gaussSmooth(c[1], sT, o[1]); gaussSmooth(c[2], sR, o[2]); gaussSmooth(c[3], sS, o[3]);
      for (int i = 0; i < len; i++) sm[i] = {o[0][i], o[1][i], o[2][i], o[3][i]};
    } else if (!cfg_.stabilise) {
      // no stabilisation: output follows the raw camera exactly
    }
    // virtual drone: constant aerial drift + gentle perspective-like pitch tilt (Spec 22)
    if (fx.on(F_DRONE)) {
      for (int i = 0; i < len; i++) {
        const float tt = i / (float)fps;
        sm[i].x += 0.012f * W * std::sin(tt * 0.35f) * fx.get(F_DRONE);
        sm[i].y += 0.010f * H * std::sin(tt * 0.27f + 1.f) * fx.get(F_DRONE);
        sm[i].th += 0.012f * std::sin(tt * 0.21f) * fx.get(F_DRONE);
      }
    }
    // Physics 02/03: boom counter-tilt on fast stops, banking proportional to angular sweep speed
    if (len >= 6 && (fx.on(P_BOOM) || fx.on(P_ORBIT))) {
      std::vector<float> vx(len, 0.f), bank(len, 0.f);
      for (int i = 1; i < len; i++) vx[i] = (sm[i].x - sm[i - 1].x) * (float)fps / W;
      std::vector<float> vs;
      gaussSmooth(vx, (float)(0.15 * fps), vs);
      float tau = 0, prev = 0;
      for (int i = 0; i < len; i++) {
        float v = vs[i];
        if (fx.on(P_ORBIT)) bank[i] += std::atan2(v * std::fabs(v) * 9.f, 9.81f) * fx.get(P_ORBIT);
        if (fx.on(P_BOOM)) {  // I*theta'' + c*theta' + mgL*sin(theta) = tau: damped pendulum driven by lateral accel
          const float acc = (v - prev) * (float)fps;
          prev = v;
          tau += (-acc * 0.02f * fx.get(P_BOOM) - tau * 6.f * (1.f / (float)fps)) ;
          bank[i] += tau;
        }
      }
      for (int i = 0; i < len; i++) sm[i].th += clampf(bank[i], -0.06f, 0.06f);
    }

    // ---- crop solver: pull toward the raw path where the window would leave the picture
    std::vector<float> lam(len, 0.f);
    std::vector<float> reX(len, 0.5f), reY(len, 0.5f);
    std::vector<float> offX(len, 0.f), offY(len, 0.f);
    // virtual cameraman for 9:16 (computed first because it moves the window)
    if (reframe) {
      std::vector<float> goal(len);
      for (int i = 0; i < len; i++) {
        const Pass1Frame& p = frames_[a + i];
        float gx = 0.5f;
        if (p.track.state == 1) gx = tx[a + i];
        goal[i] = gx;
      }
      // fill gaps (no subject): hold last good, else centre
      float last = 0.5f;
      for (int i = 0; i < len; i++) {
        if (frames_[a + i].track.state == 1) last = goal[i]; else goal[i] = last;
      }
      // fluid-head dead zone then critically-damped mass-spring-damper (Physics 01), forward + backward averaged
      const float dz = 0.07f * cropW / W;
      std::vector<float> f1(len), f2(len);
      float c = goal[0];
      for (int i = 0; i < len; i++) {
        if (goal[i] > c + dz) c = goal[i] - dz;
        else if (goal[i] < c - dz) c = goal[i] + dz;
        f1[i] = c;
      }
      const float w0 = 2.f * kPi * 1.1f, dt = 1.f / (float)fps;
      float x = f1[0], v = 0;
      for (int i = 0; i < len; i++) {
        const float acc = w0 * w0 * (f1[i] - x) - 2.f * w0 * v;  // m x'' + c x' + k x = F, critically damped
        v += acc * dt;
        x += v * dt;
        f2[i] = x;
      }
      std::vector<float> back(len);
      x = f1[len - 1]; v = 0;
      for (int i = len - 1; i >= 0; i--) {
        const float acc = w0 * w0 * (f1[i] - x) - 2.f * w0 * v;
        v += acc * dt;
        x += v * dt;
        back[i] = x;
      }
      for (int i = 0; i < len; i++) reX[i] = 0.5f * (f2[i] + back[i]);
      const float lo = 0.5f * cropW / W, hi = 1.f - lo;
      for (int i = 0; i < len; i++) {
        reX[i] = clampf(reX[i], lo, hi);
        offX[i] = (reX[i] - 0.5f) * W;
      }
    }
    float maxReq = 1.f;
    for (int i = 0; i < len; i++) {
      float A, B, TX, TY;
      mapFromPaths(raw[i], sm[i], A, B, TX, TY);
      if (zoomReq(A, B, TX, TY, W, H, wh, hh, offX[i], offY[i]) > zmax) {
        float lo = 0, hi = 1;
        for (int it = 0; it < 12; it++) {
          const float m = 0.5f * (lo + hi);
          P4 q;
          q.x = sm[i].x + m * (raw[i].x - sm[i].x);
          q.y = sm[i].y + m * (raw[i].y - sm[i].y);
          q.th = sm[i].th + m * (raw[i].th - sm[i].th);
          q.ls = sm[i].ls + m * (raw[i].ls - sm[i].ls);
          float a2, b2, x2, y2;
          mapFromPaths(raw[i], q, a2, b2, x2, y2);
          if (zoomReq(a2, b2, x2, y2, W, H, wh, hh, offX[i], offY[i]) > zmax) lo = m; else hi = m;
        }
        lam[i] = hi;
      }
    }
    // dilate then blur the pull so the path never jerks, but never relaxes below what is needed
    {
      const int k = std::max(1, (int)std::lround(0.25 * fps));
      std::vector<float> d(len, 0.f), o;
      for (int i = 0; i < len; i++) {
        float m = 0;
        for (int j = std::max(0, i - k); j <= std::min(len - 1, i + k); j++) m = std::max(m, lam[j]);
        d[i] = m;
      }
      gaussSmooth(d, k * 0.5f, o);
      for (int i = 0; i < len; i++) lam[i] = std::max(lam[i], clampf(o[i], 0.f, 1.f));
    }
    for (int i = 0; i < len; i++) {
      P4 q;
      q.x = sm[i].x + lam[i] * (raw[i].x - sm[i].x);
      q.y = sm[i].y + lam[i] * (raw[i].y - sm[i].y);
      q.th = sm[i].th + lam[i] * (raw[i].th - sm[i].th);
      q.ls = sm[i].ls + lam[i] * (raw[i].ls - sm[i].ls);
      sm[i] = q;
      float A, B, TX, TY;
      mapFromPaths(raw[i], sm[i], A, B, TX, TY);
      maxReq = std::max(maxReq, zoomReq(A, B, TX, TY, W, H, wh, hh, offX[i], offY[i]));
    }
    float zScene = clampf(maxReq * 1.004f + 0.002f, 1.0f, zmax);
    if (fx.on(F_PUNCH)) zScene = zScene;  // punch-in handled by the timeline segments
    sceneInfo.zoom = zScene;

    for (int i = 0; i < len; i++) {
      PlanFrame& pf = plan.f[a + i];
      float A, B, TX, TY;
      mapFromPaths(raw[i], sm[i], A, B, TX, TY);
      // final safety: keep the window inside the picture
      for (int pass = 0; pass < 2; pass++) {
        for (int sx = -1; sx <= 1; sx += 2)
          for (int sy = -1; sy <= 1; sy += 2) {
            const float cx = sx * wh / zScene, cy = sy * hh / zScene;
            const float px = A * cx - B * cy + TX + offX[i], py = B * cx + A * cy + TY + offY[i];
            if (px > W * 0.5f) TX -= px - W * 0.5f;
            if (px < -W * 0.5f) TX -= px + W * 0.5f;
            if (py > H * 0.5f) TY -= py - H * 0.5f;
            if (py < -H * 0.5f) TY -= py + H * 0.5f;
          }
      }
      pf.a = A; pf.b = B; pf.tx = TX + offX[i]; pf.ty = TY + offY[i];
      pf.zoom = zScene;
      pf.scene = si;
      pf.cut = frames_[a + i].cut;
      pf.rawX = raw[i].x; pf.rawY = raw[i].y; pf.rawRot = raw[i].th;
      pf.smX = sm[i].x; pf.smY = sm[i].y; pf.smRot = sm[i].th;
      pf.reframeX = reX[i];
      pf.reframeY = 0.5f;
      if (i > 0) {
        pf.vx = (raw[i].x - raw[i - 1].x);
        pf.vy = (raw[i].y - raw[i - 1].y);
        const float s2 = (sm[i].x - sm[i - 1].x), s3 = (sm[i].y - sm[i - 1].y);
        sumB += std::hypot(pf.vx - (frames_[a + i].tx * sc * 0.f), pf.vy);
        (void)s2; (void)s3;
      }
      pf.energy = frames_[a + i].energy;
    }
    // shake metric: RMS second difference of the path (px / frame^2) before and after
    for (int i = 1; i + 1 < len; i++) {
      const float bx = raw[i - 1].x - 2 * raw[i].x + raw[i + 1].x, by = raw[i - 1].y - 2 * raw[i].y + raw[i + 1].y;
      const float ax = sm[i - 1].x - 2 * sm[i].x + sm[i + 1].x, ay = sm[i - 1].y - 2 * sm[i].y + sm[i + 1].y;
      sumB += 0;  // (kept simple: accumulators below)
      plan.shakeBefore += bx * bx + by * by;
      plan.shakeAfter += ax * ax + ay * ay;
      nB++;
    }
  }
  (void)sumA;
  plan.shakeBefore = nB ? std::sqrt(plan.shakeBefore / nB) : 0.f;
  plan.shakeAfter = nB ? std::sqrt(plan.shakeAfter / nB) : 0.f;

  // ---- tracker -> plan, object velocity, subject focus
  plan.hasTrack = false;
  for (int i = 0; i < n; i++) {
    PlanFrame& pf = plan.f[i];
    pf.track = frames_[i].track;
    pf.track.x = tx[i];
    pf.track.y = ty[i];
    if (pf.track.state == 1) plan.hasTrack = true;
    pf.focusX = pf.track.state ? pf.track.x : 0.5f;
    pf.focusY = pf.track.state ? pf.track.y : 0.5f;
    pf.focusR = 0.16f;
    if (i > 0 && pf.track.state == 1 && plan.f[i - 1].track.state == 1 && !frames_[i].cut) {
      pf.objVx = (pf.track.x - plan.f[i - 1].track.x) * W - frames_[i].tx * sc;
      pf.objVy = (pf.track.y - plan.f[i - 1].track.y) * H - frames_[i].ty * sc;
    }
  }
  // holes in the subject path: hold the last good focus, ease back to the centre in scenes without a subject
  {
    float fx0 = 0.5f, fy0 = 0.5f;
    for (int i = 0; i < n; i++) {
      if (frames_[i].cut) { fx0 = 0.5f; fy0 = 0.5f; }
      if (plan.f[i].track.state) { fx0 = plan.f[i].focusX; fy0 = plan.f[i].focusY; }
      else { plan.f[i].focusX = fx0; plan.f[i].focusY = fy0; }
    }
  }

  // ---- per-scene colour: smoothing inside the scene (reset at every cut), fingerprints, hero scene, shot match
  std::vector<FrameStats> sm(n);
  for (int i = 0; i < n; i++) sm[i] = frames_[i].stats;
  static_assert(sizeof(FrameStats) % sizeof(float) == 0, "FrameStats must be floats only");
  const int nf = (int)(sizeof(FrameStats) / sizeof(float));
  for (int si = 0; si < nScenes; si++) {
    const int a = starts[si], b = starts[si + 1];
    for (int k = 0; k < nf; k++) {
      std::vector<float> v(b - a);
      for (int i = a; i < b; i++) v[i - a] = reinterpret_cast<const float*>(&sm[i])[k];
      expSmooth(v, (float)(1.2 * fps));
      for (int i = a; i < b; i++) reinterpret_cast<float*>(&sm[i])[k] = v[i - a];
    }
    FrameStats mean;
    std::vector<double> acc(nf, 0.0);
    for (int i = a; i < b; i++)
      for (int k = 0; k < nf; k++) acc[k] += reinterpret_cast<const float*>(&sm[i])[k];
    for (int k = 0; k < nf; k++) reinterpret_cast<float*>(&mean)[k] = (float)(acc[k] / std::max(1, b - a));
    plan.scenes[si].stats = mean;
  }
  // overall average for the label
  {
    std::vector<double> acc(nf, 0.0);
    for (int i = 0; i < n; i++)
      for (int k = 0; k < nf; k++) acc[k] += reinterpret_cast<const float*>(&sm[i])[k];
    for (int k = 0; k < nf; k++) reinterpret_cast<float*>(&plan.avgStats)[k] = (float)(acc[k] / n);
  }

  // hero scene = longest and best balanced; per-scene percentiles from 128-bin RGB CDFs
  struct Pc { float p10[3], p50[3], p90[3]; };
  std::vector<Pc> pcs(nScenes);
  for (int si = 0; si < nScenes; si++) {
    for (int k = 0; k < 3; k++) {
      uint32_t h[128];
      float tot = 0;
      for (int i = 0; i < 128; i++) { h[i] = (uint32_t)sceneHist_[si][k * 128 + i]; tot += (float)h[i]; }
      pcs[si].p10[k] = pctHist(h, 128, tot, 0.10f);
      pcs[si].p50[k] = pctHist(h, 128, tot, 0.50f);
      pcs[si].p90[k] = pctHist(h, 128, tot, 0.90f);
    }
  }
  for (int si = 0; si < nScenes; si++) {
    const int cl = si < (int)sceneClip_.size() ? sceneClip_[si] : 0;
    plan.scenes[si].clip = cl;
    plan.scenes[si].stock = cl < (int)cfg_.clipStock.size() && cfg_.clipStock[cl];
  }
  int hero = 0;
  {
    float best = -1;
    for (int si = 0; si < nScenes; si++) {
      if (plan.scenes[si].stock) continue;   // the look to copy is always the creator's own camera
      const FrameStats& st = plan.scenes[si].stats;
      const float len = (float)(starts[si + 1] - starts[si]);
      const float rng = st.p95 - st.p05;
      const float bal = 1.f - std::min(1.f, std::fabs(rng - 0.62f) * 1.6f + std::fabs(st.p50 - 0.45f) * 1.4f + st.clipHi * 4.f + st.crush * 2.f);
      const float score = std::sqrt(len) * (0.15f + bal);
      if (score > best) { best = score; hero = si; }
    }
  }
  for (int si = 0; si < nScenes; si++) plan.scenes[si].hero = (si == hero);
  // ---- Solver 31 / F23 / F24: Look DNA of the hero scene (or the reference clip) and per-scene optimal-transport curves
  {
    LookDna heroDna; heroDna.fromHist(sceneOk_[hero]);
    LookDna refDna; const bool haveRef = !cfg_.refDna.empty() && LookDna::fromBase64(cfg_.refDna, refDna);
    const LookDna& target = haveRef ? refDna : heroDna;
    plan.lookDna = target.toBase64();
    const bool useOt = fx.otMatch > 0.f && ((nScenes > 1 && fx.on(F_SHOTMATCH)) || haveRef);
    for (int si = 0; si < nScenes && useOt; si++) {
      if (si == hero && !haveRef) continue;
      LookDna sd; sd.fromHist(sceneOk_[si]);
      transportCurves(target, sd, plan.scenes[si].otCurve);
      // Scenes with a very different colour distribution (blue sky vs grey haze) are different content, not a different grade:
      // transporting all of it would repaint the content. Strength falls with the distance between the two DNAs.
      float qa[3][kDnaQ], qb[3][kDnaQ]; sd.quantiles(qa); target.quantiles(qb);
      double dist = 0; for (int ch = 0; ch < 3; ch++) { double d = 0; for (int q = 0; q < kDnaQ; q++) d += std::fabs(qa[ch][q] - qb[ch][q]); dist += (ch == 0 ? 1.0 : 3.0) * d / kDnaQ; }
      dist /= 7.0;
      const float sim = clampf(1.f - (float)((dist - 0.03) / 0.10), 0.25f, 1.f);
      plan.scenes[si].otAmount = fx.otMatch * sim;
      plan.scenes[si].otWheelKeep = 1.f - 0.8f * sim;
    }
  }

  std::vector<Wheel> mL(nScenes), mG(nScenes), mA(nScenes);
  Pc target = pcs[hero];
  if (cfg_.useStyle) for (int k = 0; k < 3; k++) { target.p10[k] = cfg_.stylePc[k]; target.p50[k] = cfg_.stylePc[3 + k]; target.p90[k] = cfg_.stylePc[6 + k]; }
  auto solveMatch = [&](int si, Wheel& lift, Wheel& gamma, Wheel& gain) {
    if (!cfg_.useStyle && (si == hero || nScenes < 2)) return;
    float L[3], Gm[3], Ga[3];
    for (int k = 0; k < 3; k++) {
      const float s10 = pcs[si].p10[k], s50 = pcs[si].p50[k], s90 = pcs[si].p90[k];
      const float h10 = target.p10[k], h50 = target.p50[k], h90 = target.p90[k];
      float p = 1.f, A = 1.f, B = 0.f;
      for (int it = 0; it < 3; it++) {
        const float t10 = std::pow(std::max(h10, 0.005f), 1.f / p), t90 = std::pow(std::max(h90, 0.01f), 1.f / p);
        A = (t90 - t10) / std::max(0.05f, s90 - s10);
        B = t10 - A * s10;
        const float m = clampf(A * s50 + B, 0.02f, 0.98f);
        p = clampf(std::log(std::max(h50, 0.02f)) / std::log(m), 0.6f, 1.6f);
      }
      // map to wheels: out = ((v*slope)*(1-L)+L)^p with A = slope*(1-L), B = L
      const float l = clampf(B, -0.2f, 0.2f);
      const float slope = clampf(A / (1.f - l), 0.8f, 1.25f);
      L[k] = l;
      Ga[k] = slope - 1.f;
      Gm[k] = clampf(-std::log2(p) * 0.5f, -0.3f, 0.3f);
    }
    auto pack = [](const float* v, Wheel& w) {
      const float m = (v[0] + v[1] + v[2]) / 3.f;
      w.m = m; w.r = v[0] - m; w.g = v[1] - m; w.b = v[2] - m;
    };
    pack(L, lift);
    pack(Gm, gamma);
    pack(Ga, gain);
  };
  for (int si = 0; si < nScenes; si++) solveMatch(si, mL[si], mG[si], mA[si]);

  for (int si = 0; si < nScenes; si++) {
    for (int i = starts[si]; i < starts[si + 1]; i++) {
      PlanFrame& pf = plan.f[i];
      pf.stats = sm[i];
      if ((nScenes > 1 && fx.on(F_SHOTMATCH)) || cfg_.useStyle) {
        // every scene is graded like the hero scene (or the reference style), then matched to it
        pf.stats = plan.scenes[hero].stats;
        pf.matchLift = mL[si]; pf.matchGamma = mG[si]; pf.matchGain = mA[si];
        if (plan.scenes[si].otAmount > 0.f) {   // transport takes over most of the match; the wheels keep a share so different content is not repainted
          const float k = plan.scenes[si].otWheelKeep;
          for (Wheel* w : {&pf.matchLift, &pf.matchGamma, &pf.matchGain}) { w->r *= k; w->g *= k; w->b *= k; w->m *= k; }
        }
      }
    }
  }

  // ---- flicker gain maps and rolling-shutter skew (Spec 12)
  for (int si = 0; si < nScenes; si++) {
    const int a = starts[si], b = starts[si + 1];
    for (int i = a; i < b; i++) {
      PlanFrame& pf = plan.f[i];
      for (int k = 0; k < 32; k++) pf.flickerGain[k] = 1.f;
      if (b - a >= 5) {
        const int lo = std::max(a, i - 2), hi = std::min(b - 1, i + 2);
        float mean = 0;
        int cnt = 0;
        for (int j = lo; j <= hi; j++) { mean += frames_[j].lumaMean; cnt++; }
        mean /= std::max(1, cnt);
        const float g0 = clampf(mean / std::max(0.02f, frames_[i].lumaMean), 0.85f, 1.18f);
        const float still = 1.f - sstep(2.f, 8.f, frames_[i].energy);
        for (int k = 0; k < 32; k++) {
          float r = 0;
          int c2 = 0;
          for (int j = lo; j <= hi; j++) { r += frames_[j].rowBand[k]; c2++; }
          r /= std::max(1, c2);
          const float cur = frames_[i].rowBand[k];
          const float gb = clampf(r / std::max(0.02f, cur), 0.88f, 1.14f);
          pf.flickerGain[k] = lerpf(1.f, g0 * gb, still);
        }
      }
      // skew from horizontal pan velocity: CMOS reads top to bottom (~11 ms)
      const float rho = clampf(0.011f * (float)fps, 0.2f, 0.9f);
      float vxm = frames_[i].tx * sc, vym = frames_[i].ty * sc;
      if (i > a && i + 1 < b) {
        vxm = 0.25f * frames_[i - 1].tx * sc + 0.5f * vxm + 0.25f * frames_[i + 1].tx * sc;
        vym = 0.25f * frames_[i - 1].ty * sc + 0.5f * vym + 0.25f * frames_[i + 1].ty * sc;
      }
      pf.shear = fx.on(F_JELLO) ? vxm * rho : 0.f;   // deskew only when the director asked for it (was applied to every clip)
      pf.vy = vym * rho;
    }
  }

  // ---- horizon, sky, haze for the scene
  for (int i = 0; i < n; i++) {
    plan.f[i].horizon = frames_[i].roll;
    plan.f[i].skyFrac = sm[i].sky;
    plan.f[i].hazeVeil = sm[i].dark;
  }
  plan.label = gradeLabel(plan.avgStats, cfg_.lookIdx, cfg_.customLut);
}

}  // namespace oc
