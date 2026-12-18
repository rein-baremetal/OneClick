// Shareable recipe (spec Solver 20 compact plan, Solver 50 integrity, F23): the decisions of an edit in ~0.5 KB of text,
// guarded by a CRC32C. Replaying a recipe on another clip applies the same effect strengths and the same Look DNA.
#pragma once
#include <cstring>
#include <string>
#include <vector>

#include "colorsci.h"
#include "engine_types.h"
#include "guard.h"

namespace oc {

inline std::string encodeRecipe(const FxParams& f, const std::string& lookDnaB64) {
  std::vector<uint8_t> b; b.push_back('O'); b.push_back('R'); b.push_back(1); b.push_back((uint8_t)FX_COUNT);
  for (int i = 0; i < FX_COUNT; i++) b.push_back((uint8_t)std::max(0, std::min(255, (int)std::lround(f.s[i] * 200.f))));
  auto put16 = [&](float v, float scale) { const int q = std::max(-32768, std::min(32767, (int)std::lround(v * scale))); b.push_back(q & 255); b.push_back((q >> 8) & 255); };
  put16(f.shutter, 1000); put16(f.lufsTarget, 100); put16(f.stabFeel, 1000); put16(f.paceSec, 1000); put16(f.grainBoost, 1000); put16(f.otMatch, 1000); put16(f.fill, 1000); put16(f.existingBlur, 1000);
  b.push_back((uint8_t)f.dofMode); b.push_back((uint8_t)f.particleKind);
  LookDna d; const bool haveDna = LookDna::fromBase64(lookDnaB64, d);
  b.push_back(haveDna ? 1 : 0); if (haveDna) b.insert(b.end(), d.b, d.b + 256);
  const uint32_t c = crc32c(b.data(), b.size()); for (int k = 0; k < 4; k++) b.push_back((uint8_t)(c >> (8 * k)));
  return "OCR1-" + base64Encode(b.data(), b.size());
}

inline bool decodeRecipe(const std::string& text, FxParams& f, std::string& lookDnaB64) {
  if (text.compare(0, 5, "OCR1-") != 0) return false;
  std::vector<uint8_t> b; if (!base64Decode(text.substr(5), b) || b.size() < 4 + FX_COUNT + 16 + 3 + 4) return false;
  const size_t n = b.size() - 4; const uint32_t c = (uint32_t)b[n] | (uint32_t)b[n + 1] << 8 | (uint32_t)b[n + 2] << 16 | (uint32_t)b[n + 3] << 24;
  if (crc32c(b.data(), n) != c) return false;                       // corrupted or edited by hand: refuse, never guess
  if (b[0] != 'O' || b[1] != 'R' || b[2] != 1 || b[3] != FX_COUNT) return false;
  size_t p = 4; FxParams r; for (int i = 0; i < FX_COUNT; i++) r.s[i] = b[p++] / 200.f;
  auto get16 = [&](float scale) { const int16_t q = (int16_t)(b[p] | b[p + 1] << 8); p += 2; return q / scale; };
  r.shutter = get16(1000); r.lufsTarget = get16(100); r.stabFeel = get16(1000); r.paceSec = get16(1000); r.grainBoost = get16(1000); r.otMatch = get16(1000); r.fill = get16(1000); r.existingBlur = get16(1000);
  r.dofMode = b[p++]; r.particleKind = b[p++];
  lookDnaB64.clear();
  if (b[p++] == 1) { if (p + 256 > n) return false; LookDna d; std::memcpy(d.b, &b[p], 256); if (!d.valid()) return false; lookDnaB64 = d.toBase64(); }
  f = r; return true;
}

}  // namespace oc
