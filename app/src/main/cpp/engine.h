// Engine 3 (Pass 3): the zero-copy renderer. A 7-slot ring (t-3 .. t+3) of stabilised, pre-grade RGB8 frames
// gives O(1) memory whatever the clip length. Stage order per output frame:
//   warp (stabilise + reframe + punch + deskew + deflicker)  -> [ring]
//   temporal denoise -> baked 33^3 grade (match+auto+look+LUT) -> look effects -> effect chain -> RGB->YUV + dither
#pragma once
#include <vector>

#include "engine_types.h"
#include "fx.h"
#include "img.h"

namespace oc {

class HdrToSdr;
class Renderer {
 public:
  struct Cfg {
    const HdrToSdr* hdr = nullptr;   // HDR source: BT.2020 -> tone-mapped SDR BT.709 at the YUV read
    int srcW = 0, srcH = 0, outW = 0, outH = 0;
    bool bt709 = true;
    int lookIdx = 0;
    bool customLut = false;
    float lutMix = 1.f;
    const CubeLut* lut = nullptr;
  };
  static constexpr int kRing = 7;

  Renderer(const Cfg& cfg, const Plan* plan);

  // Warp one decoded source frame into the ring (idx = source frame index). extraZoom >= 1 is the punch-in.
  // The untouched source picture scaled to the output size (centre crop, no stabilisation, no grade): the "before" of the reveal.
  void plain(const SrcFrame& f, Img& out) const;
  void feed(int idx, const SrcFrame& f, float extraZoom = 1.f);
  bool has(int idx) const { return idx >= 0 && slotIdx_[idx % kRing] == idx; }

  // Final RGB for source frame idx (requires feed(idx); neighbours are used when present).
  // speed = playback speed of this output frame (motion blur / slow-mo), beat/bass from the audio profiler.
  void renderRgb(int idx, Img& out, float speed = 1.f, float beat = 0.f, float bass = 0.f, float pitchHz = 0.f,
                 const char* caption = nullptr, float captionT = 0.f);
  // RGB -> encoder buffer (I420 / NV12 by strides) with dither.
  void pack(const Img& rgb, DstFrame& dst, uint32_t seed) const;

  // Slow-mo: blend of two neighbouring ring frames (t, t+1) before grading. frac in [0,1).
  void feedBlend(int idx, float frac);

  // Render from an explicit pre-grade image (slow-mo interpolated frame) instead of the ring slot. nullptr = ring.
  void setOverride(const Img* o) { override_ = o; }
  const Grade& grade() const { return grade_; }
  const Img& preGrade(int idx) const { return slot_[idx % kRing]; }
  const FxCtx& lastCtx() const { return ctx_; }
  int outW() const { return cfg_.outW; }
  int outH() const { return cfg_.outH; }

  // subject position in output pixels for a plan frame
  void subjectOut(const PlanFrame& pf, float& x, float& y, float& r) const;

 private:
  void rebake(const Grade& g);
  Cfg cfg_;
  const Plan* plan_;
  float wh_, hh_;
  Img slot_[kRing];
  int slotIdx_[kRing];
  float slotZoom_[kRing];
  Grade grade_, baked_;
  bool haveBake_ = false;
  std::vector<float> table_;
  FxCtx ctx_;
  Img tmp_;
  const Img* override_ = nullptr;
};

}  // namespace oc
