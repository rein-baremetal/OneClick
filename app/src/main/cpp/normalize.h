// Probe-and-normalise (spec F02 / F03 / F48): odd files are detected before any work starts and converted to a
// safe form: HDR (HLG / PQ, BT.2020) is tone-mapped to SDR BT.709, variable frame rate is retimed to a constant
// frame rate. Pure C++, no Android code; the Android source only has to report the stream facts.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "job.h"

namespace oc {

// ------------------------------------------------------------------------------------------------ HDR
enum HdrKind : int { HDR_NONE = 0, HDR_HLG = 1, HDR_PQ = 2 };

// MediaFormat "color-transfer" values (MediaFormat.COLOR_TRANSFER_*): 3 = sRGB-ish SDR, 6 = ST2084 (PQ), 7 = HLG.
int hdrKindFromTransfer(int colorTransfer);

// Converts one 8-bit-coded BT.2020 non-linear RGB triple (0..255, full range) to SDR BT.709 display RGB (0..255).
// This is the whole HDR -> SDR path: inverse transfer (LUT) -> OOTF -> BT.2020 -> BT.709 primaries -> luminance
// tone-map (soft shoulder, hue preserving) -> BT.709 OETF (LUT).
class HdrToSdr {
 public:
  explicit HdrToSdr(int kind = HDR_NONE);
  bool active() const { return kind_ != HDR_NONE; }
  int kind() const { return kind_; }
  void map(float* rgb255) const;                 // in place, 0..255
  // Tone-map curve on relative scene luminance (1.0 = reference white, 203 nit), exposed for tests.
  static float shoulder(float x);

 private:
  int kind_ = HDR_NONE;
  float lin_[256];           // inverse transfer per code value -> relative linear light (reference white = 1)
  std::vector<uint8_t> oetf_;  // linear 0..1 (4096 steps) -> 0..255
};

// ------------------------------------------------------------------------------------------------ VFR
struct TimeBase {
  bool vfr = false;
  double nominalFps = 30;      // constant rate the edit runs at
  double meanFps = 30;
  double jitterPct = 0;        // spread of the frame gaps, percent of the median gap
  int dropped = 0;             // frames that retiming will repeat
  int count = 0;
};

// Analyses presentation times (microseconds, any order). Variable frame rate = gaps differ from the median by more
// than 15% for more than 3% of the frames, or there are gaps longer than 1.6x the median.
TimeBase analyseTimestamps(std::vector<int64_t> ptsUs, double headerFps = 0);

// Wraps a FrameSource so that the engine always sees a constant frame rate: frames are repeated into gaps and
// extra frames are dropped (nearest-in-time pick). Uses one private copy of the held frame, so it also works with
// zero-copy decoders. When the stream is already constant the wrapper is never created.
std::unique_ptr<FrameSource> makeCfrSource(FrameSource& inner, double fps);

// Normalisation report: what was found and what was done, in plain words (shown as the "HDR converted to SDR" note).
struct NormalizeNote {
  bool hdrConverted = false, vfrRetimed = false;
  std::string text() const;
};

}  // namespace oc
