// Object tracker: zero-mean normalised cross-correlation (ZNCC) with sub-pixel peak refinement,
// scale hypotheses (0.9x / 1.1x templates), camera-motion compensation + velocity prediction, drift correction against the first template,
// occlusion handling (predict, then re-acquire by searching the whole frame). Pure C++.
#pragma once
#include <cstdint>
#include <vector>

#include "motion.h"

namespace oc {

struct TrackSample {
  float x = 0, y = 0;   // thumbnail pixels
  float conf = 0;       // 0..1 match score
  uint8_t state = 0;    // 0 not started, 1 locked, 2 predicting (object hidden / lost)
  float fbErr = 0;      // forward-backward check: distance (thumb px) the match lands from where it started when searched back
};

class Tracker {
 public:
  void init(int w, int h);
  bool started() const { return started_; }
  int pyramidRescues() const { return pyramidHits_; }   // diagnostics: wide coarse-to-fine searches that beat the local window
  int fbRejections() const { return fbRejects_; }       // diagnostics: matches thrown out by the forward-backward check
  int scaleAdaptations() const { return scaleHits_; }   // how often a 0.9x / 1.1x template beat the plain one (diagnostics)
  void start(const uint8_t* gray, float x, float y);
  // Camera motion cam (previous -> current frame) is used to predict where the object moves.
  TrackSample step(const uint8_t* gray, const Sim& cam);
  // After a hard scene cut: forget the position and look for the object again.
  void sceneCut() { lost_ = true; miss_ = 1000; vx_ = vy_ = 0; }

  // Picks the most "independently moving" patch between two frames (after removing camera motion).
  static bool pickMoving(const uint8_t* prev, const uint8_t* cur, int w, int h, const Sim& cam, float& x, float& y,
                         float& energy);
  // Picks the best textured patch near the centre (fallback when nothing moves).
  static bool pickTextured(const uint8_t* gray, int w, int h, float& x, float& y);

 private:
  static constexpr int P = 33, H = 16;
  struct Patch {
    std::vector<float> t;  // zero-mean template, P*P
    float norm = 0;
  };
  void makePatch(const uint8_t* g, float x, float y, Patch& out) const;
  float zncc(const Patch& tp, int x0, int y0) const;  // top-left of window in current frame
  float search(const Patch& tp, int cx, int cy, int rad, int stride, float& bx, float& by, float* map, int mapW) const;
  void integral(const uint8_t* g);
  // coarse-to-fine pyramid (1/4 -> 1/2 -> full) for fast motion and re-acquisition
  struct Lvl { int w = 0, h = 0; std::vector<uint8_t> g; std::vector<double> s, s2; void build(const uint8_t* src, int sw, int sh); };
  struct PyrPatch { std::vector<float> t; float norm = 0; int p = 0; };
  static void shrinkPatch(const std::vector<float>& src, int P, std::vector<float>& dst, float& norm);
  static float lvlSearch(const Lvl& L, const PyrPatch& tp, int cx, int cy, int rad, int& bx, int& by);
  bool pyramidFind(const Patch& tp, float predX, float predY, int radFull, float& bx, float& by, float& sc);
  float fbCheck(const uint8_t* gray, float fx, float fy);   // forward-backward error in thumb px

  int w_ = 0, h_ = 0;
  bool started_ = false, lost_ = false;
  int miss_ = 0, frame_ = 0, scaleHits_ = 0, pyramidHits_ = 0, fbRejects_ = 0;
  float x_ = 0, y_ = 0, vx_ = 0, vy_ = 0;
  Patch anchor_, adapt_;
  const uint8_t* g_ = nullptr;
  std::vector<double> sum_, sum2_;
  Lvl l1_, l2_;
  std::vector<uint8_t> prevG_, curG_; bool haveCur_ = false; std::vector<double> prevSum_, prevSum2_; bool havePrev_ = false;
};

}  // namespace oc
