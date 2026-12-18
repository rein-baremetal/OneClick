// 1click Editor colour science: lift/gamma/gain/offset wheels (ASC-CDL), 3D LUTs (.cube),
// highlight/shadow protection, skin protection, looks and the automatic grader.
// Pure C++ (no Android code).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace oc {

// One colour wheel: per-channel colour push (r+g+b = 0 for a pure tint) plus a master value.
struct Wheel {
  float r = 0, g = 0, b = 0, m = 0;
};

// Wheel from a position on the colour disc: hue angle in degrees (0 red, 120 green, 240 blue),
// radius (strength) and master.
Wheel polarWheel(float hueDeg, float radius, float master = 0.f);

// One set of primary controls.
//   slope  = (1 + gain.m + gain.c) * 2^exposure * whiteBalance
//   offset = offset.m + offset.c
//   power  = 2^(-2 * (gamma.m + gamma.c))
//   out    = ((in * slope + offset) * (1 - lift) + lift) ^ power      (ASC-CDL with a lift that keeps white fixed)
struct Layer {
  Wheel lift, gamma, gain, offset;
  float exposure = 0;                 // stops
  float blackPt = 0, whitePt = 1;     // levels
  float temp = 0, tint = 0;           // -1..1
  float shadows = 0, highlights = 0;  // -1..1 (Resolve style: + brightens that range)
  float shadowProt = 0;               // 0..1: soft toe, keeps shadow detail instead of crushing
  float highlightProt = 0;            // 0..1: soft shoulder, rolls highlights off instead of clipping
  float contrast = 1, pivot = 0.44f;
  float saturation = 1, vibrance = 0;
  float fade = 0;                     // lifted (matte) blacks
};

struct Effects {
  float clarity = 0;   // mid-tone local contrast
  float sharpen = 0;
  float glow = 0;      // highlight bloom / halation
  float grain = 0;
  float vignette = 0;
};

struct Grade {
  Layer match;          // shot-to-shot colour match against the hero scene (wheels only)
  Layer base;           // corrective layer (automatic analysis)
  Layer look;           // creative layer (look preset)
  Effects fx;
  float skinProtect = 0.5f;  // 0..1: keeps skin tones out of the creative layer
  float lutMix = 0.f;        // 0..1: amount of the loaded .cube LUT
  const float (*otC)[33] = nullptr;   // Solver 31: OKLab transport curves of this scene (null = off)
  float otAmt = 0.f;
  // Totals shown to the user (corrective + creative).
  Wheel total(int which) const;  // 0 lift, 1 gamma, 2 gain, 3 offset
};

// ------------------------------------------------------------------ .cube LUT
class CubeLut {
 public:
  bool parse(const std::string& text, std::string& err);
  bool valid() const { return n_ > 0; }
  int size() const { return n_; }
  void apply(float r, float g, float b, float* out) const;  // 0..1 in, 0..1 out
  std::string title;

 private:
  int n_ = 0;
  bool oneD_ = false;
  float dmin_[3] = {0, 0, 0}, dmax_[3] = {1, 1, 1};
  std::vector<float> d_;
};

// -------------------------------------------------------- measurements + auto grade
struct FrameStats {
  float p01 = 0, p05 = 0.05f, p50 = 0.45f, p95 = 0.9f, p99 = 0.98f;  // luma percentiles, 0..1
  float sat = 0.35f;            // mean HSV saturation
  float clipHi = 0, crush = 0;  // fraction of pixels above 0.97 / below 0.03
  float cast[3][3] = {};        // [shadows, mids, highlights][r,g,b] colour cast of neutral pixels
  float castW[3] = {0, 0, 0};   // confidence per band 0..1
  float skin = 0;               // fraction of skin-coloured pixels
  float meanY = 0.45f;
  float dark = 0;               // dark-channel (haze veil) 5th percentile, 0..1
  float sky = 0;                // fraction of bright low-saturation / blue pixels in the upper frame
  float noise = 0;              // estimated sensor noise sigma (8-bit levels)
};

// Looks
int lookCount();
const char* lookName(int idx);

// Builds the full grade for one shot from its measurements.
Grade makeGrade(const FrameStats& s, int lookIdx, bool customLut, float lutMix);
// Short description of what the automatic grader did, e.g. "Auto · low-light lift, ...".
std::string gradeLabel(const FrameStats& avg, int lookIdx, bool customLut);

// Largest absolute difference between all numeric controls (used to decide when to re-bake).
float gradeDistance(const Grade& a, const Grade& b);

// Skin-tone likelihood 0..1 for an RGB colour (0..1).
float skinMaskRgb(const float* rgb);

// ------------------------------------------------------------------- baking
constexpr int kLatN = 33;

// Evaluates the whole colour pipeline on a kLatN^3 lattice and stores full-range RGB codes (0..255)
// so every pixel needs only one tetrahedral lookup.
void bakeGrade(const Grade& g, const CubeLut* lut, bool bt709, std::vector<float>& table);

// One RGB colour (0..1) through the full pipeline (reference implementation used by bakeGrade).
void gradeRgb(const Grade& g, const CubeLut* lut, const float* in, float* out);

}  // namespace oc
