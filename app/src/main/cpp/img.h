// Small image toolbox for the effect modules: RGB8 images, single-channel float planes, fast blurs.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "util.h"

namespace oc {

// Interleaved RGB, 8 bits.
struct Img {
  int w = 0, h = 0;
  std::vector<uint8_t> d;
  Img() = default;
  Img(int W, int H) : w(W), h(H), d((size_t)W * H * 3, 0) {}
  uint8_t* px(int x, int y) { return &d[((size_t)y * w + x) * 3]; }
  const uint8_t* px(int x, int y) const { return &d[((size_t)y * w + x) * 3]; }
  bool empty() const { return d.empty(); }
};

// Single float plane.
struct Plane32 {
  int w = 0, h = 0;
  std::vector<float> d;
  Plane32() = default;
  Plane32(int W, int H, float v = 0.f) : w(W), h(H), d((size_t)W * H, v) {}
  float& at(int x, int y) { return d[(size_t)y * w + x]; }
  float at(int x, int y) const { return d[(size_t)y * w + x]; }
  float sample(float x, float y) const {  // bilinear, clamped
    x = clampf(x, 0.f, (float)(w - 1));
    y = clampf(y, 0.f, (float)(h - 1));
    const int x0 = std::min((int)x, std::max(0, w - 2)), y0 = std::min((int)y, std::max(0, h - 2));
    const float fx = x - x0, fy = y - y0;
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const float a = d[(size_t)y0 * w + x0], b = d[(size_t)y0 * w + x1], c = d[(size_t)y1 * w + x0], e = d[(size_t)y1 * w + x1];
    return (a + (b - a) * fx) * (1.f - fy) + (c + (e - c) * fx) * fy;
  }
};

inline float lumaOf(const uint8_t* p) { return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; }

// Bilinear sample of an RGB image, edge-clamped. out = 0..255 floats.
inline void sampleRgb(const Img& im, float x, float y, float* o) {
  x = clampf(x, 0.f, (float)(im.w - 1));
  y = clampf(y, 0.f, (float)(im.h - 1));
  const int x0 = std::min((int)x, std::max(0, im.w - 2)), y0 = std::min((int)y, std::max(0, im.h - 2));
  const float fx = x - x0, fy = y - y0;
  const int x1 = std::min(x0 + 1, im.w - 1), y1 = std::min(y0 + 1, im.h - 1);
  const uint8_t *a = im.px(x0, y0), *b = im.px(x1, y0), *c = im.px(x0, y1), *e = im.px(x1, y1);
  for (int k = 0; k < 3; k++) {
    const float t = a[k] + (b[k] - a[k]) * fx, u = c[k] + (e[k] - c[k]) * fx;
    o[k] = t + (u - t) * fy;
  }
}

inline uint8_t to8(float v) { return (uint8_t)(v < 0.f ? 0 : (v > 255.f ? 255 : (int)(v + 0.5f))); }

// Box average down by an integer factor into float RGB planes (3 planes) - used for big blurs.
inline void downscale(const Img& s, int f, Plane32 out[3]) {
  const int w = std::max(1, s.w / f), h = std::max(1, s.h / f);
  for (int k = 0; k < 3; k++) out[k] = Plane32(w, h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float acc[3] = {0, 0, 0};
      int n = 0;
      for (int j = 0; j < f; j++)
        for (int i = 0; i < f; i++) {
          const int sx = std::min(s.w - 1, x * f + i), sy = std::min(s.h - 1, y * f + j);
          const uint8_t* p = s.px(sx, sy);
          acc[0] += p[0]; acc[1] += p[1]; acc[2] += p[2];
          n++;
        }
      for (int k = 0; k < 3; k++) out[k].at(x, y) = acc[k] / n;
    }
}

// In-place box blur (separable, running sums) with the given radius on a float plane.
inline void boxBlur(Plane32& p, int r) {
  if (r < 1) return;
  const int w = p.w, h = p.h;
  std::vector<float> tmp((size_t)w * h);
  for (int y = 0; y < h; y++) {
    const float* row = &p.d[(size_t)y * w];
    float* o = &tmp[(size_t)y * w];
    float s = 0;
    for (int i = -r; i <= r; i++) s += row[clampi(i, 0, w - 1)];
    for (int x = 0; x < w; x++) {
      o[x] = s / (2 * r + 1);
      s += row[clampi(x + r + 1, 0, w - 1)] - row[clampi(x - r, 0, w - 1)];
    }
  }
  for (int x = 0; x < w; x++) {
    float s = 0;
    for (int i = -r; i <= r; i++) s += tmp[(size_t)clampi(i, 0, h - 1) * w + x];
    for (int y = 0; y < h; y++) {
      p.d[(size_t)y * w + x] = s / (2 * r + 1);
      s += tmp[(size_t)clampi(y + r + 1, 0, h - 1) * w + x] - tmp[(size_t)clampi(y - r, 0, h - 1) * w + x];
    }
  }
}

// Gaussian-like blur from three box passes.
inline void gaussBlur(Plane32& p, float sigma) {
  if (sigma < 0.5f) return;
  const int r = std::max(1, (int)std::lround(std::sqrt(12.f * sigma * sigma / 3.f + 1.f) * 0.5f));
  boxBlur(p, r);
  boxBlur(p, r);
  boxBlur(p, r);
}

}  // namespace oc
