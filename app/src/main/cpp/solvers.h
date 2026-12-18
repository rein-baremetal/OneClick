// Embedded mathematical solvers (spec "50 Embedded Mathematical & Physics Intelligence Solvers", Pass 2 decision core).
// Everything here is dependency-free, allocation-light and deterministic. Numbers in brackets are the spec's solver numbers.
#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace oc {

// [1] Log-likelihood Bayesian scene classifier: P(C_k | x) ~ P(C_k) * prod N(x_i; mu_ki, sigma_ki^2)
struct GaussClass { std::string name; double prior; std::vector<double> mu, sigma; };
std::vector<double> bayesPosterior(const std::vector<GaussClass>& classes, const std::vector<double>& x);   // sums to 1

// [2] Nelder-Mead simplex with box constraints, at most maxIter iterations.
std::vector<double> nelderMead(const std::function<double(const std::vector<double>&)>& f, std::vector<double> x0, const std::vector<double>& lo, const std::vector<double>& hi, int maxIter = 18, double* fbest = nullptr);

// [3] Viterbi over shot scales (0 wide, 1 medium, 2 close). logEmit[t][s]; transitions punish a repeated scale (jump cut) and reward W->M->C style alternation.
std::vector<int> viterbiShotScales(const std::vector<std::array<double, 3>>& logEmit);

// [4] Nash-style J/L-cut: voice and music each pick the best response until neither moves. Returns the audio lead (ms, negative = audio leads the picture) and the music gain (dB).
struct JlCut { double leadMs = 0, musicGainDb = 0; };
JlCut solveJlCut(double speechOnsetAheadMs, double speechLevelDb, double musicLevelDb);

// [5] Recursive least squares taste learner: 8 floats = 32 bytes of state, forgetting factor 0.96
struct TasteLearner {
  static constexpr int D = 8;
  float w[D] = {};  float p[D] = {};            // weights and the diagonal of the inverse covariance (diagonal RLS keeps the state at 32 + 32 bytes)
  TasteLearner() { for (float& v : p) v = 100.f; }
  void update(const float x[D], float y, float lambda = 0.96f);
  float predict(const float x[D]) const;
  std::string serialize() const;                  // base64 of the 32 weight bytes
  static bool parse(const std::string& s, TasteLearner& t);
};

// [6] Minimum-jerk speed profile: v(u) = v0 + (v1 - v0) * (10u^3 - 15u^4 + 6u^5), zero acceleration at both ends
float minJerk(float u);

// [8] UCB1 bandit: reward per millisecond for optional stages
struct Ucb1 { std::vector<double> sum; std::vector<int> n; int total = 0; explicit Ucb1(int arms = 0) : sum(arms, 0.0), n(arms, 0) {}
  int pick(double c = 1.0) const; void reward(int arm, double r) { sum[arm] += r; n[arm]++; total++; } };

// [9] Rate-distortion: D_i(R) = c_i * 2^(-2R/n_i); minimise sum D_i + lambda * sum R_i for a total budget -> bits per segment.
std::vector<double> allocateBits(const std::vector<double>& complexity, const std::vector<double>& samples, double totalBits);

// [10] Dempster-Shafer on a two-hypothesis frame {A, B} with ignorance: masses (a, b, theta) sum to 1. Returns the combined masses and conflict K.
struct Mass { double a = 0, b = 0, th = 1; };
Mass dempster(const Mass& m1, const Mass& m2, double* conflict = nullptr);

// [13] Hungarian (Kuhn-Munkres) minimum-cost assignment, rows <= cols. Returns the column per row.
std::vector<int> hungarian(const std::vector<std::vector<double>>& cost);

// [14] Comb-filter tempo: beat period from a novelty envelope (frames at envFps); snaps a time to the 1/16 grid within tolSec.
double combTempoBpm(const std::vector<float>& novelty, double envFps);
double snapToGrid(double t, double beatSec, double firstBeat, double tolSec = 0.035, int division = 4);

// [20] Ramer-Douglas-Peucker on a sampled curve (index, value): returns the kept indices.
std::vector<int> rdp(const std::vector<float>& y, float eps);

// [30] BLAKE3 (inputs up to 64 bytes, one block) and Xoshiro256**
std::array<uint8_t, 32> blake3Small(const uint8_t* data, size_t n);
struct Xoshiro256 { uint64_t s[4]; explicit Xoshiro256(uint64_t a = 1, uint64_t b = 2, uint64_t c = 3, uint64_t d = 4) { s[0] = a; s[1] = b; s[2] = c; s[3] = d; }
  uint64_t next(); float uniform() { return (float)(next() >> 40) * (1.f / 16777216.f); } };
Xoshiro256 frameRng(uint64_t masterSeed, uint32_t sceneId, uint32_t frameIndex);   // BLAKE3(master || scene || frame) seeds the generator

// [40] Golden-section search on [lo, hi] for a unimodal f, at most maxEval evaluations.
double goldenSection(const std::function<double(double)>& f, double lo, double hi, int maxEval = 8);

// [45] RLS cost per work unit with forgetting factor 0.95 (ms per megapixel); predicts time left.
struct ThroughputRls { double w = 0, p = 1000; int n = 0; void update(double workUnits, double ms, double lambda = 0.95) { const double x = workUnits, e = ms - w * x, k = p * x / (lambda + x * p * x); w += k * e; p = (p - k * x * p) / lambda; n++; } double predictMs(double workUnits) const { return w * workUnits; } };

// [46] Ring-buffer depth 7..11 from free memory and thermal slope (degC per second); never above the 70% memory ceiling.
int ringDepth(double freeBytes, double slotBytes, double thermalSlope);

// [47] Worst-case output size = 1.15 * seconds * (video bps + audio bps) / 8
double estimateOutputBytes(double seconds, double videoBps, double audioBps);

// [49] cache key: BLAKE3 over (clip hash || trim range || physics bitmask), 8 bytes
uint64_t cacheKey(uint64_t clipHash, uint32_t trimA, uint32_t trimB, uint64_t physicsMask);

}  // namespace oc
