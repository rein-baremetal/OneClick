#include <cmath>
#include <cstdio>
#include "solvers.h"
#include "guard.h"
using namespace oc;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } else { printf("ok   : "); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main() {
  // BLAKE3 known answer for the empty input
  auto h = blake3Small(nullptr, 0); char hex[65]; for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", h[i]);
  CHECK(std::string(hex) == "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262", "BLAKE3(\"\") = %.16s...", hex);
  auto r1 = frameRng(7, 1, 100), r2 = frameRng(7, 1, 100), r3 = frameRng(7, 1, 101);
  CHECK(r1.next() == r2.next() && r1.next() == r2.next(), "frame RNG is bit-identical for the same (seed, scene, frame)");
  CHECK(frameRng(7, 1, 100).next() != r3.next(), "frame RNG differs between frames");
  CHECK(crc32c((const uint8_t*)"123456789", 9) == 0xE3069283u, "CRC32C check value 0xE3069283");
  // Hungarian
  std::vector<std::vector<double>> C = {{4, 1, 3}, {2, 0, 5}, {3, 2, 2}}; auto as = hungarian(C); double tot = 0; for (int i = 0; i < 3; i++) tot += C[i][as[i]];
  CHECK(tot == 5, "Hungarian optimum cost %.0f (expected 5)", tot);
  // RDP
  std::vector<float> line(100); for (int i = 0; i < 100; i++) line[i] = 0.5f * i + (i == 50 ? 3.f : 0.f); auto k = rdp(line, 0.15f);
  CHECK(k.size() >= 3 && k.size() <= 6, "RDP keeps %zu knots of a straight line with one spike", k.size());
  // Viterbi: three identical wide shots must be broken up
  std::vector<std::array<double, 3>> em(6, {std::log(0.6), std::log(0.25), std::log(0.15)}); auto path = viterbiShotScales(em); int rep = 0; for (size_t i = 1; i < path.size(); i++) rep += path[i] == path[i - 1];
  CHECK(rep == 0, "Viterbi avoids back-to-back identical framing (repeats: %d)", rep);
  // min jerk
  CHECK(minJerk(0) == 0 && std::fabs(minJerk(1) - 1) < 1e-6 && std::fabs(minJerk(0.5f) - 0.5f) < 1e-6, "min-jerk profile 0 -> 0.5 -> 1");
  // Dempster-Shafer
  Mass a{0.7, 0.1, 0.2}, b{0.6, 0.2, 0.2}; double K; Mass c = dempster(a, b, &K);
  CHECK(std::fabs(c.a + c.b + c.th - 1) < 1e-9 && c.a > a.a, "Dempster combine: masses sum to 1, agreement strengthens (a %.3f, K %.2f)", c.a, K);
  // Bayes
  std::vector<GaussClass> cl = {{"talking", 0.5, {0.8, 0.1}, {0.2, 0.1}}, {"action", 0.5, {0.1, 0.9}, {0.2, 0.2}}};
  auto pp = bayesPosterior(cl, {0.85, 0.1}); CHECK(pp[0] > 0.95, "Bayes posterior picks 'talking' (%.3f)", pp[0]);
  // Nelder-Mead on a bowl
  double fb; auto xm = nelderMead([](const std::vector<double>& x) { return (x[0] - 0.3) * (x[0] - 0.3) + (x[1] + 0.2) * (x[1] + 0.2); }, {0.9, 0.9}, {-1, -1}, {1, 1}, 60, &fb);
  CHECK(std::fabs(xm[0] - 0.3) < 0.05 && std::fabs(xm[1] + 0.2) < 0.05, "Nelder-Mead finds (%.3f, %.3f) f=%.5f", xm[0], xm[1], fb);
  // golden section
  double g = goldenSection([](double x) { return (x - 0.4) * (x - 0.4); }, 0, 1, 12); CHECK(std::fabs(g - 0.4) < 0.03, "golden section %.3f (expected 0.4)", g);
  // bit allocation
  auto R = allocateBits({4, 1, 0.25}, {1000, 1000, 1000}, 3000); double sR = R[0] + R[1] + R[2];
  CHECK(std::fabs(sR - 3000) < 1 && R[0] > R[1] && R[1] > R[2], "Lagrangian rates %.0f / %.0f / %.0f sum %.0f", R[0], R[1], R[2], sR);
  // RLS taste learner: the user nudges contrast up, warmth down and denoise up a few times (slider-sized one-hot features)
  TasteLearner t; const float tgt[3] = {0.30f, -0.20f, 0.25f};
  for (int rep = 0; rep < 4; rep++) for (int j = 0; j < 3; j++) { float x[8] = {}; x[j] = 1.f; t.update(x, tgt[j]); }
  double err = 0; for (int j = 0; j < 3; j++) err += std::fabs(t.w[j] - tgt[j]);
  CHECK(err < 0.05, "RLS taste learner within %.3f of the user's taste after 4 nudges per slider", err);
  TasteLearner t2; CHECK(TasteLearner::parse(t.serialize(), t2) && std::fabs(t2.w[0] - t.w[0]) < 1e-6, "taste state round-trips through 32 bytes");
  // comb tempo: impulses at 120 BPM on a 100 Hz envelope
  std::vector<float> nv(2000, 0.f); for (int i = 0; i < 2000; i += 50) nv[i] = 1.f; double bpm = combTempoBpm(nv, 100); CHECK(std::fabs(bpm - 120) < 1.5, "comb-filter tempo %.1f BPM (expected 120)", bpm);
  CHECK(std::fabs(snapToGrid(1.02, 0.5, 0.0, 0.035, 4) - 1.0) < 1e-9, "cut at 1.02 s snaps to the 1/16 grid at 1.0 s");
  // J/L cut
  JlCut j = solveJlCut(350, -12, -16); CHECK(j.leadMs >= -900 && j.leadMs <= 450 && j.musicGainDb <= 0, "J/L-cut lead %.0f ms, music %.0f dB", j.leadMs, j.musicGainDb);
  // UCB1 explores every arm first
  Ucb1 u(3); int seen[3] = {}; for (int i = 0; i < 3; i++) { int a2 = u.pick(); seen[a2]++; u.reward(a2, a2 == 1 ? 2.0 : 1.0); } CHECK(seen[0] == 1 && seen[1] == 1 && seen[2] == 1, "UCB1 tries each arm once, then prefers arm %d", u.pick());
  ThroughputRls tr; for (int i = 0; i < 30; i++) tr.update(2.0, 80.0 + (i % 3)); CHECK(std::fabs(tr.predictMs(2.0) - 81) < 4, "RLS throughput predicts %.1f ms for 2 MP", tr.predictMs(2.0));
  CHECK(ringDepth(4e9, 3e6, 0) == 11 && ringDepth(1e7, 3e6, 0) == 7 && ringDepth(4e9, 3e6, 0.2) == 9, "ring depth 11 / 7 / 9 for roomy / tight / hot");
  CHECK(std::fabs(estimateOutputBytes(10, 8e6, 128e3) - 1.15 * 10 * 8.128e6 / 8) < 1, "storage estimate");
  CHECK(cacheKey(1, 0, 100, 5) == cacheKey(1, 0, 100, 5) && cacheKey(1, 0, 100, 5) != cacheKey(1, 0, 100, 6), "cache key is stable and sensitive to the physics bitmask");
  printf("\n%s (%d failed)\n", fails ? "SOME CHECKS FAILED" : "ALL SOLVER CHECKS PASSED", fails);
  return fails;
}
