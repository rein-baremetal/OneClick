// Full-job test: raw I420 source -> runJob -> out.yuv (+ audio raw). Source emulates MediaCodec seek (sync frames every 30).
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <random>
#include "../../app/src/main/cpp/job.h"
using namespace oc;
struct RawSrc : FrameSource {
  std::vector<std::vector<uint8_t>> fr; int W, H; double fps; int pos = 0; int seeks = 0;
  int next(SrcFrame& f, int64_t& t) override {
    if (pos >= (int)fr.size()) return 0;
    const uint8_t* p = fr[pos].data(); f.w = W; f.h = H; f.y = {p, W, 1}; f.u = {p + (size_t)W * H, W / 2, 1}; f.v = {p + (size_t)W * H * 5 / 4, W / 2, 1};
    t = (int64_t)(pos * 1e6 / fps); pos++; return 1;
  }
  bool seek(int64_t us) override { seeks++; int idx = (int)std::llround(us * fps / 1e6); pos = idx / 30 * 30; return true; }  // previous sync frame
};
struct RawSink : FrameSink {
  std::ofstream o; int w = 0, h = 0; std::vector<uint8_t> buf; double fps = 30; long long n = 0; std::vector<int64_t> pts; Audio a; bool hasA = false;
  RawSink(const char* fn) : o(fn, std::ios::binary) {}
  bool begin(int W, int H, double f, const Audio* au) override { w = W; h = H; fps = f; buf.resize((size_t)W * H * 3 / 2); if (au) { a = *au; hasA = true; } return true; }
  bool acquire(DstFrame& d) override { d.w = w; d.h = h; d.y = buf.data(); d.yStride = w; d.u = buf.data() + (size_t)w * h; d.v = d.u + (size_t)(w / 2) * (h / 2); d.cRowStride = w / 2; d.cPixStride = 1; return true; }
  bool submit(int64_t t) override { o.write((const char*)buf.data(), buf.size()); pts.push_back(t); n++; return true; }
  bool finish() override { o.close(); return true; }
};
static Audio speechAudio(double sec, int sr, const std::vector<std::pair<double,double>>& pauses) {
  Audio a; a.sr = sr; a.d.assign((size_t)(sec * sr), 0.f); std::mt19937 r(3);
  for (size_t i = 0; i < a.d.size(); i++) { const double t = (double)i / sr; bool p = false; for (auto& q : pauses) if (t > q.first && t < q.second) p = true;
    const double env = p ? 0.0 : 0.5 + 0.5 * std::sin(2 * 3.14159 * 3.1 * t); const double f0 = 140 + 40 * std::sin(t * 1.7);
    double s = 0; if (!p) for (int h = 1; h < 8; h++) s += std::sin(2 * 3.14159265 * f0 * h * t) / h;
    a.d[i] = (float)(s * env * 0.12 + ((int)(r() % 2000) - 1000) * 1e-5); }
  return a;
}
int main(int argc, char** argv) {
  const char* mode = argc > 1 ? argv[1] : "oneclick";
  RawSrc src; src.W = 640; src.H = 360; src.fps = 30;
  { std::ifstream f("clip.yuv", std::ios::binary); std::vector<uint8_t> b((size_t)640 * 360 * 3 / 2); while (f.read((char*)b.data(), b.size())) src.fr.push_back(b); }
  Audio au = speechAudio(src.fr.size() / 30.0, 48000, {{2.0, 3.6}, {3.9, 4.1}});
  JobCfg c; c.srcW = 640; c.srcH = 360; c.fps = 30; c.durationUs = (int64_t)(src.fr.size() * 1e6 / 30); c.audio = &au;
  c.budget = [] { return 1.f; };
  if (!strcmp(mode, "pills")) c.pillMask = (1u << PILL_9X16) | (1u << PILL_FILM35);
  if (!strcmp(mode, "sports")) c.fxOverride = [](FxParams& f) { f.s[T_RAMP] = 1; f.s[T_REPLAY] = 1; f.s[F_TRACER] = 1; f.s[A_FOLEY] = 1; f.s[F_MBLUR] = 1; };
  if (!strcmp(mode, "story")) c.fxOverride = [](FxParams& f) { f.s[T_HOOK] = 1; f.s[T_WHIP] = 1; f.s[T_TRIM] = 1; f.s[A_FOLEY] = 1; f.s[F_PUNCH] = 1; };
  int tels = 0, thumbs = 0; Direction dd;
  c.telemetry = [&](int, const std::vector<float>& t, const Thumb* a, const Thumb*) { tels++; if (a) thumbs++; (void)t; };
  c.onDirection = [&](const Direction& d) { dd = d; };
  RawSink sink("out.yuv");
  auto t0 = std::chrono::steady_clock::now();
  JobResult r = runJob(c, src, sink);
  const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (!r.error.empty()) { printf("ERROR: %s\n", r.error.c_str()); return 1; }
  printf("[%s] category '%s' -> %dx%d, %lld frames (%.2f s), audio %.2f s, decoder seeks %d, telemetry msgs %d (%d with thumbnails), total %.1f s\n", mode, r.category.c_str(), r.outW, r.outH, r.frames, r.durationSec, sink.hasA ? sink.a.seconds() : -1.0, src.seeks, tels, thumbs, sec);
  printf("   doing:"); for (auto& s : r.doing) printf(" [%s]", s.c_str()); printf("\n   pills:"); for (int p : dd.pills) printf(" [%s]", pillLabel(p)); printf("\n   shake %.2f -> %.2f   label: %s\n", r.shakeBefore, r.shakeAfter, r.label.c_str());
  printf("   summary: speech %.2f silence %.2f motionMean %.1f peak %.1f shake %.2f skin %.3f noise %.1f scenes %d\n", r.summary.speech, r.summary.silence, r.summary.motionMean, r.summary.motionPeak, r.summary.shakePx, r.summary.skin, r.summary.noise, r.summary.scenes);
  if (sink.hasA) { FILE* f = fopen("job_audio.raw", "wb"); fwrite(sink.a.d.data(), 4, sink.a.d.size(), f); fclose(f); printf("   audio ch %d sr %d LUFS %.2f\n", sink.a.ch, sink.a.sr, measureLufs(sink.a)); }
}
