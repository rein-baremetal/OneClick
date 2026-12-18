// Scenic Mastering chain (specs 101-141 of the finishing roadmap, one fused pass, one strength).
//   - mid-frequency local contrast with an edge-stop (no halos on lamp spheres, no pore/noise boost on smooth areas)
//   - vegetation-weighted texture + gentle green chroma refinement (foliage "snap" without an HDR look)
//   - sky-aware luminance lift + a faint overhead soft-light gradient (flat overcast skies)
//   - mid-tone contrast pivot (lifts the important mid-tones, leaves deepest shadows / brightest sky alone)
//   - film-shoulder highlight desaturation (specular spheres turn creamy white instead of clipping neon)
// All gains are constants of the strength, never of the frame, so nothing flickers or breathes (spec 115).
#include "fx.h"

namespace oc {

void fxScenic(Img& im, FxCtx& c, float amount) {
  if (amount <= 0.001f || im.w < 32 || im.h < 32) return;
  const int W = im.w, H = im.h;
  const int f = std::max(2, std::max(W, H) / 400);            // working resolution ~400 px long edge
  Plane32 p[3];
  downscale(im, f, p);
  const int w = p[0].w, h = p[0].h;
  Plane32 Ys(w, h), lo(w, h), en(w, h), veg(w, h);
  for (int i = 0; i < w * h; i++) {
    const float r = p[0].d[i], g = p[1].d[i], b = p[2].d[i];
    Ys.d[i] = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    veg.d[i] = clampf((g - std::max(r * 0.92f, b)) / 38.f, 0.f, 1.f);       // vegetation chrominance mask
  }
  lo = Ys; gaussBlur(lo, 2.2f);                                  // low band (~2 working px = ~8 source px)
  for (int i = 0; i < w * h; i++) en.d[i] = std::fabs(Ys.d[i] - lo.d[i]);
  boxBlur(en, 2); boxBlur(veg, 1);
  const float k = amount;
  parallelFor(H, 48, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const float ys = (y + 0.5f) / H;
      for (int x = 0; x < W; x++) {
        uint8_t* o = im.px(x, y);
        const float fx = (x + 0.5f) / f - 0.5f, fy = (y + 0.5f) / f - 0.5f;
        const float yv = lumaOf(o);
        const float l = lo.sample(fx, fy), e = en.sample(fx, fy), v = veg.sample(fx, fy);
        const float m = yv * (1.f / 255.f);
        // 1. local contrast with edge-stop and highlight guard
        const float tex = sstep(1.2f, 5.f, e) * (1.f - sstep(13.f, 26.f, e));
        const float hl = 1.f - sstep(205.f, 245.f, yv);
        float d = (yv - l) * k * (0.50f + 0.60f * v) * tex * hl;
        d = clampf(d, -26.f, 26.f);
        // 2. mid-tone pivot
        const float tone = 0.10f * k * (m - 0.45f) * (1.f - std::pow(std::fabs(2.f * m - 1.f), 2.f)) * 255.f;
        // 3. sky lift + overhead soft light
        const float lowSat = 1.f - clampf((std::max(o[0], std::max(o[1], o[2])) - std::min(o[0], std::min(o[1], o[2]))) / 70.f, 0.f, 1.f);
        const float sky = sstep(0.6f, 0.12f, ys) * sstep(0.45f, 0.75f, m) * lowSat * (1.f - v);
        const float lift = (255.f - yv) * 0.10f * k * sky + 5.f * k * (1.f - ys) * (1.f - ys) * (1.f - m);
        const float dy = d + tone + lift;
        float rgb[3] = {o[0] + dy, o[1] + dy, o[2] + dy};
        // 4. foliage chroma refinement (stays inside the vegetation mask)
        const float ny = yv + dy;
        const float sat = 1.f + 0.14f * k * v;
        // 5. film shoulder: highlights lose saturation smoothly
        const float sh = sstep(0.80f, 1.0f, m) * 0.5f * k;
        for (int q = 0; q < 3; q++) {
          float chroma = (rgb[q] - ny) * sat;
          chroma *= 1.f - sh;
          o[q] = to8(ny + chroma);
        }
      }
    }
  });
}

}  // namespace oc
