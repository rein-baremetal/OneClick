#include <cstdio>
#include <cstring>
#include <random>
#include "colorsci.h"
using namespace oc;
int main() {
  std::mt19937 r(1); std::uniform_int_distribution<int> a(50, 130), b(130, 230);
  std::vector<uint8_t> clip, hero;
  for (int i = 0; i < 5000; i++) { int v = a(r); clip.push_back(v); clip.push_back(v); clip.push_back(v); v = b(r); hero.push_back(v); hero.push_back(v); hero.push_back(v); }
  OkHist hc, hh; hc.add(clip.data(), 5000); hh.add(hero.data(), 5000);
  LookDna dc, dh; dc.fromHist(hc); dh.fromHist(hh);
  printf("valid %d %d\n", dc.valid(), dh.valid());
  float cur[3][33]; transportCurves(dh, dc, cur);
  float q[3][kDnaQ]; dc.quantiles(q); printf("clip L q0 %.3f q40 %.3f q79 %.3f | a q40 %.3f\n", q[0][0], q[0][40], q[0][79], q[1][40]);
  dh.quantiles(q); printf("hero L q0 %.3f q40 %.3f q79 %.3f\n", q[0][0], q[0][40], q[0][79]);
  for (int i = 0; i < 33; i += 4) printf("L knot %2d x=%.3f -> %.3f   a: %.3f -> %.3f\n", i, i / 32.f, cur[0][i], -0.4f + 0.8f * i / 32.f, cur[1][i]);
  for (int v : {60, 90, 120}) { float in[3] = {v / 255.f, v / 255.f, v / 255.f}, out[3]; applyTransport(cur, 1.f, in, out); printf("grey %d -> %.0f %.0f %.0f\n", v, out[0] * 255, out[1] * 255, out[2] * 255); }
  LookDna x; printf("b64 round trip %d\n", LookDna::fromBase64(dc.toBase64(), x) && !memcmp(x.b, dc.b, 256));
}
