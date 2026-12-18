// Effect modules (Engine 3 / Pass 3). Each takes the working RGB image and a context, and runs only when
// the AutoDirector or a pill switched it on. Pure C++.
#pragma once
#include <string>
#include "engine_types.h"
#include "img.h"

namespace oc {

struct FxCtx {
  const Plan* plan = nullptr;
  const PlanFrame* pf = nullptr;
  int frame = 0;
  double time = 0, fps = 30;
  int w = 0, h = 0;
  float subjX = 0.5f, subjY = 0.5f, subjR = 0.15f;  // subject in OUTPUT pixels (cx, cy) and radius
  bool hasSubject = false;
  float objVx = 0, objVy = 0;      // subject motion in output px / frame
  float camVx = 0, camVy = 0;      // camera motion in output px / frame
  float speed = 1.f;               // playback speed of this output frame
  uint32_t seed = 1;               // (scene_id ^ frame_index): deterministic, pause/resume safe
  const FxParams* fx = nullptr;
  const Img* nb[7] = {};           // ring neighbours t-3..t+3 (stabilised, pre-grade), nullptr if absent
  int scene = 0;
  float sceneT = 0;                // seconds since the scene started
  float beat = 0;                  // 0..1 audio beat envelope (kicks, bass)
  float bass = 0;                  // 0..1 low-frequency (20-90 Hz) energy
  float pitchHz = 0;               // dominant musical pitch
  float horizon = 0;               // radians
  float wh = 0, hh = 0;            // output window half size in source px (for geometry helpers)
  int srcW = 0, srcH = 0;
  int sceneLen = 1;                // frames in this scene
  float aspect = 0;                // output aspect w/h
  const char* caption = nullptr;   // current caption line (UTF-8, ASCII subset rendered), nullptr = none
  float captionT = 0;              // 0..1 progress through the current caption
};

inline uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}
inline float rand01(uint32_t& s) {
  s = hash32(s + 0x9e3779b9U);
  return (s & 0xffffff) / 16777216.f;
}

// source-normalised point -> output pixels for a given plan frame
inline void srcToOut(const FxCtx& c, const PlanFrame& pf, float nx, float ny, float& x, float& y) {
  const float sx = (nx - 0.5f) * c.srcW - pf.tx, sy = (ny - 0.5f) * c.srcH - pf.ty;
  const float d = std::max(1e-6f, pf.a * pf.a + pf.b * pf.b);
  const float cx = (pf.a * sx + pf.b * sy) / d * pf.zoom, cy = (-pf.b * sx + pf.a * sy) / d * pf.zoom;
  x = (cx / (2.f * c.wh) + 0.5f) * c.w;
  y = (cy / (2.f * c.hh) + 0.5f) * c.h;
}

// --- fx_basic.cpp : look effects from the grade
void blurImg(const Img& src, Img& dst, float sigma);               // fast Gaussian-ish blur (any size)
void warpImg(Img& im, const Plane32& dx, const Plane32& dy, int f); // displacement fields at 1/f resolution (px)
void screenAdd(Img& im, const Plane32 p[3], int f, float amount);  // screen-blend a 1/f float RGB layer
void blendImg(Img& a, const Img& b, float t);

void fxSharpen(Img& im, float amount);
void fxClarity(Img& im, float amount);
void fxGlow(Img& im, float amount);
void fxVignette(Img& im, float amount, float cx, float cy, float rx, float ry);
void fxGrain(Img& im, float amount, uint32_t seed);

}  // namespace oc

namespace oc {
// --- fx_chain.cpp : runs every enabled effect module in the Arbitrator-approved order.
void applyEffects(Img& im, FxCtx& c);
}  // namespace oc

namespace oc {
// --- fx_optics.cpp
void fxMotionBlur(Img& im, FxCtx& c, float amount);
void fxDefocus(Img& im, FxCtx& c);
void fxAnamorphic(Img& im, FxCtx& c, float amount);
void fxPromist(Img& im, float amount);
void fxChromatic(Img& im, float k);
void fxHalation(Img& im, float amount);
void fxGateWeave(Img& im, FxCtx& c, float amount);
void fxStarburst(Img& im, float amount);
void fxDispersion(Img& im, float amount);
void fxPanini(Img& im, float d);
void fxBreathing(Img& im, FxCtx& c, float amount);
}  // namespace oc

namespace oc {
// Smooth value noise in [0,1].
inline float vnoise(float x, float y, uint32_t seed) {
  const int xi = (int)std::floor(x), yi = (int)std::floor(y);
  const float fx = x - xi, fy = y - yi;
  auto h = [&](int i, int j) { return (hash32((uint32_t)(i * 73856093) ^ (uint32_t)(j * 19349663) ^ seed) & 0xffff) / 65535.f; };
  const float u = fx * fx * (3.f - 2.f * fx), v = fy * fy * (3.f - 2.f * fy);
  return lerpf(lerpf(h(xi, yi), h(xi + 1, yi), u), lerpf(h(xi, yi + 1), h(xi + 1, yi + 1), u), v);
}
// --- fx_atmos.cpp
void fxDehaze(Img& im, FxCtx& c, float amount);
void fxHeatHaze(Img& im, FxCtx& c, float amount);
void fxGodRays(Img& im, FxCtx& c, float amount);
void fxAerial(Img& im, FxCtx& c, float amount);
void fxWetGround(Img& im, FxCtx& c, float amount);
void fxThinFilm(Img& im, FxCtx& c, float amount);
void fxSway(Img& im, FxCtx& c, float amount);
void fxCaustics(Img& im, FxCtx& c, float amount);
void fxFire(Img& im, FxCtx& c, float amount);
void fxParticles(Img& im, FxCtx& c, float amount, int kind);
void fxShimmer(Img& im, FxCtx& c, float amount);
void fxShock(Img& im, FxCtx& c, float amount);
void fxVortex(Img& im, FxCtx& c, float amount);
void fxChladni(Img& im, FxCtx& c, float amount);
void fxDayForNight(Img& im, float amount);
void fxGolden(Img& im, float amount);
}  // namespace oc

namespace oc {
// --- fx_subject.cpp
void fxSkinLock(Img& im, float amount);
void fxSSS(Img& im, float amount);
void fxLightWrap(Img& im, FxCtx& c, float amount);
void fxTrackedVignette(Img& im, FxCtx& c, float amount);
void fxDolly(Img& im, FxCtx& c, float amount);
void fxHeal(Img& im, float amount);
void fxPin(Img& im, FxCtx& c, float amount);
void fxTracer(Img& im, FxCtx& c, float amount);
void fxHighlightStrip(Img& im, FxCtx& c, float amount);
void fxKenBurns(Img& im, FxCtx& c, float amount);
void fxCompress(Img& im, FxCtx& c, float amount);
float maxTileLuma(const Img& im);                                   // Engine 3 #10
void fxFillLight(Img& im, const FxCtx& c, float amount);            // Engine 1 #5 consumer
void fxChromaDespeckle(Img& im, float amount);                      // Engine 3 #8
void fxPreDither(Img& im, uint32_t seed, float amount);             // Engine 3 #6
void fxNoiseMatch(Img& im, FxCtx& c, float amount);
void fxSuperRes(Img& im, float amount);
void fxCaptions(Img& im, FxCtx& c, float amount);
void fxScenic(Img& im, FxCtx& c, float amount);   // fx_scenic.cpp
// Platform safe zone as fractions of the frame: platform 0 = generic, 1 = Reels/TikTok/Shorts (9:16).
void safeRect(float aspect, int platform, float& x0, float& y0, float& x1, float& y1);
}  // namespace oc

namespace oc {
// --- fx_temporal.cpp
// Spec 07: motion-compensated frame between a and b at t in [0,1] (block flow, bidirectional warp).
void interpolateFrame(const Img& a, const Img& b, float t, Img& out);
// Spec 27: whip-pan - horizontal slide + streak blur. amount 0..1, dir +1/-1.
void fxWhip(Img& im, float amount, int dir);
// Spec 27: jump-cut / loop smoothing: cross-dissolve toward a held frame (k = weight of the held frame).
void fxMorph(Img& im, const Img& held, float k);
}  // namespace oc
