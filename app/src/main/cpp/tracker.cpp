#include <cstdlib>
#include "tracker.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "util.h"

namespace oc {
namespace {

inline float bilG(const uint8_t* g, int w, int h, float x, float y) {
  x = clampf(x, 0.f, (float)(w - 1));
  y = clampf(y, 0.f, (float)(h - 1));
  int x0 = std::min((int)x, w - 2), y0 = std::min((int)y, h - 2);
  const float fx = x - x0, fy = y - y0;
  const uint8_t* p = g + (size_t)y0 * w + x0;
  return ((p[0] + (p[1] - p[0]) * fx) * (1.f - fy)) + ((p[w] + (p[w + 1] - p[w]) * fx) * fy);
}

}  // namespace

void Tracker::init(int w, int h) {
  w_ = w;
  h_ = h;
  started_ = lost_ = false;
  miss_ = frame_ = 0;
  vx_ = vy_ = 0;
  sum_.assign((size_t)(w + 1) * (h + 1), 0.0);
  sum2_.assign((size_t)(w + 1) * (h + 1), 0.0);
}

void Tracker::integral(const uint8_t* g) {
  const int W1 = w_ + 1;
  for (int y = 0; y < h_; y++) {
    double rs = 0, rs2 = 0;
    for (int x = 0; x < w_; x++) {
      const double v = g[(size_t)y * w_ + x];
      rs += v;
      rs2 += v * v;
      sum_[(size_t)(y + 1) * W1 + x + 1] = sum_[(size_t)y * W1 + x + 1] + rs;
      sum2_[(size_t)(y + 1) * W1 + x + 1] = sum2_[(size_t)y * W1 + x + 1] + rs2;
    }
  }
}

void Tracker::makePatch(const uint8_t* g, float x, float y, Patch& out) const {
  out.t.assign(P * P, 0.f);
  double s = 0;
  int k = 0;
  for (int j = 0; j < P; j++)
    for (int i = 0; i < P; i++, k++) {
      out.t[k] = bilG(g, w_, h_, x - H + i, y - H + j);
      s += out.t[k];
    }
  const float m = (float)(s / (P * P));
  double n2 = 0;
  for (auto& v : out.t) {
    v -= m;
    n2 += (double)v * v;
  }
  out.norm = (float)std::sqrt(n2);
}

float Tracker::zncc(const Patch& tp, int x0, int y0) const {
  const int W1 = w_ + 1;
  auto box = [&](const std::vector<double>& I) {
    return I[(size_t)(y0 + P) * W1 + x0 + P] - I[(size_t)y0 * W1 + x0 + P] - I[(size_t)(y0 + P) * W1 + x0] +
           I[(size_t)y0 * W1 + x0];
  };
  const double S = box(sum_), S2 = box(sum2_);
  const double var = S2 - S * S / (P * P);
  if (var < 25.0 || tp.norm < 1e-3f) return -1.f;
  float cross = 0;
  const float* t = tp.t.data();
  for (int j = 0; j < P; j++) {
    const uint8_t* row = g_ + (size_t)(y0 + j) * w_ + x0;
    for (int i = 0; i < P; i++) cross += t[j * P + i] * row[i];
  }
  return (float)(cross / (tp.norm * std::sqrt(var)));
}

float Tracker::search(const Patch& tp, int cx, int cy, int rad, int stride, float& bx, float& by, float* map,
                      int mapW) const {
  float best = -2.f;
  bx = (float)cx;
  by = (float)cy;
  if (map) std::fill(map, map + mapW * mapW, -2.f);
  for (int y = cy - rad; y <= cy + rad; y += stride) {
    if (y - H < 0 || y + H >= h_) continue;
    for (int x = cx - rad; x <= cx + rad; x += stride) {
      if (x - H < 0 || x + H >= w_) continue;
      const float s = zncc(tp, x - H, y - H);
      if (map) map[(y - (cy - rad)) * mapW + (x - (cx - rad))] = s;
      if (s > best) {
        best = s;
        bx = (float)x;
        by = (float)y;
      }
    }
  }
  return best;
}

// Rescales a zero-mean template about its centre (scale > 1 = the object got bigger), re-normalised.
static void scalePatch(const std::vector<float>& src, int P, float s, std::vector<float>& dst, float& norm) {
  dst.assign((size_t)P * P, 0.f);
  const float c = (P - 1) * 0.5f;
  double sum = 0;
  for (int j = 0; j < P; j++)
    for (int i = 0; i < P; i++) {
      const float u = clampf(c + (i - c) / s, 0.f, (float)(P - 1)), v = clampf(c + (j - c) / s, 0.f, (float)(P - 1));
      const int x0 = std::min((int)u, P - 2), y0 = std::min((int)v, P - 2);
      const float fx = u - x0, fy = v - y0;
      const float* p = src.data() + (size_t)y0 * P + x0;
      const float val = (p[0] + (p[1] - p[0]) * fx) * (1.f - fy) + (p[P] + (p[P + 1] - p[P]) * fx) * fy;
      dst[(size_t)j * P + i] = val; sum += val;
    }
  const float m = (float)(sum / (P * P)); double n2 = 0;
  for (auto& v : dst) { v -= m; n2 += (double)v * v; }
  norm = (float)std::sqrt(n2);
}

void Tracker::start(const uint8_t* gray, float x, float y) {
  x_ = clampf(x, (float)H, (float)(w_ - 1 - H));
  y_ = clampf(y, (float)H, (float)(h_ - 1 - H));
  makePatch(gray, x_, y_, anchor_);
  adapt_ = anchor_;
  started_ = true;
  lost_ = false;
  miss_ = 0;
  vx_ = vy_ = 0;
  frame_ = 0;
}

// ---------------------------------------------------------------------------------------------------- pyramid
void Tracker::Lvl::build(const uint8_t* src, int sw, int sh) {
  w = sw / 2; h = sh / 2; g.resize((size_t)w * h);
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
    g[(size_t)y * w + x] = (uint8_t)((src[(size_t)(2 * y) * sw + 2 * x] + src[(size_t)(2 * y) * sw + 2 * x + 1] + src[(size_t)(2 * y + 1) * sw + 2 * x] + src[(size_t)(2 * y + 1) * sw + 2 * x + 1] + 2) >> 2);
  const size_t W1 = (size_t)w + 1; s.assign(W1 * (h + 1), 0.0); s2.assign(W1 * (h + 1), 0.0);
  for (int y = 0; y < h; y++) { double rs = 0, rs2 = 0; for (int x = 0; x < w; x++) { const double v = g[(size_t)y * w + x]; rs += v; rs2 += v * v; s[(y + 1) * W1 + x + 1] = s[y * W1 + x + 1] + rs; s2[(y + 1) * W1 + x + 1] = s2[y * W1 + x + 1] + rs2; } }
}

void Tracker::shrinkPatch(const std::vector<float>& src, int P, std::vector<float>& dst, float& norm) {
  const int Q = P / 2; dst.assign((size_t)Q * Q, 0.f); double m = 0;
  for (int y = 0; y < Q; y++) for (int x = 0; x < Q; x++) { const float v = 0.25f * (src[(size_t)(2 * y) * P + 2 * x] + src[(size_t)(2 * y) * P + 2 * x + 1] + src[(size_t)(2 * y + 1) * P + 2 * x] + src[(size_t)(2 * y + 1) * P + 2 * x + 1]); dst[(size_t)y * Q + x] = v; m += v; }
  m /= (double)Q * Q; double n2 = 0; for (auto& v : dst) { v -= (float)m; n2 += (double)v * v; }
  norm = (float)std::sqrt(n2);
}

float Tracker::lvlSearch(const Lvl& L, const PyrPatch& tp, int cx, int cy, int rad, int& bx, int& by) {
  float best = -2.f; bx = cx; by = cy; const int p = tp.p, hh = p / 2; const size_t W1 = (size_t)L.w + 1; const double N = (double)p * p;
  for (int y = cy - rad; y <= cy + rad; y++) for (int x = cx - rad; x <= cx + rad; x++) {
    const int x0 = x - hh, y0 = y - hh; if (x0 < 0 || y0 < 0 || x0 + p > L.w || y0 + p > L.h) continue;
    auto box = [&](const std::vector<double>& I) { return I[(size_t)(y0 + p) * W1 + x0 + p] - I[(size_t)y0 * W1 + x0 + p] - I[(size_t)(y0 + p) * W1 + x0] + I[(size_t)y0 * W1 + x0]; };
    const double sum = box(L.s), var = box(L.s2) - sum * sum / N; if (var < 1e-3 * N) continue;
    double cross = 0; for (int j = 0; j < p; j++) { const uint8_t* row = &L.g[(size_t)(y0 + j) * L.w + x0]; const float* t = &tp.t[(size_t)j * p]; for (int i = 0; i < p; i++) cross += (double)t[i] * row[i]; }
    const float sc = (float)(cross / (tp.norm * std::sqrt(var)));
    if (sc > best) { best = sc; bx = x; by = y; }
  }
  return best;
}

// Coarse search over a wide window at 1/4 resolution, refine at 1/2, then the full-resolution matcher decides.
bool Tracker::pyramidFind(const Patch& tp, float predX, float predY, int radFull, float& bx, float& by, float& sc) {
  PyrPatch p1, p2; p1.p = P / 2; shrinkPatch(tp.t, P, p1.t, p1.norm);
  p2.p = p1.p / 2; shrinkPatch(p1.t, p1.p, p2.t, p2.norm);
  if (p1.norm < 1e-3f || p2.norm < 1e-3f) return false;
  int c2x, c2y; const int r2 = std::max(3, (radFull + 3) / 4);
  const float s2 = lvlSearch(l2_, p2, (int)std::lround(predX / 4), (int)std::lround(predY / 4), r2, c2x, c2y);
  if (s2 < 0.45f) return false;
  int c1x, c1y; const float s1 = lvlSearch(l1_, p1, c2x * 2, c2y * 2, 3, c1x, c1y);
  if (s1 < 0.45f) return false;
  float qx, qy; const float s0 = search(tp, c1x * 2, c1y * 2, 3, 1, qx, qy, nullptr, 0);
  if (s0 < 0.5f) return false;
  bx = qx; by = qy; sc = s0; return true;
}

// Forward-backward check: the patch under the new position is searched back into the previous frame.
float Tracker::fbCheck(const uint8_t* gray, float fx, float fy) {
  if (!havePrev_) return 0.f;
  Patch cur; makePatch(gray, fx, fy, cur);
  const uint8_t* sg = g_; std::vector<double> a = std::move(sum_), b = std::move(sum2_);
  sum_ = prevSum_; sum2_ = prevSum2_; g_ = prevG_.data();
  float bx, by; const float s = search(cur, (int)std::lround(x_), (int)std::lround(y_), 5, 1, bx, by, nullptr, 0);
  g_ = sg; sum_ = std::move(a); sum2_ = std::move(b);
  if (s < 0.3f) return 99.f;     // nothing resembling it in the previous frame
  return std::hypot(bx - x_, by - y_);
}

TrackSample Tracker::step(const uint8_t* gray, const Sim& cam) {
  TrackSample out;
  if (!started_) return out;
  if (haveCur_) { prevG_.swap(curG_); prevSum_ = sum_; prevSum2_ = sum2_; havePrev_ = true; }   // owned copy: the caller reuses its gray buffer
  g_ = gray;
  integral(gray);
  curG_.assign(gray, gray + (size_t)w_ * h_); haveCur_ = true;
  l1_.build(gray, w_, h_); l2_.build(l1_.g.data(), l1_.w, l1_.h);
  frame_++;

  const float cxm = (w_ - 1) * 0.5f, cym = (h_ - 1) * 0.5f;
  const float px = x_ - cxm, py = y_ - cym;
  float predX = cam.a * px - cam.b * py + cam.tx + cxm + vx_;
  float predY = cam.b * px + cam.a * py + cam.ty + cym + vy_;
  predX = clampf(predX, (float)H, (float)(w_ - 1 - H));
  predY = clampf(predY, (float)H, (float)(h_ - 1 - H));

  bool found = false;
  float fx = predX, fy = predY, conf = 0;

  if (!lost_) {
    const int rad = clampi((int)(8 + 2 * std::hypot(vx_, vy_) + 0.5f), 8, 20);
    const int mw = 2 * rad + 1;
    std::vector<float> map((size_t)mw * mw);
    float bx, by;
    const int cx = (int)std::lround(predX), cy = (int)std::lround(predY);
    float sc = search(adapt_, cx, cy, rad, 1, bx, by, map.data(), mw);
    const Patch* used = &adapt_;
    if (sc < 0.8f) {
      std::vector<float> map2((size_t)mw * mw);
      float bx2, by2;
      float s2 = search(anchor_, cx, cy, rad, 1, bx2, by2, map2.data(), mw);
      if (s2 > sc) {
        sc = s2;
        bx = bx2;
        by = by2;
        map = map2;
        used = &anchor_;
      }
    }
    (void)used;
    // fast motion: the local window missed the object, so look over a wide area coarse-to-fine
    if (sc < 0.55f) {
      float pbx, pby, psc;
      if (pyramidFind(adapt_, predX, predY, 3 * rad, pbx, pby, psc) && psc > sc + 0.05f) { sc = psc; bx = pbx; by = pby; std::fill(map.begin(), map.end(), -2.f); pyramidHits_++; }
    }
    // Spec 04: scale hypotheses. Objects that approach or recede (lamps along a path) change size; when the
    // plain match is imperfect, try the template at 0.9x / 1.1x around the best position and keep the better one.
#ifndef OC_NO_SCALE
    if (sc >= 0.35f && sc < 0.93f) {
      float bestS = sc, bestScale = 1.f; float sbx = bx, sby = by; Patch bestP;
      for (float s : {0.90f, 1.10f}) {
        Patch sp; scalePatch(adapt_.t, P, s, sp.t, sp.norm);
        float qx, qy; const float ss = search(sp, (int)std::lround(bx), (int)std::lround(by), 3, 1, qx, qy, nullptr, 0);
        if (ss > bestS + 0.03f) { bestS = ss; bestScale = s; sbx = qx; sby = qy; bestP = std::move(sp); }
      }
      if (bestScale != 1.f) {      // adopt: the template follows the object's new size, and the position is re-centred (integer search)
        sc = bestS; bx = sbx; by = sby; adapt_ = std::move(bestP); scaleHits_++;
        std::fill(map.begin(), map.end(), -2.f);   // the correlation map belongs to the old scale: skip sub-pixel refinement
      }
    }
#endif
    if (sc >= 0.5f) {
      // sub-pixel refinement: parabola through the correlation peak
      float sx = bx, sy = by;
      const int ix = (int)bx - (cx - rad), iy = (int)by - (cy - rad);
      if (ix >= 1 && iy >= 1 && ix < mw - 1 && iy < mw - 1) {
        const float c0 = map[iy * mw + ix];
        const float l = map[iy * mw + ix - 1], r = map[iy * mw + ix + 1];
        const float u = map[(iy - 1) * mw + ix], d = map[(iy + 1) * mw + ix];
        const float dxd = l - 2 * c0 + r, dyd = u - 2 * c0 + d;
        if (l > -1.5f && r > -1.5f && dxd < -1e-4f) sx += clampf(0.5f * (l - r) / dxd, -1.f, 1.f);
        if (u > -1.5f && d > -1.5f && dyd < -1e-4f) sy += clampf(0.5f * (u - d) / dyd, -1.f, 1.f);
      }
      fx = sx;
      fy = sy;
      conf = sc;
      found = true;
    }
  } else if (miss_ >= 1000 || frame_ % 3 == 0) {
    float bx, by;
    float sc = search(anchor_, (int)(w_ / 2), (int)(h_ / 2), std::max(w_, h_), 2, bx, by, nullptr, 0);
    if (sc >= 0.72f) {
      float bx2, by2;
      float s2 = search(anchor_, (int)bx, (int)by, 2, 1, bx2, by2, nullptr, 0);
      if (s2 >= 0.7f) {
        fx = bx2;
        fy = by2;
        conf = s2;
        found = true;
      }
    }
  }

  float fbErr = 0.f;
  if (found && !lost_ && started_) {
    // Forward-backward check (spec R01). It tempers the reported confidence of a match that does not return to its start; it never drops
    // the lock by itself, because on fast portrait clips it flagged matches that were fine (measured: lock fraction 0.96 -> 0.64).
    fbErr = fbCheck(gray, fx, fy);
    if (fbErr > 3.f && fbErr < 90.f) { conf *= 0.9f; fbRejects_++; }
  }
  if (found) {
    vx_ = 0.6f * vx_ + 0.4f * (fx - (cam.a * px - cam.b * py + cam.tx + cxm));
    vy_ = 0.6f * vy_ + 0.4f * (fy - (cam.b * px + cam.a * py + cam.ty + cym));
    if (lost_) vx_ = vy_ = 0;
    x_ = fx;
    y_ = fy;
    lost_ = false;
    miss_ = 0;
    if (conf >= 0.8f) {
      Patch cur;
      makePatch(gray, x_, y_, cur);
      double n2 = 0;
      for (size_t i = 0; i < adapt_.t.size(); i++) {
        adapt_.t[i] = 0.85f * adapt_.t[i] + 0.15f * cur.t[i];
        n2 += (double)adapt_.t[i] * adapt_.t[i];
      }
      adapt_.norm = (float)std::sqrt(n2);
    }
    // drift check against the very first template
    if (frame_ % 8 == 0) {
      float bx, by;
      const float s = search(anchor_, (int)std::lround(x_), (int)std::lround(y_), 4, 1, bx, by, nullptr, 0);
      if (s >= 0.72f && std::hypot(bx - x_, by - y_) > 0.8f) {
        x_ = bx;
        y_ = by;
      }
    }
    out.x = x_;
    out.y = y_;
    out.conf = clampf(conf, 0.f, 1.f);
    out.fbErr = fbErr;
    out.state = 1;
  } else {
    miss_ = std::min(miss_ + 1, 999);
    if (!lost_ && miss_ > 8) lost_ = true;
    vx_ *= 0.9f;
    vy_ *= 0.9f;
    x_ = predX;
    y_ = predY;
    out.x = x_;
    out.y = y_;
    out.conf = 0;
    out.state = 2;
  }
  return out;
}

bool Tracker::pickMoving(const uint8_t* prev, const uint8_t* cur, int w, int h, const Sim& cam, float& x, float& y,
                         float& energy) {
  const float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
  float best = 0;
  bool ok = false;
  const int win = 12;
  for (int Y = 24; Y < h - 24; Y += 12)
    for (int X = 24; X < w - 24; X += 12) {
      float sum = 0, mean = 0, var = 0;
      int n = 0;
      for (int j = -win; j <= win; j += 2)
        for (int i = -win; i <= win; i += 2) {
          const float p = prev[(size_t)(Y + j) * w + X + i];
          const float qx = cam.a * (X + i - cx) - cam.b * (Y + j - cy) + cam.tx + cx;
          const float qy = cam.b * (X + i - cx) + cam.a * (Y + j - cy) + cam.ty + cy;
          if (qx < 1 || qy < 1 || qx > w - 2 || qy > h - 2) continue;
          sum += std::fabs(p - bilG(cur, w, h, qx, qy));
          mean += p;
          var += p * p;
          n++;
        }
      if (n < 20) continue;
      mean /= n;
      var = var / n - mean * mean;
      if (var < 80.f) continue;
      const float e = sum / n;
      if (e > best) {
        best = e;
        x = (float)X;
        y = (float)Y;
        ok = true;
      }
    }
  energy = best;
  return ok;
}

bool Tracker::pickTextured(const uint8_t* g, int w, int h, float& x, float& y) {
  float best = 0;
  bool ok = false;
  for (int Y = (int)(h * 0.2f); Y < (int)(h * 0.8f); Y += 12)
    for (int X = (int)(w * 0.2f); X < (int)(w * 0.8f); X += 12) {
      float m = 0, v = 0;
      int n = 0;
      for (int j = -12; j <= 12; j += 2)
        for (int i = -12; i <= 12; i += 2) {
          const float p = g[(size_t)(Y + j) * w + X + i];
          m += p;
          v += p * p;
          n++;
        }
      m /= n;
      v = v / n - m * m;
      if (v > best) {
        best = v;
        x = (float)X;
        y = (float)Y;
        ok = true;
      }
    }
  return ok && best > 100.f;
}

}  // namespace oc
