// Real-footage test: any video file -> ffmpeg pipe (I420) -> runJob (Pass 1/2/3) -> ffmpeg encoder -> out.mp4.
// Replaces the old synthetic-clip drivers. The source emulates MediaCodec exactly: sequential decode, seek() to a
// time (a new ffmpeg process starts there), frames valid until the next call, O(1) memory whatever the length.
//
//   realtest <clip> [more clips...] -o out.mp4 [--long 1280] [--frames N] [--pills 0,4] [--noclick]
//            [--captions 0|1] [--music file] [--fx NAME=1,NAME=0.5] [--style ref.ocstyle]
//   Several clips are joined by the multi-clip source (the same code the phone uses).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>

#include "../../app/src/main/cpp/job.h"
#ifdef HAVE_MULTI
#include "../../app/src/main/cpp/multiclip.h"
#include "../../app/src/main/cpp/style.h"
#endif

using namespace oc;

static std::string sh(const std::string& cmd) {
  std::string out; FILE* p = popen(cmd.c_str(), "r"); if (!p) return out;
  char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, p)) > 0) out.append(b, n); pclose(p); return out;
}


// FX names parsed from engine_types.h at build time would be nicer; the generated Tel.kt table is the single list, so use the same text.
static std::string fxName(int i) {
  static const char* N[] = {"F_STAB","F_SHOTMATCH","F_DEFLICKER","F_JELLO","F_DENOISE","F_SUPERRES","F_DEHAZE","F_HEATHAZE","F_CLARITY_SUBJECT","F_MBLUR","F_RACK","F_SPLIT","F_TILT","F_ANAMORPHIC","F_PROMIST","F_CHROMA","F_HALATION","F_GRAIN35","F_GATEWEAVE","F_LIGHTWRAP","F_SKIN","F_VIGNETTE_TRACK","F_DRONE","F_DOLLY","F_DAYNIGHT","F_GOLDEN","F_ERASER","F_PIN","F_STOCKBLEND","F_TRACER","F_HIGHLIGHT","F_KENBURNS","F_REFRAME","F_PUNCH","F_SAFEZONE","F_CAPTIONS","F_COMPRESS","F_SCENIC","P_GODRAYS","P_SHIMMER","P_SHOCK","P_PARTICLES","P_FIRE","P_WET","P_THINFILM","P_CLOTH","P_CAUSTICS","P_RAYLEIGH","P_BREATH","P_SSS","P_STARBURST","P_DISPERSION","P_VORTEX","P_CHLADNI","P_SPRING","P_BOOM","P_ORBIT","P_PANINI","T_TRIM","T_BESTTAKE","T_RAMP","T_HOOK","T_REPLAY","T_WHIP","T_LOOP","T_LJCUT","T_BEATCUT","A_VOICE","A_DEREVERB","A_LUFS","A_FOLEY","A_DUCK","A_SYNC","A_DOPPLER","A_ROOM","A_RUMBLE"};
  return i >= 0 && i < (int)(sizeof N / sizeof *N) ? N[i] : "";
}

struct Probe { int w = 0, h = 0; double fps = 30, dur = 0; bool audio = false; int arate = 0; };
static Probe probe(const std::string& f) {
  Probe P;
  std::string o = sh("ffprobe -v error -select_streams v:0 -show_entries stream=width,height,r_frame_rate,duration -of default=nw=1 '" + f + "'");
  std::istringstream in(o); std::string l;
  while (std::getline(in, l)) {
    if (l.rfind("width=", 0) == 0) P.w = atoi(l.c_str() + 6);
    else if (l.rfind("height=", 0) == 0) P.h = atoi(l.c_str() + 7);
    else if (l.rfind("duration=", 0) == 0) P.dur = atof(l.c_str() + 9);
    else if (l.rfind("r_frame_rate=", 0) == 0) { double a = 0, b = 1; if (sscanf(l.c_str() + 13, "%lf/%lf", &a, &b) == 2 && b > 0) P.fps = a / b; }
  }
  P.audio = !sh("ffprobe -v error -select_streams a:0 -show_entries stream=sample_rate -of csv=p=0 '" + f + "'").empty();
  return P;
}

// One real file as a FrameSource (scaled so the long edge <= longEdge, like a phone proxy decode).
struct FfmpegSrc : FrameSource {
  std::string file; int W = 0, H = 0; double fps = 30; int maxFrames = 1 << 30;
  FILE* p = nullptr; int pos = 0; std::vector<uint8_t> buf; int seeks = 0;
  ~FfmpegSrc() override { closep(); }
  void closep() { if (p) { pclose(p); p = nullptr; } }
  void openAt(int idx) {
    closep();
    char c[1024];
    snprintf(c, sizeof c, "ffmpeg -v error -ss %.6f -i '%s' -vf scale=%d:%d:flags=bicubic -pix_fmt yuv420p -f rawvideo - 2>/dev/null", idx / fps, file.c_str(), W, H);
    p = popen(c, "r"); pos = idx; buf.resize((size_t)W * H * 3 / 2);
  }
  int next(SrcFrame& f, int64_t& t) override {
    if (!p) openAt(0);
    if (pos >= maxFrames) return 0;
    if (fread(buf.data(), 1, buf.size(), p) != buf.size()) return 0;
    const uint8_t* b = buf.data(); f.w = W; f.h = H;
    f.y = {b, W, 1}; f.u = {b + (size_t)W * H, W / 2, 1}; f.v = {b + (size_t)W * H * 5 / 4, W / 2, 1};
    t = (int64_t)std::llround(pos * 1e6 / fps); pos++; return 1;
  }
  bool seek(int64_t us) override { seeks++; openAt((int)std::llround(us * fps / 1e6)); return true; }
};

// Simulated variable-frame-rate phone clip: some frames are missing (screen-recorder style), timestamps are the real ones.
struct VfrSrc : FrameSource {
  FfmpegSrc& in; explicit VfrSrc(FfmpegSrc& i) : in(i) {}
  static bool dropped(long long idx) { return idx % 5 == 2 || idx % 11 == 7; }
  bool segmentStart() const override { return false; }
  int next(SrcFrame& f, int64_t& t) override {
    for (;;) { const int r = in.next(f, t); if (r != 1) return r; if (!dropped((long long)std::llround(t * in.fps / 1e6))) return 1; }
  }
  void release() override { in.release(); }
  bool seek(int64_t us) override { return in.seek(us); }
  bool sampleTimes(std::vector<int64_t>& o) override { o.clear(); for (int i = 0; i < in.maxFrames; i++) if (!dropped(i)) o.push_back((int64_t)std::llround(i * 1e6 / in.fps)); return true; }
};

struct PipeSink : FrameSink {
  std::string out; FILE* p = nullptr; int w = 0, h = 0; std::vector<uint8_t> buf; long long n = 0; Audio a; bool hasA = false; std::string audioFile;
  double bps = 0;
  void setBitrate(double b) override { bps = b; }
  bool begin(int W, int H, double fps, const Audio* au) override {
    w = W; h = H; buf.resize((size_t)W * H * 3 / 2);
    if (au) { a = *au; hasA = true; }
    char c[1024]; snprintf(c, sizeof c, "ffmpeg -v error -y -f rawvideo -pix_fmt yuv420p -s %dx%d -r %.5f -i - -c:v libx264 -preset veryfast %s -pix_fmt yuv420p '%s.v.mp4'", W, H, fps, bps > 0 ? ("-b:v " + std::to_string((long long)bps)).c_str() : "-crf 17", out.c_str());
    p = popen(c, "w"); return p != nullptr;
  }
  bool acquire(DstFrame& d) override { d.w = w; d.h = h; d.y = buf.data(); d.yStride = w; d.u = buf.data() + (size_t)w * h; d.v = d.u + (size_t)(w / 2) * (h / 2); d.cRowStride = w / 2; d.cPixStride = 1; return true; }
  bool submit(int64_t) override { fwrite(buf.data(), 1, buf.size(), p); n++; return true; }
  bool finish() override {
    pclose(p); p = nullptr;
    if (hasA) {
      FILE* f = fopen((out + ".a.f32").c_str(), "wb"); fwrite(a.d.data(), 4, a.d.size(), f); fclose(f);
      char c[1024]; snprintf(c, sizeof c, "ffmpeg -v error -y -i '%s.v.mp4' -f f32le -ar %d -ac %d -i '%s.a.f32' -c:v copy -c:a aac -b:a 192k -shortest '%s'", out.c_str(), a.sr, a.ch, out.c_str(), out.c_str());
      return system(c) == 0;
    }
    char c[1024]; snprintf(c, sizeof c, "mv '%s.v.mp4' '%s'", out.c_str(), out.c_str()); return system(c) == 0;
  }
};

static bool loadAudio(const std::string& f, Audio& a, int sr = 48000) {
  char c[1024]; snprintf(c, sizeof c, "ffmpeg -v error -i '%s' -vn -f f32le -ac 1 -ar %d - 2>/dev/null", f.c_str(), sr);
  FILE* p = popen(c, "r"); if (!p) return false;
  a.sr = sr; a.ch = 1; a.d.clear(); float tmp[4096]; size_t n;
  while ((n = fread(tmp, 4, 4096, p)) > 0) a.d.insert(a.d.end(), tmp, tmp + n);
  pclose(p); return !a.d.empty();
}

int main(int argc, char** argv) {
  std::vector<std::string> clips; std::string out = "out.mp4", music, fxs, styleFile; int longEdge = 1280, maxFrames = 1 << 30; unsigned pills = 0; bool oneClick = true; int captions = 0; bool multicam = false; std::vector<int> stockIdx; unsigned mcMask = 0; std::string extractOut; int platform = 0; bool showEta = false; float tapX = -1, tapY = -1, tapSec = 0; bool reveal = false, vfr = false; int hookPick = 0; float otAmt = -1.f;
  for (int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
    if (a == "-o") out = val(); else if (a == "--long") longEdge = atoi(val().c_str()); else if (a == "--frames") maxFrames = atoi(val().c_str());
    else if (a == "--pills") { std::stringstream s(val()); std::string t; while (std::getline(s, t, ',')) pills |= 1u << atoi(t.c_str()); }
    else if (a == "--noclick") oneClick = false; else if (a == "--captions") captions = atoi(val().c_str()); else if (a == "--music") music = val();
    else if (a == "--fx") fxs = val(); else if (a == "--style") styleFile = val(); else if (a == "--multicam") multicam = true; else if (a == "--mask") mcMask = (unsigned)atoi(val().c_str()); else if (a == "--stock") { std::stringstream q(val()); std::string t; while (std::getline(q, t, ',')) stockIdx.push_back(atoi(t.c_str())); } else if (a == "--extract") extractOut = val(); else if (a == "--platform") platform = atoi(val().c_str()); else if (a == "--eta") showEta = true; else if (a == "--reveal") reveal = true; else if (a == "--vfr") vfr = true; else if (a == "--ot") otAmt = (float)atof(val().c_str()); else if (a == "--hook") hookPick = atoi(val().c_str()); else if (a == "--tap") { sscanf(val().c_str(), "%f,%f,%f", &tapX, &tapY, &tapSec); }
    else clips.push_back(a);
  }
  if (clips.empty()) { fprintf(stderr, "usage: realtest clip.mp4 [clip2.mp4 ...] -o out.mp4 [--long 1280] [--frames N] [--pills ids] [--fx NAME=v,..]\n"); return 2; }

  // probe + build the sources
  std::vector<std::unique_ptr<FfmpegSrc>> srcs; std::vector<Probe> pr; double fps0 = 0;
  for (auto& c : clips) {
    Probe P = probe(c); if (P.w <= 0) { fprintf(stderr, "cannot read %s\n", c.c_str()); return 1; }
    auto s = std::make_unique<FfmpegSrc>(); s->file = c; s->fps = P.fps;
    const double sc = std::min(1.0, (double)longEdge / std::max(P.w, P.h)); s->W = ((int)std::lround(P.w * sc) / 2) * 2; s->H = ((int)std::lround(P.h * sc) / 2) * 2;
    s->maxFrames = std::min(maxFrames, (int)std::floor(P.dur * P.fps + 0.5)); if (!fps0) fps0 = P.fps;
    pr.push_back(P); srcs.push_back(std::move(s));
  }
#ifdef HAVE_MULTI
  if (!extractOut.empty()) {   // style cloner: Pass 1 over the reference clip only -> .ocstyle
    StyleDna sd; std::string err; Audio ra; const bool ha = pr[0].audio && loadAudio(clips[0], ra);
    if (!extractStyle(*srcs[0], srcs[0]->W, srcs[0]->H, pr[0].fps, ha ? &ra : nullptr, sd, err)) { printf("ERROR: %s\n", err.c_str()); return 1; }
    sd.name = clips[0].substr(clips[0].find_last_of('/') + 1); std::ofstream(extractOut) << styleToText(sd); printf("%s", styleToText(sd).c_str()); return 0;
  }
#endif
  JobCfg cfg; PipeSink sink; sink.out = out; JobResult r; FrameSource* src = nullptr;
#ifdef HAVE_MULTI
  std::unique_ptr<MultiClipSource> multi; std::vector<Audio> clipAudio(clips.size());
#endif
  std::unique_ptr<VfrSrc> vfrSrc;
  if (srcs.size() == 1) {
    src = srcs[0].get(); if (vfr) { vfrSrc = std::make_unique<VfrSrc>(*srcs[0]); src = vfrSrc.get(); }
    cfg.srcW = srcs[0]->W; cfg.srcH = srcs[0]->H; cfg.fps = pr[0].fps; cfg.durationUs = (int64_t)(srcs[0]->maxFrames * 1e6 / pr[0].fps);
  }
#ifdef HAVE_MULTI
  else {
    std::vector<ClipDesc> cd;
    for (size_t i = 0; i < srcs.size(); i++) { ClipDesc d; d.src = srcs[i].get(); d.w = srcs[i]->W; d.h = srcs[i]->H; d.fps = pr[i].fps; d.durationUs = (int64_t)(srcs[i]->maxFrames * 1e6 / d.fps); cd.push_back(d); }
    multi = std::make_unique<MultiClipSource>(cd, std::vector<ClipSeg>{}, 0, 0, 0); src = multi.get();
    cfg.srcW = multi->width(); cfg.srcH = multi->height(); cfg.fps = multi->fps(); cfg.durationUs = multi->durationUs();
    for (auto& g : multi->segments()) cfg.segs.push_back(g);
    cfg.clipStock.assign(clips.size(), 0); for (int k : stockIdx) if (k >= 0 && k < (int)clips.size()) cfg.clipStock[k] = 1;
    cfg.multiMask = mcMask;
  }
#endif
  Audio au; if (srcs.size() == 1 && pr[0].audio && loadAudio(clips[0], au)) cfg.audio = &au;
  Audio mus; if (!music.empty() && loadAudio(music, mus)) cfg.music = &mus;
  cfg.reveal = reveal; cfg.hookPick = hookPick; cfg.platform = platform; if (showEta) cfg.eta = [](int s) { fprintf(stderr, "eta %d s\n", s); };
  cfg.tapX = tapX; cfg.tapY = tapY; cfg.tapUs = (int64_t)(tapSec * 1e6);
  cfg.pillMask = pills; cfg.oneClick = oneClick; cfg.budget = [] { return 1.f; };
#ifdef HAVE_MULTI
  cfg.captions = captions != 0;
  if (!styleFile.empty()) { std::ifstream f(styleFile); std::stringstream ss; ss << f.rdbuf(); cfg.styleText = ss.str(); }
#endif
  if (!fxs.empty()) {
    std::map<std::string, float> ov; std::stringstream s(fxs); std::string t;
    while (std::getline(s, t, ',')) { auto e = t.find('='); if (e != std::string::npos) ov[t.substr(0, e)] = (float)atof(t.c_str() + e + 1); }
    cfg.fxOverride = [ov](FxParams& f) { for (auto& kv : ov) { int id = -1; for (int q = 0; q < FX_COUNT; q++) if (fxName(q) == kv.first) id = q; if (id >= 0) f.s[id] = kv.second; else fprintf(stderr, "unknown fx %s\n", kv.first.c_str()); } };
  }
  if (otAmt >= 0.f) { auto prev = cfg.fxOverride; cfg.fxOverride = [prev, otAmt](FxParams& f) { if (prev) prev(f); f.otMatch = otAmt; }; }
  Direction dd; int tels = 0; cfg.onDirection = [&](const Direction& d) { dd = d; }; cfg.telemetry = [&](int, const std::vector<float>&, const Thumb*, const Thumb*) { tels++; };
  auto t0 = std::chrono::steady_clock::now();
  r = runJob(cfg, *src, sink);
  const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (!r.error.empty()) { printf("ERROR: %s\n", r.error.c_str()); return 1; }
  printf("category: %s\nsource  : %dx%d @ %.3f fps, %d clip(s)\noutput  : %dx%d, %lld frames, %.2f s, total wall %.1f s (%.0f ms/frame)\n", r.category.c_str(), cfg.srcW, cfg.srcH, cfg.fps, (int)clips.size(), r.outW, r.outH, r.frames, r.durationSec, sec, sec * 1000 / std::max<long long>(1, r.frames));
  printf("doing   :"); for (auto& s : r.doing) printf(" [%s]", s.c_str()); printf("\npills   :"); for (int p : dd.pills) printf(" [%s]", pillLabel(p)); printf("\nlook    : %s\n", r.label.c_str());
  printf("hook    : %d (%s)\n", r.hookScore, r.hookReason.c_str());
  for (auto& h : r.hooks) printf("opener  : %.2fs score %d (%s)\n", h.startSec, h.score, h.reason.c_str());
  if (!r.notes.empty()) printf("notes   : %s\n", r.notes.c_str());
  printf("confid  : %d%%\n", r.confidence); for (auto& a : r.audioDone) printf("audio   : %s\n", a.c_str());
  printf("recipe  : %zu chars, look code %zu chars\n", r.recipe.size(), r.lookDna.size());
  printf("shake   : %.2f -> %.2f px\n", r.shakeBefore, r.shakeAfter);
  const Summary& s = r.summary;
  printf("summary : scenes %d clips %d motionMean %.2f peak %.1f shake %.2f skin %.3f sky %.2f haze %.2f noise %.1f lowLight %.2f flicker %.2f jello %.2f shimmer %.2f speech %.2f tracked %.2f subjectLocked %d drift %.2f inlier %.2f\n",
         s.scenes, s.clips, s.motionMean, s.motionPeak, s.shakePx, s.skin, s.sky, s.haze, s.noise, s.lowLight, s.flicker, s.jello, s.shimmer, s.speech, s.trackedFrac, (int)s.subjectLocked, s.drift, s.inlier);
  printf("telemetry messages %d, seeks %d\n", tels, srcs[0]->seeks);
  if (!r.srt.empty()) printf("captions:\n%s\n", r.srt.c_str());
  if (sink.hasA) printf("audio   : %.2f s, %d Hz x %d, %.2f LUFS\n", sink.a.seconds(), sink.a.sr, sink.a.ch, measureLufs(sink.a));
  return 0;
}
