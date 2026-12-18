#include <cmath>
#include <cstdio>
#include "normalize.h"
using namespace oc;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); } else printf("ok   : "); printf(__VA_ARGS__); printf("\n"); } while (0)
static float hlgOetf(float e) { const float a = 0.17883277f, b = 0.28466892f, c = 0.55991073f; return e <= 1.f / 12.f ? std::sqrt(3.f * e) : a * std::log(12.f * e - b) + c; }
// a source whose Y plane holds the frame number, with arbitrary timestamps
struct FakeSrc : FrameSource {
  std::vector<int64_t> t; size_t i = 0; std::vector<uint8_t> y, u, v; int seeks = 0;
  explicit FakeSrc(std::vector<int64_t> ts) : t(std::move(ts)), y(16 * 16), u(64, 128), v(64, 128) {}
  bool segmentStart() const override { return false; }
  int next(SrcFrame& f, int64_t& pts) override { if (i >= t.size()) return 0; std::fill(y.begin(), y.end(), (uint8_t)(i + 1)); f.w = 16; f.h = 16; f.y = {y.data(), 16, 1}; f.u = {u.data(), 8, 1}; f.v = {v.data(), 8, 1}; pts = t[i++]; return 1; }
  void release() override {}
  bool seek(int64_t us) override { seeks++; size_t k = 0; while (k + 1 < t.size() && t[k + 1] <= us) k++; i = k; return true; }
  bool sampleTimes(std::vector<int64_t>& o) override { o = t; return true; }
};
int main() {
  // ---------------- HDR
  HdrToSdr hlg(HDR_HLG), pq(HDR_PQ);
  auto run = [](const HdrToSdr& m, float code) { float p[3] = {code, code, code}; m.map(p); return p[1]; };
  const float ref = 255.f * hlgOetf(0.265f);   // HLG signal 0.75 = 203 nit reference white
  CHECK(run(hlg, 0) <= 1.f, "HLG black stays black (%.1f)", run(hlg, 0));
  CHECK(run(hlg, ref) > 200.f && run(hlg, ref) < 250.f, "HLG reference white (signal %.0f) lands at SDR %.0f of 255, not clipped", ref, run(hlg, ref));
  CHECK(run(hlg, 255) > run(hlg, ref) && run(hlg, 255) <= 255.f, "HLG peak %.0f is above reference white and does not clip", run(hlg, 255));
  float prev = -1; bool mono = true; for (int c = 0; c < 256; c++) { const float v = run(hlg, (float)c); if (v + 1e-3f < prev) mono = false; prev = v; } CHECK(mono, "HLG tone curve is monotonic");
  CHECK(run(pq, 255.f * 0.58f) > 200.f && run(pq, 255.f * 0.58f) < 255.f, "PQ 58%% (203 nit) maps to SDR %.0f", run(pq, 255.f * 0.58f));
  CHECK(std::fabs(HdrToSdr::shoulder(0.4f) - 0.4f) < 1e-6f && HdrToSdr::shoulder(5.f) < 1.f && HdrToSdr::shoulder(5.f) > 0.97f, "shoulder: identity under the knee, asymptote 1 (%.3f at 5x white)", HdrToSdr::shoulder(5.f));
  { float p[3] = {200, 60, 60}; hlg.map(p); CHECK(p[0] > p[1] && p[0] > p[2], "hue order is preserved on a saturated red (%.0f %.0f %.0f)", p[0], p[1], p[2]); }
  // ---------------- VFR analysis
  std::vector<int64_t> cfr; for (int i = 0; i < 90; i++) cfr.push_back((int64_t)(i * 1e6 / 30));
  TimeBase a = analyseTimestamps(cfr, 30); CHECK(!a.vfr && std::fabs(a.nominalFps - 30) < 0.1, "constant 30 fps recognised (vfr=%d, %.2f fps)", a.vfr, a.nominalFps);
  std::vector<int64_t> vfr; int64_t tt = 0; for (int i = 0; i < 90; i++) { vfr.push_back(tt); tt += (i % 7 == 3) ? 100000 : 33333; }   // every 7th frame is 3x late
  TimeBase b = analyseTimestamps(vfr, 30); CHECK(b.vfr && b.dropped > 0, "variable frame rate recognised (jitter %.0f%%, %d frames to repeat)", b.jitterPct, b.dropped);
  // ---------------- CFR retiming
  FakeSrc fs(vfr); auto cf = makeCfrSource(fs, 30.0);
  std::vector<int> seq; std::vector<int64_t> pts; SrcFrame f; int64_t p;
  while (cf->next(f, p) == 1 && seq.size() < 400) { seq.push_back(f.y.data[0]); pts.push_back(p); }
  bool even = true; for (size_t i = 1; i < pts.size(); i++) if (std::llabs((pts[i] - pts[i - 1]) - 33333) > 2) even = false;
  CHECK(even, "retimed stream has constant 33.3 ms spacing (%zu frames from %zu)", seq.size(), vfr.size());
  int rep = 0, back = 0; for (size_t i = 1; i < seq.size(); i++) { if (seq[i] == seq[i - 1]) rep++; if (seq[i] < seq[i - 1]) back++; }
  CHECK(back == 0 && rep >= 8, "frames only move forward; %d repeats fill the late-frame gaps", rep);
  int maxSeen = 0; for (int v : seq) maxSeen = std::max(maxSeen, v); CHECK(maxSeen == 90, "every source frame up to the last is shown (last = %d of 90)", maxSeen);
  // seek lands on the same content as the first pass
  const size_t at = 40; cf->seek(pts[at]); bool same = true; int cmp = 0;
  for (int k = 0; k < 14 && cf->next(f, p) == 1; k++) { size_t idx = (size_t)((double)p / (1e6 / 30.0) + 0.5); if (idx < seq.size()) { cmp++; if (seq[idx] != f.y.data[0]) same = false; } }
  size_t off = 0;
  CHECK(same && cmp >= 8, "after a seek the same frames come back at the same timestamps (%d compared)", cmp);
  printf("\n%s\n", fails ? "SOME CHECKS FAILED" : "ALL NORMALISE CHECKS PASSED"); return fails;
}
