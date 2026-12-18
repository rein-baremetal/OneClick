// Multi-clip projects (Spec 10/28/29/37/27): several video files become ONE frame source for the three-pass job.
//   * story mode  : the clips play one after another (a segment = a whole clip)
//   * multicam    : the segments are an edit list over time-aligned angles (planMulticam)
// Every clip is rotated upright, scaled to one canvas ("cover" fill) and conformed to one frame rate by nearest-frame
// selection, so Pass 1 and Pass 3 see an ordinary constant-rate stream. Pure C++, no Android code.
#pragma once
#include <memory>
#include <vector>

#include "job.h"

namespace oc {

struct ClipDesc {
  FrameSource* src = nullptr;   // sequential decoder with seek(); frames are STORED orientation
  int w = 0, h = 0;             // stored size
  int rotation = 0;             // clockwise degrees to display it upright (Android rotation-degrees)
  double fps = 30;
  int64_t durationUs = 0;
};

class MultiClipSource : public FrameSource {
 public:
  // segs empty = every clip, whole, in order. canvas 0 = display size of the first clip, fps 0 = fps of the first clip.
  MultiClipSource(std::vector<ClipDesc> clips, std::vector<ClipSeg> segs, int canvasW = 0, int canvasH = 0, double fps = 0);
  int width() const { return cw_; }
  int height() const { return ch_; }
  double fps() const { return fps_; }
  int64_t durationUs() const;
  const std::vector<ClipSeg>& segments() const { return segs_; }
  // global output frame index where each segment started (complete after one full read)
  const std::vector<int>& segmentStarts() const { return starts_; }

  int next(SrcFrame& f, int64_t& ptsUs) override;
  bool seek(int64_t ptsUs) override;
  void release() override;
  bool segmentStart() const override { return startFlag_; }

 private:
  bool openSegment(int seg, int startOut, bool exact);
  void render(const SrcFrame& in, int rot, SrcFrame& out);

  std::vector<ClipDesc> clips_;
  std::vector<ClipSeg> segs_;
  std::vector<int> starts_;
  int cw_ = 0, ch_ = 0;
  double fps_ = 30;
  int seg_ = 0, segOut_ = 0;
  int64_t global_ = 0;
  bool open_ = false, haveCur_ = false, startFlag_ = false, startPending_ = false;
  SrcFrame cur_;
  double curTs_ = 0;
  std::vector<uint8_t> yb_, ub_, vb_;
};

// Audio of the joined clips: for each segment, [t0, t0 + frames/fps) of its clip's audio (silence if the clip has none),
// one sample rate / mono-or-stereo for the whole result. starts = MultiClipSource::segmentStarts(), total = frame count.
Audio concatSegmentAudio(const std::vector<const Audio*>& clipAudio, const std::vector<ClipSeg>& segs, const std::vector<int>& starts,
                         int total, double fps);

// Spec 29: align every angle (and an optional external recorder) by GCC-PHAT cross-correlation and cut between angles by
// who is speaking, with a minimum hold time. clipAudio[i] may be null (that angle is never chosen for sound).
struct MulticamPlan {
  std::vector<ClipSeg> segs;            // edit list in output order
  std::vector<double> offsetSec;        // clip time = reference time + offset (per clip)
  std::vector<float> confidence;        // sync confidence 0..1 per clip
  Audio master;                         // audio of the joined edit: external recorder if given, else the reference clip
  bool ok = false;
};
// ref = index of the angle that defines time zero (ignored when ext is given). minHold seconds between switches.
MulticamPlan planMulticam(const std::vector<const Audio*>& clipAudio, const std::vector<double>& clipDurSec, const Audio* ext,
                          double minHold = 2.5, int wideClip = 0);

}  // namespace oc
