// YUV <-> RGB helpers shared by the analyser and the renderer.
#pragma once
#include "engine_types.h"
#include "util.h"

namespace oc {

inline int pixY(const SrcFrame& f, int x, int y) {
  return f.y.data[(size_t)y * f.y.rowStride + (size_t)x * f.y.pixStride];
}
inline int pixU(const SrcFrame& f, int x, int y) {
  return f.u.data[(size_t)(y >> 1) * f.u.rowStride + (size_t)(x >> 1) * f.u.pixStride];
}
inline int pixV(const SrcFrame& f, int x, int y) {
  return f.v.data[(size_t)(y >> 1) * f.v.rowStride + (size_t)(x >> 1) * f.v.pixStride];
}

// BT.2020 non-constant-luminance Y'CbCr to RGB (HDR sources, before tone-mapping).
inline void yuvToRgb2020(int Y, int U, int V, float& r, float& g, float& b) {
  const float yf = (Y - 16) * (255.f / 219.f), cb = (U - 128) * (255.f / 224.f), cr = (V - 128) * (255.f / 224.f);
  r = clampf(yf + 1.4746f * cr, 0, 255); g = clampf(yf - 0.16455f * cb - 0.57135f * cr, 0, 255); b = clampf(yf + 1.8814f * cb, 0, 255);
}

// Video-range Y'CbCr to full-range RGB (0..255).
inline void yuvToRgb(int Y, int U, int V, bool bt709, float& r, float& g, float& b) {
  const float yf = (Y - 16) * (255.f / 219.f);
  const float cb = (U - 128) * (255.f / 224.f);
  const float cr = (V - 128) * (255.f / 224.f);
  if (bt709) {
    r = yf + 1.5748f * cr;
    g = yf - 0.1873f * cb - 0.4681f * cr;
    b = yf + 1.8556f * cb;
  } else {
    r = yf + 1.402f * cr;
    g = yf - 0.3441f * cb - 0.7141f * cr;
    b = yf + 1.772f * cb;
  }
  r = clampf(r, 0, 255);
  g = clampf(g, 0, 255);
  b = clampf(b, 0, 255);
}

// Full-range RGB (0..255) to video-range Y'CbCr codes.
inline void rgbToYuv(float r, float g, float b, bool bt709, float& Y, float& U, float& V) {
  const float kr = bt709 ? 0.2126f : 0.299f, kb = bt709 ? 0.0722f : 0.114f, kg = 1.f - kr - kb;
  const float y = kr * r + kg * g + kb * b;
  const float cb = (b - y) / (bt709 ? 1.8556f : 1.772f);
  const float cr = (r - y) / (bt709 ? 1.5748f : 1.402f);
  Y = 16.f + y * (219.f / 255.f);
  U = 128.f + cb * (224.f / 255.f);
  V = 128.f + cr * (224.f / 255.f);
}

}  // namespace oc
