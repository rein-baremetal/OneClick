// Live telemetry for the UI (colour wheels, histograms, vectorscope, motion graphs, tracker, X-Ray thumbnails).
// Pure C++: the pipeline calls these, then hands the arrays to JNI.
#pragma once
#include <vector>

#include "analyser.h"
#include "engine.h"
#include "timeline.h"
#include "telemetry.h"

namespace oc {

struct Thumb { int w = 0, h = 0; std::vector<int> argb; };

struct LiveState {            // smoothing state for the Pass 1 "preview" of the smoothed path
  float smX = 0, smY = 0, smRot = 0;
  float fpsEma = 0;
};

// Pass 1: from the analyser's live state.
void liveAnalyse(std::vector<float>& t, LiveState& st, const Analyser& an, int frame, int total, double timeSec, float progress);
// Pass 3: from the plan + renderer + the final output picture.
void liveRender(std::vector<float>& t, LiveState& st, const Plan& plan, int srcIdx, const OutFrame* of, int outIdx, int outTotal,
                const Renderer& r, const Img& out, const Img* before, float progress, double msPerFrame, float audioDb, bool speech);
void makeThumb(const Img& im, int longEdge, Thumb& th);
void makeThumbGrid(const Grid& g, Thumb& th);
// Kind 1: whole-clip path overview: raw vs smoothed path, cuts and speed per frame (downsampled to TEL_MAX_PATH).
void pathOverview(std::vector<float>& v, const Plan& plan, size_t outFrames);

}  // namespace oc
