// Advanced audio DSP (spec Cluster 5 + Engine 1 #1 + Engine 3 #7): pure C++, no models.
//   Solver 41  minimum-statistics noise tracker driving a decision-directed Wiener gain (voiceStudio)
//   Engine 1 #1 spectral-flatness + crest-factor wind-gust detector (windGusts)
//   Solver 15  spectral-flux crossfade length (crossfadeMs)
//   Engine 3 #7 phase-coherent mid/side widener with a mono-foldback guard (widenStereo)
//   plus de-esser, three-band compressor and harmonic / percussive separation (HPSS).
#pragma once
#include <string>
#include <vector>

#include "audio.h"

namespace oc {

struct StudioReport { bool denoised = false, windGated = false, deessed = false, compressed = false; float windFrac = 0; float noiseDb = -90; };

// Per video frame wind-gust flag/score (0..1) from Wiener entropy (SFM), crest factor and low-band dominance (F40).
std::vector<float> windGusts(const Audio& a, double fps, int nFrames);

// Studio voice chain (F40): non-stationary noise tracking + Wiener denoise, local wind rumble filtering, de-ess, compression.
// amount 0..1. Mono or stereo.
StudioReport voiceStudio(Audio& a, float amount, double fps);
// The noise-tracking denoise stage on its own (no de-ess / compression), so its effect can be measured against a clean reference.
StudioReport voiceDenoise(Audio& a, float amount, double fps);

void deEss(Audio& a, float amount);
void multibandCompress(Audio& a, float amount);           // 3 bands (200 Hz / 3 kHz), gentle ratios, makeup by band
void widenStereo(Audio& a, float width);                  // width 1 = unchanged; > 1 wider above 300 Hz; mono compatible

// Harmonic / percussive split by median filtering of the magnitude spectrogram (Fitzgerald). Returns the percussive energy share 0..1.
float hpss(const Audio& mono, Audio& harmonic, Audio& percussive);

// Solver 15: crossfade length at a splice from the level and spectral difference of the two sides, clamped to 6..28 ms.
float crossfadeMs(float rmsA, float rmsB, float fluxA, float fluxB);

}  // namespace oc
