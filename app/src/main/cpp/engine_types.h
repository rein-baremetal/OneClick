// Unified core data structures (Spec Part VI, Stage 1). Pure C++, no Android code.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "grade.h"
#include "motion.h"
#include "tracker.h"

namespace oc {

// ---------------------------------------------------------------------------- frames
struct Plane {
  const uint8_t* data = nullptr;
  int rowStride = 0;
  int pixStride = 1;
};

// Source frame: any 4:2:0 layout (I420, NV12, NV21) described by strides. Pointers come straight
// from MediaCodec / AImage buffers (zero copy).
struct SrcFrame {
  int w = 0, h = 0;
  Plane y, u, v;
};

// Destination frame (encoder input buffer): I420 or NV12 chosen by strides.
struct DstFrame {
  int w = 0, h = 0;
  uint8_t* y = nullptr;
  int yStride = 0;
  uint8_t* u = nullptr;
  uint8_t* v = nullptr;
  int cRowStride = 0;
  int cPixStride = 1;
};

// Small RGB sample grid used for statistics and live previews.
struct Grid {
  int w = 0, h = 0;
  std::vector<uint8_t> rgb;  // w*h*3
};

// ------------------------------------------------------------------- effect registry
// Every spec / physics system maps to one or more strengths (0 = off .. 1 = full).
enum FxId : int {
  F_STAB = 0, F_SHOTMATCH, F_DEFLICKER, F_JELLO, F_DENOISE, F_SUPERRES, F_DEHAZE, F_HEATHAZE, F_CLARITY_SUBJECT,
  F_MBLUR, F_RACK, F_SPLIT, F_TILT, F_ANAMORPHIC, F_PROMIST, F_CHROMA, F_HALATION, F_GRAIN35, F_GATEWEAVE,
  F_LIGHTWRAP, F_SKIN, F_VIGNETTE_TRACK, F_DRONE, F_DOLLY, F_DAYNIGHT, F_GOLDEN, F_ERASER, F_PIN, F_STOCKBLEND,
  F_TRACER, F_HIGHLIGHT, F_KENBURNS, F_REFRAME, F_PUNCH, F_SAFEZONE, F_CAPTIONS, F_COMPRESS, F_SCENIC,
  P_GODRAYS, P_SHIMMER, P_SHOCK, P_PARTICLES, P_FIRE, P_WET, P_THINFILM, P_CLOTH, P_CAUSTICS, P_RAYLEIGH,
  P_BREATH, P_SSS, P_STARBURST, P_DISPERSION, P_VORTEX, P_CHLADNI, P_SPRING, P_BOOM, P_ORBIT, P_PANINI,
  T_TRIM, T_BESTTAKE, T_RAMP, T_HOOK, T_REPLAY, T_WHIP, T_LOOP, T_LJCUT, T_BEATCUT,
  A_VOICE, A_DEREVERB, A_LUFS, A_FOLEY, A_DUCK, A_SYNC, A_DOPPLER, A_ROOM, A_RUMBLE,
  FX_COUNT
};

struct FxParams {
  float s[FX_COUNT] = {};
  float get(FxId i) const { return s[i]; }
  bool on(FxId i) const { return s[i] > 0.001f; }
  int dofMode = 0;       // 0 none, 1 rack focus, 2 split diopter, 3 tilt-shift (Arbitrator allows one)
  int particleKind = 0;  // 0 dust, 1 rain, 2 snow, 3 embers
  float reframeAspect = 0;   // 0 = keep, else target width/height (9/16)
  float shutter = 0.5f;      // 180 degrees
  float budget = 1.f;        // 0..1 from the startup benchmark / thermal state: heavy effects switch off below 0.5
  float lutMix = 1.f;
  float targetSec = 0;       // story-length pills: 15 / 30 / 0 = full
  float lufsTarget = -14.f;  // -14 social, -16 podcast (Style DNA / platform profile may change it)
  float audioPunch = 0.f;    // 0..1 dynamic-range compression (Style DNA pillar 5)
  float stabFeel = 1.f;      // 1 = locked-off tripod look, < 1 keeps some natural handheld float (Style DNA pillar 4)
  float paceSec = 0.f;       // wanted average shot length in seconds (Style DNA pillar 3), 0 = engine default
  float grainBoost = 0.f;    // extra film texture asked for by a Style DNA (0..1)
  // --- extra controls that are not per-effect strengths (kept out of FxId so the telemetry layout stays stable)
  float existingBlur = 0.f;  // Engine 1 #2: 0..1 motion blur the camera already recorded; synthetic blur is reduced by it
  float fill = 0.f;          // Engine 1 #5: local shadow fill on a strongly backlit subject (0..1)
  float chromaFix = 0.f;     // Engine 3 #8: ICtCp chroma despeckle in deep shadows (night footage), 0..1
  float preDither = 0.f;     // Engine 3 #6: encoder-aware grain / blue-noise shaping above the DCT dead zone, 0..1
  float otMatch = 0.f;       // Solver 31: optimal-transport colour match strength between scenes, 0..1
  float adjContrast = 0.f;   // Adjust drawer: -1..1
  float adjWarmth = 0.f;     // Adjust drawer: -1..1 (cool .. warm)
  float adjStrength = 1.f;   // Adjust drawer: overall strength
  bool earlyExit = true;     // Engine 3 #10: skip multi-tap optical shaders on frames whose brightest tile stays below 0.85
};

// -------------------------------------------------------------- Pass 1 / Pass 2 data
struct TrackPt {
  float x = 0, y = 0, conf = 0;  // source-normalised 0..1 (before stabilisation)
  uint8_t state = 0;
};

// Compact per-frame record produced by Engine 1.
struct Pass1Frame {
  float tx = 0, ty = 0, rot = 0, lscale = 0;   // frame-to-frame motion (thumb px, rad, ln s)
  float energy = 0;                            // motion energy (source px / frame, camera + object)
  float inlier = 0;
  float lumaMean = 0;
  float rowBand[32] = {};                      // horizontal band luma means (deflicker / rolling shutter)
  float audioRms = 0;                          // dB, filled by the audio profiler
  float jelloSkew = 0;                         // px shear across the frame
  float roll = 0;                              // dominant horizon angle (rad), 0 if none
  float sharp = 0;                             // mean |Laplacian| of the proxy luma, 0..1 (take-quality utility, Solver 12)
  float backlight = 0;                         // Engine 1 #5: background-ring luma minus skin luma (-1..1), 0 if no skin
  float blurFrac = 0;                          // Engine 1 #2: 0..1 share of the motion already blurred in the picture (natural shutter)
  uint8_t cut = 0;
  TrackPt track;
  FrameStats stats;
};

// Everything the renderer needs per frame (Engine 2 output).
struct PlanFrame {
  float a = 1, b = 0, tx = 0, ty = 0;          // sample map (source px, centre origin)
  float zoom = 1.f;
  int scene = 0;
  uint8_t cut = 0;
  float rawX = 0, rawY = 0, rawRot = 0, smX = 0, smY = 0, smRot = 0;
  TrackPt track;                               // smoothed
  float vx = 0, vy = 0;                        // camera velocity (source px / frame)
  float objVx = 0, objVy = 0;
  float flickerGain[32];                       // per row-band gain (deflicker)
  float shear = 0;                             // rolling shutter shear (px across frame height)
  float energy = 0;
  FrameStats stats;                            // smoothed per-scene measurement
  Wheel matchLift, matchGamma, matchGain;      // shot-to-shot colour match solved against the hero scene
  float matchGainStrength = 1.f;
  float reframeX = 0.5f, reframeY = 0.5f;      // 9:16 virtual camera centre (normalised source)
  float focusX = 0.5f, focusY = 0.5f;          // subject centre for bokeh / vignette (normalised source)
  float focusR = 0.2f;
  float horizon = 0.f;                         // roll angle (rad)
  float skyFrac = 0.f, hazeVeil = 0.f;
};

struct SceneInfo {
  int start = 0, end = 0;     // [start,end)
  float zoom = 1.f;
  bool hero = false;
  bool stock = false;         // scene comes from a clip the user marked as stock footage (Spec 28)
  float otCurve[3][33] = {};  // Solver 31: quantile transport maps (OKLab L, a, b) from this scene to the hero scene, 0..1 / -0.5..0.5
  float otAmount = 0.f;       // 0 = off for this scene
  float otWheelKeep = 1.f;    // share of the wheel match kept next to the transport
  int clip = 0;               // index of the source clip this scene belongs to
  FrameStats stats;
};

// Cut list produced by Engine 2 (output timeline). Frames are source indices.
struct Segment {
  int a = 0, b = 0;            // source frames [a,b)
  float speed0 = 1.f, speed1 = 1.f;   // speed at start/end of the segment (1 = real time)
  float punch = 1.f;           // extra zoom for this segment (auto-punch)
  uint8_t flash = 0;           // broadcast flash cut at start (replay)
  uint8_t replay = 0;
  uint8_t hook = 0;
  float audioLead = 0.f;       // seconds the audio starts before the picture (J-cut > 0) / after (L-cut < 0)
  uint8_t whipIn = 0, whipOut = 0, morphIn = 0;  // transition styles at the segment edges
};

struct Plan {
  int W = 0, H = 0;
  double fps = 30;
  std::vector<PlanFrame> f;
  std::vector<SceneInfo> scenes;
  std::vector<Segment> timeline;          // empty = whole clip 1:1
  float shakeBefore = 0, shakeAfter = 0;
  FrameStats avgStats;
  std::string label;
  FxParams fx;
  std::string lookDna;                    // base64 Look DNA of the hero scene / reference (F23)
  int hookFrom = -1;                      // source frame where the chosen 3 s opener starts (-1 = automatic)
  bool hasTrack = false;
  int size() const { return (int)f.size(); }
};

}  // namespace oc
