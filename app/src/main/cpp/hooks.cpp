#include "hooks.h"

#include <algorithm>
#include <cmath>

#include "util.h"

namespace oc {

namespace {
struct Ingr { float motion, light, face, audio, sharp, lock, clip, shake; bool hasAudio; };

Ingr measure(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, int a, int b) {
  Ingr g{};
  const int n = std::max(1, b - a);
  double en = 0, lum = 0, skin = 0, sh = 0, lk = 0, cl = 0, jit = 0;
  for (int i = a; i < b; i++) {
    en += fr[i].energy; lum += fr[i].stats.meanY; skin += fr[i].stats.skin; sh += fr[i].sharp; lk += fr[i].track.state == 1 ? fr[i].track.conf : 0.f;
    cl += fr[i].stats.clipHi;
    if (i > a + 1) jit += std::fabs(fr[i].tx - 2.f * fr[i - 1].tx + fr[i - 2].tx) + std::fabs(fr[i].ty - 2.f * fr[i - 1].ty + fr[i - 2].ty);   // second difference of the camera path = shake residual
  }
  g.motion = clampf((float)(en / n) / 4.f, 0.f, 1.f);
  g.light = clampf((float)((lum / n - 0.08) / 0.3), 0.f, 1.f);
  g.face = clampf((float)(skin / n) / 0.08f, 0.f, 1.f);
  g.sharp = clampf((float)(sh / n) / 0.06f, 0.f, 1.f);
  g.lock = (float)(lk / n);
  g.clip = clampf((float)(cl / n) * 8.f, 0.f, 1.f);
  g.shake = clampf((float)(jit / n) / 3.f, 0.f, 1.f);
  g.hasAudio = ap && !ap->rmsDb.empty();
  if (g.hasAudio) {
    float mx = -90, mean = 0, sp = 0; int c = 0;
    for (int i = a; i < b && i < (int)ap->rmsDb.size(); i++) { mx = std::max(mx, ap->rmsDb[i]); mean += ap->rmsDb[i]; sp += i < (int)ap->speech.size() ? ap->speech[i] : 0; c++; }
    if (c) { mean /= c; sp /= c; g.audio = clampf((mx - mean) / 12.f + (mx > -40.f ? 0.3f : 0.f) + 0.4f * sp, 0.f, 1.f); }
  }
  return g;
}
}  // namespace

void scoreOpening(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, int a, int b, double fps, int& score, std::string& reason) {
  (void)fps;
  a = std::max(0, a); b = std::min<int>((int)fr.size(), b);
  if (b - a < 2) { score = -1; return; }
  const Ingr g = measure(fr, ap, a, b);
  const float w[4] = {0.35f, 0.25f, 0.2f, g.hasAudio ? 0.2f : 0.f}; const float v[4] = {g.motion, g.light, g.face, g.audio};
  float sw = 0, sv = 0; for (int i = 0; i < 4; i++) { sw += w[i]; sv += w[i] * v[i]; }
  score = (int)std::lround(100.f * sv / sw);
  if (g.motion < 0.15f) reason = "static opening";
  else if (g.light < 0.15f) reason = "dark opening";
  else if (g.hasAudio && g.audio < 0.15f) reason = "quiet opening";
  else if (g.face < 0.1f && g.motion < 0.4f) reason = "no face or action up front";
  else reason = score >= 60 ? "strong opening" : "average opening";
}

std::vector<HookWindow> rankHooks(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, double fps, double windowSec, int topN) {
  std::vector<HookWindow> out;
  const int n = (int)fr.size();
  // short clips cannot hold three separate 3 s moments: shrink the window (never below 1 s) until three fit
  for (double ws = windowSec; ws >= 1.0 - 1e-9 && (int)out.size() < topN; ws = (ws > 1.0 ? std::max(1.0, ws * 0.7) : 0.0)) {
    const int W = std::max(2, (int)std::lround(ws * fps));
    if (n < W + 2) continue;
    const int hop = std::max(1, (int)std::lround(0.25 * fps));
    std::vector<HookWindow> all;
    for (int a = 0; a + W <= n; a += hop) {
      const Ingr g = measure(fr, ap, a, a + W);
      // Solver 12 utility, plus the two extra hook ingredients (motion, face) and audio when present
      float q = 0.30f * g.sharp + 0.15f * g.lock + 0.25f * g.motion + 0.15f * g.face + 0.10f * g.light - 0.20f * g.clip - 0.20f * g.shake;
      if (g.hasAudio) q += 0.25f * g.audio;
      HookWindow h; h.a = a; h.b = a + W; h.q = q; all.push_back(h);
    }
    std::sort(all.begin(), all.end(), [](const HookWindow& x, const HookWindow& y) { return x.q > y.q; });
    for (auto& h : all) {
      bool clash = false;
      for (auto& o : out) if (h.a < o.b + W / 3 && o.a < h.b + W / 3) { clash = true; break; }   // three different moments
      if (clash) continue;
      out.push_back(h);
      if ((int)out.size() >= topN) break;
    }
    if (ws <= 1.0) break;
  }
  std::sort(out.begin(), out.end(), [](const HookWindow& x, const HookWindow& y) { return x.q > y.q; });
  for (auto& h : out) {
    scoreOpening(fr, ap, h.a, h.b, fps, h.score, h.reason);
    const Ingr g = measure(fr, ap, h.a, h.b);   // name what makes this one strong instead of what is weak
    const float v[4] = {g.motion, g.face, g.hasAudio ? g.audio : 0.f, g.sharp};
    static const char* nm[4] = {"action peak", "face close-up", "clear speech or sound", "crisp, sharp frame"};
    int bi = 0; for (int i = 1; i < 4; i++) if (v[i] > v[bi]) bi = i;
    if (v[bi] > 0.35f) h.reason = nm[bi];
  }
  // the list is shown with its scores, so order it by them (utility breaks ties): best opener first
  std::sort(out.begin(), out.end(), [](const HookWindow& x, const HookWindow& y) { return x.score != y.score ? x.score > y.score : x.q > y.q; });
  return out;
}

}  // namespace oc
