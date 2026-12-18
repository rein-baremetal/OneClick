// PC test driver: raw I420 clip -> Analyser (Pass 1) -> solve (Pass 2) -> Renderer (Pass 3) -> out.yuv + plan.csv
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>
#include "../../app/src/main/cpp/analyser.h"
#include "../../app/src/main/cpp/engine.h"
using namespace oc;
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

int main(int argc, char** argv) {
  const char* in = argc > 1 ? argv[1] : "clip.yuv";
  int W = argc > 2 ? atoi(argv[2]) : 640, H = argc > 3 ? atoi(argv[3]) : 360;
  double fps = argc > 4 ? atof(argv[4]) : 30;
  int lookIdx = argc > 5 ? atoi(argv[5]) : 0;
  const char* outp = argc > 6 ? argv[6] : "out.yuv";
  std::ifstream f(in, std::ios::binary);
  const size_t fsz = (size_t)W * H * 3 / 2;
  std::vector<std::vector<uint8_t>> frames;
  std::vector<uint8_t> buf(fsz);
  while (f.read((char*)buf.data(), fsz)) frames.push_back(buf);
  const int N = (int)frames.size();
  auto src = [&](int i) {
    SrcFrame s; s.w = W; s.h = H;
    const uint8_t* b = frames[i].data();
    s.y = {b, W, 1}; s.u = {b + (size_t)W * H, W / 2, 1}; s.v = {b + (size_t)W * H * 5 / 4, W / 2, 1};
    return s;
  };
  AnalyserCfg cfg; cfg.srcW = W; cfg.srcH = H; cfg.fps = fps; cfg.lookIdx = lookIdx;
  FxParams fx; fx.s[F_STAB] = 1; fx.s[F_SHOTMATCH] = 1; fx.s[F_DEFLICKER] = 1; fx.s[F_DENOISE] = 0.5f;
  Analyser an(cfg);
  double t0 = now();
  for (int i = 0; i < N; i++) an.add(src(i), (int64_t)(i * 1e6 / fps));
  double t1 = now();
  Plan plan; plan.W = W; plan.H = H; plan.fps = fps; plan.fx = fx;
  an.solve(plan, fx);
  double t2 = now();
  Renderer::Cfg rc; rc.srcW = W; rc.srcH = H; rc.outW = W; rc.outH = H; rc.lookIdx = lookIdx;
  Renderer r(rc, &plan);
  std::ofstream o(outp, std::ios::binary);
  std::vector<uint8_t> ob(fsz);
  Img rgb;
  double tr = 0;
  for (int i = 0; i < N + 3; i++) {
    if (i < N) r.feed(i, src(i));
    const int k = i - 3;  // render lags feed by 3 (ring of 7)
    if (k >= 0) {
      double a = now();
      r.renderRgb(k, rgb);
      DstFrame d; d.w = W; d.h = H; d.y = ob.data(); d.yStride = W;
      d.u = ob.data() + (size_t)W * H; d.v = ob.data() + (size_t)W * H * 5 / 4; d.cRowStride = W / 2; d.cPixStride = 1;
      r.pack(rgb, d, k);
      tr += now() - a;
      o.write((const char*)ob.data(), fsz);
      if (k == 10 || k == 70 || k == 120) { char n[64]; snprintf(n, 64, "frame_%d.ppm", k); FILE* p = fopen(n, "wb"); fprintf(p, "P6\n%d %d\n255\n", rgb.w, rgb.h); fwrite(rgb.d.data(), 1, rgb.d.size(), p); fclose(p); }
    }
  }
  FILE* c = fopen("plan.csv", "w");
  fprintf(c, "i,a,b,tx,ty,zoom,scene,cut,rawX,rawY,smX,smY\n");
  for (int i = 0; i < N; i++) { auto& p = plan.f[i]; fprintf(c, "%d,%g,%g,%g,%g,%g,%d,%d,%g,%g,%g,%g\n", i, p.a, p.b, p.tx, p.ty, p.zoom, p.scene, p.cut, p.rawX, p.rawY, p.smX, p.smY); }
  fclose(c);
  printf("frames %d  scenes %zu  pass1 %.0f ms (%.1f ms/f)  solve %.0f ms  render %.0f ms (%.1f ms/f)\n", N, plan.scenes.size(), (t1 - t0) * 1e3, (t1 - t0) * 1e3 / N, (t2 - t1) * 1e3, tr * 1e3, tr * 1e3 / N);
  printf("shake before %.2f after %.2f  label: %s\n", plan.shakeBefore, plan.shakeAfter, plan.label.c_str());
  for (size_t s = 0; s < plan.scenes.size(); s++) printf("scene %zu: [%d,%d) zoom %.3f hero %d\n", s, plan.scenes[s].start, plan.scenes[s].end, plan.scenes[s].zoom, plan.scenes[s].hero);
}
