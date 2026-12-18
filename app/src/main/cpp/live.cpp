#include "live.h"

#include <cmath>

namespace oc {

static void hist32(const uint8_t* rgb, int w, int h, int stride, float* hr, float* hg, float* hb, float* hy, float* hy2 = nullptr) {
  for (int i = 0; i < 32; i++) hr[i] = hg[i] = hb[i] = hy[i] = 0;
  float n = 0;
  for (int y = 0; y < h; y += stride) for (int x = 0; x < w; x += stride) {
    const uint8_t* p = rgb + ((size_t)y * w + x) * 3;
    hr[p[0] >> 3] += 1; hg[p[1] >> 3] += 1; hb[p[2] >> 3] += 1;
    hy[(int)clampf(lumaOf(p), 0.f, 255.f) >> 3] += 1; n++;
  }
  (void)hy2;
  float mx = 1e-6f; for (int i = 0; i < 32; i++) mx = std::max(mx, std::max(std::max(hr[i], hg[i]), std::max(hb[i], hy[i])));
  for (int i = 0; i < 32; i++) { hr[i] /= mx; hg[i] /= mx; hb[i] /= mx; hy[i] /= mx; }
}

static void wheelsOf(float* t, const Grade& g) {
  for (int k = 0; k < 4; k++) { const Wheel w = g.total(k); t[TEL_WHEELS + k * 4 + 0] = w.r; t[TEL_WHEELS + k * 4 + 1] = w.g; t[TEL_WHEELS + k * 4 + 2] = w.b; t[TEL_WHEELS + k * 4 + 3] = w.m; }
  t[TEL_EXPO] = g.base.exposure + g.look.exposure;
  t[TEL_CONTRAST] = g.base.contrast * g.look.contrast;
  t[TEL_SAT] = g.base.saturation * g.look.saturation;
  t[TEL_VIB] = g.base.vibrance + g.look.vibrance;
  t[TEL_SHADOWS] = g.base.shadows + g.look.shadows;
  t[TEL_HIGHLIGHTS] = g.base.highlights + g.look.highlights;
  t[TEL_SHPROT] = std::max(g.base.shadowProt, g.look.shadowProt);
  t[TEL_HLPROT] = std::max(g.base.highlightProt, g.look.highlightProt);
  t[TEL_BLACKPT] = g.base.blackPt + g.look.blackPt;
  t[TEL_WHITEPT] = g.base.whitePt * g.look.whitePt;
  t[TEL_LUTMIX] = g.lutMix;
  t[TEL_FADE] = g.base.fade + g.look.fade;
  t[TEL_CLARITY] = g.fx.clarity; t[TEL_SHARPEN] = g.fx.sharpen; t[TEL_GLOW] = g.fx.glow; t[TEL_GRAIN] = g.fx.grain; t[TEL_VIGNETTE] = g.fx.vignette;
}

void liveAnalyse(std::vector<float>& t, LiveState& st, const Analyser& an, int frame, int total, double timeSec, float progress) {
  t.assign(TEL_SIZE, 0.f);
  const Pass1Frame& f = an.lastFrame(); const MotionResult& m = an.lastMotion();
  t[TEL_PASS] = 1; t[TEL_FRAME] = (float)frame; t[TEL_TOTAL] = (float)total; t[TEL_TIME] = (float)timeSec; t[TEL_PROGRESS] = progress;
  t[TEL_SCENE] = (float)an.scene(); t[TEL_CUT] = f.cut; t[TEL_TW] = (float)an.thumbW(); t[TEL_TH] = (float)an.thumbH();
  t[TEL_NFEAT] = (float)m.nFeat; t[TEL_NINL] = (float)m.nInl; t[TEL_MOTION_PX] = f.energy; t[TEL_RES_PX] = m.resid;
  t[TEL_TRK_STATE] = f.track.state; t[TEL_TRK_CONF] = f.track.conf; t[TEL_TRK_X] = f.track.x; t[TEL_TRK_Y] = f.track.y;
  t[TEL_RAW_X] = an.pathX(); t[TEL_RAW_Y] = an.pathY(); t[TEL_RAW_ROT] = an.pathRot();
  if (f.cut || frame <= 1) { st.smX = an.pathX(); st.smY = an.pathY(); st.smRot = an.pathRot(); }  // smoothing resets at scene cuts
  const float a = 0.12f; st.smX += a * (an.pathX() - st.smX); st.smY += a * (an.pathY() - st.smY); st.smRot += a * (an.pathRot() - st.smRot);
  t[TEL_SM_X] = st.smX; t[TEL_SM_Y] = st.smY; t[TEL_SM_ROT] = st.smRot;
  t[TEL_MEAN_BEFORE] = f.stats.meanY; t[TEL_CLIP_BEFORE] = f.stats.clipHi; t[TEL_SKIN] = f.stats.skin; t[TEL_THREADS] = 3;
  const Grid& g = an.lastGrid();
  if (!g.rgb.empty()) hist32(g.rgb.data(), g.w, g.h, 1, &t[TEL_HIST_R], &t[TEL_HIST_G], &t[TEL_HIST_B], &t[TEL_HIST_Y]);
  for (int i = 0; i < 32; i++) t[TEL_HIST_BEFORE + i] = t[TEL_HIST_Y + i];
  // live auto-grade preview: what the grader would do to this frame's statistics
  wheelsOf(t.data(), makeGrade(f.stats, 0, false, 0.f));
  // features: up to 48 tracked points (x, y, inlier flag) normalised to the thumbnail
  const auto& fs = an.features(); const int nf = (int)std::min<size_t>(fs.size(), 48);
  for (int i = 0; i < nf; i++) { t[TEL_FEATS + i * 3] = fs[i].x; t[TEL_FEATS + i * 3 + 1] = fs[i].y; t[TEL_FEATS + i * 3 + 2] = fs[i].inlier ? 1.f : 0.f; }
  t[TEL_NFEAT] = (float)nf;
}

void liveRender(std::vector<float>& t, LiveState& st, const Plan& plan, int idx, const OutFrame* of, int outIdx, int outTotal,
                const Renderer& r, const Img& out, const Img* before, float progress, double ms, float audioDb, bool speech) {
  t.assign(TEL_SIZE, 0.f);
  const PlanFrame& pf = plan.f[clampi(idx, 0, plan.size() - 1)];
  t[TEL_PASS] = 3; t[TEL_FRAME] = (float)outIdx; t[TEL_TOTAL] = (float)outTotal; t[TEL_TIME] = (float)(outIdx / plan.fps); t[TEL_PROGRESS] = progress;
  t[TEL_SCENE] = (float)pf.scene; t[TEL_SCENES] = (float)plan.scenes.size(); t[TEL_CUT] = pf.cut;
  t[TEL_RAW_X] = pf.rawX; t[TEL_RAW_Y] = pf.rawY; t[TEL_RAW_ROT] = pf.rawRot; t[TEL_SM_X] = pf.smX; t[TEL_SM_Y] = pf.smY; t[TEL_SM_ROT] = pf.smRot;
  t[TEL_ZOOM] = pf.zoom * (of ? of->zoom : 1.f); t[TEL_SPEED] = of ? of->speed : 1.f;
  t[TEL_TRK_X] = pf.track.x; t[TEL_TRK_Y] = pf.track.y; t[TEL_TRK_CONF] = pf.track.conf; t[TEL_TRK_STATE] = pf.track.state;
  t[TEL_FOCUS_X] = pf.focusX; t[TEL_FOCUS_Y] = pf.focusY; t[TEL_REFR_X] = pf.reframeX; t[TEL_SHEAR] = pf.shear;
  float fl = 0; for (int k = 0; k < 32; k++) fl += std::fabs(pf.flickerGain[k] - 1.f); t[TEL_FLICKER] = fl / 32.f;
  t[TEL_AUDIO_DB] = audioDb; t[TEL_SPEECH] = speech ? 1.f : 0.f; t[TEL_KEEP] = of ? 1.f : 0.f;
  t[TEL_HERO] = (pf.scene >= 0 && pf.scene < (int)plan.scenes.size() && plan.scenes[pf.scene].hero) ? 1.f : 0.f;
  t[TEL_THREADS] = 3; t[TEL_RING] = (float)Renderer::kRing;
  st.fpsEma = st.fpsEma <= 0 ? (float)(1000.0 / std::max(1.0, ms)) : 0.9f * st.fpsEma + 0.1f * (float)(1000.0 / std::max(1.0, ms));
  t[TEL_FPS_RENDER] = st.fpsEma;
  t[TEL_MEAN_BEFORE] = pf.stats.meanY; t[TEL_CLIP_BEFORE] = pf.stats.clipHi; t[TEL_SKIN] = pf.stats.skin;
  wheelsOf(t.data(), r.grade());
  if (before && !before->empty()) {
    float a[32], b[32], c[32], d[32];
    hist32(before->d.data(), before->w, before->h, 4, a, b, c, d);
    for (int i = 0; i < 32; i++) t[TEL_HIST_BEFORE + i] = d[i];
  }
  hist32(out.d.data(), out.w, out.h, 4, &t[TEL_HIST_R], &t[TEL_HIST_G], &t[TEL_HIST_B], &t[TEL_HIST_Y]);
  double mean = 0; int cl = 0, n = 0;
  float* vec = &t[TEL_VEC];  // 24x24 vectorscope (Cb x Cr density), skin line is drawn by the UI
  for (int y = 0; y < out.h; y += 4) for (int x = 0; x < out.w; x += 4) {
    const uint8_t* p = out.px(x, y); const float Y = lumaOf(p);
    mean += Y; n++; if (Y > 247.f) cl++;
    const float cb = (p[2] - Y) / 1.8556f, cr = (p[0] - Y) / 1.5748f;
    const int u = clampi((int)((cb / 128.f * 0.5f + 0.5f) * 24.f), 0, 23), v = clampi((int)((cr / 128.f * 0.5f + 0.5f) * 24.f), 0, 23);
    vec[v * 24 + u] += 1.f;
  }
  float mx = 1e-6f; for (int i = 0; i < 576; i++) mx = std::max(mx, vec[i]);
  for (int i = 0; i < 576; i++) vec[i] = std::sqrt(vec[i] / mx);
  t[TEL_MEAN_AFTER] = (float)(mean / std::max(1, n) / 255.0); t[TEL_CLIP_AFTER] = (float)cl / std::max(1, n);
  for (int i = 0; i < FX_COUNT && i < 74; i++) t[TEL_FX + i] = plan.fx.s[i];
}

void makeThumb(const Img& im, int L, Thumb& th) {
  const float s = (float)L / std::max(im.w, im.h);
  th.w = std::max(1, (int)(im.w * s)); th.h = std::max(1, (int)(im.h * s)); th.argb.resize((size_t)th.w * th.h);
  for (int y = 0; y < th.h; y++) for (int x = 0; x < th.w; x++) {
    const uint8_t* p = im.px(std::min(im.w - 1, (int)((x + 0.5f) / s)), std::min(im.h - 1, (int)((y + 0.5f) / s)));
    th.argb[(size_t)y * th.w + x] = (int)(0xff000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]);
  }
}
void makeThumbGrid(const Grid& g, Thumb& th) {
  th.w = g.w; th.h = g.h; th.argb.resize((size_t)g.w * g.h);
  for (int i = 0; i < g.w * g.h; i++) th.argb[i] = (int)(0xff000000u | (uint32_t)g.rgb[i * 3] << 16 | (uint32_t)g.rgb[i * 3 + 1] << 8 | g.rgb[i * 3 + 2]);
}

void pathOverview(std::vector<float>& v, const Plan& plan, size_t outFrames) {
  const int n = plan.size(), N = std::min(n, TEL_MAX_PATH);
  v.assign(TELP_HDR + 6 * (size_t)N, 0.f);
  v[TELP_N] = (float)N; v[TELP_FPS] = (float)plan.fps; v[TELP_FRAMES] = (float)n; v[TELP_SCENES] = (float)plan.scenes.size();
  v[TELP_SHAKE_BEFORE] = plan.shakeBefore; v[TELP_SHAKE_AFTER] = plan.shakeAfter;
  v[TELP_REDUCTION] = plan.shakeBefore > 1e-4f ? 1.f - plan.shakeAfter / plan.shakeBefore : 0.f;
  float z = 0; for (auto& f : plan.f) z += f.zoom; v[TELP_ZOOM_AVG] = n ? z / n : 1.f; v[TELP_OUT_FRAMES] = (float)outFrames; v[TELP_SPEED_N] = (float)N;
  for (int i = 0; i < N; i++) {
    const int a = (int)((long long)i * n / N), b = std::max(a + 1, (int)((long long)(i + 1) * n / N));
    float rx = 0, ry = 0, sx = 0, sy = 0, cut = 0; for (int k = a; k < b; k++) { rx += plan.f[k].rawX; ry += plan.f[k].rawY; sx += plan.f[k].smX; sy += plan.f[k].smY; cut = std::max<float>(cut, plan.f[k].cut); }
    const float c = (float)(b - a);
    float* base = &v[TELP_HDR];
    base[0 * N + i] = rx / c; base[1 * N + i] = ry / c; base[2 * N + i] = sx / c; base[3 * N + i] = sy / c; base[4 * N + i] = cut; base[5 * N + i] = 1.f;
  }
  for (auto& s : plan.timeline) {  // speed curve across the timeline in source space
    for (int i = 0; i < N; i++) { const int fr = (int)((long long)i * n / N); if (fr >= s.a && fr < s.b) v[TELP_HDR + 5 * (size_t)N + i] = lerpf(s.speed0, s.speed1, (float)(fr - s.a) / std::max(1, s.b - s.a)); }
  }
}

}  // namespace oc
