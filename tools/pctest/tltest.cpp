// Timeline + interpolation tests with synthetic metadata.
#include <cstdio>
#include <random>
#include "../../app/src/main/cpp/timeline.h"
#include "../../app/src/main/cpp/fx.h"
using namespace oc;
int main() {
  const int n = 900; const double fps = 30; const int sr = 48000;
  // 30 s: speech phrases with 1.5 s dead pauses at 8-9.5 s and 18-19.5 s; a motion burst at 24 s
  std::vector<Pass1Frame> p1(n); AudioProfile ap; ap.rmsDb.assign(n, -60); ap.speech.assign(n, 0); ap.noiseFloorDb = -60;
  Audio au; au.sr = sr; au.d.assign((size_t)n * sr / 30, 0.f);
  std::mt19937 rng(1);
  for (int i = 0; i < n; i++) {
    const double t = i / fps; const bool dead = (t > 8 && t < 9.5) || (t > 18 && t < 19.5);
    p1[i].energy = dead ? 0.1f : 2.f; p1[i].lumaMean = 0.4f; if (!dead) { ap.rmsDb[i] = -25; ap.speech[i] = ((i / 9) % 5) != 4; }
    if (t > 24 && t < 24.5) p1[i].energy = 25.f;
    for (size_t s = (size_t)(t * sr); s < (size_t)((t + 1 / fps) * sr); s++) au.d[s] = dead ? 0.0005f * ((rng() % 100) / 50.f - 1) : 0.2f * std::sin(2 * 3.14159 * 200 * s / sr + 0.0f * s);
  }
  Plan plan; plan.fps = fps; plan.f.resize(n);
  TimelineInput in; in.p1 = &p1; in.ap = &ap; in.audio = &au; in.fps = fps; in.n = n;
  auto run = [&](const char* name, FxParams fx) {
    plan.fx = fx; buildTimeline(plan, in); auto map = buildOutputMap(plan, in); Audio o = assembleAudio(au, map, plan, fps);
    printf("%-22s segments %2zu  out %5.2f s (src 30.00)  audio %5.2f s  %s\n", name, plan.timeline.size(), map.size() / fps, o.seconds(), std::fabs(o.seconds() - map.size() / fps) < 0.02 ? "A/V in sync" : "A/V MISMATCH");
  };
  FxParams f; run("none", f);
  f = FxParams(); f.s[T_TRIM] = 1; run("dead-air trim", f);
  f = FxParams(); f.s[T_RAMP] = 1; f.s[T_REPLAY] = 1; run("ramp + replay", f);
  f = FxParams(); f.s[T_HOOK] = 1; run("hook", f);
  f = FxParams(); f.s[F_PUNCH] = 1; run("punch-in", f);
  f = FxParams(); f.s[T_TRIM] = 1; f.s[T_WHIP] = 1; f.s[A_FOLEY] = 1; run("trim+whip+foley", f);
  f = FxParams(); f.targetSec = 15; run("15 s highlight", f);
  f = FxParams(); f.s[T_LOOP] = 1; run("loop", f);
  f = FxParams(); f.s[T_TRIM] = 1; plan.fx = f; buildTimeline(plan, in);
  for (auto& s : plan.timeline) printf("   seg [%.2f, %.2f) s\n", s.a / fps, s.b / fps);
  // interpolation: a bright square moving 24 px between frames; the t=0.5 frame should have it at +12
  Img a(320, 180), b(320, 180); for (auto& v : a.d) v = 40; b.d = a.d;
  for (int y = 70; y < 110; y++) for (int x = 100; x < 140; x++) { uint8_t* p = a.px(x, y); p[0] = p[1] = p[2] = 230; uint8_t* q = b.px(x + 24, y); q[0] = q[1] = q[2] = 230; }
  for (int y = 0; y < 180; y++) for (int x = 0; x < 320; x++) { a.px(x, y)[2] = std::min(255, a.px(x, y)[2] + (x * 37 + y * 11) % 30); b.px(x, y)[2] = a.px(x, y)[2]; }
  Img m, blend = a; interpolateFrame(a, b, 0.5f, m); blendImg(blend, b, 0.5f);
  auto cx = [&](const Img& im) { double sx = 0, sw = 0; for (int y = 60; y < 120; y++) for (int x = 0; x < 320; x++) if (im.px(x, y)[0] > 180) { sx += x; sw++; } return sw ? sx / sw : -1; };
  auto cnt = [&](const Img& im) { int c = 0; for (int y = 60; y < 120; y++) for (int x = 0; x < 320; x++) if (im.px(x, y)[0] > 180) c++; return c; };
  printf("interp: square centre x: a %.1f, b %.1f, flow-interp %.1f (expect 132), plain blend bright px %d vs flow %d (expect 1600)\n", cx(a), cx(b), cx(m), cnt(blend), cnt(m));
}
