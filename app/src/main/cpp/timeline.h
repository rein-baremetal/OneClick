// Engine 2 (timeline half): turns the Pass 1 metadata + audio profile into a cut list (Segments) and an output frame map.
#pragma once
#include "analyser.h"
#include "audio.h"
#include "engine_types.h"

namespace oc {

// One output frame: which source frame(s) to show and how.
struct OutFrame {
  int src = 0;            // source frame index (floor)
  float frac = 0;         // fraction toward src+1 (slow-mo interpolation)
  float speed = 1;        // playback speed here
  float zoom = 1;         // punch-in (smoothly eased)
  float whip = 0;         // 0..1 whip-pan amount (signed by dir)
  int whipDir = 1;
  float morph = 0;        // 1 -> blend with the held last frame of the previous segment (jump-cut smoothing)
  float loopFade = 0;     // 0..1 cross-fade toward the first frames (seamless loop)
  uint8_t flash = 0, replay = 0, hook = 0, segStart = 0;
  int seg = 0;
};

struct TimelineInput {
  const std::vector<Pass1Frame>* p1 = nullptr;
  const AudioProfile* ap = nullptr;   // may be null (no audio)
  const Audio* audio = nullptr;       // for best-take matching, may be null
  double fps = 30;
  int n = 0;
  std::vector<int> clipStarts;        // source frame index where each clip begins (multi-clip)
};

// Fills plan.timeline according to plan.fx (trim, best take, hook, ramp, replay, punch, beat cuts, loop).
void buildTimeline(Plan& plan, const TimelineInput& in);
std::vector<OutFrame> buildOutputMap(const Plan& plan, const TimelineInput& in);
// Cuts, retimes and crossfades the source audio to match the output map exactly, then adds foley.
Audio assembleAudio(const Audio& src, const std::vector<OutFrame>& map, const Plan& plan, double fps);
int findLoopPoint(const std::vector<Pass1Frame>& p1, double fps);  // best frame to end on so the clip loops

}  // namespace oc
