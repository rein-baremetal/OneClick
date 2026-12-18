#include "multiclip.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio.h"
#include "util.h"

namespace oc {
namespace {

inline float bil(const Plane& p, int w, int h, float x, float y) {
  x = clampf(x, 0.f, (float)(w - 1)); y = clampf(y, 0.f, (float)(h - 1));
  const int x0 = std::min((int)x, std::max(0, w - 2)), y0 = std::min((int)y, std::max(0, h - 2));
  const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
  const float fx = x - x0, fy = y - y0;
  auto at = [&](int xx, int yy) { return (float)p.data[(size_t)yy * p.rowStride + (size_t)xx * p.pixStride]; };
  const float a = at(x0, y0), b = at(x1, y0), c = at(x0, y1), d = at(x1, y1);
  return (a + (b - a) * fx) * (1.f - fy) + (c + (d - c) * fx) * fy;
}

}  // namespace

MultiClipSource::MultiClipSource(std::vector<ClipDesc> clips, std::vector<ClipSeg> segs, int canvasW, int canvasH, double fps)
    : clips_(std::move(clips)), segs_(std::move(segs)) {
  if (segs_.empty()) for (size_t i = 0; i < clips_.size(); i++) segs_.push_back({(int)i, 0.0, clips_[i].durationUs / 1e6});
  const ClipDesc& f = clips_[segs_[0].clip];
  const bool rot = (f.rotation % 180) != 0;
  cw_ = canvasW > 0 ? canvasW : (rot ? f.h : f.w);
  ch_ = canvasH > 0 ? canvasH : (rot ? f.w : f.h);
  cw_ &= ~1; ch_ &= ~1;
  fps_ = fps > 1 ? fps : (f.fps > 1 ? f.fps : 30.0);
  starts_.assign(segs_.size(), 0);
}

int64_t MultiClipSource::durationUs() const {
  double s = 0; for (auto& g : segs_) s += std::max(0.0, g.t1 - g.t0);
  return (int64_t)(s * 1e6);
}

void MultiClipSource::release() {
  if (seg_ >= (int)segs_.size() && open_) { /* all done: nothing is held */ }
}

// Opens segment `seg` so the next frame returned is output index `startOut` of that segment (exact) or the first frame the
// decoder can give at/before it (a seek after Pass 1, which the job's cursor logic expects).
bool MultiClipSource::openSegment(int seg, int startOut, bool exact) {
  const ClipSeg& sg = segs_[seg]; ClipDesc& cd = clips_[sg.clip];
  const double fc = cd.fps > 1 ? cd.fps : fps_;
  const double T = sg.t0 + startOut / fps_;
  cd.src->release();
  if (!cd.src->seek((int64_t)(std::max(0.0, T) * 1e6))) return false;
  int64_t ts = 0;
  int r = cd.src->next(cur_, ts);
  if (r < 0) return false;
  if (r == 0) { haveCur_ = false; return true; }
  curTs_ = ts / 1e6;
  if (exact) {
    while (curTs_ + 0.5 / fc < T) {
      r = cd.src->next(cur_, ts);
      if (r < 0) return false;
      if (r == 0) { haveCur_ = false; return true; }
      curTs_ = ts / 1e6;
    }
    segOut_ = startOut;
  } else {
    segOut_ = std::max(0, (int)std::ceil((curTs_ - 0.5 / fc - sg.t0) * fps_ - 1e-6));
  }
  haveCur_ = true;
  return true;
}

int MultiClipSource::next(SrcFrame& f, int64_t& pts) {
  startFlag_ = false;
  for (;;) {
    if (seg_ >= (int)segs_.size()) return 0;
    const ClipSeg& sg = segs_[seg_]; ClipDesc& cd = clips_[sg.clip];
    const double fc = cd.fps > 1 ? cd.fps : fps_;
    if (!open_) {
      if (!openSegment(seg_, 0, true)) return -1;
      open_ = true; startPending_ = true;
      if (!haveCur_) { seg_++; open_ = false; startPending_ = false; continue; }
    }
    const double T = sg.t0 + segOut_ / fps_;
    if (T >= sg.t1 - 0.5 / fps_) { seg_++; open_ = false; continue; }
    bool eos = false;
    while (T > curTs_ + 0.5 / fc + 1e-6) {
      int64_t ts = 0; const int r = cd.src->next(cur_, ts);
      if (r < 0) return -1;
      if (r == 0) { eos = true; break; }
      curTs_ = ts / 1e6;
    }
    if (eos) { seg_++; open_ = false; continue; }
    render(cur_, cd.rotation, f);
    pts = (int64_t)std::llround((double)global_ * 1e6 / fps_);
    if (startPending_) { starts_[seg_] = (int)global_; startFlag_ = seg_ > 0 || false; startPending_ = false; if (seg_ == 0) startFlag_ = false; }
    global_++; segOut_++;
    return 1;
  }
}

bool MultiClipSource::seek(int64_t ptsUs) {
  const int64_t g = (int64_t)std::llround(ptsUs * fps_ / 1e6);
  int s = 0;
  for (int i = 0; i < (int)segs_.size(); i++) if (i == 0 || (starts_[i] > 0 && starts_[i] <= g)) s = i;
  if (g <= 0) s = 0;
  seg_ = s; startFlag_ = false; startPending_ = false;
  const int local = (int)std::max<int64_t>(0, g - starts_[s]);
  haveCur_ = false;
  if (local == 0) { open_ = false; global_ = starts_[s]; return true; }   // normal sequential open (exact start)
  if (!openSegment(s, local, false)) return false;
  open_ = true;
  if (!haveCur_) { seg_++; open_ = false; return true; }
  global_ = starts_[s] + segOut_;
  return true;
}

void MultiClipSource::render(const SrcFrame& in, int rot, SrcFrame& out) {
  rot = ((rot % 360) + 360) % 360;
  if (rot == 0 && in.w == cw_ && in.h == ch_) { out = in; return; }
  const bool r90 = rot == 90 || rot == 270;
  const int dw = r90 ? in.h : in.w, dh = r90 ? in.w : in.h;
  yb_.resize((size_t)cw_ * ch_); ub_.resize((size_t)cw_ / 2 * (ch_ / 2)); vb_.resize(ub_.size());
  const float s = std::max((float)cw_ / dw, (float)ch_ / dh);
  auto map = [&](float X, float Y, float& sx, float& sy) {      // canvas pixel (luma coordinates) -> stored pixel
    const float u = clampf(0.5f + ((X - cw_ * 0.5f) / s) / dw, 0.f, 1.f), v = clampf(0.5f + ((Y - ch_ * 0.5f) / s) / dh, 0.f, 1.f);
    float nx, ny;
    switch (rot) { case 90: nx = v; ny = 1.f - u; break; case 180: nx = 1.f - u; ny = 1.f - v; break; case 270: nx = 1.f - v; ny = u; break; default: nx = u; ny = v; }
    sx = nx * in.w; sy = ny * in.h;
  };
  parallelFor(ch_, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < cw_; x++) {
        float sx, sy; map(x + 0.5f, y + 0.5f, sx, sy);
        yb_[(size_t)y * cw_ + x] = (uint8_t)(bil(in.y, in.w, in.h, sx - 0.5f, sy - 0.5f) + 0.5f);
      }
  });
  const int cw2 = cw_ / 2, ch2 = ch_ / 2, iw2 = std::max(1, in.w / 2), ih2 = std::max(1, in.h / 2);
  parallelFor(ch2, 32, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < cw2; x++) {
        float sx, sy; map(2 * x + 1.f, 2 * y + 1.f, sx, sy);
        ub_[(size_t)y * cw2 + x] = (uint8_t)(bil(in.u, iw2, ih2, sx * 0.5f - 0.5f, sy * 0.5f - 0.5f) + 0.5f);
        vb_[(size_t)y * cw2 + x] = (uint8_t)(bil(in.v, iw2, ih2, sx * 0.5f - 0.5f, sy * 0.5f - 0.5f) + 0.5f);
      }
  });
  out.w = cw_; out.h = ch_;
  out.y = {yb_.data(), cw_, 1}; out.u = {ub_.data(), cw2, 1}; out.v = {vb_.data(), cw2, 1};
}

// ------------------------------------------------------------------------------------------------ audio
Audio concatSegmentAudio(const std::vector<const Audio*>& clipAudio, const std::vector<ClipSeg>& segs, const std::vector<int>& starts,
                         int total, double fps) {
  Audio out; int sr = 0, ch = 1;
  for (auto* a : clipAudio) if (a && !a->d.empty()) { sr = a->sr; ch = a->ch; break; }
  if (!sr) return out;
  out.sr = sr; out.ch = ch;
  const size_t N = (size_t)std::llround(total / fps * sr);
  out.d.assign(N * ch, 0.f);
  std::vector<Audio> conv(clipAudio.size());
  std::vector<const Audio*> use(clipAudio.size(), nullptr);
  for (size_t i = 0; i < clipAudio.size(); i++) {
    const Audio* a = clipAudio[i]; if (!a || a->d.empty()) continue;
    if (a->sr == sr && a->ch == ch) { use[i] = a; continue; }
    Audio t = a->ch == ch ? *a : toMono(*a);
    if (t.sr != sr) t = resample(t, sr);
    if (t.ch != ch) { Audio m; m.sr = sr; m.ch = ch; m.d.resize(t.frames() * ch); for (size_t k = 0; k < t.frames(); k++) for (int c = 0; c < ch; c++) m.d[k * ch + c] = t.d[k]; t = m; }
    conv[i] = std::move(t); use[i] = &conv[i];
  }
  for (size_t s = 0; s < segs.size() && s < starts.size(); s++) {
    const int a = starts[s], b = s + 1 < starts.size() ? starts[s + 1] : total;
    if (b <= a && !(s + 1 == segs.size())) continue;
    const Audio* A = use[segs[s].clip]; if (!A) continue;
    const size_t pos = (size_t)std::llround(a / fps * sr), len = (size_t)std::llround((b - a) / fps * sr);
    const size_t from = (size_t)std::llround(std::max(0.0, segs[s].t0) * sr);
    for (size_t k = 0; k < len && pos + k < N && from + k < A->frames(); k++) for (int c = 0; c < ch; c++) out.d[(pos + k) * ch + c] = A->d[(from + k) * ch + c];
  }
  return out;
}

// -------------------------------------------------------------------------------------------- multicam
MulticamPlan planMulticam(const std::vector<const Audio*>& clipAudio, const std::vector<double>& clipDurSec, const Audio* ext, double minHold, int wide) {
  MulticamPlan P; const int n = (int)clipAudio.size();
  P.offsetSec.assign(n, 0.0); P.confidence.assign(n, 0.f);
  if (n < 2 && !ext) return P;
  int refIdx = -1; for (int i = 0; i < n; i++) if (clipAudio[i] && !clipAudio[i]->d.empty()) { refIdx = i; break; }
  const Audio* ref = ext && !ext->d.empty() ? ext : (refIdx >= 0 ? clipAudio[refIdx] : nullptr);
  if (!ref) return P;
  const Audio refM = toMono(*ref);
  for (int i = 0; i < n; i++) {
    if (!clipAudio[i] || clipAudio[i]->d.empty() || (!ext && i == refIdx)) continue;
    float conf = 0; P.offsetSec[i] = syncOffset(refM, toMono(*clipAudio[i]), 30.0, &conf); P.confidence[i] = conf;
  }
  // common range in reference time: clip time = ref time + offset
  double t0 = 0, t1 = ext ? ref->seconds() : (refIdx >= 0 ? clipDurSec[refIdx] : 0);
  for (int i = 0; i < n; i++) { t0 = std::max(t0, -P.offsetSec[i]); t1 = std::min(t1, clipDurSec[i] - P.offsetSec[i]); }
  if (t1 - t0 < 1.0) return P;
  // speaker activity per 100 ms, smoothed over 0.5 s
  const double step = 0.1; const int K = (int)((t1 - t0) / step);
  std::vector<std::vector<float>> act(n, std::vector<float>(K, -120.f)); std::vector<Audio> mono(n);
  for (int i = 0; i < n; i++) {
    if (!clipAudio[i] || clipAudio[i]->d.empty()) continue;
    mono[i] = toMono(*clipAudio[i]); const int sr = mono[i].sr;
    for (int k = 0; k < K; k++) {
      const size_t a = (size_t)std::max(0.0, (t0 + k * step + P.offsetSec[i]) * sr), b = std::min(mono[i].d.size(), a + (size_t)(step * sr));
      double e = 0; for (size_t q = a; q < b; q++) e += (double)mono[i].d[q] * mono[i].d[q];
      act[i][k] = b > a ? 10.f * std::log10((float)(e / (b - a)) + 1e-10f) : -120.f;
    }
    std::vector<float> sm(K); for (int k = 0; k < K; k++) { float s = 0; int c = 0; for (int q = std::max(0, k - 2); q <= std::min(K - 1, k + 2); q++) { s += act[i][q]; c++; } sm[k] = s / c; }
    act[i] = sm;
  }
  std::vector<int> pick(K, 0); int cur = -1, held = 0; const int hold = (int)(minHold / step);
  for (int k = 0; k < K; k++) {
    int best = -1; float bv = -1e9f;
    for (int i = 0; i < n; i++) if (i != wide && !mono[i].d.empty() && act[i][k] > bv) { bv = act[i][k]; best = i; }
    if (best < 0) best = std::max(0, wide);
    if (cur < 0) { cur = best; held = 0; }
    else if (best != cur && held >= hold && bv > act[cur][k] + 3.f) { cur = best; held = 0; }
    pick[k] = cur; held++;
  }
  // occasional wide / reaction shot if one angle ran for a long time
  if (wide >= 0 && wide < n) {
    int run = 0; for (int k = 0; k < K; k++) { run = (k && pick[k] == pick[k - 1]) ? run + 1 : 0; if (run > (int)(12 / step) && pick[k] != wide) { for (int q = k; q < std::min(K, k + (int)(1.5 / step)); q++) pick[q] = wide; run = 0; } }
  }
  for (int k = 0; k < K;) { int j = k; while (j < K && pick[j] == pick[k]) j++; const int c = pick[k];
    P.segs.push_back({c, t0 + k * step + P.offsetSec[c], t0 + j * step + P.offsetSec[c]}); k = j; }
  // master audio: external recorder when given (scratch camera mics muted), else the reference angle
  const Audio& M = *ref; P.master.sr = M.sr; P.master.ch = M.ch;
  const size_t a = (size_t)(t0 * M.sr), b = std::min(M.frames(), (size_t)(t1 * M.sr));
  if (b > a) P.master.d.assign(M.d.begin() + a * M.ch, M.d.begin() + b * M.ch);
  P.ok = !P.segs.empty();
  return P;
}

}  // namespace oc
