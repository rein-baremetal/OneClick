// Subject-aware effects: skin, light wrap, dolly zoom, heal, pin, tracer, highlight, Ken Burns, captions...
#include "font.h"
#include "fx.h"

namespace oc {

void safeRect(float aspect, int platform, float& x0, float& y0, float& x1, float& y1) {
  if (aspect < 0.7f || platform == 1) { x0 = 0.06f; x1 = 0.86f; y0 = 0.12f; y1 = 0.74f; }  // clear of the like/comment rail + caption bar
  else { x0 = 0.05f; x1 = 0.95f; y0 = 0.06f; y1 = 0.90f; }
}

// Spec 21: skin vectorscope lock - pulls skin hues onto the I-line (about 123 degrees in YIQ).
void fxSkinLock(Img& im, float amount) {
  const float target = 123.f * kPi / 180.f;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float rgb[3] = {o[0] / 255.f, o[1] / 255.f, o[2] / 255.f};
        const float m = skinMaskRgb(rgb);
        if (m < 0.05f) continue;
        const float Y = 0.299f * o[0] + 0.587f * o[1] + 0.114f * o[2];
        const float I = 0.596f * o[0] - 0.274f * o[1] - 0.322f * o[2], Q = 0.211f * o[0] - 0.523f * o[1] + 0.312f * o[2];
        const float mag = std::sqrt(I * I + Q * Q), ang = std::atan2(Q, I);
        float d = target - ang;
        while (d > kPi) d -= 2 * kPi;
        while (d < -kPi) d += 2 * kPi;
        const float na = ang + clampf(d, -0.26f, 0.26f) * m * amount;
        const float I2 = mag * std::cos(na), Q2 = mag * std::sin(na);
        o[0] = to8(Y + 0.956f * I2 + 0.621f * Q2);
        o[1] = to8(Y - 0.272f * I2 - 0.647f * Q2);
        o[2] = to8(Y - 1.106f * I2 + 1.703f * Q2);
      }
  });
}

// Physics 18: subsurface scattering - red light bleeds into skin shadows, softening them.
void fxSSS(Img& im, float amount) {
  Img b;
  blurImg(im, b, 0.006f * im.w);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float rgb[3] = {o[0] / 255.f, o[1] / 255.f, o[2] / 255.f};
        const float m = skinMaskRgb(rgb);
        if (m < 0.05f) continue;
        const uint8_t* q = b.px(x, y);
        o[0] = to8(o[0] + (q[0] - o[0]) * 0.55f * m * amount + 6.f * m * amount);
        o[1] = to8(o[1] + (q[1] - o[1]) * 0.30f * m * amount);
        o[2] = to8(o[2] + (q[2] - o[2]) * 0.22f * m * amount);
      }
  });
}

// Spec 21: light wrap - background light spills a little way onto the subject's edge.
void fxLightWrap(Img& im, FxCtx& c, float amount) {
  if (!c.hasSubject) return;
  Img b;
  blurImg(im, b, 0.02f * im.w);
  const float R = c.subjR;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float dx = x - c.subjX, dy = y - c.subjY, d = std::sqrt(dx * dx + dy * dy);
        const float ring = sstep(R * 0.55f, R * 1.0f, d) * (1.f - sstep(R * 1.0f, R * 1.35f, d));
        if (ring < 0.01f) continue;
        uint8_t* o = im.px(x, y);
        const uint8_t* q = b.px(x, y);
        const float w = ring * amount * 0.4f;
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + std::max(0.f, (float)q[k] - o[k]) * w);
      }
  });
}

void fxTrackedVignette(Img& im, FxCtx& c, float amount) {
  const float cx = c.hasSubject ? c.subjX : im.w * 0.5f, cy = c.hasSubject ? c.subjY : im.h * 0.5f;
  fxVignette(im, amount * 0.9f, cx, cy, im.w * 0.75f, im.w * 0.75f);
}

// Spec 23: dolly zoom (vertigo) - the subject keeps its size while the background scale changes.
void fxDolly(Img& im, FxCtx& c, float amount) {
  const float p = clampf(c.sceneT / std::max(0.5f, (float)(c.sceneLen / c.fps)), 0.f, 1.f);
  const float s = 1.f + 0.22f * amount * p;
  const Img src = im;
  const float cx = c.hasSubject ? c.subjX : im.w * 0.5f, cy = c.hasSubject ? c.subjY : im.h * 0.5f, R = c.subjR;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        const float dx = x - cx, dy = y - cy, d = std::sqrt(dx * dx + dy * dy);
        const float keep = 1.f - sstep(R * 1.1f, R * 2.2f, d);  // subject region unscaled
        const float sc = 1.f + (s - 1.f) * (1.f - keep);
        float rgb[3];
        sampleRgb(src, cx + dx / sc, cy + dy / sc, rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

// Spec 25: blemish / sensor-dust healer - small outliers on skin are replaced by their neighbourhood.
void fxHeal(Img& im, float amount) {
  Img b;
  blurImg(im, b, 2.2f);
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float rgb[3] = {o[0] / 255.f, o[1] / 255.f, o[2] / 255.f};
        const float m = skinMaskRgb(rgb);
        if (m < 0.2f) continue;
        const uint8_t* q = b.px(x, y);
        const float diff = std::fabs(lumaOf(o) - lumaOf(q));
        const float w = sstep(5.f, 14.f, diff) * (1.f - sstep(30.f, 50.f, diff)) * m * amount;  // spots, not real edges
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] + (q[k] - o[k]) * w);
      }
  });
}

namespace {
void disc(Img& im, float cx, float cy, float r, const uint8_t col[3], float a) {
  for (int y = std::max(0, (int)(cy - r - 1)); y <= std::min(im.h - 1, (int)(cy + r + 1)); y++)
    for (int x = std::max(0, (int)(cx - r - 1)); x <= std::min(im.w - 1, (int)(cx + r + 1)); x++) {
      const float d = std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
      const float k = a * clampf(r + 0.7f - d, 0.f, 1.f);
      if (k <= 0) continue;
      uint8_t* o = im.px(x, y);
      for (int q = 0; q < 3; q++) o[q] = to8(o[q] + (col[q] - o[q]) * k);
    }
}
void line(Img& im, float x0, float y0, float x1, float y1, float r, const uint8_t col[3], float a) {
  const float len = std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
  const int n = std::max(1, (int)(len / std::max(1.f, r * 0.6f)));
  for (int i = 0; i <= n; i++) disc(im, x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, r, col, a);
}
}  // namespace

// Spec 26: planar pin - a label locked to the tracked point (stabilised track, so it never swims).
void fxPin(Img& im, FxCtx& c, float amount) {
  if (!c.hasSubject) return;
  const uint8_t white[3] = {255, 255, 255}, accent[3] = {255, 214, 10};
  const float x = c.subjX, y = c.subjY, r = std::max(6.f, c.subjR * 0.12f);
  const float a = amount * sstep(0.f, 0.4f, c.sceneT);
  disc(im, x, y, r * 1.6f, white, 0.35f * a);
  disc(im, x, y, r, accent, a);
  const int sc = std::max(2, im.w / 320);
  const float bx = x + c.subjR * 0.9f, by = y - c.subjR * 1.1f;
  line(im, x + r, y - r, bx, by + 4.f * sc, std::max(1.2f, sc * 0.6f), white, 0.9f * a);
  const char* txt = "LOCKED";
  const int tw = textWidth(txt, sc), th = 7 * sc;
  for (int yy = (int)by - 3 * sc; yy < (int)by + th + 3 * sc; yy++)
    for (int xx = (int)bx - 3 * sc; xx < (int)bx + tw + 3 * sc; xx++)
      if (xx >= 0 && yy >= 0 && xx < im.w && yy < im.h) {
        uint8_t* o = im.px(xx, yy);
        for (int k = 0; k < 3; k++) o[k] = to8(o[k] * (1.f - 0.55f * a));
      }
  drawText(im, txt, (int)bx, (int)by, sc, white, a);
}

// Spec 40: ball / athlete tracer - glowing trail along the tracked path.
void fxTracer(Img& im, FxCtx& c, float amount) {
  if (!c.plan) return;
  const int N = 36;
  const uint8_t col[3] = {120, 235, 255}, hot[3] = {255, 255, 255};
  Img layer(im.w, im.h);
  float px = 0, py = 0;
  bool have = false;
  for (int i = N; i >= 0; i--) {
    const int j = c.frame - i;
    if (j < 0 || j >= c.plan->size() || c.plan->f[j].scene != c.scene) { have = false; continue; }
    const PlanFrame& pj = c.plan->f[j];
    if (pj.track.conf < 0.3f) { have = false; continue; }
    float x, y;
    srcToOut(c, pj, pj.track.x, pj.track.y, x, y);
    if (have) {
      const float k = 1.f - (float)i / N;
      line(layer, px, py, x, y, (1.5f + 4.f * k) * c.w / 1280.f * 1.6f, col, 0.85f * k);
    }
    px = x; py = y; have = true;
  }
  Img g;
  blurImg(layer, g, 0.006f * im.w);
  for (size_t i = 0; i < im.d.size(); i++) {
    const float s = std::min(255.f, layer.d[i] + g.d[i] * 0.9f) * amount;
    im.d[i] = to8(255.f - (255.f - im.d[i]) * (255.f - s) / 255.f);
  }
  if (have) disc(im, px, py, 4.f * c.w / 1280.f * 1.6f, hot, 0.9f * amount);
}

// Spec 36: document highlight strip - a translucent marker sweeping under the tracked point (multiply blend).
void fxHighlightStrip(Img& im, FxCtx& c, float amount) {
  const float cy = c.hasSubject ? c.subjY : im.h * 0.5f, hh = 0.03f * im.h;
  const float reveal = sstep(0.f, 0.6f, c.sceneT);
  const float x0 = im.w * 0.08f, x1 = x0 + (im.w * 0.84f) * reveal;
  const float col[3] = {255.f, 236.f, 60.f};
  for (int y = std::max(0, (int)(cy - hh)); y < std::min(im.h, (int)(cy + hh)); y++) {
    const float edge = clampf((hh - std::fabs(y - cy)) / 2.f, 0.f, 1.f);
    for (int x = std::max(0, (int)x0); x < std::min(im.w, (int)x1); x++) {
      uint8_t* o = im.px(x, y);
      for (int k = 0; k < 3; k++) o[k] = to8(o[k] * (1.f - 0.62f * amount * edge + 0.62f * amount * edge * col[k] / 255.f));
    }
  }
}

// Spec 35: Ken Burns 2.5D - slow push-in with a little parallax between subject and background.
void fxKenBurns(Img& im, FxCtx& c, float amount) {
  const float p = clampf((float)(c.frame - (c.plan->scenes.empty() ? 0 : c.plan->scenes[c.scene].start)) / std::max(1, c.sceneLen), 0.f, 1.f);
  const float e = p * p * (3.f - 2.f * p);
  const float s = 1.f + 0.16f * amount * e;
  const float cx = im.w * (0.5f + (c.subjX / im.w - 0.5f) * 0.4f * e), cy = im.h * (0.5f + (c.subjY / im.h - 0.5f) * 0.4f * e);
  const Img src = im;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        float fg = 0;
        if (c.hasSubject) {
          const float dx = x - c.subjX, dy = y - c.subjY;
          fg = 1.f - sstep(c.subjR * 1.2f, c.subjR * 2.5f, std::sqrt(dx * dx + dy * dy));
        }
        const float sc = s * (1.f + 0.035f * amount * e * fg);
        float rgb[3];
        sampleRgb(src, cx + (x - im.w * 0.5f) / sc, cy + (y - im.h * 0.5f) / sc, rgb);
        uint8_t* o = im.px(x, y);
        o[0] = to8(rgb[0]); o[1] = to8(rgb[1]); o[2] = to8(rgb[2]);
      }
  });
}

// Spec 33: WhatsApp compression pre-compensator - restores detail and colour that H.264 at low rates will eat and
// dithers smooth gradients so they do not band.
void fxCompress(Img& im, FxCtx& c, float amount) {
  fxSharpen(im, 0.35f * amount);
  uint32_t s = c.seed ^ 0x51ed270bu;
  parallelFor(im.h, 64, [&](int y0, int y1) {
    for (int y = y0; y < y1; y++)
      for (int x = 0; x < im.w; x++) {
        uint8_t* o = im.px(x, y);
        const float l = lumaOf(o);
        const uint8_t* r = im.px(std::min(im.w - 1, x + 1), y);
        const uint8_t* d = im.px(x, std::min(im.h - 1, y + 1));
        const float g = std::fabs(l - lumaOf(r)) + std::fabs(l - lumaOf(d));
        const float flat = 1.f - sstep(2.f, 8.f, g);
        const float n = ((hash32(s + (uint32_t)(y * 4099 + x)) & 0xff) / 255.f - 0.5f) * 2.4f * flat * amount;
        for (int k = 0; k < 3; k++) o[k] = to8(l + (o[k] - l) * (1.f + 0.06f * amount) + n);
      }
  });
}

// Spec 28: stock-to-camera blend - brings the grain of cleaner (stock) shots up to the hero camera's noise level.
void fxNoiseMatch(Img& im, FxCtx& c, float amount) {
  float hero = 0;
  for (auto& s : c.plan->scenes) if (s.hero) hero = s.stats.noise;
  const float diff = hero - c.pf->stats.noise;
  if (diff < 0.8f) return;
  fxGrain(im, clampf(diff / 10.f, 0.f, 0.6f) * amount, c.seed ^ 0x77u);
}

// Spec 13: multi-frame super-resolution proxy - neighbours are already aligned and fused by the temporal denoiser;
// this recovers edge detail with a wide-radius unsharp and local contrast.
void fxSuperRes(Img& im, float amount) {
  fxSharpen(im, 0.7f * amount);
  fxClarity(im, 0.25f * amount);
}

// Spec 31 (render half): karaoke-style captions inside the platform safe zone. Text comes from the caption track.
void fxCaptions(Img& im, FxCtx& c, float amount) {
  if (!c.caption || !*c.caption) return;
  float sx0, sy0, sx1, sy1;
  safeRect(c.aspect, c.aspect < 0.7f ? 1 : 0, sx0, sy0, sx1, sy1);
  std::string txt(c.caption);
  for (auto& ch : txt) if (ch >= 'a' && ch <= 'z') ch -= 32;
  const int maxW = (int)((sx1 - sx0) * im.w);
  int sc = std::max(2, im.w / 160);
  while (sc > 2 && textWidth("MMMMMMMMMMMMMM", sc) > maxW) sc--;
  const int perLine = std::max(6, maxW / (6 * sc));
  std::vector<std::string> lines;
  std::string cur;
  std::vector<std::string> words;
  { size_t i = 0; while (i < txt.size()) { size_t j = txt.find(' ', i); if (j == std::string::npos) j = txt.size(); if (j > i) words.push_back(txt.substr(i, j - i)); i = j + 1; } }
  for (auto& w : words) {
    if (!cur.empty() && (int)(cur.size() + 1 + w.size()) > perLine) { lines.push_back(cur); cur.clear(); }
    cur += (cur.empty() ? "" : " ") + w;
  }
  if (!cur.empty()) lines.push_back(cur);
  if (lines.size() > 2) lines.resize(2);
  const int active = (int)(clampf(c.captionT, 0.f, 0.999f) * std::max<size_t>(1, words.size()));
  const float pop = sstep(0.f, 0.12f, c.captionT);
  const int lh = 10 * sc;
  int y = (int)(sy1 * im.h) - (int)lines.size() * lh;
  int wi = 0;
  const uint8_t white[3] = {255, 255, 255}, yel[3] = {255, 214, 10};
  for (auto& ln : lines) {
    int x = (int)((sx0 + sx1) * 0.5f * im.w) - textWidth(ln.c_str(), sc) / 2;
    size_t i = 0;
    while (i < ln.size()) {
      size_t j = ln.find(' ', i);
      if (j == std::string::npos) j = ln.size();
      const std::string w = ln.substr(i, j - i);
      drawText(im, w.c_str(), x, y + (int)((1.f - pop) * 4 * sc), sc, wi == active ? yel : white, amount * pop);
      x += (int)(w.size() + 1) * 6 * sc;
      wi++;
      i = j + 1;
    }
    y += lh;
  }
}

}  // namespace oc
