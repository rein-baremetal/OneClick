// Renders one frame with each effect enabled in turn; prints ms per effect and writes fx_<name>.ppm
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
#include "../../app/src/main/cpp/analyser.h"
#include "../../app/src/main/cpp/engine.h"
using namespace oc;
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
struct E { const char* name; FxId id; int dof; int part; float beat, bass, pitch; };
int main() {
  const int W = 640, H = 360; const double fps = 30;
  const char* inFile = getenv("FXIN") ? getenv("FXIN") : "clip.yuv";
  const char* pre = getenv("FXPRE") ? getenv("FXPRE") : "fx_";
  std::ifstream f(inFile, std::ios::binary);
  const size_t fsz = (size_t)W * H * 3 / 2; std::vector<std::vector<uint8_t>> fr; std::vector<uint8_t> b(fsz);
  while (fr.size() < 90 && f.read((char*)b.data(), fsz)) fr.push_back(b);
  auto src = [&](int i) { SrcFrame s; s.w = W; s.h = H; const uint8_t* p = fr[i].data(); s.y = {p, W, 1}; s.u = {p + (size_t)W * H, W / 2, 1}; s.v = {p + (size_t)W * H * 5 / 4, W / 2, 1}; return s; };
  AnalyserCfg cfg; cfg.srcW = W; cfg.srcH = H; cfg.fps = fps;
  FxParams base; base.s[F_STAB] = 1;
  Analyser an(cfg); for (int i = 0; i < (int)fr.size(); i++) an.add(src(i), (int64_t)(i * 1e6 / fps));
  Plan plan; plan.W = W; plan.H = H; plan.fps = fps; plan.fx = base; an.solve(plan, base);
  plan.hasTrack = true;
  for (auto& p : plan.f) { p.focusX = 0.38f; p.focusY = 0.35f; p.focusR = 0.14f; p.track.conf = 0.9f; p.track.x = 0.38f + 0.002f * (&p - &plan.f[0]); p.track.y = 0.35f; p.objVx = 6; p.vx = 3; p.hazeVeil = 0.2f; }
  const E list[] = {
    {"none", FX_COUNT, 0, 0, 0, 0, 0},
    {"denoise", F_DENOISE, 0, 0, 0, 0, 0}, {"dehaze", F_DEHAZE, 0, 0, 0, 0, 0}, {"heathaze", F_HEATHAZE, 0, 0, 0, 0, 0},
    {"clarity", F_CLARITY_SUBJECT, 0, 0, 0, 0, 0}, {"mblur", F_MBLUR, 0, 0, 0, 0, 0},
    {"rack", F_RACK, 1, 0, 0, 0, 0}, {"split", F_SPLIT, 2, 0, 0, 0, 0}, {"tilt", F_TILT, 3, 0, 0, 0, 0},
    {"anamorphic", F_ANAMORPHIC, 0, 0, 0, 0, 0}, {"promist", F_PROMIST, 0, 0, 0, 0, 0}, {"chroma", F_CHROMA, 0, 0, 0, 0, 0},
    {"halation", F_HALATION, 0, 0, 0, 0, 0}, {"grain35", F_GRAIN35, 0, 0, 0, 0, 0}, {"gateweave", F_GATEWEAVE, 0, 0, 0, 0, 0},
    {"lightwrap", F_LIGHTWRAP, 0, 0, 0, 0, 0}, {"skin", F_SKIN, 0, 0, 0, 0, 0}, {"vigtrack", F_VIGNETTE_TRACK, 0, 0, 0, 0, 0},
    {"dolly", F_DOLLY, 0, 0, 0, 0, 0}, {"daynight", F_DAYNIGHT, 0, 0, 0, 0, 0}, {"golden", F_GOLDEN, 0, 0, 0, 0, 0},
    {"heal", F_ERASER, 0, 0, 0, 0, 0}, {"pin", F_PIN, 0, 0, 0, 0, 0}, {"tracer", F_TRACER, 0, 0, 0, 0, 0},
    {"highlight", F_HIGHLIGHT, 0, 0, 0, 0, 0}, {"kenburns", F_KENBURNS, 0, 0, 0, 0, 0}, {"compress", F_COMPRESS, 0, 0, 0, 0, 0},
    {"superres", F_SUPERRES, 0, 0, 0, 0, 0}, {"stockblend", F_STOCKBLEND, 0, 0, 0, 0, 0}, {"captions", F_CAPTIONS, 0, 0, 0, 0, 0},
    {"godrays", P_GODRAYS, 0, 0, 0, 0, 0}, {"shimmer", P_SHIMMER, 0, 0, 0, 0, 0}, {"shock", P_SHOCK, 0, 0, 0.9f, 0, 0},
    {"dust", P_PARTICLES, 0, 0, 0, 0, 0}, {"rain", P_PARTICLES, 0, 1, 0, 0, 0}, {"snow", P_PARTICLES, 0, 2, 0, 0, 0}, {"embers", P_PARTICLES, 0, 3, 0, 0, 0},
    {"fire", P_FIRE, 0, 0, 0, 0, 0}, {"wet", P_WET, 0, 0, 0, 0, 0}, {"thinfilm", P_THINFILM, 0, 0, 0, 0, 0}, {"cloth", P_CLOTH, 0, 0, 0, 0, 0},
    {"caustics", P_CAUSTICS, 0, 0, 0, 0, 0}, {"rayleigh", P_RAYLEIGH, 0, 0, 0, 0, 0}, {"breath", P_BREATH, 0, 0, 0, 0, 0},
    {"sss", P_SSS, 0, 0, 0, 0, 0}, {"starburst", P_STARBURST, 0, 0, 0, 0, 0}, {"dispersion", P_DISPERSION, 0, 0, 0, 0, 0},
    {"vortex", P_VORTEX, 0, 0, 0, 0, 0}, {"chladni", P_CHLADNI, 0, 0, 0, 0.8f, 220.f}, {"panini", P_PANINI, 0, 0, 0, 0, 0}};
  const int K = (int)fr.size() > 60 ? 40 : 5;
  for (const E& e : list) {
    plan.fx = base;
    if (e.id != FX_COUNT) plan.fx.s[e.id] = 1.f;
    plan.fx.dofMode = e.dof; plan.fx.particleKind = e.part;
    Renderer::Cfg rc; rc.srcW = W; rc.srcH = H; rc.outW = W; rc.outH = H;
    Renderer r(rc, &plan);
    for (int i = K - 3; i <= K + 3; i++) r.feed(i, src(i));
    Img out; double a = now();
    r.renderRgb(K, out, 1.f, e.beat, e.bass, e.pitch, e.id == F_CAPTIONS ? "this is a test caption line" : nullptr, 0.45f);
    // captions / pitch need ctx: re-render with caption text for captions
    const double ms = (now() - a) * 1e3;
    printf("%-12s %7.1f ms\n", e.name, ms);
    char n[64]; snprintf(n, 64, "%s%s.ppm", pre, e.name); FILE* p = fopen(n, "wb"); fprintf(p, "P6\n%d %d\n255\n", out.w, out.h); fwrite(out.d.data(), 1, out.d.size(), p); fclose(p);
  }
}
