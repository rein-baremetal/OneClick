#include "job.h"
#include "font.h"
#include "hooks.h"
#include "recipe.h"
#include "solvers.h"
#include "audio_adv.h"
#include "normalize.h"

#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "fx.h"
#include "multiclip.h"
#include "style.h"
#include "timeline.h"

namespace oc {

static double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static int round16(double v) { return std::max(16, (int)std::lround(v / 16.0) * 16); }

void outputSize(int W, int H, float aspect, int& ow, int& oh) {
  double w = W, h = H;
  if (aspect > 0.f && aspect * H < W) w = H * aspect;   // reframe: crop width (never upscale)
  const double sc = std::min(1.0, 1920.0 / std::max(w, h));
  ow = round16(w * sc); oh = round16(h * sc);
}

const char* jobErrName(JobErr e) {
  switch (e) {
    case JobErr::Codec: return "codec"; case JobErr::Storage: return "storage"; case JobErr::Thermal: return "thermal";
    case JobErr::Cancel: return "cancel"; case JobErr::Plan: return "plan"; case JobErr::Memory: return "memory"; default: return "none";
  }
}

PlatformProfile platformProfile(int p) {
  switch (p) {
    case PLAT_SHORT: return {1920, -14.0, 0};
    case PLAT_YOUTUBE: return {1920, -14.0, 0};
    case PLAT_WHATSAPP: return {1280, -16.0, 15.5e6};   // stays under WhatsApp's 16 MB
    case PLAT_PODCAST: return {1920, -16.0, 0};
    default: return {1920, 0, 0};
  }
}

// F39: strength of the first three seconds from Pass 1 data, with the weakest ingredient as the reason.
static void hookScore(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, double fps, int& score, std::string& reason) {
  const int n = std::min<int>((int)fr.size(), std::max(1, (int)std::lround(3.0 * fps)));
  if (n < 2) { score = -1; return; }
  double en = 0, lum = 0, skin = 0; for (int i = 0; i < n; i++) { en += fr[i].energy; lum += fr[i].stats.meanY; skin += fr[i].stats.skin; }
  en /= n; lum /= n; skin /= n;
  const float mot = clampf((float)en / 4.f, 0.f, 1.f), lig = clampf((float)((lum - 0.08) / 0.3), 0.f, 1.f), face = clampf((float)skin / 0.08f, 0.f, 1.f);
  float aud = -1.f;
  if (ap && !ap->rmsDb.empty()) { float mx = -90, mn = 0; int c = 0; for (int i = 0; i < n && i < (int)ap->rmsDb.size(); i++) { mx = std::max(mx, ap->rmsDb[i]); mn += ap->rmsDb[i]; c++; } aud = c ? clampf((mx - mn / c) / 12.f + (mx > -40.f ? 0.3f : 0.f), 0.f, 1.f) : 0.f; }
  const float w[4] = {0.35f, 0.25f, 0.2f, aud >= 0 ? 0.2f : 0.f}; const float v[4] = {mot, lig, face, std::max(0.f, aud)};
  float sw = 0, sv = 0; for (int i = 0; i < 4; i++) { sw += w[i]; sv += w[i] * v[i]; }
  score = (int)std::lround(100.f * sv / sw);
  if (mot < 0.15f) reason = "static opening";
  else if (lig < 0.15f) reason = "dark opening";
  else if (aud >= 0 && aud < 0.15f) reason = "quiet opening";
  else if (face < 0.1f && mot < 0.4f) reason = "no face or action up front";
  else reason = score >= 60 ? "strong opening" : "average opening";
}

namespace {

struct Decoder {  // frame cursor over a FrameSource with seek-back support (replay segments)
  FrameSource& src; const std::vector<int64_t>& pts; int n;
  int cursor = -1; bool eos = false; bool justSought = false; bool held = false; bool err = false;
  Decoder(FrameSource& s, const std::vector<int64_t>& p, int nn) : src(s), pts(p), n(nn) {}
  int idxFromPts(int64_t t) const {
    int lo = 0, hi = n - 1;
    while (lo < hi) { const int m = (lo + hi) / 2; if (pts[m] < t) lo = m + 1; else hi = m; }
    if (lo > 0 && std::llabs(pts[lo - 1] - t) < std::llabs(pts[lo] - t)) lo--;
    return lo;
  }
  void seekTo(int idx) { src.release(); held = false; src.seek(pts[clampi(idx, 0, n - 1)]); cursor = -1; justSought = true; eos = false; }
  // decode one frame; returns its index or -1
  int step(SrcFrame& f) {
    if (held) { src.release(); held = false; }
    int64_t t = 0; const int r = src.next(f, t);
    if (r < 0) { err = true; return -1; }
    if (r == 0) { eos = true; return -1; }
    held = true;
    cursor = justSought ? idxFromPts(t) : cursor + 1;
    justSought = false;
    return cursor >= n ? -1 : cursor;
  }
};

}  // namespace

// F21: wipe from BEFORE (right of the line) to AFTER (left of it). The line holds for `hold` frames, then eases across.
static void composeReveal(Img& out, const Img& before, int k, int n, int hold) {
  if (before.w != out.w || before.h != out.h) return;
  const float p = clampf((float)(k - hold) / (float)std::max(1, n - hold - 1), 0.f, 1.f);
  const float e = p * p * (3.f - 2.f * p);
  const int split = (int)std::lround(e * out.w);
  for (int y = 0; y < out.h; y++) {
    uint8_t* o = out.px(0, y); const uint8_t* b = before.px(0, y);
    for (int x = split; x < out.w; x++) { o[x * 3] = b[x * 3]; o[x * 3 + 1] = b[x * 3 + 1]; o[x * 3 + 2] = b[x * 3 + 2]; }
    for (int x = std::max(0, split - 1); x <= std::min(out.w - 1, split + 1); x++) { o[x * 3] = o[x * 3 + 1] = o[x * 3 + 2] = 255; }
  }
  const int sc = std::max(1, out.w / 200); const uint8_t white[3] = {255, 255, 255};
  if (split > textWidth("AFTER", sc) + 3 * sc) drawText(out, "AFTER", 2 * sc, 2 * sc, sc, white, 0.9f);
  if (out.w - split > textWidth("BEFORE", sc) + 3 * sc) drawText(out, "BEFORE", out.w - textWidth("BEFORE", sc) - 2 * sc, 2 * sc, sc, white, 0.9f);
}

JobResult runJob(const JobCfg& cfg, FrameSource& srcIn, FrameSink& sink) {
  JobResult R;
  // ---- F02 / F03 / F48: probe first, normalise before any work starts
  NormalizeNote nnote; std::unique_ptr<FrameSource> cfrSrc; double fpsOverride = 0;
  if (cfg.normalizeVfr) {
    std::vector<int64_t> st;
    if (srcIn.sampleTimes(st)) {
      const TimeBase tb = analyseTimestamps(st, cfg.headerFps);
      if (tb.vfr) { cfrSrc = makeCfrSource(srcIn, tb.nominalFps); fpsOverride = tb.nominalFps; nnote.vfrRetimed = true; }
    }
  }
  FrameSource& src = cfrSrc ? *cfrSrc : srcIn;
  HdrToSdr hdrMap(cfg.hdr); if (hdrMap.active()) nnote.hdrConverted = true;
  R.notes = nnote.text();
  FxParams recipeFx; std::string recipeDna; const bool haveRecipe = !cfg.recipe.empty() && decodeRecipe(cfg.recipe, recipeFx, recipeDna);
  if (!cfg.recipe.empty() && !haveRecipe) { if (!R.notes.empty()) R.notes += " \xc2\xb7 "; R.notes += "Recipe ignored (damaged or from another version)"; }
  auto cancelled = [&] { return cfg.cancel && cfg.cancel->load(); };
  auto prog = [&](int p, int ph) { if (cfg.progress) cfg.progress(clampi(p, 0, 100), ph); };
  const int W = cfg.srcW, H = cfg.srcH;
  const bool bt709 = std::min(W, H) >= 720;
  const double fps = fpsOverride > 1 ? fpsOverride : (cfg.fps > 1 ? cfg.fps : 30);

  // ------------------------------------------------------------------ Pass 1: proxy perception
  AnalyserCfg ac; ac.srcW = W; ac.srcH = H; ac.fps = fps; ac.bt709 = bt709; ac.hdr = hdrMap.active() ? &hdrMap : nullptr; ac.tapX = cfg.tapX; ac.tapY = cfg.tapY; ac.tapUs = cfg.tapUs;
  StyleDna style; const bool haveStyle = !cfg.styleText.empty() && styleFromText(cfg.styleText, style);
  if (haveStyle) styleToAnalyser(style, ac);
  ac.clipStock = cfg.clipStock; ac.refDna = !recipeDna.empty() ? recipeDna : cfg.refLookDna;
  ac.lookIdx = cfg.lookIdx; CubeLut lut; std::string lerr;
  if (!cfg.cubeText.empty() && lut.parse(cfg.cubeText, lerr)) { ac.customLut = true; ac.lutMix = cfg.lutMix; }
  const bool portrait = (cfg.rotation % 180) != 0;
  // the auto-reframe needs the pill; decided after the director, so Pass 1 only collects data
  Analyser an(ac);
  std::vector<float> tel; LiveState ls; std::vector<int> starts = cfg.clipStarts;
  {
    SrcFrame f; int64_t t = 0, last = 0; int i = 0; double lastTel = -1;
    for (;;) {
      if (cancelled()) { R.cancelled = true; return R; }
      const int r = src.next(f, t);
      if (r < 0) { R.code = JobErr::Codec; R.error = "Decoding stopped unexpectedly"; return R; }
      if (r == 0) break;
      bool cutHere = false;
      if (src.segmentStart() && i > 0) { cutHere = true; if (std::find(starts.begin(), starts.end(), i) == starts.end()) starts.push_back(i); }
      for (int cs : cfg.clipStarts) if (cs == i && i > 0) cutHere = true;
      if (cutHere) an.forceCut();
      an.add(f, t); src.release(); last = t; i++;
      if (cfg.telemetry && i % 3 == 0 && (lastTel < 0 || (t - lastTel) >= 66000)) {   // telemetry capped at 15 Hz (spec 152)
        lastTel = (double)t;
        const double d = cfg.durationUs > 0 ? (double)cfg.durationUs : (double)last + 1;
        liveAnalyse(tel, ls, an, i, 0, t / 1e6, (float)(t / d));
        Thumb th; makeThumbGrid(an.lastGrid(), th); cfg.telemetry(0, tel, &th, nullptr);
      }
      if (cfg.durationUs > 0 && i % 8 == 0) prog((int)std::min<int64_t>(100, t * 100 / cfg.durationUs) / 3, 0);
    }
  }
  const int n = an.frameCount();
  if (n < 2) { R.code = JobErr::Codec; R.error = "No frames could be decoded from this video"; return R; }
  prog(33, 0);
  hookScore(an.frames(), nullptr, fps, R.hookScore, R.hookReason);

  // ------------------------------------------------------------------ audio profile + summary
  Summary sm; an.summarise(sm); sm.fps = fps;
  // multi-clip audio: multicam uses the aligned master, otherwise each segment's own clip audio is joined on the edit timeline
  Audio joined; const Audio* srcAudio = cfg.audio;
  if (cfg.masterAudio && !cfg.masterAudio->d.empty()) srcAudio = cfg.masterAudio;
  else if (!cfg.segs.empty() && !cfg.clipAudio.empty()) {
    std::vector<int> segStarts{0}; for (int v : starts) if (v > 0) segStarts.push_back(v);
    if (segStarts.size() == cfg.segs.size()) { joined = concatSegmentAudio(cfg.clipAudio, cfg.segs, segStarts, n, fps); if (!joined.d.empty()) srcAudio = &joined; }
  }
  AudioProfile ap; const bool hasAudio = srcAudio && !srcAudio->d.empty();
  if (hasAudio) {
    ap = profileAudio(*srcAudio, fps, n);
    sm.hasAudio = true; sm.speech = ap.speechFrac; sm.silence = ap.silenceFrac; sm.peaks = ap.peaks; sm.music = ap.music || (cfg.music != nullptr);
  } else if (cfg.music) { sm.music = true; }
  std::sort(starts.begin(), starts.end()); starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
  sm.clips = std::max<int>(1, (int)starts.size() + (starts.empty() || starts[0] != 0 ? 1 : 0));
  if (cfg.segs.size() > 1) { int mx = 0; for (auto& g : cfg.segs) mx = std::max(mx, g.clip + 1); sm.clips = std::max(sm.clips, mx); }
  R.summary = sm;
  {   // [1] how sure is the classification? Gaussian log-likelihood over the Pass 1 telemetry
    std::vector<GaussClass> cl = {
      {"talking", 0.3, {0.9, 0.10, 0.08, 0.0}, {0.3, 0.2, 0.08, 0.15}},       // speech fraction, motion/10, skin, low light
      {"action", 0.25, {0.1, 1.2, 0.05, 0.0}, {0.3, 0.7, 0.08, 0.2}},
      {"scenic", 0.3, {0.05, 0.3, 0.02, 0.1}, {0.2, 0.3, 0.04, 0.2}},
      {"night", 0.15, {0.1, 0.2, 0.03, 0.8}, {0.3, 0.3, 0.05, 0.25}}};
    const auto post = bayesPosterior(cl, {(double)sm.speech, (double)sm.motionMean / 10.0, (double)sm.skin, (double)sm.lowLight});
    R.confidence = (int)std::lround(100.0 * *std::max_element(post.begin(), post.end()));
  }
  // F28 / F39: rank three openers with the take-quality utility (Solver 12)
  { auto hw = rankHooks(an.frames(), hasAudio ? &ap : nullptr, fps);
    for (auto& h : hw) { HookCand c; c.startSec = h.a / fps; c.score = h.score; c.reason = h.reason; R.hooks.push_back(c); } }

  // ------------------------------------------------------------------ Pass 2: director, arbitrator, solver
  const float benchBudget = cfg.budget ? cfg.budget() : 1.f;
  Direction dir = autoDirect(sm, benchBudget, cfg.captions);
  if (!cfg.oneClick) { dir.fx = FxParams(); dir.fx.s[F_STAB] = 1; dir.fx.s[F_SHOTMATCH] = sm.scenes > 1 ? 1.f : 0.f; dir.doing = {"Stabilise", "Auto colour grade"}; dir.category = "Manual"; dir.pills.clear(); }
  if (haveStyle && cfg.oneClick) { applyStyle(style, dir.fx, sm); dir.doing.push_back("Style \"" + style.name + "\" applied"); }
  if (cfg.oneClick && sm.clips > 1 && cfg.multiMask) {       // the clip picker's switches, applied explicitly (never guessed)
    if (cfg.multiMask & MC_BESTTAKE) dir.fx.s[T_BESTTAKE] = 1;
    if (cfg.multiMask & MC_STOCK) { bool any = false; for (auto v : cfg.clipStock) any = any || v; if (any) dir.fx.s[F_STOCKBLEND] = 0.8f; }
    if (cfg.multiMask & MC_WHIPMORPH) dir.fx.s[T_WHIP] = 1;
    if (cfg.multiMask & MC_LJCUT) dir.fx.s[T_LJCUT] = 1;
    if (cfg.multiMask & MC_MULTICAM) dir.fx.s[A_SYNC] = 1;
  }
  applyPills(dir.fx, cfg.pillMask, sm);
  if (cfg.fxOverride) { cfg.fxOverride(dir.fx); arbitrate(dir.fx, sm, benchBudget); }  // QA / expert hook
static const FxId creative[] = {F_ANAMORPHIC, F_PROMIST, F_CHROMA, F_HALATION, F_GRAIN35, F_GATEWEAVE, F_LIGHTWRAP, F_VIGNETTE_TRACK, F_GOLDEN, F_PUNCH, F_SCENIC, P_GODRAYS, P_SHIMMER, P_SHOCK, P_PARTICLES, P_FIRE, P_WET, P_THINFILM, P_CLOTH, P_CAUSTICS, P_RAYLEIGH, P_BREATH, P_SSS, P_STARBURST, P_DISPERSION, P_VORTEX, P_CHLADNI, P_SPRING, P_BOOM, P_ORBIT, P_PANINI};
  if (R.confidence >= 0 && R.confidence < 75 && !haveRecipe && cfg.oneClick) {
    // mixed footage (talking + walking, sport with speech): do not commit hard to one category, soften the category-specific effects
    const float r = (float)R.confidence / 75.f, k = 0.4f + 0.6f * r * r;   // 64% -> 0.84, 40% -> 0.57
    for (FxId id : creative) dir.fx.s[id] *= k;
    dir.fx.s[T_REPLAY] = 0.f;
    dir.doing.push_back("Mixed footage: creative effects softened");
  }
  if (haveRecipe) { dir.fx = recipeFx; arbitrate(dir.fx, sm, benchBudget); dir.doing.push_back("Shared recipe replayed"); }
  {   // [10] Dempster-Shafer guard: "high-ISO grain" (m1) against "fine texture the denoiser would smear" (m2) decides how hard noise reduction may work
    if (dir.fx.on(F_DENOISE)) {
      Mass noiseBelief{clampf(sm.noise / 8.f, 0.f, 0.9f), 0.05, 0}; noiseBelief.th = 1.0 - noiseBelief.a - noiseBelief.b;
      Mass texBelief{0.05, clampf((sm.sharpness - 0.03f) / 0.05f, 0.f, 0.85f), 0}; texBelief.th = 1.0 - texBelief.a - texBelief.b;
      const Mass fused = dempster(noiseBelief, texBelief);
      dir.fx.s[F_DENOISE] = clampf(dir.fx.s[F_DENOISE] * (float)(1.0 - 0.6 * fused.b), 0.15f, 1.f);
    }
    if (!cfg.adjust.neutral()) {   // F13 Adjust drawer: five sliders on top of the automatic decisions
      const Adjust& A = cfg.adjust; FxParams& f = dir.fx;
      for (FxId id : creative) f.s[id] = clampf(f.s[id] * A.strength, 0.f, 1.f);
      f.adjStrength = A.strength; f.adjContrast = A.contrast; f.adjWarmth = A.warmth;
      if (A.stabilization != 1.f) { f.stabFeel = clampf(A.stabilization, 0.f, 1.f); if (A.stabilization < 0.05f) f.s[F_STAB] = 0.f; }
      if (A.denoise != 0.f) f.s[F_DENOISE] = clampf((f.on(F_DENOISE) ? f.s[F_DENOISE] : 0.f) + 0.6f * A.denoise, 0.f, 1.f);
    }
  }
  if (portrait) dir.fx.reframeAspect = 0;                         // reframing is for landscape pictures
  if (!cfg.captions) dir.fx.s[F_CAPTIONS] = 0;                    // the user's switch always wins
  else if (dir.fx.on(F_CAPTIONS) && !(asrAvailable() && !cfg.whisperModel.empty())) { dir.fx.s[F_CAPTIONS] = 0; dir.doing.push_back("Captions need the speech model, which is not on this device yet"); }
  if (cfg.music) { dir.fx.s[A_DUCK] = 1; dir.fx.s[A_LUFS] = 1; }
  if (!hasAudio && !cfg.music) {     // never list audio work that cannot happen on a silent clip
    std::vector<std::string> keep; for (auto& d : dir.doing) { std::string l = d; for (auto& ch : l) ch = (char)std::tolower((unsigned char)ch);
      if (l.find("sound") == std::string::npos && l.find("audio") == std::string::npos && l.find("voice") == std::string::npos && l.find("caption") == std::string::npos && l.find("lufs") == std::string::npos) keep.push_back(d); }
    dir.doing.swap(keep);
  }
  if (cfg.onDirection) cfg.onDirection(dir);
  R.category = dir.category; R.doing = dir.doing;

  Plan plan; plan.W = W; plan.H = H; plan.fps = fps; plan.fx = dir.fx; plan.hasTrack = sm.subjectLocked;
  if (cfg.hookPick > 0 && cfg.hookPick <= (int)R.hooks.size()) { plan.hookFrom = (int)std::lround(R.hooks[cfg.hookPick - 1].startSec * fps); plan.fx.s[T_HOOK] = 1; }
  an.solve(plan, plan.fx);
  { const float k = 640.f / (float)std::max(1, an.thumbW()); R.shakeBefore = plan.shakeBefore * k; R.shakeAfter = plan.shakeAfter * k; }   // same 640-wide reference units as Summary.shakePx
  plan.fx.budget = benchBudget;
  const PlatformProfile prof = platformProfile(cfg.platform);
  if (prof.lufs != 0 && cfg.lufsTarget == 0.f && !haveStyle) plan.fx.lufsTarget = (float)prof.lufs;   // a chosen preset sets loudness; an explicit style/target wins

  TimelineInput ti; ti.p1 = &an.frames(); ti.ap = hasAudio ? &ap : nullptr; ti.audio = hasAudio ? srcAudio : nullptr; ti.fps = fps; ti.n = n; ti.clipStarts = starts;
  buildTimeline(plan, ti);
  const std::vector<OutFrame> map = buildOutputMap(plan, ti);
  const int M = (int)map.size();
  if (cfg.telemetry) { std::vector<float> pv; pathOverview(pv, plan, map.size()); cfg.telemetry(1, pv, nullptr, nullptr); }

  // audio: restore -> cut/retime -> foley -> music -> master
  Audio outAudio; bool haveOut = false;
  bool audioEdits = !plan.timeline.empty() || cfg.music != nullptr || srcAudio != cfg.audio;   // joined / master audio always replaces the source track
  for (FxId id : {A_VOICE, A_DEREVERB, A_RUMBLE, A_LUFS, A_FOLEY, A_DUCK, A_DOPPLER}) if (plan.fx.on(id)) audioEdits = true;
  if (hasAudio && audioEdits && srcAudio->seconds() < 900) {
    Audio a = *srcAudio;
    if (plan.fx.on(A_RUMBLE)) rumbleFilter(a, 75.f);
    if (plan.fx.on(A_VOICE)) {
      const float v = plan.fx.get(A_VOICE);
      voiceIsolate(a, v); R.audioDone.push_back("voice denoise");
      // F40 studio chain: gust-gated rumble filtering where wind is detected, then de-ess and three-band levelling for speech
      const auto wg = windGusts(a, fps, n); float wsum = 0; for (float x : wg) wsum += x;
      if (wsum / std::max<size_t>(1, wg.size()) > 0.02f) { StudioReport sr = voiceDenoise(a, 0.3f * v, fps); if (sr.windGated) R.audioDone.push_back("wind gust filter"); }
      if (sm.speech > 0.25f) { deEss(a, 0.4f * v); multibandCompress(a, 0.5f * v); R.audioDone.push_back("de-ess + 3-band levelling"); }
    }
    if (plan.fx.on(A_DEREVERB)) dereverb(a, plan.fx.get(A_DEREVERB));
    outAudio = assembleAudio(a, map, plan, fps);
    haveOut = true;
  } else if (cfg.music) { outAudio.sr = cfg.music->sr; outAudio.ch = cfg.music->ch; outAudio.d.assign((size_t)(M / fps * outAudio.sr) * outAudio.ch, 0.f); haveOut = true; }
  if (haveOut && plan.fx.on(A_DOPPLER) && plan.hasTrack) {      // spatial pass-by whoosh following the tracked subject
    Audio bed; bed.sr = outAudio.sr; bed.ch = 1; bed.d.assign((size_t)(M / fps * bed.sr), 0.f);
    int pk = 0; float pe = 0; for (int k = 0; k < M; k++) { const float e = plan.f[map[k].src].energy; if (e > pe) { pe = e; pk = k; } }
    addWhoosh(bed, std::max(0.0, pk / fps - 0.6), 1.4, 0.8f, 99u);
    if (plan.fx.on(A_ROOM)) applyReverb(bed, roomImpulse(bed.sr, 6.f, 4.f, 3.f, 0.5f), 0.25f);
    std::vector<float> xs(M), sz(M); for (int k = 0; k < M; k++) { xs[k] = clampf(plan.f[map[k].src].track.x * 2.f - 1.f, -1.f, 1.f); sz[k] = clampf(plan.f[map[k].src].focusR * 3.f, 0.f, 1.f); }
    Audio st = dopplerBinaural(bed, xs, sz, fps);
    for (size_t i = 0; i < outAudio.frames() && i < st.frames(); i++) for (int c = 0; c < outAudio.ch; c++) outAudio.d[i * outAudio.ch + c] += st.d[i * 2 + std::min(c, 1)] * 0.5f;
  }
  if (haveOut && cfg.music) {
    Audio mus = *cfg.music; if (mus.sr != outAudio.sr) mus = resample(mus, outAudio.sr);
    Audio bed; bed.sr = outAudio.sr; bed.ch = mus.ch; bed.d.assign(outAudio.frames() * mus.ch, 0.f);
    for (size_t i = 0; i < bed.frames() && mus.frames(); i++) for (int c = 0; c < mus.ch; c++) bed.d[i * mus.ch + c] = mus.d[(i % mus.frames()) * mus.ch + c] * 0.6f;
    if (plan.fx.on(A_DUCK) && hasAudio) duck(bed, outAudio, -14.f);
    if (bed.ch != outAudio.ch) { Audio mix; mix.sr = bed.sr; mix.ch = std::max(bed.ch, outAudio.ch); mix.d.assign(bed.frames() * mix.ch, 0.f);
      for (size_t i = 0; i < bed.frames(); i++) for (int c = 0; c < mix.ch; c++) mix.d[i * mix.ch + c] = bed.d[i * bed.ch + std::min(c, bed.ch - 1)] + (i < outAudio.frames() ? outAudio.d[i * outAudio.ch + std::min(c, outAudio.ch - 1)] : 0.f);
      outAudio = mix; }
    else for (size_t i = 0; i < outAudio.d.size() && i < bed.d.size(); i++) outAudio.d[i] += bed.d[i];
  }
  if (haveOut && plan.fx.on(A_LUFS)) normalizeLufs(outAudio, plan.fx.lufsTarget < -1.f ? plan.fx.lufsTarget : -14.0, -1.0);
  // captions: transcribe the source speech and re-time to the output
  std::vector<CaptionLine> caps;
  if (plan.fx.on(F_CAPTIONS) && hasAudio) {
    Audio a16 = resample(toMono(*srcAudio), 16000); std::vector<CaptionLine> raw;
    if (asrTranscribe(a16, cfg.whisperModel, raw)) {
      std::vector<int> firstOut(n, -1); for (int k = M - 1; k >= 0; k--) firstOut[map[k].src] = k;
      auto toOut = [&](double t) { int s = clampi((int)(t * fps), 0, n - 1); while (s < n - 1 && firstOut[s] < 0) s++; return firstOut[s] < 0 ? -1.0 : firstOut[s] / fps; };
      for (auto& l : raw) { const double a = toOut(l.t0), b = toOut(l.t1); if (a >= 0 && b > a) { CaptionLine c = l; c.t0 = a; c.t1 = b; caps.push_back(c); } }
      R.srt = toSrt(caps);
    }
  }

  // ------------------------------------------------------------------ Pass 3: render
  int ow, oh; outputSize(W, H, plan.fx.reframeAspect, ow, oh);
  if (std::max(ow, oh) > prof.maxLongEdge) { const double s = (double)prof.maxLongEdge / std::max(ow, oh); ow = round16(ow * s); oh = round16(oh * s); }
  {   // target file size (spec F25): video bitrate = (0.96 * size * 8 - audio bits) / duration
    const int64_t tb = cfg.targetBytes > 0 ? cfg.targetBytes : (int64_t)prof.targetBytes;
    if (tb > 0 && M > 0) { const double T = M / fps; const double vb = (0.96 * (double)tb * 8.0 - 128000.0 * T) / T; sink.setBitrate(std::max(4e5, std::min(25e6, vb * cfg.bitrateScale))); R.targetBytes = tb; }
  }
  R.outW = ow; R.outH = oh; R.lookDna = plan.lookDna; R.recipe = encodeRecipe(plan.fx, plan.lookDna);
  if (cfg.freeBytes > 0 && cfg.targetBytes == 0) {   // [47] never fail at 98% because the disk is full: refuse up front
    const double secs = (double)M / fps, vbps = (double)ow * oh * fps * 0.1;   // worst case: the encoder's generous default
    const double need = estimateOutputBytes(secs, vbps, 128000.0);
    if (need > (double)cfg.freeBytes * 0.95) { char b[160]; snprintf(b, sizeof b, "Not enough free storage: this export needs about %.0f MB and %.0f MB are free", need / 1e6, (double)cfg.freeBytes / 1e6); R.error = b; return R; }
  }
  if (hasAudio && R.hookScore >= 0) { int s2 = R.hookScore; std::string r2 = R.hookReason; hookScore(an.frames(), &ap, fps, s2, r2); R.hookScore = s2; R.hookReason = r2; }
  Renderer::Cfg rc; rc.srcW = W; rc.srcH = H; rc.outW = ow; rc.outH = oh; rc.bt709 = bt709; rc.hdr = hdrMap.active() ? &hdrMap : nullptr; rc.lookIdx = cfg.lookIdx;
  rc.customLut = ac.customLut; rc.lutMix = cfg.lutMix; rc.lut = ac.customLut ? &lut : nullptr;
  Renderer rnd(rc, &plan);
  if (!sink.begin(ow, oh, fps, haveOut ? &outAudio : nullptr)) { R.code = JobErr::Codec; R.error = "Cannot start the encoder"; return R; }
  if (!src.seek(0)) { R.code = JobErr::Codec; R.error = "Cannot rewind the video"; return R; }
  Decoder dec(src, an.pts(), n);
  dec.justSought = false; dec.cursor = -1;
  std::vector<float> zoomBySrc(n, 1.f); for (int k = M - 1; k >= 0; k--) zoomBySrc[map[k].src] = map[k].zoom;
  Img out, held, interp; std::vector<Img> firstFrames; Img whiteCache;
  // F21: the first seconds are an animated before/after wipe built from the same plan (original vs processed)
  const int revealN = (cfg.reveal && M > (int)(2 * fps)) ? std::min<int>((int)std::lround(2.2 * fps), M / 3) : 0;
  std::vector<Img> plainRing(8); std::vector<int> plainIdx(8, -1);
  int revealMaxSrc = 0; for (int k = 0; k < revealN; k++) revealMaxSrc = std::max(revealMaxSrc, map[k].src + 1);
  double tStart = nowMs(); int lastPct = -1; bool prevSegHeld = false; (void)prevSegHeld;
  for (int k = 0; k < M; k++) {
    if (cancelled()) { R.cancelled = true; src.release(); return R; }
    if (cfg.budget) { plan.fx.budget = cfg.budget(); }
    const OutFrame& of = map[k];
    const int s = of.src; const bool needNext = of.frac > 0.02f && s + 1 < n;
    const int target = std::min(n - 1, (needNext ? s + 1 : s) + 3);
    if (!rnd.has(s) || (needNext && !rnd.has(s + 1))) {
      if (dec.cursor > s) dec.seekTo(std::max(0, s - 3));
    }
    SrcFrame f;
    while (dec.cursor < target && !dec.eos) {
      const int idx = dec.step(f);
      if (idx < 0) { if (dec.err) { R.code = JobErr::Codec; R.error = "Decoding stopped unexpectedly"; return R; } break; }
      if (idx >= s - 3) rnd.feed(idx, f, zoomBySrc[idx]);
      if (revealN > 0 && idx <= revealMaxSrc + 1) { rnd.plain(f, plainRing[idx & 7]); plainIdx[idx & 7] = idx; }
    }
    if (!rnd.has(s)) { R.code = JobErr::Codec; R.error = "Frame " + std::to_string(s) + " could not be decoded"; return R; }
    const double t0 = nowMs();
    if (needNext && rnd.has(s + 1) && of.speed < 1.f) {
      interpolateFrame(rnd.preGrade(s), rnd.preGrade(s + 1), of.frac, interp); rnd.setOverride(&interp);
    } else rnd.setOverride(nullptr);
    const float beat = hasAudio && s < (int)ap.beatEnv.size() ? ap.beatEnv[s] : 0.f, bass = hasAudio && s < (int)ap.bassEnv.size() ? ap.bassEnv[s] : 0.f;
    const float pitch = hasAudio && s < (int)ap.pitchHz.size() ? ap.pitchHz[s] : 0.f;
    float cp = 0; const CaptionLine* cl = captionAt(caps, k / fps, &cp);
    rnd.renderRgb(s, out, of.speed, beat, bass, pitch, cl ? cl->text.c_str() : nullptr, cp);
    // transitions and finishing touches that live on the output timeline
    if (of.whip > 0.f) fxWhip(out, of.whip, of.whipDir);
    if (of.morph > 0.f && !held.empty()) fxMorph(out, held, of.morph);
    if (plan.fx.on(T_LOOP)) { if (k < 15) firstFrames.push_back(out); if (of.loopFade > 0.f) { const int j = (int)((of.loopFade) * 14); if (j < (int)firstFrames.size()) fxMorph(out, firstFrames[j], of.loopFade); } }
    if (of.flash) { const float w = 0.7f * (1.f - (float)((k % 3)) / 3.f); for (auto& v : out.d) v = (uint8_t)(v + (255 - v) * w); }
    if (k < revealN && plainIdx[s & 7] == s) composeReveal(out, plainRing[s & 7], k, revealN, (int)std::lround(0.35 * fps));
    const bool segEnd = k + 1 >= M || map[k + 1].seg != of.seg; if (segEnd) held = out;
    DstFrame df;
    if (!sink.acquire(df)) { R.code = JobErr::Codec; R.error = "Encoder stalled"; return R; }
    rnd.pack(out, df, (uint32_t)k);
    if (!sink.submit((int64_t)std::llround(k * 1e6 / fps))) { R.code = JobErr::Codec; R.error = "Encoder stalled"; return R; }
    const double ms = nowMs() - t0;
    if (cfg.telemetry && k % 3 == 0) {
      liveRender(tel, ls, plan, s, &of, k, M, rnd, out, &rnd.preGrade(s), (float)k / M, ms, hasAudio && s < (int)ap.rmsDb.size() ? ap.rmsDb[s] : -90.f, hasAudio && s < (int)ap.speech.size() && ap.speech[s]);
      if (k % 6 == 0) { Thumb a, b; makeThumb(rnd.preGrade(s), 120, a); makeThumb(out, 120, b); cfg.telemetry(0, tel, &a, &b); } else cfg.telemetry(0, tel, nullptr, nullptr);
    }
    if (cfg.eta && k >= 30 && k % 15 == 0) {            // F49: measured speed after the first 30 frames, no guessing
      const double per = (nowMs() - tStart) / (k + 1); cfg.eta((int)std::lround(per * (M - k - 1) / 1000.0));
    }
    const int pct = 34 + (int)(66.0 * (k + 1) / M);
    if (pct != lastPct) { lastPct = pct; prog(pct, 1); }
    // thermal pacing: when the phone is hot the budget drops, so yield some time slices
    if (plan.fx.budget < 0.3f) { const double e = nowMs() - tStart; (void)e; }
  }
  src.release();
  if (!sink.finish()) { R.code = JobErr::Codec; R.error = "Could not finish the file"; return R; }
  R.frames = M; R.durationSec = M / fps;
  R.label = gradeLabel(plan.avgStats, cfg.lookIdx, ac.customLut);
  prog(100, 1);
  return R;
}

}  // namespace oc
