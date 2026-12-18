// Camera motion estimation: Shi-Tomasi corners, pyramidal Lucas-Kanade with forward-backward
// checking, RANSAC similarity fit (translation + rotation + zoom), and scene-cut detection.
// Works on small grey thumbnails. Pure C++.
#pragma once
#include <cstdint>
#include <vector>

namespace oc {

// q = [[a,-b],[b,a]] * p + (tx,ty), with p and q measured from the picture centre, in thumbnail pixels.
struct Sim {
  float a = 1, b = 0, tx = 0, ty = 0;
};

struct Feature {
  float x = 0, y = 0;  // normalised 0..1 in the current frame
  bool inlier = false;
};

struct MotionResult {
  Sim m;                 // motion of the picture content from the previous to this frame
  int nFeat = 0, nInl = 0;
  float inlRatio = 0;    // inliers / tracked features
  float resid = 0;       // mean grey difference after aligning the previous frame
  float histDiff = 0;    // 0..1 brightness-histogram change
  bool cut = false;      // hard scene cut
  bool reliable = false; // enough consistent features
};

class MotionEstimator {
 public:
  void init(int w, int h);
  // gray: w*h thumbnail of the current frame. The first call (or the first after restart) returns identity.
  MotionResult step(const uint8_t* gray);
  const std::vector<Feature>& features() const { return feats_; }
  void restart() { havePrev_ = false; }

 private:
  struct Level {
    int w = 0, h = 0;
    std::vector<float> d;
  };
  static constexpr int kLevels = 3;
  void build(const uint8_t* gray, Level* pyr);
  void detect(std::vector<float>& px, std::vector<float>& py);
  bool lk(const Level* A, const Level* B, float x, float y, float gx, float gy, float& dx, float& dy, float& err) const;
  void globalGuess(float& gx, float& gy) const;
  float residual(const Sim& s) const;

  int w_ = 0, h_ = 0;
  bool havePrev_ = false;
  Level prev_[kLevels], cur_[kLevels];
  float histPrev_[32] = {};
  std::vector<Feature> feats_;
  uint32_t rng_ = 12345;
};

}  // namespace oc
