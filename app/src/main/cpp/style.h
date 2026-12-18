// Style cloner (Spec 31): a reference video is reduced to a tiny "Style DNA" (.ocstyle text file) of five pillars and
// the DNA is mapped onto the ordinary FxParams / analyser targets, so it can never conflict with the director.
#pragma once
#include <string>

#include "analyser.h"
#include "audio.h"
#include "job.h"

namespace oc {

struct StyleDna {
  bool valid = false;
  std::string name = "Style";
  // 1 colour and contrast curve (0..1 per channel)
  float pc[9] = {};                  // p10/p50/p90 of R,G,B
  float sat = 0.35f;
  // 2 film texture and halation
  float noise = 0;                   // sensor/grain sigma, 8-bit levels
  float highlightBloom = 0;          // fraction of near-white pixels (halation proxy)
  // 3 pacing
  float avgShotSec = 0;              // 0 = unknown (single shot)
  // 4 camera feel
  float shakePx = 0, drift = 0;
  // 5 audio
  float lufs = -14.f, crestDb = 12.f; bool hasAudio = false;
};

std::string styleToText(const StyleDna&);
bool styleFromText(const std::string&, StyleDna&);

// Pass 1 over a reference clip (any FrameSource) plus its optional audio.
bool extractStyle(FrameSource& src, int w, int h, double fps, const Audio* audio, StyleDna& out, std::string& err);

// Mapping onto the engine. Colour goes to the analyser; everything else is a gentle nudge on FxParams that the arbitrator
// still validates afterwards.
void styleToAnalyser(const StyleDna&, AnalyserCfg&);
void applyStyle(const StyleDna&, FxParams&, const Summary&);

}  // namespace oc
