// Optics & lens effects: specs 14-20 (motion blur, rack focus, split diopter, tilt-shift, anamorphic, pro-mist,
// chromatic aberration, halation, gate weave, starburst, dispersion, Panini, focus breathing).
#include "fx.h"

namespace oc {

namespace {
// Pre-blur a lifted-highlight copy so out-of-focus lights become bokeh discs rather than grey smears.
void bokehBlur(const Img& src, Img& dst, float sigma) {
  Img lift = src;
  for (size_t i = 0; i < lift.d.size(); i += 3) {
    const float l = lumaOf(&lift.d[i]);
    const float g = 1.f + 1.6f * sstep(190.f, 250.f, l);
    for (int k = 0; k < 3; k++) lift.d[i + k] = to8(lift.d[i + k] * g);
  }
  blurImg(lift, dst, sigma);
}
// Mixes src with blurred levels by a per-pixel blur amount 0..1 (mask evaluated at 1/4 res).
template <class M>
void variableBlur(Img& im, float maxSigma, M mask) {
  Img b1, b2;
  bokehBlur(im, b1, maxSigma * 0.4f);
  bokehBlur(im, b2, maxSigma);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float m = clampf(mask(x, y), 0.f, 1.f);
        if (m < 0.01f) continue;
        uint8_t* o = im.px(x, y);
        const uint8_t *p1 = b1.px(x, y), *p2 = b2.px(x, y);
        const float t = m * 2.f;
        for (int k = 0; k < 3; k++) {
          const float v = t < 1.f ? o[k] + (p1[k] - o[k]) * t : p1[k] + (p2[k] - p1[k]) * (t - 1.f);
          o[k] = to8(v);
        }
      }
  });
}
}  // namespace

// Spec 14: 180-degree shutter. Blur along the motion of the background relative to the subject (panning look),
// so tracked subjects stay crisp while the world streaks.
void fxMotionBlur(Img& im, FxCtx& c, float amount) {
  float vx = c.camVx - c.objVx * (c.hasSubject ? 1.f : 0.f), vy = c.camVy - c.objVy * (c.hasSubject ? 1.f : 0.f);
  const float len = std::min(std::sqrt(vx * vx + vy * vy) * c.fx->shutter * amount * std::max(1.f, c.speed) * (1.f - 0.8f * c.fx->existingBlur), 0.03f * c.w);
  if (len < 0.8f) return;
  const float ux = vx / (std::sqrt(vx * vx + vy * vy) + 1e-6f), uy = vy / (std::sqrt(vx * vx + vy * vy) + 1e-6f);
  const Img src = im;
  const int taps = clampi((int)len + 1, 3, 15);
  parallelFor(im.h, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        float keep = 1.f;
        if (c.hasSubject) {
          const float dx = x - c.subjX, dy = y - c.subjY;
          keep = sstep(c.subjR * 0.9f, c.subjR * 1.8f, std::sqrt(dx * dx + dy * dy));
        }
        if (keep < 0.02f) continue;
        float acc[3] = {0, 0, 0};
        for (int t = 0; t < taps; t++) {
          const float s = ((float)t / (taps - 1) - 0.5f) * len;
          float rgb[3];
          sampleRgb(src, x + ux * s, y + uy * s, rgb);
          acc[0] += rgb[0]; acc[1] += rgb[1]; acc[2] += rgb[2];
        }
        uint8_t* o = im.px(x, y);
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (acc[k] / taps - o[k]) * keep);
      }
  });
}

// Specs 15/16/17: one defocus effect per segment (the Arbitrator picks the mode).
void fxDefocus(Img& im, FxCtx& c) {
  const FxParams& fx = *c.fx;
  const float W = (float)c.w, H = (float)c.h;
  if (fx.dofMode == 1 && fx.on(F_RACK)) {  // rack focus: background soft, subject sharp; focus racks in over the first 1.2 s
    const float rack = sstep(0.f, 1.2f, c.sceneT) * fx.get(F_RACK);
    const float sig = 0.012f * W * (0.4f + 0.6f * rack);
    const float sx = c.subjX, sy = c.subjY, r = c.subjR;
    variableBlur(im, sig * 1.8f, [&](int x, int y) {
      const float d = std::sqrt((x - sx) * (x - sx) + (y - sy) * (y - sy));
      return sstep(r * 1.1f, r * 2.6f, d) * (0.35f + 0.65f * rack);
    });
  } else if (fx.dofMode == 2 && fx.on(F_SPLIT)) {  // split diopter: two focal planes, soft seam along a tilted line
    const float ang = 0.35f, nx = std::cos(ang), ny = std::sin(ang);
    const float px = c.subjX, py = c.subjY, band = 0.05f * W;
    variableBlur(im, 0.016f * W * fx.get(F_SPLIT), [&](int x, int y) {
      const float d = std::fabs((x - px) * nx + (y - py * 0.9f) * ny);
      return 1.f - sstep(band, band * 2.5f, d);
    });
  } else if (fx.dofMode == 3 && fx.on(F_TILT)) {  // tilt-shift miniature: blur grows away from a focus band, punchy colour
    const float cy = c.hasSubject ? c.subjY : H * 0.5f, band = 0.14f * H;
    const float tilt = 0.06f * (c.pf ? c.pf->horizon : 0.f);
    variableBlur(im, 0.02f * W * fx.get(F_TILT), [&](int x, int y) {
      const float d = std::fabs((y - cy) + (x - W * 0.5f) * tilt);
      return sstep(band, band * 2.6f, d);
    });
    for (size_t i = 0; i < im.d.size(); i += 3) {
      const float l = lumaOf(&im.d[i]);
      for (int k = 0; k < 3; k++) im.d[i + k] = to8(l + (im.d[i + k] - l) * (1.f + 0.35f * fx.get(F_TILT)));
    }
  }
}

// Spec 18: anamorphic - horizontal blue streak flares from highlights.
void fxAnamorphic(Img& im, FxCtx& c, float amount) {
  const int f = 4;
  Plane32 p[3];
  downscale(im, f, p);
  Plane32 m(p[0].w, p[0].h);
  for (int i = 0; i < (int)m.d.size(); i++) {
    const float l = 0.2126f * p[0].d[i] + 0.7152f * p[1].d[i] + 0.0722f * p[2].d[i];
    m.d[i] = std::max(0.f, l - 205.f) * (255.f / 50.f);
  }
  // long horizontal smear (3 wide box passes along x only)
  Plane32 s = m;
  const int r = std::max(2, (int)(0.12f * c.w / f));
  std::vector<float> row(s.w);
  for (int pass = 0; pass < 2; pass++)
    for (int y = 0; y < s.h; y++) {
      float acc = 0;
      for (int i = -r; i <= r; i++) acc += s.at(clampi(i, 0, s.w - 1), y);
      for (int x = 0; x < s.w; x++) {
        row[x] = acc / (2 * r + 1);
        acc += s.at(clampi(x + r + 1, 0, s.w - 1), y) - s.at(clampi(x - r, 0, s.w - 1), y);
      }
      for (int x = 0; x < s.w; x++) s.at(x, y) = row[x];
    }
  Plane32 o[3] = {s, s, s};
  for (auto& v : o[0].d) v *= 0.45f;
  for (auto& v : o[1].d) v *= 0.75f;
  for (auto& v : o[2].d) v *= 1.6f;
  screenAdd(im, o, f, amount * 1.4f);
}

// Spec 19: pro-mist diffusion (highlight-weighted softening) and chromatic aberration.
void fxPromist(Img& im, float amount) {
  Img b;
  blurImg(im, b, 0.01f * im.w);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const uint8_t* q = b.px(x, y);
        const float l = lumaOf(o) / 255.f;
        const float w = amount * (0.18f + 0.55f * sstep(0.45f, 0.95f, l));
        for (int k = 0; k < 3; k++) {
          const float s = 255.f - (255.f - o[k]) * (255.f - q[k]) / 255.f;  // screen of the blurred copy
          o[k] = to8(o[k] + (s - o[k]) * w);
        }
      }
  });
}

void fxChromatic(Img& im, float k) {
  const Img src = im;
  const float cx = im.w * 0.5f, cy = im.h * 0.5f, rn = 1.f / std::sqrt(cx * cx + cy * cy);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float dx = x - cx, dy = y - cy, r = std::sqrt(dx * dx + dy * dy) * rn;
        const float sh = k * 0.012f * r * r * std::sqrt(cx * cx + cy * cy);
        float a[3], b[3];
        const float ux = dx / (std::sqrt(dx * dx + dy * dy) + 1e-3f), uy = dy / (std::sqrt(dx * dx + dy * dy) + 1e-3f);
        sampleRgb(src, x - ux * sh, y - uy * sh, a);  // red sampled nearer the centre
        sampleRgb(src, x + ux * sh, y + uy * sh, b);  // blue further out
        uint8_t* o = im.px(x, y);
        o[0] = to8(a[0]);
        o[2] = to8(b[2]);
      }
  });
}

// Spec 20: halation (red-orange glow around highlights), gate weave.
void fxHalation(Img& im, float amount) {
  const int f = 4;
  Plane32 p[3];
  downscale(im, f, p);
  Plane32 lum(p[0].w, p[0].h);
  for (int i = 0; i < (int)lum.d.size(); i++) {
    const float l = 0.2126f * p[0].d[i] + 0.7152f * p[1].d[i] + 0.0722f * p[2].d[i];
    lum.d[i] = std::max(0.f, l - 190.f) * (255.f / 65.f);
  }
  gaussBlur(lum, 0.012f * im.w / f);
  Plane32 o[3] = {lum, lum, lum};
  for (auto& v : o[1].d) v *= 0.28f;
  for (auto& v : o[2].d) v *= 0.08f;
  screenAdd(im, o, f, amount * 0.9f);
}

void fxGateWeave(Img& im, FxCtx& c, float amount) {
  uint32_t s = hash32((uint32_t)c.frame * 7919u + 11);
  const float dx = (rand01(s) - 0.5f) * 1.4f * amount, dy = (rand01(s) - 0.5f) * 1.0f * amount;
  const float rot = (rand01(s) - 0.5f) * 0.0015f * amount;
  const Img src = im;
  const float cx = im.w * 0.5f, cy = im.h * 0.5f, cr = std::cos(rot), sr = std::sin(rot);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float u = x - cx, v = y - cy;
        float rgb[3];
        sampleRgb(src, cx + cr * u - sr * v + dx, cy + sr * u + cr * v + dy, rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

// Physics 19: Fraunhofer diffraction - six-point star on the brightest highlights.
void fxStarburst(Img& im, float amount) {
  const int f = 4;
  Plane32 p[3];
  downscale(im, f, p);
  Plane32 m(p[0].w, p[0].h);
  for (int i = 0; i < (int)m.d.size(); i++) {
    const float l = 0.2126f * p[0].d[i] + 0.7152f * p[1].d[i] + 0.0722f * p[2].d[i];
    m.d[i] = l > 235.f ? (l - 235.f) * (255.f / 20.f) : 0.f;
  }
  Plane32 acc(m.w, m.h);
  const int len = std::max(6, (int)(0.05f * im.w / f));
  for (int a = 0; a < 3; a++) {  // 3 axes -> 6 spikes
    const float ang = a * kPi / 3.f + 0.2f, ux = std::cos(ang), uy = std::sin(ang);
    for (int y = 0; y < m.h; y++)
      for (int x = 0; x < m.w; x++) {
        float s = 0;
        for (int t = -len; t <= len; t++) {
          const int sx = x + (int)std::lround(ux * t), sy = y + (int)std::lround(uy * t);
          if (sx < 0 || sy < 0 || sx >= m.w || sy >= m.h) continue;
          s += m.at(sx, sy) * (1.f - std::fabs((float)t) / (len + 1));
        }
        acc.at(x, y) += s / len;
      }
  }
  Plane32 o[3] = {acc, acc, acc};
  for (auto& v : o[2].d) v *= 1.1f;
  for (auto& v : o[0].d) v *= 0.95f;
  screenAdd(im, o, f, amount * 1.2f);
}

// Physics 20: Cauchy dispersion (wavelength-dependent radial shift grows with r^3) + Panini projection.
void fxDispersion(Img& im, float amount) { fxChromatic(im, amount * 1.6f); }

void fxPanini(Img& im, float d) {  // horizontal compression of the edges for wide frames
  const Img src = im;
  const float cx = im.w * 0.5f, hw = im.w * 0.5f;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float u = (x - cx) / hw;  // -1..1
        const float su = u * (1.f + d * 0.25f * u * u);  // stretch edges in the source -> compress in the output
        float rgb[3];
        sampleRgb(src, cx + su * hw / (1.f + d * 0.25f), (float)y, rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

// Physics 17: focus breathing - while the focus racks the image scales slightly about the centre.
void fxBreathing(Img& im, FxCtx& c, float amount) {
  const float rack = 1.f - sstep(0.f, 1.2f, c.sceneT);
  const float s = 1.f + 0.025f * amount * rack;
  if (s < 1.0005f) return;
  const Img src = im;
  const float cx = im.w * 0.5f, cy = im.h * 0.5f;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        float rgb[3];
        sampleRgb(src, cx + (x - cx) / s, cy + (y - cy) / s, rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

}  // namespace oc
