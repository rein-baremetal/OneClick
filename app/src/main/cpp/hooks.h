// Hook ranker (spec F28 / F39, Solver 12): scores 3 second windows with the take-quality utility
//   Q = w1*Sharpness + w2*ZNCC lock confidence + w3*vocal clarity - w4*exposure clipping - w5*shake residual
// plus motion, face presence and brightness, and returns the best non-overlapping openers with a plain reason.
#pragma once
#include <string>
#include <vector>

#include "audio.h"
#include "engine_types.h"
#include "job.h"

namespace oc {

// Strength 0..100 of the picture/sound in frames [a,b) with the weakest ingredient as the reason (F39).
void scoreOpening(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, int a, int b, double fps, int& score, std::string& reason);

struct HookWindow { int a = 0, b = 0; float q = 0; int score = 0; std::string reason; };
// Up to topN non-overlapping windows of ~windowSec, best first. Empty when the clip is shorter than the window.
std::vector<HookWindow> rankHooks(const std::vector<Pass1Frame>& fr, const AudioProfile* ap, double fps, double windowSec = 3.0, int topN = 3);

}  // namespace oc
