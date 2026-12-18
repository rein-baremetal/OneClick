#include "style.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace oc {

static float pctOf(std::vector<uint32_t>& h, float q) {
  uint64_t tot = 0; for (auto v : h) tot += v; if (!tot) return 0.5f;
  uint64_t acc = 0; const uint64_t t = (uint64_t)(tot * q);
  for (size_t i = 0; i < h.size(); i++) { acc += h[i]; if (acc >= t) return (i + 0.5f) / h.size(); }
  return 1.f;
}

std::string styleToText(const StyleDna& s) {
  char b[1024];
  std::snprintf(b, sizeof b,
    "OCSTYLE 1\nname=%s\npc=%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\nsat=%.4f\nnoise=%.3f\nbloom=%.4f\nshot=%.3f\nshake=%.3f\ndrift=%.3f\nlufs=%.2f\ncrest=%.2f\naudio=%d\n",
    s.name.c_str(), s.pc[0], s.pc[1], s.pc[2], s.pc[3], s.pc[4], s.pc[5], s.pc[6], s.pc[7], s.pc[8], s.sat, s.noise, s.highlightBloom,
    s.avgShotSec, s.shakePx, s.drift, s.lufs, s.crestDb, s.hasAudio ? 1 : 0);
  return b;
}

bool styleFromText(const std::string& t, StyleDna& s) {
  std::istringstream is(t); std::string ln;
  if (!std::getline(is, ln) || ln.compare(0, 7, "OCSTYLE") != 0) return false;
  StyleDna r; int got = 0;
  while (std::getline(is, ln)) {
    const size_t e = ln.find('='); if (e == std::string::npos) continue;
    const std::string k = ln.substr(0, e), v = ln.substr(e + 1);
    auto f = [&](float& d) { d = (float)std::atof(v.c_str()); got++; };
    if (k == "name") r.name = v;
    else if (k == "pc") { const char* p = v.c_str(); for (int i = 0; i < 9; i++) { char* q; r.pc[i] = (float)std::strtod(p, &q); if (q == p) return false; p = q; if (*p == ',') p++; } got++; }
    else if (k == "sat") f(r.sat); else if (k == "noise") f(r.noise); else if (k == "bloom") f(r.highlightBloom);
    else if (k == "shot") f(r.avgShotSec); else if (k == "shake") f(r.shakePx); else if (k == "drift") f(r.drift);
    else if (k == "lufs") f(r.lufs); else if (k == "crest") f(r.crestDb); else if (k == "audio") r.hasAudio = std::atoi(v.c_str()) != 0;
  }
  for (int i = 0; i < 9; i++) if (!(r.pc[i] >= 0.f && r.pc[i] <= 1.f)) return false;
  if (got < 5) return false;
  r.lufs = std::min(-8.f, std::max(-30.f, r.lufs));
  r.valid = true; s = r; return true;
}

bool extractStyle(FrameSource& src, int w, int h, double fps, const Audio* audio, StyleDna& out, std::string& err) {
  AnalyserCfg ac; ac.srcW = w; ac.srcH = h; ac.fps = fps; ac.bt709 = std::min(w, h) >= 720;
  Analyser an(ac);
  std::vector<uint32_t> hist[3]; for (auto& v : hist) v.assign(128, 0);
  uint64_t bright = 0, total = 0; double satAcc = 0; int cnt = 0, i = 0;
  SrcFrame f; int64_t t = 0; Grid g;
  for (;;) {
    const int r = src.next(f, t);
    if (r < 0) { err = "Could not read the reference video"; return false; }
    if (r == 0) break;
    if (src.segmentStart()) an.forceCut();
    an.add(f, t);
    if (i % 4 == 0) {                         // colour percentiles from a thinned set of frames
      sampleGrid(f, ac.bt709, g);
      for (size_t k = 0; k + 2 < g.rgb.size(); k += 3) {
        int mx = 0, mn = 255;
        for (int c = 0; c < 3; c++) { hist[c][g.rgb[k + c] >> 1]++; mx = std::max<int>(mx, g.rgb[k + c]); mn = std::min<int>(mn, g.rgb[k + c]); }
        if (mn > 240) bright++;
        satAcc += mx ? (double)(mx - mn) / mx : 0.0; total++;
      }
      cnt++;
    }
    src.release(); i++;
  }
  if (i < 2 || !total) { err = "The reference video has too few frames"; return false; }
  Summary sm; an.summarise(sm); sm.fps = fps;
  StyleDna s; s.valid = true;
  for (int c = 0; c < 3; c++) { s.pc[c] = pctOf(hist[c], .10f); s.pc[3 + c] = pctOf(hist[c], .50f); s.pc[6 + c] = pctOf(hist[c], .90f); }
  s.sat = (float)(satAcc / total); s.noise = sm.noise; s.highlightBloom = (float)bright / (float)total;
  s.avgShotSec = sm.scenes > 1 ? (float)(sm.durationSec / sm.scenes) : 0.f;
  s.shakePx = sm.shakePx; s.drift = sm.drift;
  if (audio && !audio->d.empty()) {
    const Audio m = toMono(*audio); double e = 0, pk = 0;
    for (float v : m.d) { e += (double)v * v; pk = std::max(pk, (double)std::fabs(v)); }
    const double rms = std::sqrt(e / std::max<size_t>(1, m.d.size()));
    if (rms > 1e-5 && pk > 0) {
      s.hasAudio = true; s.crestDb = (float)(20.0 * std::log10(pk / rms));
      s.lufs = (float)std::min(-8.0, std::max(-30.0, 20.0 * std::log10(rms) - 0.7));   // RMS based estimate; the limiter does the exact work
    }
  }
  out = s; return true;
}

void styleToAnalyser(const StyleDna& s, AnalyserCfg& ac) {
  if (!s.valid) return;
  ac.useStyle = true; for (int i = 0; i < 9; i++) ac.stylePc[i] = s.pc[i];
}

void applyStyle(const StyleDna& s, FxParams& f, const Summary& sm) {
  if (!s.valid) return;
  // 2 film texture: noisy/grainy reference -> grain + halation; clean reference leaves them alone
  if (s.noise > 3.5f) { f.s[F_GRAIN35] = std::max(f.s[F_GRAIN35], std::min(1.f, (s.noise - 3.f) / 8.f)); f.s[F_COMPRESS] = 0.f; f.grainBoost = std::min(1.f, s.noise / 10.f); }
  if (s.highlightBloom > 0.01f) f.s[F_HALATION] = std::max(f.s[F_HALATION], std::min(0.8f, s.highlightBloom * 12.f));
  // 3 pacing
  if (s.avgShotSec > 0.4f) f.paceSec = s.avgShotSec;
  // 4 camera feel: a floaty reference keeps more of the natural motion (looser smoothing), a locked-off one smooths fully
  const float feel = std::min(1.f, std::max(0.25f, 1.f - s.drift * 0.25f + s.shakePx * 0.05f));
  f.stabFeel = feel;
  // 5 audio
  if (s.hasAudio) { f.lufsTarget = s.lufs; f.audioPunch = std::min(1.f, std::max(0.f, (14.f - s.crestDb) / 8.f)); }
  (void)sm;
}

}  // namespace oc
