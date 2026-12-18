// Basic look effects: sharpen, clarity (mid-tone local contrast), glow, vignette, grain.
#include "fx.h"

namespace oc {

void blurImg(const Img& src, Img& dst, float sigma) {
  dst = src;
  if (sigma < 0.7f) return;
  int f = 1;
  while (sigma / f > 3.f) f *= 2;
  Plane32 p[3];
  if (f == 1) {
    for (int k = 0; k < 3; k++) {
      p[k] = Plane32(src.w, src.h);
      for (int i = 0; i < src.w * src.h; i++) p[k].d[i] = src.d[(size_t)i * 3 + k];
      gaussBlur(p[k], sigma);
      for (int i = 0; i < src.w * src.h; i++) dst.d[(size_t)i * 3 + k] = to8(p[k].d[i]);
    }
    return;
  }
  downscale(src, f, p);
  for (int k = 0; k < 3; k++) gaussBlur(p[k], sigma / f);
  parallelFor(src.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < src.w; x++) {
        uint8_t* o = dst.px(x, y);
        const float fx = (x + 0.5f) / f - 0.5f, fy = (y + 0.5f) / f - 0.5f;
        for (int k = 0; k < 3; k++) o[k] = to8(p[k].sample(fx, fy));
      }
  });
}

void warpImg(Img& im, const Plane32& dx, const Plane32& dy, int f) {
  Img src = im;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float fx = (x + 0.5f) / f - 0.5f, fy = (y + 0.5f) / f - 0.5f;
        float rgb[3];
        sampleRgb(src, x + dx.sample(fx, fy), y + dy.sample(fx, fy), rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

void screenAdd(Img& im, const Plane32 p[3], int f, float amount) {
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float fx = (x + 0.5f) / f - 0.5f, fy = (y + 0.5f) / f - 0.5f;
        for (int k = 0; k < 3; k++) {
          const float g = clampf(p[k].sample(fx, fy) * amount, 0.f, 255.f);
          o[k] = to8(255.f - (255.f - o[k]) * (255.f - g) / 255.f);
        }
      }
  });
}

void blendImg(Img& a, const Img& b, float t) {
  const int i256 = (int)(clampf(t, 0.f, 1.f) * 256.f);
  for (size_t i = 0; i < a.d.size(); i++) a.d[i] = (uint8_t)((a.d[i] * (256 - i256) + b.d[i] * i256) >> 8);
}

void fxSharpen(Img& im, float amount) {
  if (amount <= 0.001f) return;
  const int w = im.w, h = im.h;
  std::vector<uint8_t> src = im.d;
  parallelFor(h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const int ya = std::max(0, y - 1), yb = std::min(h - 1, y + 1);
      for (int x = 0; x < w; x++) {
        const int xa = std::max(0, x - 1), xb = std::min(w - 1, x + 1);
        const uint8_t* c = &src[((size_t)y * w + x) * 3];
        const uint8_t *l = &src[((size_t)y * w + xa) * 3], *r = &src[((size_t)y * w + xb) * 3];
        const uint8_t *u = &src[((size_t)ya * w + x) * 3], *d = &src[((size_t)yb * w + x) * 3];
        const float yc = lumaOf(c), yb2 = 0.25f * (lumaOf(l) + lumaOf(r) + lumaOf(u) + lumaOf(d));
        const float dl = clampf((yc - yb2) * amount * 0.9f, -24.f, 24.f);
        uint8_t* o = im.px(x, y);
        o[0] = to8(c[0] + dl);
        o[1] = to8(c[1] + dl);
        o[2] = to8(c[2] + dl);
      }
    }
  });
}

void fxClarity(Img& im, float amount) {
  if (amount <= 0.001f) return;
  Plane32 p[3];
  const int f = 8;
  downscale(im, f, p);
  Plane32 l(p[0].w, p[0].h);
  for (size_t i = 0; i < l.d.size(); i++) l.d[i] = 0.2126f * p[0].d[i] + 0.7152f * p[1].d[i] + 0.0722f * p[2].d[i];
  boxBlur(l, 3);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float yc = lumaOf(o);
        const float bl = l.sample((x + 0.5f) / f - 0.5f, (y + 0.5f) / f - 0.5f);
        const float mid = 1.f - std::fabs(yc / 127.5f - 1.f);  // strongest in the mid-tones
        const float dl = clampf((yc - bl) * amount * 0.8f * mid, -30.f, 30.f);
        o[0] = to8(o[0] + dl);
        o[1] = to8(o[1] + dl);
        o[2] = to8(o[2] + dl);
      }
  });
}

void fxGlow(Img& im, float amount) {
  if (amount <= 0.001f) return;
  Plane32 p[3];
  const int f = 4;
  downscale(im, f, p);
  for (int k = 0; k < 3; k++) {
    for (auto& v : p[k].d) v = std::max(0.f, v - 170.f) * (255.f / 85.f);  // keep only the brightest light
    gaussBlur(p[k], 6.f);
  }
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float fx = (x + 0.5f) / f - 0.5f, fy = (y + 0.5f) / f - 0.5f;
        for (int k = 0; k < 3; k++) {
          const float g = p[k].sample(fx, fy) * amount * (k == 0 ? 1.08f : (k == 2 ? 0.9f : 1.f));
          o[k] = to8(255.f - (255.f - o[k]) * (255.f - g) / 255.f);  // screen
        }
      }
  });
}

void fxVignette(Img& im, float amount, float cx, float cy, float rx, float ry) {
  if (amount <= 0.001f) return;
  rx = std::max(rx, 1.f);
  ry = std::max(ry, 1.f);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const float dy = (y - cy) / ry;
      for (int x = 0; x < im.w; x++) {
        const float dx = (x - cx) / rx;
        const float r2 = dx * dx + dy * dy;
        const float f = 1.f - amount * sstep(0.35f, 1.6f, r2) * 0.85f;
        uint8_t* o = im.px(x, y);
        o[0] = to8(o[0] * f);
        o[1] = to8(o[1] * f);
        o[2] = to8(o[2] * f);
      }
    }
  });
}

void fxGrain(Img& im, float amount, uint32_t seed) {
  if (amount <= 0.001f) return;
  static std::vector<int8_t> tile;
  if (tile.empty()) {
    tile.resize(256 * 256);
    uint32_t s = 1234567u;
    for (auto& t : tile) t = (int8_t)((int)(rand01(s) * 255.f) - 127);
  }
  uint32_t s = seed;
  const int ox = (int)(rand01(s) * 256), oy = (int)(rand01(s) * 256);
  const int scale = std::max(1, im.w / 900);  // coarser grain on big frames
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o) / 255.f;
        const float w = 4.f * l * (1.f - l) + 0.15f;  // luma-weighted: strongest in the mid-tones
        const float n = tile[(((y / scale) + oy) & 255) * 256 + (((x / scale) + ox) & 255)] * (1.f / 127.f);
        const float d = n * amount * 26.f * w;
        o[0] = to8(o[0] + d);
        o[1] = to8(o[1] + d * 0.95f);
        o[2] = to8(o[2] + d * 0.9f);
      }
  });
}

}  // namespace oc
