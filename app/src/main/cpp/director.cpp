#include "director.h"

#include <chrono>

#include "fx.h"
#include "img.h"

namespace oc {

const char* pillLabel(int id) {
  static const char* L[PILL_COUNT] = {"9:16", "Cinema Bokeh", "Keep Pauses", "Beat-Sync", "35mm Film", "Drone Orbit", "Sunbeams",
                                      "Water Caustics", "Strobe Trail", "Shockwave", "15 s Hook", "30 s Highlight", "Full Story"};
  return id >= 0 && id < PILL_COUNT ? L[id] : "";
}

static void on(FxParams& f, FxId id, float v) { f.s[id] = std::max(f.s[id], v); }

Direction autoDirect(const Summary& s, float budget, bool captions) {
  Direction d; FxParams& f = d.fx;
  auto note = [&](const char* t) { d.doing.push_back(t); };
  // ---- always: the corrective baseline
  on(f, F_STAB, 1); note("Stabilise (3-pass smoothing, auto-crop)");
  if (s.scenes > 1) { on(f, F_SHOTMATCH, 1); f.otMatch = 1.f; note("Match colour between shots (optimal transport)"); }
  if (s.backlight > 0.35f && s.skin > 0.03f) note("Fill light on a backlit face");
  if (s.flicker > 0.15f) { on(f, F_DEFLICKER, 1); note("Remove light flicker"); }
  if (s.jello > 0.25f) { on(f, F_JELLO, 1); note("Fix rolling-shutter wobble"); }
  if (s.noise > 3.5f || s.lowLight > 0.4f) { on(f, F_DENOISE, clampf(s.noise / 10.f, 0.3f, 1.f)); note("Reduce noise (temporal)"); }
  if (s.haze > 0.2f) { on(f, F_DEHAZE, clampf(s.haze * 2.f, 0.3f, 1.f)); note("Clear haze"); }
  on(f, F_COMPRESS, 0.4f);
  if (s.hasAudio) { on(f, A_LUFS, 1); on(f, A_RUMBLE, 1); note("Master audio to -14 LUFS with a true-peak ceiling, wind rumble removed"); if (s.speech > 0.25f) { on(f, A_VOICE, 0.7f); on(f, A_DEREVERB, 0.5f); note("Clean the voice (noise + room echo)"); } }
  on(f, F_SKIN, s.skin > 0.03f ? 0.8f : 0.f);

  // ---- classify
  const bool multi = s.clips > 1;
  const bool wildlife = !multi && s.shimmer > 0.3f && s.motionMean < 3.f;
  const bool sports = !multi && !wildlife && s.motionPeak > 14.f && s.motionMean > 4.f && s.speech < 0.3f;
  const bool talking = !multi && !wildlife && !sports && s.speech > 0.4f && s.skin > 0.03f && s.motionMean < 4.f;
  // walking = the camera really travels (drift) and shakes; a tripod shot with wind-blown leaves is scenic, not handheld
  const bool walking = !multi && !wildlife && !sports && !talking && s.shakePx > 2.5f && s.drift > 0.8f;
  if (multi) {
    d.category = s.music ? "Multiple clips + music" : "Multiple clips";
    // best take / stock blend / whip+morph / L-J cut are chosen explicitly on the clip picker screen (job.cpp applies that mask)
    if (s.music) { on(f, T_BEATCUT, 1); note("Cut on the beat"); on(f, A_DUCK, 1); note("Duck the music under voice"); }
    if (s.durationSec > 12.0) { on(f, T_HOOK, 1); note("3 s hook opener"); }
    on(f, F_SCENIC, s.speech > 0.25f ? 0.f : 0.6f);
    d.pills = {PILL_HOOK15, PILL_HL30, PILL_FULL};
  } else if (talking) {
    d.category = "Talking head";
    on(f, T_TRIM, 1); on(f, T_BESTTAKE, 1); on(f, A_VOICE, 1); on(f, F_PUNCH, 1); on(f, F_SKIN, 1); on(f, A_DEREVERB, 0.7f);
    note("Trim dead air"); note("Keep the best take"); note("Studio voice"); note("Punch-in zooms"); note("Skin-tone lock");
    d.pills = {PILL_9X16, PILL_BOKEH, PILL_KEEP_PAUSES};
  } else if (walking) {
    d.category = "Walking / handheld";
    on(f, F_STAB, 1); on(f, F_MBLUR, 1); on(f, F_HALATION, 0.0f); on(f, A_FOLEY, 0.8f); on(f, F_SCENIC, 0.9f); note("Scenic finish (local contrast, sky, foliage)");
    note("Gimbal-style lock"); note("Natural motion blur"); note("Shot match");
    on(f, F_HALATION, 0.35f); note("Soft highlight halation");
    d.pills = {PILL_BEATSYNC, PILL_FILM35, PILL_DRONE};
  } else if (wildlife) {
    d.category = "Telephoto / wildlife";
    on(f, F_HEATHAZE, 1); on(f, F_DEHAZE, 0.6f); on(f, F_CLARITY_SUBJECT, 0.8f); on(f, P_SHIMMER, 0.f);
    note("Heat-haze stabiliser"); note("Dehaze"); note("Fur / feather clarity");
    d.pills = {PILL_SUNBEAMS, PILL_CAUSTICS};
  } else if (sports) {
    d.category = "Sports / action";
    // One tap must not rewrite the clip: a gentle ramp on the peak, the 0.25x replay only on clips long enough to afford it,
    // and no tracer / vortex overlays unless the person taps those pills. Motion blur is scaled by what the camera already blurred.
    on(f, T_RAMP, 1); if (s.durationSec >= 10.f) on(f, T_REPLAY, 1);
    on(f, A_DOPPLER, 0.8f); on(f, A_FOLEY, 1); on(f, F_MBLUR, 0.6f); f.stabFeel = 0.7f;
    note(s.durationSec >= 10.f ? "Speed ramp + 0.25x replay" : "Speed ramp on the peak"); note("Doppler sound");
    d.pills = {PILL_STROBE, PILL_SHOCKWAVE};
  } else {
    d.category = "Scenic";
    on(f, F_SCENIC, 0.9f); note("Scenic finish (local contrast, sky, foliage)");
    if (s.sky > 0.2f && s.sky < 0.8f) { on(f, P_RAYLEIGH, 0.4f); note("Aerial perspective"); }
    d.pills = {PILL_FILM35, PILL_DRONE, PILL_SUNBEAMS};
  }
  // captions: a switch the user can turn off, ON by default, for any footage with speech (not only talking heads)
  if (captions && s.hasAudio && s.speech > 0.15f) { on(f, F_CAPTIONS, 1); note("Captions (word by word, on-device)"); }
  f.reframeAspect = 0;
  arbitrate(f, s, budget);
  return d;
}

void applyPills(FxParams& f, unsigned m, const Summary& s) {
  auto has = [&](PillId p) { return (m >> p) & 1u; };
  if (has(PILL_9X16)) { f.reframeAspect = 9.f / 16.f; on(f, F_REFRAME, 1); on(f, F_SAFEZONE, 1); }
  if (has(PILL_BOKEH)) { f.dofMode = 1; on(f, F_RACK, 1); on(f, P_BREATH, 0.8f); }
  if (has(PILL_KEEP_PAUSES)) f.s[T_TRIM] = 0.f;
  if (has(PILL_BEATSYNC)) on(f, T_BEATCUT, 1);
  if (has(PILL_FILM35)) { on(f, F_GRAIN35, 1); on(f, F_HALATION, 0.8f); on(f, F_GATEWEAVE, 0.7f); on(f, F_VIGNETTE_TRACK, 0.4f); f.s[F_COMPRESS] = 0.f; }
  if (has(PILL_DRONE)) { on(f, F_DRONE, 1); on(f, P_ORBIT, 1); }
  if (has(PILL_SUNBEAMS)) on(f, P_GODRAYS, 1);
  if (has(PILL_CAUSTICS)) on(f, P_CAUSTICS, 1);
  if (has(PILL_STROBE)) { on(f, F_TRACER, 1); on(f, F_MBLUR, 1); }
  if (has(PILL_SHOCKWAVE)) on(f, P_SHOCK, 1);
  if (has(PILL_HOOK15)) f.targetSec = 15.f;
  if (has(PILL_HL30)) f.targetSec = 30.f;
  if (has(PILL_FULL)) f.targetSec = 0.f;
  arbitrate(f, s, f.budget);
}

void arbitrate(FxParams& f, const Summary& s, float budget) {
  f.budget = clampf(budget, 0.f, 1.f);
  // one defocus effect per segment: the strongest wins
  int mode = 0; float best = 0.001f;
  if (f.s[F_RACK] > best) { mode = 1; best = f.s[F_RACK]; }
  if (f.s[F_SPLIT] > best) { mode = 2; best = f.s[F_SPLIT]; }
  if (f.s[F_TILT] > best) { mode = 3; best = f.s[F_TILT]; }
  if (f.dofMode == 1 && f.s[F_RACK] > 0.001f) mode = 1;  // an explicit pill beats the auto choice
  f.dofMode = mode;
  if (mode != 1) f.s[F_RACK] = 0;
  if (mode != 2) f.s[F_SPLIT] = 0;
  if (mode != 3) f.s[F_TILT] = 0;
  if (mode != 1) f.s[P_BREATH] = 0;
  // exclusive looks
  if (f.s[F_DAYNIGHT] > 0.001f) f.s[F_GOLDEN] = 0;
  if (f.s[F_DEHAZE] > 0.001f && s.haze > 0.2f) f.s[P_RAYLEIGH] = 0;     // never add haze to hazy footage
  if (f.s[F_GRAIN35] > 0.001f) f.s[F_COMPRESS] = 0;                       // grain would be eaten by the encoder
  if (f.reframeAspect > 0.f) f.s[F_REFRAME] = 1;
  if (f.s[T_REPLAY] > 0.001f) f.s[T_RAMP] = 1;
  f.existingBlur = s.naturalBlur;
  if (s.lowLight > 0.3f || s.noise > 5.f) f.chromaFix = clampf(0.5f + s.noise / 12.f, 0.5f, 1.f);
  f.preDither = 0.6f;
  if (s.backlight > 0.35f && s.skin > 0.03f) { f.fill = clampf((s.backlight - 0.25f) * 2.f, 0.3f, 1.f); }
  if (f.s[F_SCENIC] > 0.001f && f.s[F_SUPERRES] > 0.001f) f.s[F_SUPERRES] = std::min(f.s[F_SUPERRES], 0.5f);   // both sharpen: never stack full strength (min, so re-arbitrating is idempotent)
  if (f.s[F_SCENIC] > 0.001f && f.s[F_CLARITY_SUBJECT] > 0.001f) f.s[F_CLARITY_SUBJECT] = std::min(f.s[F_CLARITY_SUBJECT], 0.4f);
  // time-based effects need audio
  if (!s.hasAudio) for (FxId id : {A_VOICE, A_DEREVERB, A_LUFS, A_FOLEY, A_DUCK, A_SYNC, A_DOPPLER, A_ROOM, A_RUMBLE, T_TRIM, T_BESTTAKE, F_CAPTIONS}) f.s[id] = 0;
  // budget: shed the expensive per-frame effects first
  if (budget < 0.5f) { for (FxId id : {F_HEATHAZE, P_GODRAYS, P_STARBURST, P_CAUSTICS, P_WET, F_SUPERRES}) f.s[id] = 0; if (f.dofMode == 3) f.s[F_TILT] = std::min(f.s[F_TILT], 0.7f); }   // was *= 0.7: shrank again on every re-arbitration
  if (budget < 0.25f) { for (FxId id : {F_ANAMORPHIC, F_PROMIST, F_HALATION, P_SHIMMER, P_VORTEX, F_LIGHTWRAP, P_FIRE}) f.s[id] = 0; }
}

float benchmarkScore() {
  using clk = std::chrono::steady_clock;
  Img im(480, 270); for (size_t i = 0; i < im.d.size(); i++) im.d[i] = (uint8_t)((i * 31) & 255);
  const auto t0 = clk::now();
  Img b; for (int i = 0; i < 3; i++) blurImg(im, b, 6.f);
  fxSharpen(im, 0.5f);
  const double ms = std::chrono::duration<double, std::milli>(clk::now() - t0).count();
  // ~12 ms on a recent phone core is "fast"; calibrate: 6 ms (desktop) -> 1.0, 60 ms -> 0.2
  return clampf(12.f / (float)std::max(1.0, ms) , 0.15f, 1.f);
}

}  // namespace oc
