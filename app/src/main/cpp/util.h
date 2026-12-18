// Small shared helpers for the 1click engine (header only, no Android code).
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <thread>
#include <vector>

namespace oc {

constexpr float kPi = 3.14159265358979f;

inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }
inline int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }
inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
inline float sstep(float a, float b, float x) {
  const float t = clampf((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

// Thermal throttle (guardrail 3): the pipeline lowers this from the PowerManager thermal status (1..3 threads).
inline std::atomic<int>& maxThreads() { static std::atomic<int> t{3}; return t; }

// Runs fn(begin, end) over [0, n) on up to 3 threads (serial when n < minN).
template <class F>
void parallelFor(int n, int minN, F fn) {
  unsigned T = std::min((unsigned)maxThreads().load(), std::max(1u, std::thread::hardware_concurrency()));
  if (T <= 1 || n < minN) {
    fn(0, n);
    return;
  }
  const int step = (int)((n + T - 1) / T);
  std::vector<std::thread> th;
  for (unsigned t = 1; t < T; t++) {
    int a = (int)t * step, b = std::min(n, a + step);
    if (a < b) th.emplace_back(fn, a, b);
  }
  fn(0, std::min(n, step));
  for (auto& t : th) t.join();
}

}  // namespace oc
