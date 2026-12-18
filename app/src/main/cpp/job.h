// The whole edit as a platform-independent job: Pass 1 (analyse) -> Pass 2 (direct + solve + timeline + audio) ->
// Pass 3 (render). Android supplies a FrameSource (MediaCodec) and a FrameSink (MediaCodec + muxer); the PC test
// harness supplies raw-file versions, so all of this logic is tested off-device.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio.h"
#include "director.h"
#include "live.h"

namespace oc {

struct FrameSource {
  virtual ~FrameSource() = default;
  virtual bool segmentStart() const { return false; }  // the frame returned by the last next() starts a new clip / angle segment
  // 1 = frame (valid until the next call), 0 = end of stream, -1 = error
  virtual int next(SrcFrame& f, int64_t& ptsUs) = 0;
  virtual void release() {}
  virtual bool seek(int64_t ptsUs) = 0;   // to the sync frame at or before ptsUs
  // Presentation times of every video sample (microseconds), cheap to read from the container without decoding.
  // Lets the job detect variable frame rate before any work starts (F02 / F48). false = not available.
  virtual bool sampleTimes(std::vector<int64_t>& /*out*/) { return false; }
};

struct FrameSink {
  virtual ~FrameSink() = default;
  virtual void setBitrate(double /*bitsPerSecond*/) {}                      // optional: video bitrate chosen by the job (target size / platform)
  virtual bool begin(int w, int h, double fps, const Audio* audio) = 0;  // audio already final (may be null)
  virtual bool acquire(DstFrame& d) = 0;                                   // buffer to fill for the next frame
  virtual bool submit(int64_t ptsUs) = 0;
  virtual bool finish() = 0;
};

struct ClipSeg { int clip = 0; double t0 = 0, t1 = 0; };   // seconds inside a clip (multi-clip / multicam edit list)

// Documented error taxonomy (spec 161): the Kotlin layer maps each code to one message + one recovery action.
enum class JobErr { None = 0, Codec, Storage, Thermal, Cancel, Plan, Memory };
const char* jobErrName(JobErr e);

// Export presets (spec F22). Values are plan parameters, not UI strings.
enum Platform : int { PLAT_NONE = 0, PLAT_SHORT = 1 /*TikTok / Reels / Shorts*/, PLAT_YOUTUBE = 2, PLAT_WHATSAPP = 3 /*<16 MB*/, PLAT_PODCAST = 4 };
struct PlatformProfile { int maxLongEdge; double lufs; double targetBytes; };
PlatformProfile platformProfile(int platform);

// Adjust drawer (F13): five neutral-by-default sliders mapped onto existing engine parameters.
struct Adjust {
  float strength = 1.f;        // 0..1.5  overall strength of the enhancement (scales every look / finishing effect)
  float contrast = 0.f;        // -1..1
  float warmth = 0.f;          // -1..1   (cool .. warm)
  float stabilization = 1.f;   // 0..1    1 = locked off, 0 = keep the handheld feel
  float denoise = 0.f;         // -1..1   offset on top of the automatic noise reduction
  bool neutral() const { return strength == 1.f && contrast == 0.f && warmth == 0.f && stabilization == 1.f && denoise == 0.f; }
};

// One candidate opener from the hook ranker (F28 / F39).
struct HookCand { double startSec = 0; int score = 0; std::string reason; };

struct JobCfg {
  int srcW = 0, srcH = 0, rotation = 0;
  double fps = 30;
  int64_t durationUs = 0;
  int lookIdx = 0;
  float tapX = -1, tapY = -1;             // stored-frame normalised (already de-rotated), -1 = none
  int64_t tapUs = 0;
  unsigned pillMask = 0;
  std::string cubeText;                   // .cube LUT (empty = none)
  float lutMix = 1.f;
  const Audio* audio = nullptr;           // decoded source audio (may be null)
  const Audio* music = nullptr;           // optional music bed
  std::string whisperModel;               // path to a ggml model (empty = none)
  bool oneClick = true;                   // false = manual: only the grade + stabiliser (no director effects)
  std::function<float()> budget;          // 0..1 thermal/benchmark budget, polled each frame
  std::atomic<bool>* cancel = nullptr;
  std::function<void(int pct, int phase)> progress;
  std::function<void(int kind, const std::vector<float>&, const Thumb*, const Thumb*)> telemetry;
  std::function<void(const Direction&)> onDirection;
  std::function<void(FxParams&)> fxOverride;  // QA / expert hook, applied after the director and pills
  std::vector<int> clipStarts;            // multi-clip projects: source frame where each clip starts (fallback when the source gives no hints)
  bool captions = true;                   // the caption switch (ON by default)
  std::string styleText;                  // .ocstyle preset (Style DNA) to apply, empty = none
  unsigned multiMask = 0;                 // multi-clip features: MC_* bits chosen on the clip picker
  std::vector<uint8_t> clipStock;         // per clip: 1 = stock footage (blended to the creator's camera look)
  std::vector<ClipSeg> segs;              // multi-clip: how the source frames map to clip audio
  std::vector<const Audio*> clipAudio;    // multi-clip: decoded audio of each clip (null = none)
  const Audio* masterAudio = nullptr;     // multicam: external recorder / reference audio already aligned to the edit
  float lufsTarget = 0;                   // 0 = from the director / style (-14)
  int platform = PLAT_NONE;               // export preset (long edge cap, loudness, size target)
  int64_t targetBytes = 0;                // exact file-size target (0 = the preset's, or none)
  std::function<void(int sec)> eta;       // honest time-left estimate, measured from the real render speed
  int hdr = 0;                            // HdrKind of the decoded pictures (0 SDR, 1 HLG, 2 PQ): tone-mapped to SDR BT.709 (F03)
  double headerFps = 0;                   // frame rate the container claims (VFR detection compares it with the real timestamps)
  bool normalizeVfr = true;               // retime variable-frame-rate sources to a constant rate (F03)
  bool reveal = false;                    // F21: the first seconds of the output are an animated before/after wipe
  int hookPick = 0;                       // 0 = automatic, 1..3 = use that ranked opener (F28)
  Adjust adjust;                          // F13: Adjust drawer sliders
  double bitrateScale = 1.0;              // < 1 re-exports smaller (used after a size target was missed)
  long long freeBytes = 0;                // F47: free storage on the device, 0 = unknown (checked before any work starts)
  std::string recipe;                     // F23: a shared recipe (OCR1-...) to replay instead of the automatic decisions
  std::string refLookDna;                 // F24: Look DNA of a reference clip (base64); the edit is graded like it
};

struct JobResult {
  std::string error;       // empty = ok
  JobErr code = JobErr::None;
  bool cancelled = false;
  std::string label, category, srt;
  std::vector<std::string> doing;
  int outW = 0, outH = 0;
  long long frames = 0;
  double durationSec = 0;
  Summary summary;
  float shakeBefore = 0, shakeAfter = 0;
  int hookScore = -1;                     // 0..100 strength of the first 3 seconds (F39), -1 = not measured
  std::string hookReason;                 // plain-language reason, e.g. "static opening"
  std::vector<HookCand> hooks;            // F28: up to three ranked opener candidates (best first)
  long long targetBytes = 0;              // size target the encoder was aimed at (0 = none), so the caller can verify the file
  std::string notes;                      // normalisation notes ("HDR converted to SDR", ...), empty = none
  int confidence = -1;                    // 0..100 confidence of the footage classification (spec 59)
  std::string recipe;                     // F23 / Solver 20: shareable recipe text (compact plan with a CRC32C), may be empty
  std::string lookDna;                    // F23: base64 Look DNA of the finished look
  std::vector<std::string> audioDone;     // audio chain steps that actually ran
};

JobResult runJob(const JobCfg& cfg, FrameSource& src, FrameSink& sink);
enum MulticlipFlag : unsigned { MC_BESTTAKE = 1, MC_STOCK = 2, MC_WHIPMORPH = 4, MC_LJCUT = 8, MC_MULTICAM = 16 };
// Output size for a source size and aspect: long edge <= 1920, multiples of 16.
void outputSize(int srcW, int srcH, float reframeAspect, int& ow, int& oh);

}  // namespace oc
