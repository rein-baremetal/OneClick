// Engine 3 additions: backlight fill light, ICtCp-style chroma despeckle, encoder-aware pre-dither, bright-tile early exit.
#include <algorithm>
#include <cmath>
#include <vector>

#include "fx.h"
#include "util.h"

namespace oc {
namespace {
inline float smooth01(float a, float b, float x) { const float t = clampf((x - a) / (b - a), 0.f, 1.f); return t * t * (3.f - 2.f * t); }
}  // namespace

// Engine 3 #10: brightest 16x16 tile (mean luma 0..1, sampled every 2nd pixel). Multi-tap optical shaders are pointless below 0.85.
float maxTileLuma(const Img& im) {
  const int T = 16; const int tw = std::max(1, im.w / T), th = std::max(1, im.h / T); float best = 0.f;
  for (int ty = 0; ty < th; ty++) for (int tx = 0; tx < tw; tx++) {
    double s = 0; int n = 0;
    for (int y = ty * T; y < std::min(im.h, (ty + 1) * T); y += 2) { const uint8_t* p = im.px(tx * T, y); for (int x = tx * T; x < std::min(im.w, (tx + 1) * T); x += 2, p += 6) { s += 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; n++; } }
    if (n) best = std::max(best, (float)(s / n / 255.0));
  }
  return best;
}

// Engine 1 #5 consumer: local fill light on a strongly backlit subject. Lifts only darker pixels (sky and highlights stay), in a soft oval around the subject.
void fxFillLight(Img& im, const FxCtx& c, float amount) {
  if (amount <= 0.f) return;
  const float cx = c.hasSubject ? c.subjX : im.w * 0.5f, cy = c.hasSubject ? c.subjY : im.h * 0.5f;
  const float rx = std::max(c.hasSubject ? c.subjR * 2.6f : im.w * 0.45f, 8.f), ry = rx * 1.4f;
  parallelFor(im.h, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      uint8_t* p = im.px(0, y); const float dy = (y - cy) / ry;
      for (int x = 0; x < im.w; x++, p += 3) {
        const float dx = (x - cx) / rx; const float w = std::exp(-1.5f * (dx * dx + dy * dy));
        if (w < 0.02f) continue;
        const float Y = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.f;
        const float dark = 1.f - smooth01(0.35f, 0.7f, Y);                 // only shadows and mid-tones
        const float g = 1.f + amount * 0.9f * w * dark;                    // up to ~+0.85 stop on a deep shadow at the centre
        for (int k = 0; k < 3; k++) { const float v = std::pow(p[k] / 255.f, 1.f / g); p[k] = to8(255.f * v); }
      }
    }
  });
}

// Engine 3 #8: purple / green budget-sensor blotches live in the chroma of deep shadows. A cross-shaped median on Cb and Cr only,
// inside pixels darker than 0.12 (soft ramp to 0.18), leaves luma - and with it every edge - untouched.
void fxChromaDespeckle(Img& im, float amount) {
  if (amount <= 0.f) return;
  std::vector<int8_t> cb((size_t)im.w * im.h), cr((size_t)im.w * im.h); std::vector<uint8_t> yy((size_t)im.w * im.h);
  for (int y = 0; y < im.h; y++) { const uint8_t* p = im.px(0, y); for (int x = 0; x < im.w; x++, p += 3) {
    const float Y = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; yy[(size_t)y * im.w + x] = (uint8_t)Y;
    cb[(size_t)y * im.w + x] = (int8_t)clampi((int)std::lround((p[2] - Y) * 0.5389f), -127, 127); cr[(size_t)y * im.w + x] = (int8_t)clampi((int)std::lround((p[0] - Y) * 0.6350f), -127, 127); } }
  auto med5 = [](int a, int b, int c, int d, int e) { int v[5] = {a, b, c, d, e}; std::nth_element(v, v + 2, v + 5); return v[2]; };
  parallelFor(im.h, 32, [&](int y0, int y1) {
    for (int y = std::max(1, y0); y < std::min(im.h - 1, y1); y++) for (int x = 1; x < im.w - 1; x++) {
      const size_t i = (size_t)y * im.w + x; const float Yn = yy[i] / 255.f;
      const float w = amount * (1.f - smooth01(0.12f, 0.18f, Yn)); if (w <= 0.f) continue;
      const int mb = med5(cb[i], cb[i - 1], cb[i + 1], cb[i - im.w], cb[i + im.w]), mr = med5(cr[i], cr[i - 1], cr[i + 1], cr[i - im.w], cr[i + im.w]);
      const float nb = cb[i] + (mb - cb[i]) * w, nr = cr[i] + (mr - cr[i]) * w;
      const float Y = (float)yy[i], B = Y + nb / 0.5389f, R = Y + nr / 0.6350f, G = (Y - 0.2126f * R - 0.0722f * B) / 0.7152f;
      uint8_t* p = im.px(x, y); p[0] = to8(R); p[1] = to8(G); p[2] = to8(B);
    }
  });
}

// Engine 3 #6: H.264 / HEVC re-encoders (TikTok, Reels, WhatsApp) zero out anything under their quantisation dead zone, so dark gradients band into
// macroblocks. Triangular-PDF noise, high-pass shaped (blue), with an amplitude just above one dead-zone step, in dark smooth areas only,
// survives the re-encode and breaks the banding up.
void fxPreDither(Img& im, uint32_t seed, float amount) {
  if (amount <= 0.f) return;
  const int W = im.w;
  std::vector<float> prev((size_t)W + 1, 0.f);
  for (int y = 0; y < im.h; y++) {
    uint8_t* p = im.px(0, y); float left = 0.f;
    for (int x = 0; x < W; x++, p += 3) {
      const uint32_t h1 = hash32((uint32_t)(y * 65599 + x) ^ seed), h2 = hash32((uint32_t)(y * 65599 + x) * 2654435761u ^ (seed + 0x9E3779B9u));
      const float tri = ((h1 & 0xff) + (h2 & 0xff)) * (1.f / 255.f) - 1.f;              // triangular, -1..1
      const float blue = tri - 0.5f * (left + prev[x]);                                 // subtract the neighbours: energy moves to high spatial frequencies
      left = tri; prev[x] = tri;
      const float Y = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.f;
      const float w = amount * (1.f - smooth01(0.18f, 0.40f, Y));                       // dark areas
      if (w <= 0.f) continue;
      const float d = blue * 1.6f * w;                                                  // ~ +-1.6 levels: just above the dead zone
      p[0] = to8(p[0] + d); p[1] = to8(p[1] + d); p[2] = to8(p[2] + d);
    }
  }
}

}  // namespace oc
