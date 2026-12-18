#include "engine.h"
#include "normalize.h"
#include "solvers.h"

#include "colorspace.h"
#include "lut.h"

namespace oc {

Renderer::Renderer(const Cfg& cfg, const Plan* plan) : cfg_(cfg), plan_(plan) {
  const float W = (float)cfg.srcW, H = (float)cfg.srcH;
  const float cropW = (cfg.outW * H < cfg.outH * W - 1.f) ? std::min(W, H * (float)cfg.outW / cfg.outH) : W;
  wh_ = cropW * 0.5f;
  hh_ = H * 0.5f;
  for (int i = 0; i < kRing; i++) {
    slotIdx_[i] = -1000;
    slotZoom_[i] = 1.f;
    slot_[i] = Img(cfg.outW, cfg.outH);
  }
}

namespace {
inline void sampleYuv(const SrcFrame& f, float x, float y, bool bt709, float* rgb, const HdrToSdr* hdr = nullptr) {
  x = clampf(x, 0.f, (float)(f.w - 1));
  y = clampf(y, 0.f, (float)(f.h - 1));
  const int x0 = std::min((int)x, f.w - 2), y0 = std::min((int)y, f.h - 2);
  const float fx = x - x0, fy = y - y0;
  auto Y = [&](int xx, int yy) { return (float)f.y.data[(size_t)yy * f.y.rowStride + (size_t)xx * f.y.pixStride]; };
  const float yy = (Y(x0, y0) * (1 - fx) + Y(x0 + 1, y0) * fx) * (1 - fy) + (Y(x0, y0 + 1) * (1 - fx) + Y(x0 + 1, y0 + 1) * fx) * fy;
  const int cw = (f.w + 1) / 2, ch = (f.h + 1) / 2;
  float cx = clampf((x + 0.5f) * 0.5f - 0.5f, 0.f, (float)(cw - 1)), cy = clampf((y + 0.5f) * 0.5f - 0.5f, 0.f, (float)(ch - 1));
  const int cx0 = std::min((int)cx, std::max(0, cw - 2)), cy0 = std::min((int)cy, std::max(0, ch - 2));
  const float gx = cx - cx0, gy = cy - cy0;
  const int cx1 = std::min(cx0 + 1, cw - 1), cy1 = std::min(cy0 + 1, ch - 1);
  auto C = [&](const Plane& p, int xx, int yy) { return (float)p.data[(size_t)yy * p.rowStride + (size_t)xx * p.pixStride]; };
  const float u = (C(f.u, cx0, cy0) * (1 - gx) + C(f.u, cx1, cy0) * gx) * (1 - gy) + (C(f.u, cx0, cy1) * (1 - gx) + C(f.u, cx1, cy1) * gx) * gy;
  const float v = (C(f.v, cx0, cy0) * (1 - gx) + C(f.v, cx1, cy0) * gx) * (1 - gy) + (C(f.v, cx0, cy1) * (1 - gx) + C(f.v, cx1, cy1) * gx) * gy;
  const float yf = (yy - 16.f) * (255.f / 219.f), cb = (u - 128.f) * (255.f / 224.f), cr = (v - 128.f) * (255.f / 224.f);
  if (hdr && hdr->active()) {
    rgb[0] = clampf(yf + 1.4746f * cr, 0.f, 255.f); rgb[1] = clampf(yf - 0.16455f * cb - 0.57135f * cr, 0.f, 255.f); rgb[2] = clampf(yf + 1.8814f * cb, 0.f, 255.f);
    hdr->map(rgb);
  } else if (bt709) {
    rgb[0] = yf + 1.5748f * cr; rgb[1] = yf - 0.1873f * cb - 0.4681f * cr; rgb[2] = yf + 1.8556f * cb;
  } else {
    rgb[0] = yf + 1.402f * cr; rgb[1] = yf - 0.3441f * cb - 0.7141f * cr; rgb[2] = yf + 1.772f * cb;
  }
}
}  // namespace

void Renderer::plain(const SrcFrame& f, Img& out) const {
  const int ow = cfg_.outW, oh = cfg_.outH;
  out.w = ow; out.h = oh; out.d.assign((size_t)ow * oh * 3, 0);
  const float sc = std::max((float)ow / f.w, (float)oh / f.h);   // cover
  const float ox = (f.w - ow / sc) * 0.5f, oy = (f.h - oh / sc) * 0.5f;
  parallelFor(oh, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      uint8_t* o = out.px(0, y);
      for (int x = 0; x < ow; x++, o += 3) {
        float rgb[3]; sampleYuv(f, ox + (x + 0.5f) / sc - 0.5f, oy + (y + 0.5f) / sc - 0.5f, cfg_.bt709, rgb, cfg_.hdr);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
    }
  });
}

void Renderer::feed(int idx, const SrcFrame& f, float extraZoom) {
  const int s = idx % kRing;
  Img& out = slot_[s];
  const int ow = cfg_.outW, oh = cfg_.outH;
  const PlanFrame& pf = plan_->f[clampi(idx, 0, plan_->size() - 1)];
  const float z = std::max(1.f, pf.zoom) * std::max(1.f, extraZoom);
  const float A = pf.a, B = pf.b, TX = pf.tx + f.w * 0.5f, TY = pf.ty + f.h * 0.5f;
  const float sx = 2.f * wh_ / ow / z, sy = 2.f * hh_ / oh / z;
  const bool hasFlicker = plan_->fx.on(F_DEFLICKER);
  const bool bt = cfg_.bt709;
  parallelFor(oh, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      const float cy = ((y + 0.5f) - oh * 0.5f) * sy;
      const float g = hasFlicker ? pf.flickerGain[std::min(31, y * 32 / oh)] : 1.f;
      const float shear = pf.shear * ((y + 0.5f) / oh - 0.5f);
      uint8_t* o = out.px(0, y);
      for (int x = 0; x < ow; x++, o += 3) {
        const float cx = ((x + 0.5f) - ow * 0.5f) * sx;
        const float px = A * cx - B * cy + TX - shear - 0.5f;
        const float py = B * cx + A * cy + TY - 0.5f;
        float rgb[3];
        sampleYuv(f, px, py, bt, rgb, cfg_.hdr);
        o[0] = to8(rgb[0] * g);
        o[1] = to8(rgb[1] * g);
        o[2] = to8(rgb[2] * g);
      }
    }
  });
  slotIdx_[s] = idx;
  slotZoom_[s] = z;
}

void Renderer::subjectOut(const PlanFrame& pf, float& x, float& y, float& r) const {
  const float W = (float)cfg_.srcW, H = (float)cfg_.srcH;
  const float sx = (pf.focusX - 0.5f) * W - pf.tx, sy = (pf.focusY - 0.5f) * H - pf.ty;
  const float d = std::max(1e-6f, pf.a * pf.a + pf.b * pf.b);
  const float cx = (pf.a * sx + pf.b * sy) / d * pf.zoom, cy = (-pf.b * sx + pf.a * sy) / d * pf.zoom;
  x = (cx / (2.f * wh_) + 0.5f) * cfg_.outW;
  y = (cy / (2.f * hh_) + 0.5f) * cfg_.outH;
  r = pf.focusR * W * pf.zoom * cfg_.outW / (2.f * wh_);
}

void Renderer::rebake(const Grade& g) {
  bakeGrade(g, (cfg_.lut && cfg_.lut->valid()) ? cfg_.lut : nullptr, cfg_.bt709, table_);
  baked_ = g;
  haveBake_ = true;
}

void Renderer::renderRgb(int idx, Img& out, float speed, float beat, float bass, float pitchHz, const char* caption, float captionT) {
  const int n = plan_->size();
  const PlanFrame& pf = plan_->f[clampi(idx, 0, n - 1)];
  const int ow = cfg_.outW, oh = cfg_.outH;
  const Img& cur = override_ ? *override_ : slot_[idx % kRing];
  out = cur;

  // --- context
  FxCtx& c = ctx_;
  c = FxCtx();
  c.plan = plan_; c.pf = &pf; c.frame = idx; c.fps = plan_->fps; c.time = idx / plan_->fps;
  c.wh = wh_; c.hh = hh_; c.srcW = cfg_.srcW; c.srcH = cfg_.srcH; c.aspect = (float)ow / oh;
  c.w = ow; c.h = oh; c.speed = speed; c.fx = &plan_->fx; c.scene = pf.scene;
  c.seed = (uint32_t)(frameRng(0x4F6E65436C69636Bull, (uint32_t)pf.scene, (uint32_t)idx).next() >> 32);   // Solver 30: BLAKE3(master || scene || frame) -> Xoshiro256**, bit-identical on pause / resume / scrub
  c.beat = beat; c.bass = bass; c.pitchHz = pitchHz; c.caption = caption; c.captionT = captionT; c.horizon = pf.horizon;
  const SceneInfo* sc = (pf.scene >= 0 && pf.scene < (int)plan_->scenes.size()) ? &plan_->scenes[pf.scene] : nullptr;
  c.sceneLen = sc ? std::max(1, sc->end - sc->start) : n;
  c.sceneT = sc ? (float)((idx - sc->start) / plan_->fps) : 0.f;
  subjectOut(pf, c.subjX, c.subjY, c.subjR);
  c.subjR = std::max(c.subjR, 0.05f * ow);
  c.hasSubject = pf.track.conf > 0.3f || plan_->fx.on(F_PUNCH) || plan_->hasTrack;
  {
    const float sc2 = ow * pf.zoom / (2.f * wh_);
    c.camVx = pf.vx * sc2; c.camVy = pf.vy * sc2;
    c.objVx = pf.objVx * sc2; c.objVy = pf.objVy * sc2;
  }
  for (int k = 0; k < 7; k++) {
    const int j = idx - 3 + k;
    c.nb[k] = has(j) ? &slot_[j % kRing] : nullptr;
  }

  // --- temporal denoise (motion adaptive; neighbours are already stabilised so static areas align)
  const float dn = plan_->fx.get(F_DENOISE);
  if (dn > 0.01f && c.nb[2] && c.nb[4]) {
    const Img &a = *c.nb[2], &b = *c.nb[4];
    const float sig = 6.f + 18.f * std::max(dn, pf.stats.noise / 14.f);
    const float inv = 1.f / (sig * sig);
    parallelFor(oh, 32, [&](int y0, int y1) {
      for (int y = y0; y < y1; y++) {
        const uint8_t *pc = cur.px(0, y), *pa = a.px(0, y), *pb = b.px(0, y);
        uint8_t* po = out.px(0, y);
        for (int x = 0; x < ow; x++, pc += 3, pa += 3, pb += 3, po += 3) {
          const float dA = lumaOf(pc) - lumaOf(pa), dB = lumaOf(pc) - lumaOf(pb);
          const float wA = std::exp(-dA * dA * inv), wB = std::exp(-dB * dB * inv);
          const float norm = 1.f / (1.f + wA + wB);
          for (int k = 0; k < 3; k++) po[k] = to8((pc[k] + wA * pa[k] + wB * pb[k]) * norm);
        }
      }
    });
  }

  // --- grade (baked 33^3, re-baked only when the controls moved)
  Grade g = makeGrade(pf.stats, cfg_.lookIdx, cfg_.customLut, cfg_.lutMix * plan_->fx.lutMix);
  if (plan_->fx.on(F_SHOTMATCH)) {
    g.match.lift = pf.matchLift; g.match.gamma = pf.matchGamma; g.match.gain = pf.matchGain;
  }
  {   // Adjust drawer: strength blends the creative layer towards neutral, contrast and warmth nudge it
    const float st = plan_->fx.adjStrength;
    if (st != 1.f) {
      Layer& L = g.look; const float k = st;
      L.contrast = 1.f + (L.contrast - 1.f) * k; L.saturation = 1.f + (L.saturation - 1.f) * k; L.vibrance *= k; L.temp *= k; L.tint *= k; L.fade *= k; L.shadows *= k; L.highlights *= k;
      for (Wheel* w : {&L.lift, &L.gamma, &L.gain, &L.offset}) { w->r *= k; w->g *= k; w->b *= k; w->m *= k; }
    }
    g.look.contrast *= 1.f + 0.3f * plan_->fx.adjContrast;
    g.look.temp = clampf(g.look.temp + 0.25f * plan_->fx.adjWarmth, -1.f, 1.f);
  }
  if (pf.scene >= 0 && pf.scene < (int)plan_->scenes.size() && plan_->scenes[pf.scene].otAmount > 0.f) { g.otC = plan_->scenes[pf.scene].otCurve; g.otAmt = plan_->scenes[pf.scene].otAmount; }
  grade_ = g;
  if (!haveBake_ || gradeDistance(g, baked_) > 0.004f) rebake(g);
  const float* t = table_.data();
  parallelFor(oh, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++) {
      uint8_t* p = out.px(0, y);
      for (int x = 0; x < ow; x++, p += 3) {
        float o[3];
        tetra3(t, kLatN, p[0] * (1.f / 255.f), p[1] * (1.f / 255.f), p[2] * (1.f / 255.f), o);
        p[0] = to8(o[0]); p[1] = to8(o[1]); p[2] = to8(o[2]);
      }
    }
  });

  // --- look effects from the grade, then the effect chain
  fxClarity(out, g.fx.clarity);
  fxSharpen(out, g.fx.sharpen);
  fxGlow(out, g.fx.glow);
  applyEffects(out, c);
  if (g.fx.vignette > 0.001f && !plan_->fx.on(F_VIGNETTE_TRACK))
    fxVignette(out, g.fx.vignette, ow * 0.5f, oh * 0.5f, ow * 0.62f, oh * 0.62f);
  fxGrain(out, g.fx.grain * (plan_->fx.on(F_GRAIN35) ? 0.f : 1.f), c.seed);
}

void Renderer::pack(const Img& rgb, DstFrame& d, uint32_t seed) const {
  const int w = std::min(rgb.w, d.w), h = std::min(rgb.h, d.h);
  const bool bt = cfg_.bt709;
  parallelFor(h / 2, 16, [&](int j0, int j1) {
    for (int j = j0; j < j1; j++) {
      for (int i = 0; i < w / 2; i++) {
        float su = 0, sv = 0;
        for (int dy = 0; dy < 2; dy++)
          for (int dx = 0; dx < 2; dx++) {
            const int x = i * 2 + dx, y = j * 2 + dy;
            const uint8_t* p = rgb.px(x, y);
            float Y, U, V;
            rgbToYuv(p[0], p[1], p[2], bt, Y, U, V);
            const float dither = ((hash32((uint32_t)(y * 65599 + x) ^ seed) & 0xff) + 0.5f) * (1.f / 256.f) - 0.5f;
            d.y[(size_t)y * d.yStride + x] = (uint8_t)clampi((int)std::floor(Y + 0.5f + dither), 16, 235);
            su += U; sv += V;
          }
        d.u[(size_t)j * d.cRowStride + (size_t)i * d.cPixStride] = (uint8_t)clampi((int)(su * 0.25f + 0.5f), 16, 240);
        d.v[(size_t)j * d.cRowStride + (size_t)i * d.cPixStride] = (uint8_t)clampi((int)(sv * 0.25f + 0.5f), 16, 240);
      }
    }
  });
}

void Renderer::feedBlend(int idx, float frac) {
  // Cross-blend slot idx with idx+1 in place (used as the cheap slow-mo frame synthesiser).
  if (!has(idx) || !has(idx + 1) || frac <= 0.f) return;
  Img& a = slot_[idx % kRing];
  const Img& b = slot_[(idx + 1) % kRing];
  const int f = (int)(frac * 256.f);
  for (size_t i = 0; i < a.d.size(); i++) a.d[i] = (uint8_t)((a.d[i] * (256 - f) + b.d[i] * f) >> 8);
}

}  // namespace oc
