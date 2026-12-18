#include <algorithm>
#include "fx.h"

namespace oc {

void interpolateFrame(const Img& a, const Img& b, float t, Img& out) {
  const int w = a.w, h = a.h;
  out = a;
  if (b.w != w || b.h != h) return;
  const int B = 16, R = 32;  // 16 px blocks, search +-32 px (on a 1/2 resolution gray proxy: +-16)
  const int gw = w / 2, gh = h / 2;
  std::vector<float> ga((size_t)gw * gh), gb((size_t)gw * gh);
  for (int y = 0; y < gh; y++) for (int x = 0; x < gw; x++) {
    ga[(size_t)y * gw + x] = lumaOf(a.px(x * 2, y * 2));
    gb[(size_t)y * gw + x] = lumaOf(b.px(x * 2, y * 2));
  }
  const int bw = w / B, bh = h / B, bs = B / 2, rs = R / 2;
  Plane32 vx(bw, bh), vy(bw, bh), conf(bw, bh);
  auto blockSad = [&](const std::vector<float>& p, const std::vector<float>& q, int x0, int y0, int sx, int sy) {
    float sad = 0;
    for (int j = 0; j < bs; j++) for (int i = 0; i < bs; i++)
      sad += std::fabs(p[(size_t)(y0 + j) * gw + (x0 + i)] - q[(size_t)clampi(y0 + j + sy, 0, gh - 1) * gw + clampi(x0 + i + sx, 0, gw - 1)]);
    return sad;
  };
  for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
    const int x0 = bx * bs, y0 = by * bs;
    float best = 1e30f; int bsx = 0, bsy = 0;
    for (int sy = -rs; sy <= rs; sy++) for (int sx = -rs; sx <= rs; sx++) {
      const float sad = blockSad(ga, gb, x0, y0, sx, sy) + 0.6f * (std::abs(sx) + std::abs(sy));
      if (sad < best) { best = sad; bsx = sx; bsy = sy; }
    }
    // Solver 48: block reliability from a forward-backward check, match quality and agreement with standing still.
    // The block found in b is searched back into a; a trustworthy vector returns to where it started.
    const float zero = blockSad(ga, gb, x0, y0, 0, 0);
    float bb = 1e30f; int bbx = 0, bby = 0;
    const int bxx = clampi(x0 + bsx, 0, gw - bs), byy = clampi(y0 + bsy, 0, gh - bs);
    for (int sy = -rs; sy <= rs; sy++) for (int sx = -rs; sx <= rs; sx++) {
      const float sad = blockSad(gb, ga, bxx, byy, sx, sy) + 0.6f * (std::abs(sx) + std::abs(sy));
      if (sad < bb) { bb = sad; bbx = sx; bby = sy; }
    }
    const float fb = std::hypot((float)(bsx + bbx), (float)(bsy + bby));
    const float per = best / (float)(bs * bs);
    int c = 0;
    if (fb <= 1.5f) c++;
    if (per < 10.f) c++;
    if (best < 0.85f * zero || zero < 2.f * bs * bs) c++;
    // the vector may only differ from "no motion" when the evidence is good; otherwise cross-fade (never a wrong tile)
    if (c < 3) { bsx = 0; bsy = 0; }
    vx.at(bx, by) = bsx * 2.f; vy.at(bx, by) = bsy * 2.f; conf.at(bx, by) = (float)c;
  }
  // 3x3 median on the vector field removes isolated outliers that survived the check
  Plane32 mx2(bw, bh), my2(bw, bh);
  for (int by = 0; by < bh; by++) for (int bx = 0; bx < bw; bx++) {
    float ax[9], ay[9]; int n = 0;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) { ax[n] = vx.at(clampi(bx + dx, 0, bw - 1), clampi(by + dy, 0, bh - 1)); ay[n] = vy.at(clampi(bx + dx, 0, bw - 1), clampi(by + dy, 0, bh - 1)); n++; }
    std::sort(ax, ax + 9); std::sort(ay, ay + 9);
    mx2.at(bx, by) = ax[4]; my2.at(bx, by) = ay[4];
  }
  parallelFor(h, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) {
      // bilinear vector field between block centres: no visible tile edges
      const float fx = clampf((x + 0.5f) / B - 0.5f, 0.f, (float)bw - 1.001f), fy = clampf((y + 0.5f) / B - 0.5f, 0.f, (float)bh - 1.001f);
      const int bx0 = (int)fx, by0 = (int)fy; const float tx = fx - bx0, ty = fy - by0;
      auto bil = [&](const Plane32& P) { return (P.at(bx0, by0) * (1 - tx) + P.at(bx0 + 1, by0) * tx) * (1 - ty) + (P.at(bx0, by0 + 1) * (1 - tx) + P.at(bx0 + 1, by0 + 1) * tx) * ty; };
      const float mx = bil(mx2), my = bil(my2);
      float pa[3], pb[3];
      sampleRgb(a, x - t * mx, y - t * my, pa);
      sampleRgb(b, x + (1.f - t) * mx, y + (1.f - t) * my, pb);
      uint8_t* o = out.px(x, y);
      for (int k = 0; k < 3; k++) o[k] = to8(pa[k] * (1.f - t) + pb[k] * t);
    }
  });
}

void fxWhip(Img& im, float amount, int dir) {
  if (amount <= 0.01f) return;
  const Img src = im;
  const float shift = dir * amount * amount * 0.18f * im.w, len = amount * 0.22f * im.w;
  const int taps = clampi((int)(len / 3.f) + 3, 3, 24);
  parallelFor(im.h, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) for (int x = 0; x < im.w; x++) {
      float acc[3] = {0, 0, 0};
      for (int t = 0; t < taps; t++) {
        float rgb[3]; sampleRgb(src, x - shift + ((float)t / (taps - 1) - 0.5f) * len, (float)y, rgb);
        acc[0] += rgb[0]; acc[1] += rgb[1]; acc[2] += rgb[2];
      }
      uint8_t* o = im.px(x, y);
      const float br = 1.f + 0.25f * amount;  // exposure bump at peak blur, like a real whip
      for (int k = 0; k < 3; k++) o[k] = to8(acc[k] / taps * br);
    }
  });
}

void fxMorph(Img& im, const Img& held, float k) {
  if (k <= 0.f || held.w != im.w || held.h != im.h) return;
  blendImg(im, held, k);
}

}  // namespace oc
