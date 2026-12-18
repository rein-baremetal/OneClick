// Colour science (spec Cluster 4, R09): OKLab / ICtCp, 1D Wasserstein optimal-transport Look DNA (Solver 31),
// Planckian-locus white balance (Solver 33), entropy auto-exposure (Solver 34), OKLab Mahalanobis skin ellipse (Solver 36),
// ICtCp chroma-preserving gamut guard (Solver 32). Pure C++, no allocations in the per-pixel paths.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace oc {

// ---- colour spaces (sRGB 0..1 in / out; OKLab L 0..1, a/b about -0.4..0.4)
void srgbToOklab(const float rgb[3], float lab[3]);
void oklabToSrgb(const float lab[3], float rgb[3]);          // result may leave 0..1; see gamutClip
void gamutClip(float rgb[3]);                                 // pull an out-of-gamut colour in along the chroma axis (keeps hue and lightness)
void rgbToICtCp(const float rgb[3], float ictcp[3]);          // sRGB display light, SDR reference white = 203 nit in PQ
void ictcpToRgb(const float ictcp[3], float rgb[3]);

// ---- Look DNA: 256 bytes = 'OC' + version + 3 x 80 quantiles (OKLab L, a, b) + CRC32C
constexpr int kDnaQ = 80;
struct OkHist {                                               // accumulates the colour distribution of a scene
  float c[3][128] = {};
  void add(const uint8_t* rgb8, int count);                   // count RGB triples
  float total() const;
};
struct LookDna {
  uint8_t b[256] = {};
  bool valid() const;
  void fromHist(const OkHist& h);
  std::string toBase64() const;
  static bool fromBase64(const std::string& s, LookDna& out);   // false on bad length / magic / checksum
  void quantiles(float q[3][kDnaQ]) const;                      // decoded OKLab quantiles
};
// T_c(x) = F_hero^-1(F_clip(x)) sampled at 33 knots over each channel's domain; knots are in the channel's own units.
void transportCurves(const LookDna& hero, const LookDna& clip, float curves[3][33]);
// Applies the curves to one sRGB colour (0..1) with strength amount 0..1; chroma moves as one (a/b share their luma-dependent gain).
void applyTransport(const float curves[3][33], float amount, const float in[3], float out[3]);

// ---- Solver 33: Planckian isotherm white balance. Input: mean scene chromaticity as linear-ish sRGB 0..1.
struct WbResult { float kelvin = 6500, tint = 0, gain[3] = {1, 1, 1}; };
WbResult planckianWb(const float meanRgb[3]);

// ---- Solver 34: entropy auto-exposure over a 256-bin luma histogram (counts). Returns the EV offset (-2..+2).
float entropyExposure(const float hist[256]);

// ---- Solver 36: elliptical skin distance in OKLab, weight 0..1 (exp(-0.5 D^2)).
float skinWeightOk(const float rgb[3]);

}  // namespace oc
