// Atmosphere, light and physics visual systems (specs 24, 38, 39 and physics 04, 07-16).
#include "fx.h"

namespace oc {

// Spec 39: dark-channel-prior dehaze (He et al.) at 1/8 resolution with a transmission floor.
void fxDehaze(Img& im, FxCtx& c, float amount) {
  const int f = 8;
  Plane32 p[3];
  downscale(im, f, p);
  const int w = p[0].w, h = p[0].h;
  Plane32 dark(w, h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float m = 255.f;
      for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
          const int xx = clampi(x + i, 0, w - 1), yy = clampi(y + j, 0, h - 1);
          m = std::min(m, std::min(p[0].at(xx, yy), std::min(p[1].at(xx, yy), p[2].at(xx, yy))));
        }
      dark.at(x, y) = m;
    }
  // atmospheric light: mean colour of the brightest 1% dark-channel pixels
  std::vector<float> ds = dark.d;
  std::nth_element(ds.begin(), ds.begin() + (size_t)(ds.size() * 0.99), ds.end());
  const float thr = ds[(size_t)(ds.size() * 0.99)];
  float A[3] = {0, 0, 0};
  int n = 0;
  for (int i = 0; i < w * h; i++)
    if (dark.d[i] >= thr) { A[0] += p[0].d[i]; A[1] += p[1].d[i]; A[2] += p[2].d[i]; n++; }
  for (float& a : A) a = std::max(80.f, a / std::max(1, n));
  const float amt = clampf(amount * (0.35f + 1.2f * c.pf->hazeVeil), 0.f, 0.85f);
  Plane32 t(w, h);
  for (int i = 0; i < w * h; i++) {
    const float dc = std::min(dark.d[i] / std::max(1.f, std::min(A[0], std::min(A[1], A[2]))), 1.f);
    t.d[i] = std::max(0.4f, 1.f - 0.8f * amt * dc);
  }
  gaussBlur(t, 1.2f);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float tt = t.sample((x + 0.5f) / f - 0.5f, (y + 0.5f) / f - 0.5f);
        uint8_t* o = im.px(x, y);
        for (int k = 0; k < 3; k++) o[k] = to8((o[k] - A[k]) / tt + A[k]);
      }
  });
}

// Spec 38: heat-haze stabiliser. Block-match each frame to the temporal mean of its ring neighbours and warp the
// local displacement away.
void fxHeatHaze(Img& im, FxCtx& c, float amount) {
  int cnt = 0;
  for (int k : {1, 2, 4, 5}) if (c.nb[k]) cnt++;
  if (cnt < 2) return;
  const int B = 16, R = 4;
  const int w = c.w, h = c.h;
  std::vector<float> ref((size_t)w * h, 0.f), cur((size_t)w * h);
  for (int k : {1, 2, 4, 5})
    if (c.nb[k]) for (int i = 0; i < w * h; i++) ref[i] += lumaOf(&c.nb[k]->d[(size_t)i * 3]) / cnt;
  for (int i = 0; i < w * h; i++) cur[i] = lumaOf(&im.d[(size_t)i * 3]);
  const int bw = w / B, bh = h / B;
  Plane32 dx(bw, bh), dy(bw, bh);
  for (int by = 0; by < bh; by++)
    for (int bx = 0; bx < bw; bx++) {
      float best = 1e30f; int bsx = 0, bsy = 0;
      for (int sy = -R; sy <= R; sy++)
        for (int sx = -R; sx <= R; sx++) {
          float sad = 0;
          for (int j = 0; j < B; j += 2)
            for (int i = 0; i < B; i += 2) {
              const int x = bx * B + i, y = by * B + j;
              const int xx = clampi(x + sx, 0, w - 1), yy = clampi(y + sy, 0, h - 1);
              sad += std::fabs(ref[(size_t)y * w + x] - cur[(size_t)yy * w + xx]);
            }
          sad += 0.4f * (std::abs(sx) + std::abs(sy));  // prefer no motion in flat areas
          if (sad < best) { best = sad; bsx = sx; bsy = sy; }
        }
      dx.at(bx, by) = (float)bsx * amount;
      dy.at(bx, by) = (float)bsy * amount;
    }
  gaussBlur(dx, 0.8f);
  gaussBlur(dy, 0.8f);
  // block centres are at (b+0.5)*B -> sample coordinates (x+0.5)/B-0.5 line up with warpImg
  warpImg(im, dx, dy, B);
}

// Physics 04: god rays - radial scattering from the dominant light source.
void fxGodRays(Img& im, FxCtx& c, float amount) {
  (void)c;
  const int f = 4;
  Plane32 p[3];
  downscale(im, f, p);
  const int w = p[0].w, h = p[0].h;
  Plane32 m(w, h);
  double sx = 0, sy = 0, sw = 0;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float l = 0.2126f * p[0].at(x, y) + 0.7152f * p[1].at(x, y) + 0.0722f * p[2].at(x, y);
      const float v = std::max(0.f, l - 215.f) * (255.f / 40.f);
      m.at(x, y) = v;
      sx += v * x; sy += v * y; sw += v;
    }
  if (sw < 30.0) return;
  const float lx = (float)(sx / sw), ly = (float)(sy / sw);
  Plane32 o(w, h);
  const int S = 28;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float acc = 0, wt = 1.f;
      for (int s = 0; s < S; s++) {
        const float t = (float)s / S * 0.9f;
        acc += m.sample(x + (lx - x) * t, y + (ly - y) * t) * wt;
        wt *= 0.93f;
      }
      o.at(x, y) = acc / S * 1.6f;
    }
  Plane32 q[3] = {o, o, o};
  for (auto& v : q[2].d) v *= 0.82f;
  for (auto& v : q[1].d) v *= 0.96f;
  screenAdd(im, q, f, amount * 0.9f);
}

// Physics 16: Rayleigh / Mie aerial perspective - distance (higher in frame) gets blue-grey veil.
void fxAerial(Img& im, FxCtx& c, float amount) {
  const float hy = c.h * (0.5f + 0.5f * c.horizon);  // horizon row
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const float d = clampf(1.f - y / std::max(1.f, hy), 0.f, 1.f);       // 0 at the horizon -> far, ~1 at the top (sky) clamp
      const float dist = clampf(1.f - std::fabs(y - hy * 0.9f) / (c.h * 0.5f), 0.f, 1.f);
      const float v = amount * 0.55f * dist * dist;
      (void)d;
      for (int x = 0; x < im.w; x++) {
        float keep = 1.f;
        if (c.hasSubject) {
          const float dx = x - c.subjX, dy = y - c.subjY;
          keep = sstep(c.subjR * 1.2f, c.subjR * 2.4f, std::sqrt(dx * dx + dy * dy));
        }
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o) / 255.f;
        const float mie = sstep(0.7f, 1.f, l) * 0.35f;  // forward scattering whitens bright areas
        const float col[3] = {150.f + 80.f * mie, 180.f + 60.f * mie, 235.f};
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (col[k] * (0.55f + 0.45f * l) - o[k]) * v * keep);
      }
    }
  });
}

// Physics 11: Fresnel wet ground - reflection strength rises toward grazing angles near the horizon.
void fxWetGround(Img& im, FxCtx& c, float amount) {
  const int H = im.h;
  const int hy = (int)(H * 0.62f);
  const Img src = im;
  parallelFor(H - hy, 32, [&](int y0, int y1) {
    for (int yy = y0; yy < y1; yy++) {
      const int y = hy + yy;
      const float t = (float)yy / (H - hy);            // 0 at the horizon
      const float cosT = 0.15f + 0.85f * t;            // view angle proxy
      const float F = 0.04f + 0.96f * std::pow(1.f - cosT, 5.f);
      const float k = clampf(amount * (0.25f + 4.f * F), 0.f, 0.75f);
      for (int x = 0; x < im.w; x++) {
        const float rip = (vnoise(x * 0.04f, y * 0.12f + c.time * 0.8f, 5) - 0.5f) * (3.f + 10.f * t);
        float rgb[3];
        sampleRgb(src, x + rip, (float)(2 * hy - y - 1), rgb);
        uint8_t* o = im.px(x, y);
        for (int q = 0; q < 3; q++) o[q] = to8(o[q] * (1.f - 0.16f * amount) * (1.f - k) + rgb[q] * k * 0.95f);
      }
    }
  });
}

// Physics 12: thin-film interference - iridescent bands on specular highlights.
void fxThinFilm(Img& im, FxCtx& c, float amount) {
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o);
        const float mx = std::max(o[0], std::max(o[1], o[2])), mn = std::min(o[0], std::min(o[1], o[2]));
        const float spec = sstep(190.f, 245.f, l) * (1.f - (mx - mn) / 255.f * 1.5f);
        if (spec <= 0.01f) continue;
        const float thick = vnoise(x * 0.02f, y * 0.02f + c.time * 0.3f, 9) * 2.f + 0.002f * (x + y);
        const float col[3] = {0.5f + 0.5f * std::cos(2 * kPi * (thick + 0.00f)), 0.5f + 0.5f * std::cos(2 * kPi * (thick + 0.33f)),
                              0.5f + 0.5f * std::cos(2 * kPi * (thick + 0.67f))};
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] * (1.f - spec * amount * 0.6f) + 255.f * col[k] * spec * amount * 0.6f);
      }
  });
}

// Physics 13: foliage / cloth sway - green-dominant (or fabric) pixels move with a wind field, tips more than roots.
void fxSway(Img& im, FxCtx& c, float amount) {
  const int f = 8;
  const int w = std::max(2, im.w / f), h = std::max(2, im.h / f);
  Plane32 dx(w, h), dy(w, h);
  Plane32 p[3];
  downscale(im, f, p);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float r = p[0].at(x, y), g = p[1].at(x, y), b = p[2].at(x, y);
      const float foliage = sstep(6.f, 30.f, g - std::max(r, b) + 4.f);
      const float tip = 1.f - (float)y / h;
      const float wind = std::sin(2 * kPi * (0.55f * c.time + x * 0.03f) + vnoise(x * 0.2f, c.time * 0.5f, 3) * 6.f);
      dx.at(x, y) = amount * foliage * (0.4f + tip) * (2.5f * wind + 1.2f * std::sin(7.f * c.time + y * 0.3f));
      dy.at(x, y) = amount * foliage * 0.8f * std::sin(5.f * c.time + x * 0.2f);
    }
  warpImg(im, dx, dy, f);
}

// Physics 14: caustics (Snell refraction pattern) over water / floors - blue-green dominant lower areas.
void fxCaustics(Img& im, FxCtx& c, float amount) {
  const int f = 4;
  const int w = im.w / f, h = im.h / f;
  Plane32 a(w, h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      float X = x * 0.09f, Y = y * 0.09f, T = c.time * 1.3f;
      X += 1.2f * std::sin(Y * 0.7f + T * 0.7f); Y += 1.2f * std::sin(X * 0.7f - T * 0.6f);
      const float m = std::fabs(std::sin(X + T) + std::sin(Y * 1.3f - T * 0.8f) + std::sin((X + Y) * 0.8f + T * 0.5f)) / 3.f;
      a.at(x, y) = std::pow(1.f - m, 7.f) * 255.f;
    }
  Plane32 p[3];
  downscale(im, f, p);
  Plane32 q[3] = {a, a, a};
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float water = sstep(-5.f, 25.f, p[2].at(x, y) - p[0].at(x, y)) * sstep(0.25f, 0.6f, (float)y / h);
      const float v = a.at(x, y) * water;
      q[0].at(x, y) = v * 0.9f; q[1].at(x, y) = v; q[2].at(x, y) = v;
    }
  screenAdd(im, q, f, amount * 0.7f);
}

// Physics 15: blackbody flame - recolours flame pixels along the Planckian ramp and adds bloom.
void fxFire(Img& im, FxCtx& c, float amount) {
  (void)c;
  Img glow = im;
  for (size_t i = 0; i < im.d.size(); i += 3) {
    uint8_t* o = &im.d[i];
    const float r = o[0], g = o[1], b = o[2], l = lumaOf(o);
    const float fire = sstep(40.f, 110.f, r - b) * sstep(110.f, 190.f, l) * (r >= g ? 1.f : 0.f);
    uint8_t* gl = &glow.d[i];
    if (fire <= 0.f) { gl[0] = gl[1] = gl[2] = 0; continue; }
    const float T = clampf((l - 110.f) / 145.f, 0.f, 1.f);  // 1000K .. 1900K ramp
    const float ramp[3] = {255.f, 70.f + 130.f * T, 5.f + 115.f * T * T};
    for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (ramp[k] * (0.7f + 0.3f * T) - o[k]) * fire * amount * 0.55f);
    for (int k = 0; k < 3; k++) gl[k] = to8(ramp[k] * fire);
  }
  Img b;
  blurImg(glow, b, 0.012f * im.w);
  for (size_t i = 0; i < im.d.size(); i++) im.d[i] = to8(255.f - (255.f - im.d[i]) * (255.f - b.d[i] * amount * 0.9f) / 255.f);
}

// Physics 09: 2.5D particles with parallax. Stateless: every particle is a pure function of (seed, time).
void fxParticles(Img& im, FxCtx& c, float amount, int kind) {
  const int N = (int)(amount * (kind == 1 ? 260 : 150) * (c.w * c.h) / (1280.f * 720.f)) + 8;
  const float t = c.time;
  const float camX = c.pf->smX * c.w / (2.f * c.wh), camY = c.pf->smY * c.h / (2.f * c.hh);
  uint32_t sd = hash32((uint32_t)c.scene * 977u + 31u);
  for (int i = 0; i < N; i++) {
    uint32_t s = hash32(sd + (uint32_t)i * 7919u);
    const float x0 = rand01(s), y0 = rand01(s), depth = 0.25f + 0.75f * rand01(s), ph = rand01(s);
    float vx = 0, vy = 0, rad = 1.f, len = 0;
    uint8_t col[3] = {255, 255, 255};
    float alpha = 0.5f;
    switch (kind) {
      case 1: vx = -0.05f * depth; vy = 1.1f + 0.9f * depth; rad = 0.8f; len = 14.f * depth + 5.f; alpha = 0.28f; col[0] = 210; col[1] = 225; col[2] = 255; break;
      case 2: vx = 0.03f * std::sin(t * 0.7f + ph * 6.f); vy = 0.07f + 0.1f * depth; rad = 1.2f + 2.6f * depth; alpha = 0.75f; break;
      case 3: vx = 0.02f * std::sin(t * 1.3f + ph * 9.f); vy = -(0.07f + 0.12f * depth); rad = 1.2f + 1.8f * depth; alpha = 0.9f; col[0] = 255; col[1] = (uint8_t)(120 + 90 * ph); col[2] = 30; break;
      default: vx = 0.012f * std::sin(t * 0.4f + ph * 6.f); vy = -0.004f + 0.01f * std::sin(t * 0.3f + ph * 4.f); rad = 1.4f + 3.f * depth; alpha = 0.35f; col[2] = 235; break;
    }
    const float tw = kind == 3 ? 0.6f + 0.4f * std::sin(t * 8.f + ph * 20.f) : 1.f;
    float x = std::fmod(x0 + vx * t - camX * depth / c.w * 0.5f + 8.f, 1.f), y = std::fmod(y0 + vy * t - camY * depth / c.h * 0.5f + 8.f, 1.f);
    x *= c.w; y *= c.h;
    rad *= c.w / 1280.f * 1.4f;
    const int R = (int)std::ceil(rad * 2.2f + len);
    for (int yy = std::max(0, (int)y - R); yy <= std::min(c.h - 1, (int)y + R); yy++)
      for (int xx = std::max(0, (int)x - R); xx <= std::min(c.w - 1, (int)x + R); xx++) {
        float d2;
        if (len > 0) {  // rain streak: capsule
          const float dy = std::clamp((float)yy - y, -len, 0.f) - ((float)yy - y), dx = (float)xx - x;
          d2 = dx * dx + dy * dy;
        } else {
          const float dx = xx - x, dy = yy - y;
          d2 = dx * dx + dy * dy;
        }
        const float a = std::exp(-d2 / (rad * rad)) * alpha * tw * amount;
        if (a < 0.01f) continue;
        uint8_t* o = im.px(xx, yy);
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (col[k] - o[k]) * std::min(1.f, a));
      }
  }
}

// Physics 07a: curl-noise shimmer (heat / air turbulence) over bright regions.
void fxShimmer(Img& im, FxCtx& c, float amount) {
  const int f = 8;
  const int w = im.w / f, h = im.h / f;
  Plane32 dx(w, h), dy(w, h), p[3];
  downscale(im, f, p);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float l = 0.2126f * p[0].at(x, y) + 0.7152f * p[1].at(x, y) + 0.0722f * p[2].at(x, y);
      const float m = sstep(110.f, 200.f, l) * (0.35f + 0.65f * (float)y / h);
      const float e = 0.5f, X = x * 0.18f, Y = y * 0.18f - c.time * 1.5f;
      const float n1 = vnoise(X, Y + e, 21), n2 = vnoise(X, Y - e, 21), n3 = vnoise(X + e, Y, 21), n4 = vnoise(X - e, Y, 21);
      dx.at(x, y) = (n1 - n2) * 7.f * amount * m;   // curl = (dn/dy, -dn/dx)
      dy.at(x, y) = -(n3 - n4) * 7.f * amount * m;
    }
  warpImg(im, dx, dy, f);
}

// Physics 07b: shockwave ring from the subject on every beat.
void fxShock(Img& im, FxCtx& c, float amount) {
  const float age = 1.f - clampf(c.beat, 0.f, 1.f);
  if (c.beat < 0.05f) return;
  const float R = age * 0.55f * c.w, wd = 0.04f * c.w;
  const int f = 4;
  const int w = im.w / f, h = im.h / f;
  Plane32 dx(w, h), dy(w, h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float px = (x + 0.5f) * f - c.subjX, py = (y + 0.5f) * f - c.subjY, r = std::sqrt(px * px + py * py) + 1e-3f;
      const float prof = std::exp(-((r - R) * (r - R)) / (wd * wd)) * c.beat;
      dx.at(x, y) = px / r * prof * 0.03f * c.w * amount;
      dy.at(x, y) = py / r * prof * 0.03f * c.w * amount;
    }
  warpImg(im, dx, dy, f);
}

// Physics 08: Karman vortex street in the wake of a moving subject.
void fxVortex(Img& im, FxCtx& c, float amount) {
  float vx = c.objVx - c.camVx, vy = c.objVy - c.camVy;
  const float sp = std::sqrt(vx * vx + vy * vy);
  if (sp < 1.5f) return;
  const float ux = -vx / sp, uy = -vy / sp;  // wake direction
  const float nx = -uy, ny = ux;
  const int f = 6;
  const int w = im.w / f, h = im.h / f;
  Plane32 dx(w, h), dy(w, h);
  const float lam = 0.09f * c.w, cone = 0.55f;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float px = (x + 0.5f) * f - c.subjX, py = (y + 0.5f) * f - c.subjY;
      const float s = px * ux + py * uy, n = px * nx + py * ny;
      if (s < c.subjR) continue;
      const float env = std::exp(-(s - c.subjR) / (0.35f * c.w)) * sstep(0.f, 1.f, 1.f - std::fabs(n) / (cone * s + 1e-3f));
      const float ph = 2.f * kPi * (s / lam - 1.6f * c.time) + (n > 0 ? 0.f : kPi);
      const float a = env * std::sin(ph) * std::min(1.f, sp / 12.f) * 0.012f * c.w * amount;
      dx.at(x, y) = nx * a; dy.at(x, y) = ny * a;
    }
  warpImg(im, dx, dy, f);
}

// Physics 10: Chladni figures - sand lines on a vibrating plate, driven by the music pitch and bass.
void fxChladni(Img& im, FxCtx& c, float amount) {
  if (c.pitchHz < 40.f) return;
  const float fq = std::log2(c.pitchHz / 55.f);
  const int n = 2 + (int)std::fmod(std::floor(fq * 1.7f), 5.f), m = n + 1 + (int)std::fmod(std::floor(fq * 3.1f), 3.f);
  const float eps = 0.06f + 0.14f * c.bass;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o);
        const float dark = 1.f - sstep(40.f, 110.f, l);
        if (dark <= 0.01f) continue;
        const float u = (float)x / im.w, v = (float)y / im.h;
        const float fval = std::cos(n * kPi * u) * std::cos(m * kPi * v) - std::cos(m * kPi * u) * std::cos(n * kPi * v);
        const float line = std::exp(-fval * fval / (eps * eps)) * dark * amount * (0.25f + 0.75f * c.bass);
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (235.f - o[k]) * line * 0.7f);
      }
  });
}

// Spec 24a: day-for-night (cool moonlight, crushed colour, darker sky).
void fxDayForNight(Img& im, float amount) {
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const float sky = 1.f - 0.35f * (1.f - (float)y / im.h);
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o) / 255.f;
        const float ln = std::pow(l, 1.45f) * 0.75f * sky;
        const float tint[3] = {0.60f, 0.78f, 1.05f};
        for (int k = 0; k < 3; k++) {
          const float col = (o[k] / 255.f) * 0.35f + l * 0.65f;  // desaturate
          const float nv = (ln + (col - l) * 0.35f * ln) * tint[k] * 255.f * 2.1f;
          o[k] = to8(o[k] + (nv - o[k]) * amount);
        }
      }
    }
  });
}

// Spec 24b: golden hour (warm highlights, cool shadows, glow).
void fxGolden(Img& im, float amount) {
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o) / 255.f, hi = sstep(0.35f, 0.9f, l), lo = 1.f - sstep(0.0f, 0.45f, l);
        const float g[3] = {1.f + 0.16f * hi, 1.f + 0.03f * hi, 1.f - 0.20f * hi};
        const float sh[3] = {-4.f * lo, 1.f * lo, 6.f * lo};
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (o[k] * g[k] + sh[k] - o[k]) * amount);
      }
  });
  fxGlow(im, 0.25f * amount);
}

}  // namespace oc
