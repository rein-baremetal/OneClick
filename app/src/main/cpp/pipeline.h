#pragma once
#include <functional>
#include <string>
#include <vector>

#include "director.h"
#include "live.h"

namespace oc {

// Returns "key=value" lines describing the video (empty string if unreadable).
std::string probe(int fd);

struct EditRequest {
  int inFd = -1;
  int musicFd = -1;              // optional music file
  std::string outPath;
  int rotation = 0;
  int look = 0;                  // 0 = Auto, 1.. = looks (see grade.cpp)
  int pillMask = 0;              // bit per PillId
  bool oneClick = true;          // false = manual: stabiliser + grade only
  float tapX = -1, tapY = -1;    // tapped target in the DISPLAYED picture, normalised
  long long tapUs = 0;
  float lutMix = 1.f;
  std::string cube;              // .cube LUT text
  std::string whisperModel;      // path to ggml model, empty = none
  bool captions = true;          // the caption switch (ON by default)
  std::string styleText;         // .ocstyle preset, empty = none
  // multi-clip project (clipFds.size() > 1 switches to the multi-clip source; inFd is then ignored)
  std::vector<int> clipFds, clipRot;
  std::vector<int> clipStock;    // 1 = stock footage
  unsigned multiMask = 0;        // MC_* bits from the clip picker
  int extAudioFd = -1;           // optional external recorder (multicam master audio)
  int platform = 0;              // export preset (Platform in job.h)
  long long targetBytes = 0;     // exact size target, 0 = none
  // second-wave options (set through setOptions so the long JNI signatures stay stable)
  bool reveal = false;           // F21: animated before/after wipe at the start
  int hookPick = 0;              // F28: 1..3 uses that ranked opener
  float adjust[5] = {1.f, 0.f, 0.f, 1.f, 0.f};   // F13: strength, contrast, warmth, stabilization, denoise
  std::string recipe, refLookDna;                // F23 / F24
  double bitrateScale = 1.0;     // from the "bitrate" option
  long long freeBytes = 0;       // F47: free storage, 0 = unknown
};

// Options for the NEXT edit(): "key=value" lines: reveal, hook, adjust (5 comma separated floats), recipe, ref, free, bitrate (scale, 0.3..1). Cleared after use.
void setOptions(const std::string& text);
// Taste learner (Solver 5): the state is a base64 string of 32 bytes. slider 0..4 = strength, contrast, warmth, stabilization, denoise.
std::string tasteUpdate(const std::string& state, int slider, float value);
std::string tasteRead(const std::string& state);   // "w0,w1,w2,w3,w4" learned slider preferences

struct EditCallbacks {
  std::function<void(int pct, int phase)> progress;                       // phase 0 analysing, 1 rendering
  std::function<void(int kind, const std::vector<float>&, const Thumb*, const Thumb*)> telemetry;
  std::function<void(const Direction&)> direction;
  std::function<void(int sec)> eta;                                       // time left, measured
};

// Whole job. Returns "OK|<label>|<WxH>|<frames>|<seconds>|<category>[\n<srt>]", "CANCEL" or "ERR|<message>".
std::string edit(const EditRequest& rq, const EditCallbacks& cb);

// Style cloner: Pass 1 over a reference video -> ".ocstyle" text ("ERR|msg" on failure).
std::string styleFromVideo(int fd, int rotation);

void requestCancel();
void setThermalLevel(int level);  // PowerManager thermal status 0..3+

}  // namespace oc
