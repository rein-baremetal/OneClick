#include "timeline.h"
#include "audio_adv.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "util.h"

namespace oc {

namespace {
struct Run { int a, b; };

std::vector<float> frameScore(const TimelineInput& in) {
  const auto& p1 = *in.p1;
  const int n = in.n;
  std::vector<float> s(n, 0.f);
  float emax = 1e-3f;
  for (int i = 0; i < n; i++) emax = std::max(emax, p1[i].energy);
  float rmin = -60.f, rmax = -10.f;
  for (int i = 0; i < n; i++) {
    float v = std::min(1.f, p1[i].energy / emax) * 0.8f + p1[i].stats.skin * 0.8f;
    if (in.ap && i < (int)in.ap->rmsDb.size()) v += 0.5f * clampf((in.ap->rmsDb[i] - rmin) / (rmax - rmin), 0.f, 1.f) + 0.6f * in.ap->speech[i];
    s[i] = v;
  }
  return s;
}
float windowScore(const std::vector<float>& s, int a, int b) {
  float t = 0; for (int i = a; i < b; i++) t += s[i];
  return t / std::max(1, b - a);
}

// Utterance signature for take matching: 6 time slices x 16 log-spaced bands, unit length.
std::vector<float> signature(const Audio& mono, double t0, double t1) {
  const int sr = mono.sr; const int N = 512;
  std::vector<float> sig(6 * 16, 0.f);
  const size_t a = (size_t)(t0 * sr), b = std::min(mono.d.size(), (size_t)(t1 * sr));
  if (b < a + N * 6) return sig;
  std::vector<cpx> X(N);
  for (int s = 0; s < 6; s++) {
    const size_t c = a + (b - a) * (2 * s + 1) / 12;
    for (int i = 0; i < N; i++) X[i] = cpx(mono.d[std::min(mono.d.size() - 1, c - N / 2 + i)] * (0.5f - 0.5f * std::cos(2 * kPi * i / N)), 0);
    fft(X, false);
    for (int k = 1; k < N / 2; k++) {
      const float f = (float)k * sr / N; if (f < 100.f || f > 6000.f) continue;
      const int band = clampi((int)(16.f * std::log(f / 100.f) / std::log(60.f)), 0, 15);
      sig[s * 16 + band] += std::norm(X[k]);
    }
    for (int q = 0; q < 16; q++) sig[s * 16 + q] = std::log(1e-9f + sig[s * 16 + q]);
  }
  float m = 0; for (float v : sig) m += v; m /= sig.size();
  float e = 0; for (float& v : sig) { v -= m; e += v * v; }
  e = std::sqrt(e) + 1e-6f; for (float& v : sig) v /= e;
  return sig;
}
}  // namespace

int findLoopPoint(const std::vector<Pass1Frame>& p1, double fps) {
  const int n = (int)p1.size(); if (n < 60) return n;
  const int ref = std::min(n - 1, (int)(0.2 * fps));
  auto dist = [&](int i, int j) { float d = std::fabs(p1[i].lumaMean - p1[j].lumaMean) * 4.f; for (int k = 0; k < 32; k++) d += std::fabs(p1[i].rowBand[k] - p1[j].rowBand[k]) / 32.f; return d; };
  int best = n; float bd = 1e30f;
  for (int i = (int)(n * 0.6); i < n; i++) { const float d = dist(i, ref) + 0.02f * (float)(n - i) / fps; if (d < bd) { bd = d; best = i; } }
  return best;
}

void buildTimeline(Plan& plan, const TimelineInput& in) {
  plan.timeline.clear();
  const int n = in.n; const double fps = in.fps; const FxParams& fx = plan.fx;
  if (n < 2 || !in.p1) return;
  const auto score = frameScore(in);
  std::vector<uint8_t> keep(n, 1);
  bool edited = false;

  // ---- Spec 09: dead-air trim (audio quiet AND picture still for >= 0.45 s; 100 ms pads stay)
  if (fx.on(T_TRIM) && in.ap && !in.ap->rmsDb.empty()) {
    const int pad = (int)std::lround(0.1 * fps), minRun = (int)std::lround(0.45 * fps);
    const float fl = in.ap->noiseFloorDb;
    std::vector<uint8_t> dead(n, 0);
    for (int i = 0; i < n && i < (int)in.ap->rmsDb.size(); i++) dead[i] = in.ap->rmsDb[i] < fl + 6.f && !in.ap->speech[i] && (*in.p1)[i].energy < 1.2f;
    for (int i = 0; i < n;) {
      if (!dead[i]) { i++; continue; }
      int j = i; while (j < n && dead[j]) j++;
      if (j - i >= minRun) {
        const int a = i == 0 ? 0 : i + pad, b = j == n ? n : j - pad;
        for (int k = a; k < b; k++) keep[k] = 0;
        edited = true;
      }
      i = j;
    }
  }
  // ---- Spec 10: best take (acoustic repeat detection; keeps the last of near-identical consecutive takes)
  if (fx.on(T_BESTTAKE) && in.ap && in.audio) {
    Audio mono = resample(toMono(*in.audio), 16000);
    std::vector<Run> utt;
    const int gap = (int)(0.35 * fps);
    for (int i = 0; i < n;) {
      if (i >= (int)in.ap->speech.size() || !in.ap->speech[i]) { i++; continue; }
      int j = i, last = i; while (j < n && j < (int)in.ap->speech.size() && j - last <= gap) { if (in.ap->speech[j]) last = j; j++; }
      if (last - i >= (int)(0.6 * fps)) utt.push_back({i, last + 1});
      i = last + 1;
    }
    for (size_t u = 0; u + 1 < utt.size(); u++) {
      const auto s1 = signature(mono, utt[u].a / fps, utt[u].b / fps), s2 = signature(mono, utt[u + 1].a / fps, utt[u + 1].b / fps);
      float dot = 0; for (size_t k = 0; k < s1.size(); k++) dot += s1[k] * s2[k];
      const float d1 = (float)(utt[u].b - utt[u].a), d2 = (float)(utt[u + 1].b - utt[u + 1].a);
      if (dot > 0.9f && std::fabs(d1 - d2) / std::max(d1, d2) < 0.35f && utt[u + 1].a - utt[u].b < (int)(6 * fps)) {
        for (int k = std::max(0, utt[u].a - (int)(0.1 * fps)); k < utt[u + 1].a - (int)(0.1 * fps); k++) keep[k] = 0;
        edited = true;
      }
    }
  }
  std::vector<Run> runs;
  for (int i = 0; i < n;) { if (!keep[i]) { i++; continue; } int j = i; while (j < n && keep[j]) j++; runs.push_back({i, j}); i = j; }
  if (runs.empty()) runs.push_back({0, n});

  // ---- story length (15 s hook / 30 s highlight): keep the best 2 s windows until the target is met
  if (fx.targetSec > 1.f) {
    const int total = std::accumulate(runs.begin(), runs.end(), 0, [](int s, const Run& r) { return s + r.b - r.a; });
    if (total > fx.targetSec * fps * 1.1) {
      const int W = (int)(2 * fps);
      struct Win { int a, b; float s; };
      std::vector<Win> wins;
      for (auto& r : runs) for (int a = r.a; a < r.b; a += W) wins.push_back({a, std::min(r.b, a + W), windowScore(score, a, std::min(r.b, a + W))});
      std::sort(wins.begin(), wins.end(), [](const Win& x, const Win& y) { return x.s > y.s; });
      int have = 0; std::vector<Win> pick;
      for (auto& w : wins) { if (have >= fx.targetSec * fps) break; pick.push_back(w); have += w.b - w.a; }
      std::sort(pick.begin(), pick.end(), [](const Win& x, const Win& y) { return x.a < y.a; });
      runs.clear();
      for (auto& w : pick) { if (!runs.empty() && runs.back().b == w.a) runs.back().b = w.b; else runs.push_back({w.a, w.b}); }
      edited = true;
    }
  }
  // ---- beat-locked story: end every long run on a beat
  if (fx.on(T_BEATCUT) && in.ap && in.ap->beats.size() > 4) {
    for (auto& r : runs) {
      if (r.b - r.a < (int)(3 * fps)) continue;
      double best = 1e9; int bb = r.b;
      for (double bt : in.ap->beats) { const int f = (int)std::lround(bt * fps); if (f > r.a + (int)(2 * fps) && f <= r.b && r.b - f < best) { best = r.b - f; bb = f; } }
      r.b = bb;
    }
  }
  for (auto& r : runs) { Segment s; s.a = r.a; s.b = r.b; if (&r != &runs[0] && fx.on(T_TRIM)) s.morphIn = 1; plan.timeline.push_back(s); }

  // ---- Spec 07/41: speed ramp + replay around the strongest action peak
  if ((fx.on(T_RAMP) || fx.on(T_REPLAY)) && n > (int)(4 * fps)) {
    int pk = -1; float pe = 0;
    for (int i = (int)fps; i < n - (int)fps; i++) { float e = 0; for (int k = -2; k <= 2; k++) e += (*in.p1)[i + k].energy; if (e > pe) { pe = e; pk = i; } }
    if (pk >= 0) {
      for (size_t si = 0; si < plan.timeline.size(); si++) {
        Segment base = plan.timeline[si];
        if (pk < base.a + (int)(0.8 * fps) || pk >= base.b - (int)(0.8 * fps)) continue;
        const int r0 = pk - (int)(0.6 * fps), r1 = pk + (int)(0.7 * fps);
        std::vector<Segment> rep;
        if (fx.on(T_RAMP)) {
          Segment s1 = base, s2 = base, s3 = base, s4 = base;
          s1.b = r0; s2.a = r0; s2.b = pk - (int)(0.2 * fps); s2.speed0 = 1.f; s2.speed1 = 0.4f; s2.morphIn = 0;
          s3.a = s2.b; s3.b = pk + (int)(0.3 * fps); s3.speed0 = s3.speed1 = 0.4f; s3.morphIn = 0;
          s4.a = s3.b; s4.b = r1; s4.speed0 = 0.4f; s4.speed1 = 1.f; s4.morphIn = 0;
          Segment s5 = base; s5.a = r1; s5.morphIn = 0;
          for (Segment* s : {&s1, &s2, &s3, &s4}) rep.push_back(*s);
          if (s5.b > s5.a) rep.push_back(s5);
          if (!(s1.b > s1.a)) rep.erase(rep.begin());
        } else {
          Segment s1 = base, s2 = base; s1.b = r1; s2.a = r1; s2.morphIn = 0; rep.push_back(s1); if (s2.b > s2.a) rep.push_back(s2);
        }
        if (fx.on(T_REPLAY)) {
          Segment r; r.a = std::max(0, pk - (int)(0.6 * fps)); r.b = std::min(n, pk + (int)(0.4 * fps)); r.speed0 = r.speed1 = 0.25f; r.flash = 1; r.replay = 1;
          auto it = rep.begin(); for (; it != rep.end(); ++it) if (it->a >= r1) break;
          rep.insert(it, r);
        }
        plan.timeline.erase(plan.timeline.begin() + si);
        plan.timeline.insert(plan.timeline.begin() + si, rep.begin(), rep.end());
        break;
      }
    }
  }
  // ---- Spec 34: 3 s hook - best 3 s from the clip repeated as a flash opener
  if (fx.on(T_HOOK) && (n > (int)(12 * fps) || plan.hookFrom >= 0)) {
    const int W = std::min((int)(3 * fps), n / 2); float bs = -1; int ba = 0;
    if (plan.hookFrom >= 0) ba = std::min(plan.hookFrom, std::max(0, n - W - 1));   // the opener the person picked from the ranked three (F28)
    else for (int a = n / 3; a + W < n; a += (int)(0.25 * fps)) { const float s = windowScore(score, a, a + W); if (s > bs) { bs = s; ba = a; } }
    Segment h; h.a = ba; h.b = ba + W; h.hook = 1; h.flash = 1; h.punch = 1.f;
    plan.timeline.insert(plan.timeline.begin(), h);
  }
  // ---- Spec 11: auto punch-in, alternating wide / 126% at phrase breaks (never inside a spoken phrase)
  if (fx.on(F_PUNCH)) {
    std::vector<Segment> out; bool tight = false;
    for (auto& s : plan.timeline) {
      if (s.replay || s.hook) { out.push_back(s); continue; }
      int a = s.a;
      while (a < s.b) {
        int b = std::min(s.b, a + (int)(fps * (3.5 + 2.0 * ((a / 37) % 3) / 2.0)));
        if (s.b - b < (int)(1.5 * fps)) b = s.b;
        else if (in.ap) { int best = b; for (int k = b - (int)(0.8 * fps); k < std::min(s.b - 1, b + (int)(0.8 * fps)); k++) if (k > a + (int)fps && k < (int)in.ap->speech.size() && !in.ap->speech[k]) { best = k; break; } b = best; }
        Segment c = s; c.a = a; c.b = b; c.punch = tight ? 1.26f : 1.f; if (a != s.a) c.morphIn = 0; if (a != s.a) c.audioLead = 0;
        out.push_back(c); tight = !tight; a = b;
      }
    }
    plan.timeline = out;
  }
  // ---- Spec 27: seamless loop - end on the frame that matches the start
  if (fx.on(T_LOOP) && !plan.timeline.empty()) {
    const int lp = findLoopPoint(*in.p1, fps);
    while (!plan.timeline.empty() && plan.timeline.back().a >= lp) plan.timeline.pop_back();
    if (!plan.timeline.empty()) plan.timeline.back().b = std::min(plan.timeline.back().b, lp);
  }
  // ---- Spec 27 whip transitions and Spec 37 J/L cuts at clip boundaries
  for (size_t i = 0; i < plan.timeline.size(); i++) {
    Segment& s = plan.timeline[i];
    if (fx.on(T_WHIP) && i > 0 && !s.replay) { s.whipIn = 1; plan.timeline[i - 1].whipOut = 1; }
    if (fx.on(T_LJCUT) && i > 0 && !s.replay && !s.hook) {
      bool clipEdge = false; for (int cs : in.clipStarts) if (cs == s.a) clipEdge = true;
      if (clipEdge) s.audioLead = 0.4f;
    }
  }
  if (!edited && plan.timeline.size() == 1 && plan.timeline[0].a == 0 && plan.timeline[0].b == n && plan.timeline[0].punch == 1.f) plan.timeline.clear();
}

std::vector<OutFrame> buildOutputMap(const Plan& plan, const TimelineInput& in) {
  std::vector<OutFrame> out;
  const int n = in.n;
  std::vector<Segment> tl = plan.timeline;
  if (tl.empty()) { Segment s; s.a = 0; s.b = n; tl.push_back(s); }
  float prevPunch = 1.f; int whipSide = 1;
  for (size_t si = 0; si < tl.size(); si++) {
    const Segment& s = tl[si];
    const int firstOut = (int)out.size();
    double pos = s.a; int k = 0;
    while (pos < s.b - 1e-6) {
      OutFrame f; const double u = (pos - s.a) / std::max(1, s.b - s.a);
      const float sp = lerpf(s.speed0, s.speed1, (float)(u * u * (3 - 2 * u)));
      f.src = clampi((int)pos, 0, n - 1); f.frac = (float)(pos - (int)pos); f.speed = sp; f.seg = (int)si;
      f.zoom = lerpf(prevPunch, s.punch, sstep(0.f, 8.f, (float)k));
      f.flash = (uint8_t)(s.flash && k < 3); f.replay = s.replay; f.hook = s.hook; f.segStart = k == 0;
      out.push_back(f); k++; pos += sp;
    }
    prevPunch = s.punch;
    const int cnt = (int)out.size() - firstOut;
    for (int q = 0; q < cnt; q++) {
      OutFrame& f = out[firstOut + q];
      if (s.whipIn && q < 5) { f.whip = 1.f - (float)q / 5.f; f.whipDir = whipSide; }
      if (s.whipOut && q >= cnt - 5) { f.whip = std::max(f.whip, (float)(q - (cnt - 5) + 1) / 5.f); f.whipDir = -whipSide; }
      if (s.morphIn && q < 4) f.morph = 1.f - (float)q / 4.f;
    }
    if (s.whipOut) whipSide = -whipSide;
  }
  if (plan.fx.on(T_LOOP)) { const int N = (int)out.size(), L = std::min(15, N / 4); for (int q = 0; q < L; q++) out[N - L + q].loopFade = (float)(q + 1) / (L + 1); }
  return out;
}

Audio assembleAudio(const Audio& src, const std::vector<OutFrame>& map, const Plan& plan, double fps) {
  Audio out; out.sr = src.sr; out.ch = src.ch;
  const size_t Fmax = (size_t)(0.028 * src.sr + 2);   // longest crossfade Solver 15 can ask for
  const size_t total = (size_t)((double)map.size() / fps * src.sr);
  out.d.assign((total + Fmax + 8) * src.ch, 0.f);
  std::vector<Segment> tl = plan.timeline;
  if (tl.empty()) { Segment s; s.a = 0; s.b = plan.size(); tl.push_back(s); }
  size_t i = 0;
  while (i < map.size()) {
    size_t j = i; while (j < map.size() && map[j].seg == map[i].seg) j++;
    const Segment& s = tl[map[i].seg];
    const size_t pos = (size_t)((double)i / fps * src.sr), len = (size_t)((double)(j - i) / fps * src.sr);
    double avg = 0; for (size_t k = i; k < j; k++) avg += map[k].speed; avg /= (double)(j - i);
    Audio piece; piece.sr = src.sr; piece.ch = src.ch;
    size_t F = (size_t)(0.010 * src.sr);
    const double t0 = s.a / fps - s.audioLead, t1 = s.b / fps - s.audioLead;
    const size_t a0 = (size_t)std::max(0.0, t0 * src.sr), a1 = std::min(src.frames(), (size_t)std::max(0.0, t1 * src.sr) + (size_t)(F * avg) + 4);
    if (a1 > a0) piece.d.assign(src.d.begin() + a0 * src.ch, src.d.begin() + a1 * src.ch);
    if (std::fabs(avg - 1.0) > 1e-3) changeSpeed(piece, (float)avg);
    if (i > 0 && pos > 0) {   // Solver 15: crossfade length from the level and brightness jump across this splice (6..28 ms)
      const size_t W = (size_t)(0.020 * src.sr);
      auto stat = [&](const float* p, size_t n, int stride, float& rmsDb, float& flux) {
        double e = 0, d = 0, m = 0; for (size_t k = 0; k < n; k++) { const double v = p[k * stride]; e += v * v; m += std::fabs(v); if (k) d += std::fabs(v - p[(k - 1) * stride]); }
        rmsDb = 10.f * std::log10((float)(e / std::max<size_t>(1, n)) + 1e-10f); flux = (float)std::min(1.0, d / (2.0 * m + 1e-9));
      };
      float ra = -90, fa = 0, rb = -90, fb = 0;
      if (pos >= W && out.d.size() >= pos * out.ch) stat(&out.d[(pos - W) * out.ch], W, out.ch, ra, fa);
      if (piece.frames() >= W) stat(piece.d.data(), W, piece.ch, rb, fb);
      F = (size_t)(crossfadeMs(ra, rb, fa, fb) * 0.001 * src.sr);
    }
    const float gain = s.replay ? 0.5f : 1.f;
    for (size_t k = 0; k < len + F && k < piece.frames(); k++) {
      const size_t o = pos + k; if (o >= out.frames()) break;
      for (int c = 0; c < out.ch; c++) {
        float& d = out.d[o * out.ch + c]; const float v = piece.d[k * out.ch + c] * gain;
        if (k < F && i > 0) { const float r = (float)(k + 1) / (F + 1); d = d * std::sqrt(1.f - r) + v * std::sqrt(r); } else d += v;
      }
    }
    i = j;
  }
  out.d.resize(total * out.ch);
  // procedural foley on transitions / flashes / hook (Spec 30)
  if (plan.fx.on(A_FOLEY)) {
    for (size_t k = 0; k < map.size(); k++) {
      const double t = (double)k / fps;
      if (map[k].segStart && map[k].whip > 0.5f) addWhoosh(out, std::max(0.0, t - 0.12), 0.38, 0.35f, (uint32_t)k);
      if (map[k].flash && (k == 0 || !map[k - 1].flash)) addImpact(out, t, 0.7f, (uint32_t)k + 11);
    }
  }
  return out;
}

}  // namespace oc
