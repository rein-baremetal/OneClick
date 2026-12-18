// Android media I/O for 1click Editor, written against the NDK C API only
// (AMediaExtractor / AMediaCodec / AImageReader / AMediaMuxer).
#include "pipeline.h"
#include "normalize.h"
#include "solvers.h"

#include <android/log.h>
#include <android/native_window.h>
#include <fcntl.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>
#include <media/NdkMediaMuxer.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include "job.h"
#include "multiclip.h"
#include "style.h"

#define LOG_TAG "oneclick"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace oc {
namespace {

std::atomic<bool> g_cancel{false};
std::atomic<float> g_budget{1.f};

int64_t fdSize(int fd) {
  struct stat st;
  if (fstat(fd, &st) == 0 && st.st_size > 0) return st.st_size;
  return -1;
}

// Owns an extractor plus a private duplicate of the file descriptor.
struct Extractor {
  AMediaExtractor* p = nullptr;
  int fd = -1;
  ~Extractor() {
    if (p) AMediaExtractor_delete(p);
    if (fd >= 0) close(fd);
  }
  bool open(int srcFd) {
    fd = dup(srcFd);
    if (fd < 0) return false;
    int64_t len = fdSize(fd);
    if (len < 0) return false;
    p = AMediaExtractor_new();
    if (!p) return false;
    return AMediaExtractor_setDataSourceFd(p, fd, 0, len) == AMEDIA_OK;
  }
};

int findTrack(AMediaExtractor* ex, const char* prefix) {
  size_t n = AMediaExtractor_getTrackCount(ex);
  for (size_t i = 0; i < n; i++) {
    AMediaFormat* f = AMediaExtractor_getTrackFormat(ex, i);
    const char* m = nullptr;
    bool match = f && AMediaFormat_getString(f, "mime", &m) && m && strncmp(m, prefix, strlen(prefix)) == 0;
    if (f) AMediaFormat_delete(f);
    if (match) return (int)i;
  }
  return -1;
}


// Real frame rate from the first sample times (header values are often wrong or missing).
double measureFps(AMediaExtractor* ex, int vt) {
  AMediaExtractor_selectTrack(ex, (size_t)vt);
  std::vector<int64_t> ts;
  for (int i = 0; i < 64; i++) {
    int64_t t = AMediaExtractor_getSampleTime(ex);
    if (t < 0) break;
    if (AMediaExtractor_getSampleTrackIndex(ex) == vt) ts.push_back(t);
    if (!AMediaExtractor_advance(ex)) break;
  }
  std::sort(ts.begin(), ts.end());
  std::vector<int64_t> d;
  for (size_t i = 1; i < ts.size(); i++)
    if (ts[i] > ts[i - 1]) d.push_back(ts[i] - ts[i - 1]);
  if (d.size() > 3) {
    std::sort(d.begin(), d.end());
    double m = 1e6 / (double)d[d.size() / 2];
    if (m > 1 && m < 500) return m;
  }
  return 0;
}

std::string trackString(AMediaFormat* f, const char* key) {
  const char* s = nullptr;
  if (f && AMediaFormat_getString(f, key, &s) && s) return s;
  return "";
}

// ------------------------------------------------------------ video decoder
// Decodes into an AImageReader surface so every phone gives us plain YUV_420_888 frames.
struct ImageWait {
  std::mutex m;
  std::condition_variable cv;
  int avail = 0;
};
void onImageAvailable(void* ctx, AImageReader*) {
  auto* w = static_cast<ImageWait*>(ctx);
  {
    std::lock_guard<std::mutex> l(w->m);
    w->avail++;
  }
  w->cv.notify_all();
}

class VideoDecoder {
 public:
  int hdr = 0;   // HdrKind of the stream, from the container colour tags
  // Presentation time of every video sample from the container's sample table (no decoding): VFR detection (F02 / F48).
  bool sampleTimes(std::vector<int64_t>& out) {
    Extractor fx; if (fd_ < 0 || !fx.open(fd_)) return false;
    const int vt = findTrack(fx.p, "video/"); if (vt < 0) return false;
    AMediaExtractor_selectTrack(fx.p, (size_t)vt); out.clear();
    for (int i = 0; i < 2000000; i++) { const int64_t t = AMediaExtractor_getSampleTime(fx.p); if (t < 0) break; if (AMediaExtractor_getSampleTrackIndex(fx.p) == vt) out.push_back(t); if (!AMediaExtractor_advance(fx.p)) break; }
    return out.size() > 3;
  }
  int fd_ = -1;
  ~VideoDecoder() {
    if (codec_) {
      AMediaCodec_stop(codec_);
      AMediaCodec_delete(codec_);
    }
    if (reader_) AImageReader_delete(reader_);
  }

  bool open(int fd, std::string& err) {
    if (!ex_.open(fd)) {
      err = "Cannot read this file";
      return false;
    }
    track_ = findTrack(ex_.p, "video/");
    if (track_ < 0) {
      err = "No video track found";
      return false;
    }
    AMediaFormat* fmt = AMediaExtractor_getTrackFormat(ex_.p, track_);
    int32_t w = 0, h = 0;
    int64_t dur = 0;
    AMediaFormat_getInt32(fmt, "width", &w);
    AMediaFormat_getInt32(fmt, "height", &h);
    AMediaFormat_getInt64(fmt, "durationUs", &dur);
    mime_ = trackString(fmt, "mime");
    { int32_t ct = 0; if (AMediaFormat_getInt32(fmt, "color-transfer", &ct)) hdr = hdrKindFromTransfer(ct);   // 6 = PQ, 7 = HLG (F03)
      if (hdr == HDR_NONE && (mime_ == "video/dolby-vision")) hdr = HDR_PQ; }
    fd_ = fd;
    width = w;
    height = h;
    durationUs = dur;
    if (w <= 0 || h <= 0) {
      AMediaFormat_delete(fmt);
      err = "Unreadable video size";
      return false;
    }
    AMediaExtractor_selectTrack(ex_.p, track_);
    codec_ = AMediaCodec_createDecoderByType(mime_.c_str());
    if (!codec_) {
      AMediaFormat_delete(fmt);
      err = "This phone has no decoder for " + mime_;
      return false;
    }
    if (AImageReader_new(w, h, AIMAGE_FORMAT_YUV_420_888, 4, &reader_) != AMEDIA_OK || !reader_) {
      AMediaFormat_delete(fmt);
      err = "Cannot create frame reader";
      return false;
    }
    AImageReader_ImageListener lst{&wait_, onImageAvailable};
    AImageReader_setImageListener(reader_, &lst);
    ANativeWindow* win = nullptr;
    AImageReader_getWindow(reader_, &win);
    media_status_t st = AMediaCodec_configure(codec_, fmt, win, nullptr, 0);
    AMediaFormat_delete(fmt);
    if (st != AMEDIA_OK) {
      err = "Decoder rejected this video";
      return false;
    }
    if (AMediaCodec_start(codec_) != AMEDIA_OK) {
      err = "Decoder failed to start";
      return false;
    }
    started_ = true;
    return true;
  }

  bool seek(int64_t us) {
    AMediaExtractor_seekTo(ex_.p, us, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);
    AMediaCodec_flush(codec_);
    inEos_ = outEos_ = false;
    std::lock_guard<std::mutex> l(wait_.m);
    wait_.avail = 0;
    return true;
  }

  // 1 = frame, 0 = end of stream, -1 = error
  int next(AImage** img, int64_t* ptsUs) {
    int idle = 0;
    for (;;) {
      if (g_cancel) return -1;
      if (outEos_) return 0;
      if (!inEos_) {
        ssize_t ii = AMediaCodec_dequeueInputBuffer(codec_, 0);
        if (ii >= 0) {
          size_t cap = 0;
          uint8_t* buf = AMediaCodec_getInputBuffer(codec_, ii, &cap);
          ssize_t n = buf ? AMediaExtractor_readSampleData(ex_.p, buf, cap) : -1;
          if (n < 0) {
            AMediaCodec_queueInputBuffer(codec_, ii, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
            inEos_ = true;
          } else {
            int64_t t = AMediaExtractor_getSampleTime(ex_.p);
            AMediaCodec_queueInputBuffer(codec_, ii, 0, (size_t)n, t < 0 ? 0 : (uint64_t)t, 0);
            AMediaExtractor_advance(ex_.p);
          }
        }
      }
      AMediaCodecBufferInfo bi;
      ssize_t oi = AMediaCodec_dequeueOutputBuffer(codec_, &bi, 5000);
      if (oi >= 0) {
        idle = 0;
        if (bi.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) outEos_ = true;
        const bool render = bi.size > 0;
        AMediaCodec_releaseOutputBuffer(codec_, (size_t)oi, render);
        if (render) {
          AImage* im = nullptr;
          if (waitImage(&im)) {
            *img = im;
            *ptsUs = bi.presentationTimeUs;
            return 1;
          }
        }
      } else if (oi == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
        if (++idle > 3000) return -1;  // ~15 s without any progress
      }
    }
  }

  int width = 0, height = 0;
  int64_t durationUs = 0;

 private:
  bool waitImage(AImage** out) {
    {
      std::unique_lock<std::mutex> l(wait_.m);
      if (!wait_.cv.wait_for(l, std::chrono::milliseconds(1500), [&] { return wait_.avail > 0; })) return false;
      wait_.avail--;
    }
    for (int i = 0; i < 20; i++) {
      if (AImageReader_acquireNextImage(reader_, out) == AMEDIA_OK && *out) return true;
      usleep(2000);
    }
    return false;
  }

  Extractor ex_;
  AMediaCodec* codec_ = nullptr;
  AImageReader* reader_ = nullptr;
  ImageWait wait_;
  std::string mime_;
  int track_ = -1;
  bool inEos_ = false, outEos_ = false, started_ = false;
};

bool toSrc(AImage* img, SrcFrame& f) {
  int32_t w = 0, h = 0;
  AImage_getWidth(img, &w);
  AImage_getHeight(img, &h);
  f.w = w;
  f.h = h;
  Plane* planes[3] = {&f.y, &f.u, &f.v};
  for (int p = 0; p < 3; p++) {
    uint8_t* data = nullptr;
    int len = 0;
    int32_t rs = 0, ps = 0;
    if (AImage_getPlaneData(img, p, &data, &len) != AMEDIA_OK || !data) return false;
    AImage_getPlaneRowStride(img, p, &rs);
    AImage_getPlanePixelStride(img, p, &ps);
    planes[p]->data = data;
    planes[p]->rowStride = rs;
    planes[p]->pixStride = ps > 0 ? ps : 1;
  }
  return true;
}

// Maps a point from the displayed (rotated) picture back to the stored frame.
void displayedToRaw(int rotation, float u, float v, float& nx, float& ny) {
  switch (((rotation % 360) + 360) % 360) {
    case 90: nx = v; ny = 1.f - u; break;
    case 180: nx = 1.f - u; ny = 1.f - v; break;
    case 270: nx = 1.f - v; ny = u; break;
    default: nx = u; ny = v; break;
  }
}

// ------------------------------------------------------------ encoder + muxer
struct Sink {
  AMediaCodec* enc = nullptr;
  AMediaMuxer* mux = nullptr;
  int outFd = -1;
  bool muxStarted = false;
  int vTrack = -1, aTrack = -1;
  Extractor aex;
  bool haveAudio = false, aDone = true;
  AMediaFormat* aFmt = nullptr;
  std::vector<uint8_t> abuf = std::vector<uint8_t>(1 << 20);
  struct Pkt { std::vector<uint8_t> d; int64_t pts; uint32_t flags; };
  std::vector<Pkt> apkts;
  size_t apos = 0;
  bool usePkts = false;
  std::string error;

  ~Sink() {
    if (enc) {
      AMediaCodec_stop(enc);
      AMediaCodec_delete(enc);
    }
    if (mux) {
      if (muxStarted) AMediaMuxer_stop(mux);
      AMediaMuxer_delete(mux);
    }
    if (outFd >= 0) close(outFd);
    if (aFmt) AMediaFormat_delete(aFmt);
  }

  void pumpAudio(int64_t untilUs, bool all) {
    if (usePkts) {
      while (muxStarted && aTrack >= 0 && apos < apkts.size()) {
        Pkt& p = apkts[apos];
        if (!all && p.pts > untilUs) break;
        AMediaCodecBufferInfo bi; bi.offset = 0; bi.size = (int32_t)p.d.size(); bi.presentationTimeUs = p.pts; bi.flags = p.flags;
        AMediaMuxer_writeSampleData(mux, (size_t)aTrack, p.d.data(), &bi);
        apos++;
      }
      return;
    }
    while (muxStarted && haveAudio && aTrack >= 0 && !aDone) {
      int64_t t = AMediaExtractor_getSampleTime(aex.p);
      if (t < 0) {
        aDone = true;
        break;
      }
      if (!all && t > untilUs) break;
      ssize_t n = AMediaExtractor_readSampleData(aex.p, abuf.data(), abuf.size());
      if (n < 0) {
        aDone = true;
        break;
      }
      AMediaCodecBufferInfo bi;
      bi.offset = 0;
      bi.size = (int32_t)n;
      bi.presentationTimeUs = t;
      bi.flags = AMediaExtractor_getSampleFlags(aex.p);
      AMediaMuxer_writeSampleData(mux, (size_t)aTrack, abuf.data(), &bi);
      AMediaExtractor_advance(aex.p);
    }
  }

  // Pulls finished packets out of the encoder. Returns true once the end of stream came out.
  bool drain(bool untilEos) {
    int idle = 0;
    for (;;) {
      AMediaCodecBufferInfo bi;
      ssize_t oi = AMediaCodec_dequeueOutputBuffer(enc, &bi, untilEos ? 10000 : 0);
      if (oi == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
        AMediaFormat* of = AMediaCodec_getOutputFormat(enc);
        vTrack = (int)AMediaMuxer_addTrack(mux, of);
        AMediaFormat_delete(of);
        if (vTrack < 0) {
          error = "Muxer rejected the video track";
          return true;
        }
        if (haveAudio && aFmt) {
          aTrack = (int)AMediaMuxer_addTrack(mux, aFmt);
          if (aTrack < 0) LOGI("audio track not supported by MP4 muxer, dropping audio");
        }
        if (AMediaMuxer_start(mux) != AMEDIA_OK) {
          error = "Muxer failed to start";
          return true;
        }
        muxStarted = true;
        continue;
      }
      if (oi == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
        if (untilEos && !g_cancel) {
          if (++idle > 1500) {  // ~15 s with nothing coming out
            error = "Encoder did not finish";
            return true;
          }
          continue;
        }
        return false;
      }
      idle = 0;
      if (oi < 0) continue;  // buffers changed etc.
      const bool eos = (bi.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) != 0;
      if (!(bi.flags & 2 /* codec config */) && bi.size > 0 && muxStarted) {
        size_t sz = 0;
        uint8_t* data = AMediaCodec_getOutputBuffer(enc, (size_t)oi, &sz);
        if (data) {
          AMediaMuxer_writeSampleData(mux, (size_t)vTrack, data, &bi);
          pumpAudio(bi.presentationTimeUs + 500000, false);
        }
      }
      AMediaCodec_releaseOutputBuffer(enc, (size_t)oi, false);
      if (eos) return true;
      if (g_cancel) return false;
    }
  }
};


// ------------------------------------------------------------ audio decode (AAC etc -> float PCM)
bool decodeAudio(int fd, Audio& out, int64_t maxUs) {
  Extractor ex;
  if (!ex.open(fd)) return false;
  const int at = findTrack(ex.p, "audio/");
  if (at < 0) return false;
  AMediaFormat* fmt = AMediaExtractor_getTrackFormat(ex.p, (size_t)at);
  int64_t dur = 0;
  AMediaFormat_getInt64(fmt, "durationUs", &dur);
  if (dur > maxUs) { AMediaFormat_delete(fmt); return false; }
  const std::string mime = trackString(fmt, "mime");
  AMediaExtractor_selectTrack(ex.p, (size_t)at);
  AMediaCodec* c = AMediaCodec_createDecoderByType(mime.c_str());
  if (!c) { AMediaFormat_delete(fmt); return false; }
  const bool ok = AMediaCodec_configure(c, fmt, nullptr, nullptr, 0) == AMEDIA_OK && AMediaCodec_start(c) == AMEDIA_OK;
  AMediaFormat_delete(fmt);
  if (!ok) { AMediaCodec_delete(c); return false; }
  out.d.clear();
  int32_t sr = 48000, ch = 2;
  bool inEos = false, outEos = false;
  int idle = 0;
  while (!outEos && !g_cancel) {
    if (!inEos) {
      ssize_t ii = AMediaCodec_dequeueInputBuffer(c, 0);
      if (ii >= 0) {
        size_t cap = 0;
        uint8_t* b = AMediaCodec_getInputBuffer(c, ii, &cap);
        ssize_t n = b ? AMediaExtractor_readSampleData(ex.p, b, cap) : -1;
        if (n < 0) { AMediaCodec_queueInputBuffer(c, ii, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM); inEos = true; }
        else { AMediaCodec_queueInputBuffer(c, ii, 0, (size_t)n, (uint64_t)std::max<int64_t>(0, AMediaExtractor_getSampleTime(ex.p)), 0); AMediaExtractor_advance(ex.p); }
      }
    }
    AMediaCodecBufferInfo bi;
    ssize_t oi = AMediaCodec_dequeueOutputBuffer(c, &bi, 5000);
    if (oi >= 0) {
      idle = 0;
      size_t sz = 0;
      uint8_t* data = AMediaCodec_getOutputBuffer(c, (size_t)oi, &sz);
      if (data && bi.size > 0) {
        const int16_t* p = reinterpret_cast<const int16_t*>(data + bi.offset);
        const size_t cnt = (size_t)bi.size / 2;
        const size_t base = out.d.size();
        out.d.resize(base + cnt);
        for (size_t i = 0; i < cnt; i++) out.d[base + i] = p[i] * (1.f / 32768.f);
      }
      if (bi.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) outEos = true;
      AMediaCodec_releaseOutputBuffer(c, (size_t)oi, false);
    } else if (oi == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      AMediaFormat* of = AMediaCodec_getOutputFormat(c);
      AMediaFormat_getInt32(of, "sample-rate", &sr);
      AMediaFormat_getInt32(of, "channel-count", &ch);
      AMediaFormat_delete(of);
    } else if (oi == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
      if (++idle > 3000) break;
    }
  }
  AMediaCodec_stop(c);
  AMediaCodec_delete(c);
  out.sr = sr > 0 ? sr : 48000;
  out.ch = ch > 0 ? ch : 2;
  return !out.d.empty() && !g_cancel;
}

// float PCM -> AAC-LC packets (kept in memory: a few MB), plus the output format the muxer needs.
bool encodeAac(const Audio& in, AMediaFormat** fmtOut, std::vector<Sink::Pkt>& pkts) {
  Audio a = in;
  if (a.ch > 2) {  // down-mix to stereo
    Audio s; s.sr = a.sr; s.ch = 2; s.d.resize(a.frames() * 2);
    for (size_t i = 0; i < a.frames(); i++) { s.d[i * 2] = a.d[i * a.ch]; s.d[i * 2 + 1] = a.d[i * a.ch + 1]; }
    a = s;
  }
  AMediaCodec* e = AMediaCodec_createEncoderByType("audio/mp4a-latm");
  if (!e) return false;
  AMediaFormat* f = AMediaFormat_new();
  AMediaFormat_setString(f, "mime", "audio/mp4a-latm");
  AMediaFormat_setInt32(f, "sample-rate", a.sr);
  AMediaFormat_setInt32(f, "channel-count", a.ch);
  AMediaFormat_setInt32(f, "bitrate", a.ch == 1 ? 96000 : 160000);
  AMediaFormat_setInt32(f, "aac-profile", 2);
  AMediaFormat_setInt32(f, "max-input-size", 65536);
  const bool ok = AMediaCodec_configure(e, f, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) == AMEDIA_OK && AMediaCodec_start(e) == AMEDIA_OK;
  AMediaFormat_delete(f);
  if (!ok) { AMediaCodec_delete(e); return false; }
  const size_t total = a.frames(), chunk = 2048;
  size_t pos = 0;
  bool inEos = false, outEos = false;
  int idle = 0;
  while (!outEos && !g_cancel) {
    if (!inEos) {
      ssize_t ii = AMediaCodec_dequeueInputBuffer(e, 0);
      if (ii >= 0) {
        size_t cap = 0;
        uint8_t* b = AMediaCodec_getInputBuffer(e, ii, &cap);
        const size_t frames = std::min(chunk, total - pos);
        if (!b || cap < frames * a.ch * 2) { AMediaCodec_stop(e); AMediaCodec_delete(e); return false; }
        if (frames == 0) { AMediaCodec_queueInputBuffer(e, ii, 0, 0, (uint64_t)((double)pos * 1e6 / a.sr), AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM); inEos = true; }
        else {
          int16_t* p = reinterpret_cast<int16_t*>(b);
          for (size_t i = 0; i < frames * a.ch; i++) p[i] = (int16_t)std::max(-32768.f, std::min(32767.f, a.d[pos * a.ch + i] * 32767.f));
          AMediaCodec_queueInputBuffer(e, ii, 0, frames * a.ch * 2, (uint64_t)((double)pos * 1e6 / a.sr), 0);
          pos += frames;
        }
      }
    }
    AMediaCodecBufferInfo bi;
    ssize_t oi = AMediaCodec_dequeueOutputBuffer(e, &bi, 5000);
    if (oi >= 0) {
      idle = 0;
      size_t sz = 0;
      uint8_t* data = AMediaCodec_getOutputBuffer(e, (size_t)oi, &sz);
      if (data && bi.size > 0 && !(bi.flags & 2)) { Sink::Pkt p; p.d.assign(data + bi.offset, data + bi.offset + bi.size); p.pts = bi.presentationTimeUs; p.flags = 0; pkts.push_back(std::move(p)); }
      if (bi.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) outEos = true;
      AMediaCodec_releaseOutputBuffer(e, (size_t)oi, false);
    } else if (oi == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      *fmtOut = AMediaCodec_getOutputFormat(e);
    } else if (oi == AMEDIACODEC_INFO_TRY_AGAIN_LATER) {
      if (++idle > 3000) break;
    }
  }
  AMediaCodec_stop(e);
  AMediaCodec_delete(e);
  return *fmtOut != nullptr && !pkts.empty();
}

// ------------------------------------------------------------ adapters for the platform-independent job
struct AndroidSource : FrameSource {
  VideoDecoder& dec;
  AImage* held = nullptr;
  explicit AndroidSource(VideoDecoder& d) : dec(d) {}
  int next(SrcFrame& f, int64_t& pts) override {
    release();
    AImage* im = nullptr;
    const int r = dec.next(&im, &pts);
    if (r != 1) return r;
    if (!toSrc(im, f)) { AImage_delete(im); return -1; }
    held = im;
    return 1;
  }
  void release() override { if (held) { AImage_delete(held); held = nullptr; } }
  bool seek(int64_t us) override { release(); return dec.seek(us); }
  bool sampleTimes(std::vector<int64_t>& out) override { return dec.sampleTimes(out); }
};

struct AndroidSink : FrameSink {
  Sink sink;
  int inFd, rotation;
  bool keepOrigAudio = true;   // false for multi-clip projects: never copy clip 1's audio track under a different edit
  const std::string& outPath;
  int w = 0, h = 0, color = 0;
  double fps = 30;
  ssize_t curIn = -1;
  int64_t lastPts = 0;
  std::string error;
  double bitrateOverride = 0;
  void setBitrate(double bps) override { bitrateOverride = bps; }
  AndroidSink(int fd, int rot, const std::string& path) : inFd(fd), rotation(rot), outPath(path) {}

  bool begin(int W, int H, double f, const Audio* audio) override {
    w = W; h = H; fps = f;
    const double bits = bitrateOverride > 0 ? bitrateOverride : std::min(25e6, std::max(1.5e6, (double)w * h * std::min(fps, 60.0) * 0.12));
    for (int c : {21 /*NV12*/, 19 /*I420*/}) {
      AMediaCodec* enc = AMediaCodec_createEncoderByType("video/avc");
      if (!enc) { error = "This phone has no H.264 encoder"; return false; }
      AMediaFormat* ef = AMediaFormat_new();
      AMediaFormat_setString(ef, "mime", "video/avc");
      AMediaFormat_setInt32(ef, "width", w);
      AMediaFormat_setInt32(ef, "height", h);
      AMediaFormat_setInt32(ef, "bitrate", (int32_t)bits);
      AMediaFormat_setInt32(ef, "frame-rate", (int32_t)std::lround(fps));
      AMediaFormat_setInt32(ef, "i-frame-interval", 1);
      AMediaFormat_setInt32(ef, "color-format", c);
      const media_status_t st = AMediaCodec_configure(enc, ef, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE);
      AMediaFormat_delete(ef);
      if (st == AMEDIA_OK && AMediaCodec_start(enc) == AMEDIA_OK) { sink.enc = enc; color = c; break; }
      AMediaCodec_delete(enc);
    }
    if (!sink.enc) { error = "The H.264 encoder on this phone rejected the settings"; return false; }
    sink.outFd = open(outPath.c_str(), O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (sink.outFd < 0) { error = "Cannot write the output file"; return false; }
    sink.mux = AMediaMuxer_new(sink.outFd, AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4);
    if (!sink.mux) { error = "Cannot create the MP4 writer"; return false; }
    AMediaMuxer_setOrientationHint(sink.mux, ((rotation % 360) + 360) % 360);
    if (audio) {  // edited audio: encode AAC up front (a few MB), mux after the video format is known
      AMediaFormat* of = nullptr;
      if (encodeAac(*audio, &of, sink.apkts)) { sink.aFmt = of; sink.usePkts = true; sink.haveAudio = true; sink.aDone = false; }
      else LOGI("AAC encode unavailable: keeping original audio");
    }
    if (!sink.haveAudio && keepOrigAudio && sink.aex.open(inFd)) {  // untouched audio: copy the compressed track as-is
      const int at = findTrack(sink.aex.p, "audio/");
      if (at >= 0) {
        sink.aFmt = AMediaExtractor_getTrackFormat(sink.aex.p, (size_t)at);
        AMediaExtractor_selectTrack(sink.aex.p, (size_t)at);
        sink.haveAudio = true; sink.aDone = false;
      }
    }
    return true;
  }
  bool acquire(DstFrame& d) override {
    for (int spin = 0; (curIn = AMediaCodec_dequeueInputBuffer(sink.enc, 10000)) < 0; spin++) {
      sink.drain(false);
      if (!sink.error.empty()) { error = sink.error; return false; }
      if (g_cancel || spin > 1500) { error = "Encoder stalled"; return false; }
    }
    size_t cap = 0;
    uint8_t* ib = AMediaCodec_getInputBuffer(sink.enc, (size_t)curIn, &cap);
    if (!ib || cap < (size_t)w * h * 3 / 2) { error = "Encoder input buffer too small"; return false; }
    d.w = w; d.h = h; d.y = ib; d.yStride = w; d.u = ib + (size_t)w * h;
    if (color == 21) { d.v = d.u + 1; d.cRowStride = w; d.cPixStride = 2; }
    else { d.v = d.u + (size_t)(w / 2) * (h / 2); d.cRowStride = w / 2; d.cPixStride = 1; }
    return true;
  }
  bool submit(int64_t pts) override {
    AMediaCodec_queueInputBuffer(sink.enc, (size_t)curIn, 0, (size_t)w * h * 3 / 2, (uint64_t)std::max<int64_t>(0, pts), 0);
    lastPts = pts;
    sink.drain(false);
    if (!sink.error.empty()) { error = sink.error; return false; }
    return true;
  }
  bool finish() override {
    ssize_t ii = -1;
    for (int spin = 0; (ii = AMediaCodec_dequeueInputBuffer(sink.enc, 10000)) < 0 && spin < 1500; spin++) sink.drain(false);
    if (ii >= 0) AMediaCodec_queueInputBuffer(sink.enc, (size_t)ii, 0, 0, (uint64_t)lastPts, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
    sink.drain(true);
    if (g_cancel) return false;
    if (!sink.error.empty()) { error = sink.error; return false; }
    if (!sink.muxStarted) { error = "Encoder produced no video"; return false; }
    sink.pumpAudio(0, true);
    return true;
  }
};

}  // namespace

void requestCancel() { g_cancel = true; }
void setThermalLevel(int level) {  // 0 none .. 3 severe: fewer worker threads, lower effect budget
  const int t = level <= 0 ? 3 : (level == 1 ? 3 : (level == 2 ? 2 : 1));
  maxThreads() = t;
  g_budget = level <= 0 ? 1.f : (level == 1 ? 0.8f : (level == 2 ? 0.4f : 0.2f));
}

// ------------------------------------------------------------------- probe
std::string probe(int fd) {
  Extractor ex;
  if (!ex.open(fd)) return "";
  int vt = findTrack(ex.p, "video/");
  if (vt < 0) return "";
  std::string out;
  AMediaFormat* f = AMediaExtractor_getTrackFormat(ex.p, vt);
  int32_t w = 0, h = 0, rot = 0, fr = 0;
  int64_t dur = 0;
  float frf = 0;
  AMediaFormat_getInt32(f, "width", &w);
  AMediaFormat_getInt32(f, "height", &h);
  AMediaFormat_getInt64(f, "durationUs", &dur);
  AMediaFormat_getInt32(f, "rotation-degrees", &rot);
  double fps = 0;
  if (AMediaFormat_getInt32(f, "frame-rate", &fr) && fr > 0) fps = fr;
  else if (AMediaFormat_getFloat(f, "frame-rate", &frf) && frf > 0) fps = frf;
  std::string mime = trackString(f, "mime");
  AMediaFormat_delete(f);

  double measured = measureFps(ex.p, vt);
  if (measured > 0) fps = measured;

  bool decodable = false;
  if (AMediaCodec* c = AMediaCodec_createDecoderByType(mime.c_str())) {
    decodable = true;
    AMediaCodec_delete(c);
  }
  char buf[256];
  snprintf(buf, sizeof buf, "width=%d\nheight=%d\ndurationUs=%lld\nfps=%.3f\nrotation=%d\ndecodable=%d\n", w, h,
           (long long)dur, fps, rot, decodable ? 1 : 0);
  out = buf;
  out += "mime=" + mime + "\n";

  int at = findTrack(ex.p, "audio/");
  if (at >= 0) {
    AMediaFormat* a = AMediaExtractor_getTrackFormat(ex.p, (size_t)at);
    int32_t sr = 0, ch = 0;
    AMediaFormat_getInt32(a, "sample-rate", &sr);
    AMediaFormat_getInt32(a, "channel-count", &ch);
    out += "audioMime=" + trackString(a, "mime") + "\n";
    snprintf(buf, sizeof buf, "audioRate=%d\naudioChannels=%d\n", sr, ch);
    out += buf;
    AMediaFormat_delete(a);
  }
  return out;
}

// -------------------------------------------------------------------- edit
namespace {
double fpsOf(int fd) {
  Extractor fx; double fps = 30;
  if (fx.open(fd)) { const int vt = findTrack(fx.p, "video/"); const double m = vt >= 0 ? measureFps(fx.p, vt) : 0; if (m >= 5 && m <= 240) fps = m; }
  return fps;
}
}  // namespace

std::string styleFromVideo(int fd, int rotation) {
  (void)rotation;
  std::string err; VideoDecoder dec;
  if (!dec.open(fd, err)) return "ERR|Codec|" + err;
  const double fps = fpsOf(fd);
  Audio au; const bool ha = decodeAudio(fd, au, 3LL * 60 * 1000000);
  AndroidSource src(dec); StyleDna sd;
  if (!extractStyle(src, dec.width, dec.height, fps, ha ? &au : nullptr, sd, err)) return "ERR|" + err;
  return styleToText(sd);
}

namespace {
std::mutex g_optMu; std::string g_options;
std::string optValue(const std::string& text, const std::string& key) {
  size_t p = 0; while (p < text.size()) { size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size(); const std::string line = text.substr(p, e - p); if (line.compare(0, key.size() + 1, key + "=") == 0) return line.substr(key.size() + 1); p = e + 1; }
  return "";
}
}  // namespace
void setOptions(const std::string& text) { std::lock_guard<std::mutex> l(g_optMu); g_options = text; }

std::string tasteUpdate(const std::string& state, int slider, float value) {
  TasteLearner t; TasteLearner::parse(state, t);
  if (slider >= 0 && slider < 5) { float x[TasteLearner::D] = {}; x[slider] = 1.f; t.update(x, value); }
  return t.serialize();
}
std::string tasteRead(const std::string& state) {
  TasteLearner t; TasteLearner::parse(state, t); std::string o; char b[32];
  for (int i = 0; i < 5; i++) { snprintf(b, sizeof b, "%s%.3f", i ? "," : "", t.w[i]); o += b; }
  return o;
}

std::string edit(const EditRequest& rqIn, const EditCallbacks& cb) {
  EditRequest rq = rqIn;
  { std::string opt; { std::lock_guard<std::mutex> l(g_optMu); opt.swap(g_options); }
    rq.reveal = optValue(opt, "reveal") == "1"; const std::string hk = optValue(opt, "hook"); rq.hookPick = hk.empty() ? 0 : atoi(hk.c_str());
    const std::string ad = optValue(opt, "adjust"); if (!ad.empty()) sscanf(ad.c_str(), "%f,%f,%f,%f,%f", &rq.adjust[0], &rq.adjust[1], &rq.adjust[2], &rq.adjust[3], &rq.adjust[4]);
    { const std::string bs = optValue(opt, "bitrate"); rq.bitrateScale = bs.empty() ? 1.0 : std::max(0.3, std::min(1.0, atof(bs.c_str()))); }
    rq.recipe = optValue(opt, "recipe"); rq.refLookDna = optValue(opt, "ref"); const std::string fr = optValue(opt, "free"); rq.freeBytes = fr.empty() ? 0 : atoll(fr.c_str()); }
  g_cancel = false;
  std::string err;
  const bool multi = rq.clipFds.size() > 1;
  JobCfg c;
  static const float bench = benchmarkScore();   // once per process (guardrail 7)
  Audio srcAudio, music, master; bool haveAudio = false, haveMusic = false;
  std::vector<Audio> clipAudio; std::vector<std::unique_ptr<VideoDecoder>> decs; std::vector<std::unique_ptr<AndroidSource>> srcs;
  std::unique_ptr<MultiClipSource> mcs; std::unique_ptr<VideoDecoder> single; std::unique_ptr<AndroidSource> one;
  FrameSource* src = nullptr; int sinkFd = rq.inFd, sinkRot = rq.rotation;

  if (multi) {
    std::vector<ClipDesc> cd; const int n = (int)rq.clipFds.size();
    clipAudio.resize(n); std::vector<double> durSec(n, 0);
    for (int i = 0; i < n; i++) {
      decs.push_back(std::make_unique<VideoDecoder>());
      if (!decs[i]->open(rq.clipFds[i], err)) return "ERR|Codec|Clip " + std::to_string(i + 1) + ": " + err;
      srcs.push_back(std::make_unique<AndroidSource>(*decs[i]));
      ClipDesc d; d.src = srcs[i].get(); d.w = decs[i]->width; d.h = decs[i]->height; d.rotation = i < (int)rq.clipRot.size() ? rq.clipRot[i] : 0;
      d.fps = fpsOf(rq.clipFds[i]); d.durationUs = decs[i]->durationUs; durSec[i] = d.durationUs / 1e6; cd.push_back(d);
      decodeAudio(rq.clipFds[i], clipAudio[i], 15LL * 60 * 1000000);
    }
    std::vector<ClipSeg> segs;
    if ((rq.multiMask & MC_MULTICAM) && n >= 2) {          // time-aligned angles: sync, then cut by active speaker
      Audio ext; const bool he = rq.extAudioFd >= 0 && decodeAudio(rq.extAudioFd, ext, 15LL * 60 * 1000000);
      std::vector<const Audio*> ca; for (auto& a : clipAudio) ca.push_back(&a);
      MulticamPlan mp = planMulticam(ca, durSec, he ? &ext : nullptr, 2.5, 0);
      if (mp.ok) { segs = mp.segs; master = std::move(mp.master); c.masterAudio = &master; }
    }
    mcs = std::make_unique<MultiClipSource>(cd, segs, 0, 0, 0);
    src = mcs.get(); c.srcW = mcs->width(); c.srcH = mcs->height(); c.rotation = 0; c.fps = mcs->fps(); c.durationUs = mcs->durationUs();
    c.segs = mcs->segments(); for (auto& a : clipAudio) c.clipAudio.push_back(a.d.empty() ? nullptr : &a);
    for (int v : rq.clipStock) c.clipStock.push_back((uint8_t)v);
    c.multiMask = rq.multiMask; sinkFd = rq.clipFds[0]; sinkRot = 0;
  } else {
    single = std::make_unique<VideoDecoder>();
    if (!single->open(rq.inFd, err)) return "ERR|Codec|" + err;
    haveAudio = decodeAudio(rq.inFd, srcAudio, 15LL * 60 * 1000000);
    one = std::make_unique<AndroidSource>(*single); src = one.get();
    c.srcW = single->width; c.srcH = single->height; c.rotation = rq.rotation; c.fps = fpsOf(rq.inFd); c.durationUs = single->durationUs;
    c.audio = haveAudio ? &srcAudio : nullptr;
    if (rq.tapX >= 0 && rq.tapY >= 0) displayedToRaw(rq.rotation, rq.tapX, rq.tapY, c.tapX, c.tapY);
  }
  if (rq.musicFd >= 0) haveMusic = decodeAudio(rq.musicFd, music, 30LL * 60 * 1000000);
  c.lookIdx = rq.look; c.pillMask = (unsigned)rq.pillMask; c.cubeText = rq.cube; c.lutMix = rq.lutMix; c.oneClick = rq.oneClick;
  c.tapUs = rq.tapUs; c.whisperModel = rq.whisperModel; c.captions = rq.captions; c.styleText = rq.styleText;
  c.music = haveMusic ? &music : nullptr;
  c.budget = [] { return std::min(bench, g_budget.load()); };
  c.cancel = &g_cancel;
  c.progress = cb.progress;
  c.telemetry = cb.telemetry;
  c.onDirection = cb.direction;
  c.eta = cb.eta; c.platform = rq.platform; c.targetBytes = rq.targetBytes;
  c.bitrateScale = rq.bitrateScale; c.reveal = rq.reveal; c.hookPick = rq.hookPick; c.recipe = rq.recipe; c.refLookDna = rq.refLookDna; c.freeBytes = rq.freeBytes; c.headerFps = c.fps;
  c.adjust.strength = rq.adjust[0]; c.adjust.contrast = rq.adjust[1]; c.adjust.warmth = rq.adjust[2]; c.adjust.stabilization = rq.adjust[3]; c.adjust.denoise = rq.adjust[4];
  if (!multi && single) c.hdr = single->hdr;

  AndroidSink sink(sinkFd, sinkRot, rq.outPath); sink.keepOrigAudio = !multi;
  JobResult r = runJob(c, *src, sink);
  if (r.cancelled || g_cancel) return "CANCEL";
  if (!r.error.empty()) return std::string("ERR|") + jobErrName(r.code == JobErr::None ? JobErr::Codec : r.code) + "|" + (sink.error.empty() ? r.error : sink.error);
  char res[200];
  snprintf(res, sizeof res, "|%dx%d|%lld|%.3f|%s", r.outW, r.outH, r.frames, r.durationSec, r.category.c_str());
  std::string out = "OK|" + r.label + res;
  out += "|" + (r.hookScore >= 0 ? std::to_string(r.hookScore) + " " + r.hookReason : std::string());
  { std::string hs; for (auto& h : r.hooks) { char b[96]; snprintf(b, sizeof b, "%s%.2f:%d:", hs.empty() ? "" : ";", h.startSec, h.score); hs += b; for (char ch : h.reason) hs += (ch == ';' || ch == '|' || ch == ':' || ch == '\n') ? ' ' : ch; }
    std::string au; for (auto& a : r.audioDone) au += (au.empty() ? "" : ", ") + a;
    long long actual = 0; { struct stat st; if (!rq.outPath.empty() && stat(rq.outPath.c_str(), &st) == 0) actual = (long long)st.st_size; }   // verify the file that was really written
    out += "|" + hs + "|" + r.notes + "|" + std::to_string(r.confidence) + "|" + r.lookDna + "|" + r.recipe + "|" + au + "|" + std::to_string(actual) + "|" + std::to_string(r.targetBytes); }
  if (!r.srt.empty()) out += "\n" + r.srt;
  return out;
}

}  // namespace oc
