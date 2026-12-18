// Engine 1 (Proxy Perception, Pass 1) and the video half of Engine 2 (Global Solver).
// Feed every decoded frame to add(); call finish() once to get the per-frame render plan.
#pragma once
#include <string>
#include "colorsci.h"
#include <memory>

#include "engine_types.h"

namespace oc {

// Footage statistics used by the AutoDirector.
struct Summary {
  double durationSec = 0, fps = 30;
  int frames = 0, scenes = 1, clips = 1;
  float shakePx = 0;                    // RMS camera shake removed (px at a 640-wide reference, resolution independent)
  float drift = 0;                      // intentional camera travel: mean |smoothed path velocity| (ref px / frame)
  float inlier = 0;                     // mean RANSAC inlier ratio (how rigid the scene motion is)
  float motionMean = 0, motionPeak = 0; // source px / frame
  float skin = 0, sky = 0, haze = 0, noise = 0, lowLight = 0, clip = 0;
  float flicker = 0, jello = 0, shimmer = 0, horizonRoll = 0;
  float aspect = 1.78f;
  float backlight = 0;                  // Engine 1 #5: mean (background ring - skin) luma over frames that show skin; > 0.35 = strongly backlit
  float naturalBlur = 0;                // Engine 1 #2: share of the motion the camera already blurred (0 crisp .. 1 smeared)
  float cadenceHz = 0, cadence = 0;     // Engine 1 #4: stride / rep rate in the 1-4 Hz band and how periodic it is (0..1)
  float sharpness = 0;                  // mean proxy Laplacian
  float trackedFrac = 0;
  bool subjectLocked = false;
  // audio (filled by the audio profiler)
  bool hasAudio = false;
  float speech = 0, silence = 0;
  int peaks = 0;
  bool music = false;
};

class HdrToSdr;
struct AnalyserCfg {
  std::string refDna;             // F24: base64 Look DNA of a reference clip; every scene is transported to it
  const HdrToSdr* hdr = nullptr;  // tone-map HDR pictures to SDR before any measurement
  int srcW = 0, srcH = 0;
  double fps = 30;
  bool bt709 = true;
  float tapX = -1, tapY = -1;     // tapped target, normalised 0..1 in the stored (unrotated) frame
  long long tapUs = 0;
  int lookIdx = 0;
  bool customLut = false;
  float lutMix = 1.f;
  bool stabilise = true;
  bool useStyle = false;          // colour-match every scene to styleStats / stylePc (Style DNA pillar 1) instead of the hero scene
  FrameStats styleStats;
  float stylePc[9] = {};          // reference p10/p50/p90 for r,g,b
  std::vector<uint8_t> clipStock; // per clip: 1 = stock footage (never the hero look)
  float reframeAspect = 0;        // 0 = keep, 9/16 = vertical auto-reframe
};

// RGB sample grid (long edge 112) and measurements from it.
void sampleGrid(const SrcFrame& f, bool bt709, Grid& g, const HdrToSdr* hdr = nullptr);
void measureStats(const Grid& g, FrameStats& s);
// Noise sigma (8-bit levels) estimated from flat-ish patches of the luma plane.
float estimateNoise(const SrcFrame& f);

class Analyser {
 public:
  explicit Analyser(const AnalyserCfg& cfg);
  void add(const SrcFrame& f, int64_t ptsUs);
  // Marks a clip boundary (multi-clip projects): the next frame starts a new scene.
  void forceCut() { forceCut_ = true; clipIdx_++; }
  const std::vector<int>& sceneClip() const { return sceneClip_; }
  // Footage statistics (for the AutoDirector). Call after the last add().
  void summarise(Summary& sum);
  // Engine 2: smooth the camera, solve crop, colour match, reframe, deflicker, deskew.
  void solve(Plan& plan, const FxParams& fx);

  // live state (for telemetry)
  int frameCount() const { return (int)frames_.size(); }
  const Pass1Frame& lastFrame() const { return frames_.back(); }
  const MotionResult& lastMotion() const { return mr_; }
  const std::vector<Feature>& features() const { return me_.features(); }
  const Grid& lastGrid() const { return grid_; }
  int scene() const { return scene_; }
  int framesSinceCut() const { return sinceCut_; }
  float pathX() const { return pathX_; }
  float pathY() const { return pathY_; }
  float pathRot() const { return pathRot_; }
  int thumbW() const { return tw_; }
  int thumbH() const { return th_; }
  const std::vector<int64_t>& pts() const { return pts_; }
  const std::vector<Pass1Frame>& frames() const { return frames_; }
  const AnalyserCfg& cfg() const { return cfg_; }

 private:
  void thumb(const SrcFrame& in, std::vector<uint8_t>& g) const;

  AnalyserCfg cfg_;
  int tw_ = 0, th_ = 0;
  MotionEstimator me_;
  Tracker trk_;
  MotionResult mr_;
  std::vector<uint8_t> gray_, prevGray_;
  Grid grid_;
  std::vector<Pass1Frame> frames_;
  std::vector<int64_t> pts_;
  std::vector<OkHist> sceneOk_;                 // per scene: OKLab L/a/b distribution (Look DNA source)
  std::vector<std::vector<float>> sceneHist_;   // per scene: 3 channels x 128 bins (counts)
  int scene_ = 0, sinceCut_ = 1000;
  bool forceCut_ = false;
  int clipIdx_ = 0;
  std::vector<int> sceneClip_{0};
  Sim lastSim_;
  float pathX_ = 0, pathY_ = 0, pathRot_ = 0;
  double pathZ_[2] = {1, 0}, pathT_[2] = {0, 0};
  bool trackStarted_ = false;
  int autoTries_ = 0;
  float noiseAcc_ = 0;
  int noiseN_ = 0;
};

}  // namespace oc
