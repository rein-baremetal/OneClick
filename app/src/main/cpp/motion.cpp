#include "motion.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "util.h"

namespace oc {
namespace {

constexpr int R = 5;  // LK window radius
constexpr int WN = (2 * R + 1) * (2 * R + 1);

inline float bil(const std::vector<float>& d, int w, int h, float x, float y) {
  x = clampf(x, 0.f, (float)(w - 1));
  y = clampf(y, 0.f, (float)(h - 1));
  int x0 = (int)x, y0 = (int)y;
  if (x0 > w - 2) x0 = std::max(0, w - 2);
  if (y0 > h - 2) y0 = std::max(0, h - 2);
  const float fx = x - x0, fy = y - y0;
  const float* p = &d[(size_t)y0 * w + x0];
  const int s1 = (x0 + 1 < w) ? 1 : 0, s2 = (y0 + 1 < h) ? w : 0;
  const float a = p[0], b = p[s1], c = p[s2], e = p[s1 + s2];
  return (a + (b - a) * fx) * (1.f - fy) + (c + (e - c) * fx) * fy;
}

void boxBlur5(std::vector<float>& v, int w, int h, std::vector<float>& tmp) {
  tmp.assign(v.size(), 0.f);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float s = 0;
      for (int k = -2; k <= 2; k++) s += v[(size_t)y * w + clampi(x + k, 0, w - 1)];
      tmp[(size_t)y * w + x] = s;
    }
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float s = 0;
      for (int k = -2; k <= 2; k++) s += tmp[(size_t)clampi(y + k, 0, h - 1) * w + x];
      v[(size_t)y * w + x] = s * (1.f / 25.f);
    }
}

bool fitSim(const float* P, const float* Q, const int* idx, int n, Sim& s) {
  if (n < 2) return false;
  double pcx = 0, pcy = 0, qcx = 0, qcy = 0;
  for (int i = 0; i < n; i++) {
    const int k = idx[i];
    pcx += P[2 * k]; pcy += P[2 * k + 1];
    qcx += Q[2 * k]; qcy += Q[2 * k + 1];
  }
  pcx /= n; pcy /= n; qcx /= n; qcy /= n;
  double num_a = 0, num_b = 0, den = 0;
  for (int i = 0; i < n; i++) {
    const int k = idx[i];
    const double px = P[2 * k] - pcx, py = P[2 * k + 1] - pcy;
    const double qx = Q[2 * k] - qcx, qy = Q[2 * k + 1] - qcy;
    num_a += px * qx + py * qy;
    num_b += px * qy - py * qx;
    den += px * px + py * py;
  }
  if (den < 1e-6) return false;
  const double a = num_a / den, b = num_b / den;
  s.a = (float)a;
  s.b = (float)b;
  s.tx = (float)(qcx - (a * pcx - b * pcy));
  s.ty = (float)(qcy - (b * pcx + a * pcy));
  return true;
}

}  // namespace

void MotionEstimator::init(int w, int h) {
  w_ = w;
  h_ = h;
  havePrev_ = false;
}

void MotionEstimator::build(const uint8_t* gray, Level* pyr) {
  pyr[0].w = w_;
  pyr[0].h = h_;
  pyr[0].d.resize((size_t)w_ * h_);
  for (size_t i = 0; i < pyr[0].d.size(); i++) pyr[0].d[i] = gray[i];
  for (int l = 1; l < kLevels; l++) {
    const Level& a = pyr[l - 1];
    Level& b = pyr[l];
    b.w = std::max(8, a.w / 2);
    b.h = std::max(8, a.h / 2);
    b.d.resize((size_t)b.w * b.h);
    for (int y = 0; y < b.h; y++)
      for (int x = 0; x < b.w; x++) {
        const int x0 = std::min(2 * x, a.w - 1), x1 = std::min(2 * x + 1, a.w - 1);
        const int y0 = std::min(2 * y, a.h - 1), y1 = std::min(2 * y + 1, a.h - 1);
        b.d[(size_t)y * b.w + x] = 0.25f * (a.d[(size_t)y0 * a.w + x0] + a.d[(size_t)y0 * a.w + x1] +
                                             a.d[(size_t)y1 * a.w + x0] + a.d[(size_t)y1 * a.w + x1]);
      }
  }
}

// Shi-Tomasi corner response, best corner per grid cell.
void MotionEstimator::detect(std::vector<float>& px, std::vector<float>& py) {
  px.clear();
  py.clear();
  const Level& L = prev_[0];
  const int w = L.w, h = L.h;
  std::vector<float> xx((size_t)w * h, 0.f), yy((size_t)w * h, 0.f), xy((size_t)w * h, 0.f), tmp;
  for (int y = 1; y < h - 1; y++)
    for (int x = 1; x < w - 1; x++) {
      const float gx = (L.d[(size_t)y * w + x + 1] - L.d[(size_t)y * w + x - 1]) * 0.5f;
      const float gy = (L.d[(size_t)(y + 1) * w + x] - L.d[(size_t)(y - 1) * w + x]) * 0.5f;
      const size_t i = (size_t)y * w + x;
      xx[i] = gx * gx;
      yy[i] = gy * gy;
      xy[i] = gx * gy;
    }
  boxBlur5(xx, w, h, tmp);
  boxBlur5(yy, w, h, tmp);
  boxBlur5(xy, w, h, tmp);
  const int cell = 32, margin = 10;
  for (int cy = margin; cy < h - margin; cy += cell)
    for (int cx = margin; cx < w - margin; cx += cell) {
      float best = 6.f;
      int bx = -1, by = -1;
      for (int y = cy; y < std::min(cy + cell, h - margin); y++)
        for (int x = cx; x < std::min(cx + cell, w - margin); x++) {
          const size_t i = (size_t)y * w + x;
          const float a = xx[i], b = xy[i], c = yy[i];
          const float e = 0.5f * ((a + c) - std::sqrt((a - c) * (a - c) + 4.f * b * b));
          if (e > best) {
            best = e;
            bx = x;
            by = y;
          }
        }
      if (bx >= 0) {
        px.push_back((float)bx);
        py.push_back((float)by);
      }
    }
}

// Pyramidal Lucas-Kanade for one feature. (x,y) and the guess are in level-0 pixels.
bool MotionEstimator::lk(const Level* A, const Level* B, float x, float y, float gx, float gy, float& dx0,
                         float& dy0, float& err) const {
  float ux = gx / (float)(1 << (kLevels - 1)), uy = gy / (float)(1 << (kLevels - 1));
  float I[WN], Ix[WN], Iy[WN];
  float lastErr = 0;
  for (int L = kLevels - 1; L >= 0; L--) {
    const Level& a = A[L];
    const Level& b = B[L];
    const float sc = 1.f / (float)(1 << L);
    const float px = x * sc, py = y * sc;
    float gxx = 0, gxy = 0, gyy = 0;
    int k = 0;
    for (int j = -R; j <= R; j++)
      for (int i = -R; i <= R; i++, k++) {
        const float sx = px + i, sy = py + j;
        I[k] = bil(a.d, a.w, a.h, sx, sy);
        Ix[k] = 0.5f * (bil(a.d, a.w, a.h, sx + 1, sy) - bil(a.d, a.w, a.h, sx - 1, sy));
        Iy[k] = 0.5f * (bil(a.d, a.w, a.h, sx, sy + 1) - bil(a.d, a.w, a.h, sx, sy - 1));
        gxx += Ix[k] * Ix[k];
        gxy += Ix[k] * Iy[k];
        gyy += Iy[k] * Iy[k];
      }
    gxx /= WN; gxy /= WN; gyy /= WN;
    const float det = gxx * gyy - gxy * gxy;
    const float emin = 0.5f * ((gxx + gyy) - std::sqrt((gxx - gyy) * (gxx - gyy) + 4.f * gxy * gxy));
    float dx = ux, dy = uy;
    if (emin > 0.8f && det > 1e-6f) {
      for (int it = 0; it < 10; it++) {
        float b1 = 0, b2 = 0;
        k = 0;
        for (int j = -R; j <= R; j++)
          for (int i = -R; i <= R; i++, k++) {
            const float e = I[k] - bil(b.d, b.w, b.h, px + i + dx, py + j + dy);
            b1 += e * Ix[k];
            b2 += e * Iy[k];
          }
        b1 /= WN; b2 /= WN;
        const float ddx = (gyy * b1 - gxy * b2) / det;
        const float ddy = (gxx * b2 - gxy * b1) / det;
        dx += ddx;
        dy += ddy;
        if (std::fabs(dx) > 60.f || std::fabs(dy) > 60.f) return false;
        if (ddx * ddx + ddy * ddy < 1e-3f) break;
      }
    } else if (L == 0) {
      return false;
    }
    float e = 0;
    k = 0;
    for (int j = -R; j <= R; j++)
      for (int i = -R; i <= R; i++, k++) e += std::fabs(I[k] - bil(b.d, b.w, b.h, px + i + dx, py + j + dy));
    lastErr = e / WN;
    if (L > 0) {
      ux = 2.f * dx;
      uy = 2.f * dy;
    } else {
      dx0 = dx;
      dy0 = dy;
    }
  }
  err = lastErr;
  return true;
}

// Whole-frame shift from the coarsest pyramid level; seeds LK so fast shakes and pans still lock.
void MotionEstimator::globalGuess(float& gx, float& gy) const {
  const Level& a = prev_[kLevels - 1];
  const Level& b = cur_[kLevels - 1];
  const int w = a.w, h = a.h, S = 10;
  auto sad = [&](int dx, int dy) {
    float s = 0;
    int n = 0;
    for (int y = S; y < h - S; y += 2)
      for (int x = S; x < w - S; x += 2) {
        s += std::fabs(a.d[(size_t)y * w + x] - b.d[(size_t)(y + dy) * w + x + dx]);
        n++;
      }
    return n ? s / n : 0.f;
  };
  const float zero = sad(0, 0);
  float best = zero;
  int bx = 0, by = 0;
  for (int dy = -S; dy <= S; dy++)
    for (int dx = -S; dx <= S; dx++) {
      const float e = sad(dx, dy);
      if (e < best) {
        best = e;
        bx = dx;
        by = dy;
      }
    }
  if (best > zero * 0.96f) bx = by = 0;
  gx = (float)(bx * (1 << (kLevels - 1)));
  gy = (float)(by * (1 << (kLevels - 1)));
}

float MotionEstimator::residual(const Sim& s) const {
  const Level& a = prev_[0];
  const Level& b = cur_[0];
  const float cx = (a.w - 1) * 0.5f, cy = (a.h - 1) * 0.5f;
  float sum = 0;
  int n = 0;
  for (int y = 10; y < a.h - 10; y += 4)
    for (int x = 10; x < a.w - 10; x += 4) {
      const float px = x - cx, py = y - cy;
      const float qx = s.a * px - s.b * py + s.tx + cx;
      const float qy = s.b * px + s.a * py + s.ty + cy;
      if (qx < 1 || qy < 1 || qx > a.w - 2 || qy > a.h - 2) continue;
      sum += std::fabs(a.d[(size_t)y * a.w + x] - bil(b.d, b.w, b.h, qx, qy));
      n++;
    }
  return n ? sum / n : 0.f;
}

MotionResult MotionEstimator::step(const uint8_t* gray) {
  MotionResult r;
  build(gray, cur_);
  float hist[32] = {};
  const int total = w_ * h_;
  int cnt = 0;
  for (int i = 0; i < total; i += 2) {
    hist[gray[i] >> 3] += 1.f;
    cnt++;
  }
  for (int i = 0; i < 32; i++) hist[i] /= (float)std::max(1, cnt);

  if (!havePrev_) {
    for (int l = 0; l < kLevels; l++) prev_[l] = cur_[l];
    std::memcpy(histPrev_, hist, sizeof(hist));
    havePrev_ = true;
    feats_.clear();
    r.reliable = true;
    return r;
  }
  float hd = 0;
  for (int i = 0; i < 32; i++) hd += std::fabs(hist[i] - histPrev_[i]);
  r.histDiff = 0.5f * hd;

  std::vector<float> px, py;
  detect(px, py);
  const int nDet = (int)px.size();
  float gx = 0, gy = 0;
  globalGuess(gx, gy);

  const float cx = (w_ - 1) * 0.5f, cy = (h_ - 1) * 0.5f;
  std::vector<float> P, Q;  // centred coordinates
  std::vector<float> cxs, cys;
  for (int i = 0; i < nDet; i++) {
    float dx, dy, e;
    if (!lk(prev_, cur_, px[i], py[i], gx, gy, dx, dy, e) || e > 30.f) continue;
    float bx, by, be;
    if (!lk(cur_, prev_, px[i] + dx, py[i] + dy, -dx, -dy, bx, by, be)) continue;
    if (std::hypot(dx + bx, dy + by) > 0.7f) continue;
    P.push_back(px[i] - cx);
    P.push_back(py[i] - cy);
    Q.push_back(px[i] + dx - cx);
    Q.push_back(py[i] + dy - cy);
  }
  const int n = (int)P.size() / 2;
  r.nFeat = nDet;

  // ---- RANSAC similarity
  std::vector<char> inl(n, 0);
  Sim best;
  int bestCount = 0;
  bool have = false;
  if (n >= 4) {
    auto rnd = [&]() {
      rng_ ^= rng_ << 13;
      rng_ ^= rng_ >> 17;
      rng_ ^= rng_ << 5;
      return rng_;
    };
    float bestSum = 1e30f;
    for (int it = 0; it < 150; it++) {
      int i = (int)(rnd() % n), j = (int)(rnd() % n);
      if (i == j) continue;
      const float pdx = P[2 * j] - P[2 * i], pdy = P[2 * j + 1] - P[2 * i + 1];
      const float pn = pdx * pdx + pdy * pdy;
      if (pn < 24.f * 24.f) continue;
      const float qdx = Q[2 * j] - Q[2 * i], qdy = Q[2 * j + 1] - Q[2 * i + 1];
      Sim s;
      s.a = (qdx * pdx + qdy * pdy) / pn;
      s.b = (qdy * pdx - qdx * pdy) / pn;
      const float sc = std::hypot(s.a, s.b);
      if (std::fabs(sc - 1.f) > 0.12f || std::fabs(std::atan2(s.b, s.a)) > 0.2f) continue;
      s.tx = Q[2 * i] - (s.a * P[2 * i] - s.b * P[2 * i + 1]);
      s.ty = Q[2 * i + 1] - (s.b * P[2 * i] + s.a * P[2 * i + 1]);
      int c = 0;
      float sum = 0;
      for (int k = 0; k < n; k++) {
        const float ex = s.a * P[2 * k] - s.b * P[2 * k + 1] + s.tx - Q[2 * k];
        const float ey = s.b * P[2 * k] + s.a * P[2 * k + 1] + s.ty - Q[2 * k + 1];
        const float e = std::sqrt(ex * ex + ey * ey);
        if (e < 0.8f) {
          c++;
          sum += e;
        }
      }
      if (c > bestCount || (c == bestCount && sum < bestSum)) {
        bestCount = c;
        bestSum = sum;
        best = s;
        have = true;
      }
    }
    if (have) {
      for (int pass = 0; pass < 2; pass++) {
        std::vector<int> idx;
        for (int k = 0; k < n; k++) {
          const float ex = best.a * P[2 * k] - best.b * P[2 * k + 1] + best.tx - Q[2 * k];
          const float ey = best.b * P[2 * k] + best.a * P[2 * k + 1] + best.ty - Q[2 * k + 1];
          if (std::sqrt(ex * ex + ey * ey) < (pass == 0 ? 1.0f : 0.9f)) idx.push_back(k);
        }
        Sim fit;
        if ((int)idx.size() >= 3 && fitSim(P.data(), Q.data(), idx.data(), (int)idx.size(), fit) &&
            std::fabs(std::hypot(fit.a, fit.b) - 1.f) < 0.15f)
          best = fit;
      }
      bestCount = 0;
      for (int k = 0; k < n; k++) {
        const float ex = best.a * P[2 * k] - best.b * P[2 * k + 1] + best.tx - Q[2 * k];
        const float ey = best.b * P[2 * k] + best.a * P[2 * k + 1] + best.ty - Q[2 * k + 1];
        if (std::sqrt(ex * ex + ey * ey) < 1.0f) {
          inl[k] = 1;
          bestCount++;
        }
      }
    }
  }
  r.nInl = have ? bestCount : 0;
  r.inlRatio = nDet > 0 ? (float)r.nInl / (float)nDet : 0.f;
  r.reliable = have && r.nInl >= 6 && r.inlRatio >= 0.35f;
  if (have && r.nInl >= 4) {
    r.m = best;
  } else if (n >= 3) {  // not enough agreement: use the median shift of what did track
    std::vector<float> ax, ay;
    for (int k = 0; k < n; k++) {
      ax.push_back(Q[2 * k] - P[2 * k]);
      ay.push_back(Q[2 * k + 1] - P[2 * k + 1]);
    }
    std::nth_element(ax.begin(), ax.begin() + ax.size() / 2, ax.end());
    std::nth_element(ay.begin(), ay.begin() + ay.size() / 2, ay.end());
    r.m.tx = ax[ax.size() / 2];
    r.m.ty = ay[ay.size() / 2];
  }

  r.resid = residual(r.m);
  const bool trackFail = !(r.nInl >= 6 && r.inlRatio >= 0.3f);
  r.cut = (trackFail && r.resid > 14.f && r.histDiff > 0.08f) ||
          (r.histDiff > 0.55f && r.resid > 28.f && r.inlRatio < 0.6f);
  if (r.cut) r.m = Sim();

  feats_.clear();
  for (int k = 0; k < n; k++) {
    Feature f;
    f.x = (Q[2 * k] + cx) / (float)w_;
    f.y = (Q[2 * k + 1] + cy) / (float)h_;
    f.inlier = inl[k] != 0;
    feats_.push_back(f);
  }

  for (int l = 0; l < kLevels; l++) std::swap(prev_[l], cur_[l]);
  std::memcpy(histPrev_, hist, sizeof(hist));
  return r;
}

}  // namespace oc
