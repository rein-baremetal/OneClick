// The ordered effect chain. The Arbitrator (director.cpp) has already resolved conflicts in FxParams (one defocus
// mode, budget flag); this file only runs what is on, in a fixed physically sensible order:
//   geometry (warps) -> blur/defocus -> skin -> light & atmosphere -> optics -> overlays -> finishing.
#include "fx.h"

namespace oc {

void applyEffects(Img& im, FxCtx& c) {
  const FxParams& f = *c.fx;
  const bool heavy = f.budget >= 0.5f;  // O(n) full-res neighbourhood effects only when the device has headroom
  auto on = [&](FxId id) { return f.on(id); };

  // Engine 3 #10: frames whose brightest 16x16 tile stays under 0.85 have nothing for halation, streaks, rays or starbursts to act on.
  const bool brightEnough = !f.earlyExit || !(on(F_HALATION) || on(F_ANAMORPHIC) || on(P_GODRAYS) || on(P_STARBURST)) || maxTileLuma(im) >= 0.85f;
  if (f.fill > 0.f) fxFillLight(im, c, f.fill);
  if (f.chromaFix > 0.f) fxChromaDespeckle(im, f.chromaFix);

  // 1. geometry
  if (on(F_HEATHAZE) && heavy) fxHeatHaze(im, c, f.get(F_HEATHAZE));
  if (on(F_DEHAZE)) fxDehaze(im, c, f.get(F_DEHAZE));
  if (on(P_SHOCK)) fxShock(im, c, f.get(P_SHOCK));
  if (on(P_SHIMMER)) fxShimmer(im, c, f.get(P_SHIMMER));
  if (on(P_VORTEX)) fxVortex(im, c, f.get(P_VORTEX));
  if (on(P_CLOTH)) fxSway(im, c, f.get(P_CLOTH));
  if (on(F_DOLLY)) fxDolly(im, c, f.get(F_DOLLY));
  if (on(F_KENBURNS)) fxKenBurns(im, c, f.get(F_KENBURNS));
  if (on(P_BREATH)) fxBreathing(im, c, f.get(P_BREATH));
  if (on(P_PANINI)) fxPanini(im, f.get(P_PANINI));

  // 2. blur
  if (on(F_MBLUR)) fxMotionBlur(im, c, f.get(F_MBLUR));
  if (f.dofMode != 0) fxDefocus(im, c);

  // 3. skin and subject
  if (on(F_ERASER)) fxHeal(im, f.get(F_ERASER));
  if (on(F_SKIN)) fxSkinLock(im, f.get(F_SKIN));
  if (on(P_SSS)) fxSSS(im, f.get(P_SSS));
  if (on(F_LIGHTWRAP)) fxLightWrap(im, c, f.get(F_LIGHTWRAP));
  if (on(F_CLARITY_SUBJECT)) fxClarity(im, 0.5f * f.get(F_CLARITY_SUBJECT));

  // 4. light and atmosphere
  if (on(F_DAYNIGHT)) fxDayForNight(im, f.get(F_DAYNIGHT));
  if (on(F_GOLDEN)) fxGolden(im, f.get(F_GOLDEN));
  if (on(P_RAYLEIGH)) fxAerial(im, c, f.get(P_RAYLEIGH));
  if (on(P_WET)) fxWetGround(im, c, f.get(P_WET));
  if (on(P_CAUSTICS)) fxCaustics(im, c, f.get(P_CAUSTICS));
  if (on(P_FIRE)) fxFire(im, c, f.get(P_FIRE));
  if (on(P_THINFILM)) fxThinFilm(im, c, f.get(P_THINFILM));
  if (on(P_GODRAYS) && brightEnough) fxGodRays(im, c, f.get(P_GODRAYS));

  // 5. optics
  if (on(F_PROMIST)) fxPromist(im, f.get(F_PROMIST));
  if (on(F_HALATION) && brightEnough) fxHalation(im, f.get(F_HALATION));
  if (on(F_ANAMORPHIC) && brightEnough) fxAnamorphic(im, c, f.get(F_ANAMORPHIC));
  if (on(P_STARBURST) && brightEnough) fxStarburst(im, f.get(P_STARBURST));
  if (on(F_CHROMA)) fxChromatic(im, f.get(F_CHROMA));
  if (on(P_DISPERSION)) fxDispersion(im, f.get(P_DISPERSION));
  if (on(F_GATEWEAVE)) fxGateWeave(im, c, f.get(F_GATEWEAVE));

  // 6. overlays
  if (on(P_PARTICLES)) fxParticles(im, c, f.get(P_PARTICLES), f.particleKind);
  if (on(P_CHLADNI)) fxChladni(im, c, f.get(P_CHLADNI));
  if (on(F_VIGNETTE_TRACK)) fxTrackedVignette(im, c, f.get(F_VIGNETTE_TRACK));
  if (on(F_TRACER)) fxTracer(im, c, f.get(F_TRACER));
  if (on(F_PIN)) fxPin(im, c, f.get(F_PIN));
  if (on(F_HIGHLIGHT)) fxHighlightStrip(im, c, f.get(F_HIGHLIGHT));

  // 7. finishing
  if (on(F_SCENIC)) fxScenic(im, c, f.get(F_SCENIC));
  if (on(F_SUPERRES)) fxSuperRes(im, f.get(F_SUPERRES));
  if (on(F_STOCKBLEND)) fxNoiseMatch(im, c, f.get(F_STOCKBLEND));
  if (on(F_GRAIN35)) fxGrain(im, 0.55f * f.get(F_GRAIN35), c.seed);
  if (on(F_CAPTIONS)) fxCaptions(im, c, f.get(F_CAPTIONS));
  if (f.preDither > 0.f) fxPreDither(im, c.seed, f.preDither);
  if (on(F_COMPRESS)) fxCompress(im, c, f.get(F_COMPRESS));
}

}  // namespace oc
