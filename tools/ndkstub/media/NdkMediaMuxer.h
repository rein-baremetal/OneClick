#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "NdkMediaCodec.h"
struct AMediaMuxer;
enum { AMEDIAMUXER_OUTPUT_FORMAT_MPEG_4 = 0 };
typedef int OutputFormat;
extern "C" {
AMediaMuxer* AMediaMuxer_new(int fd, OutputFormat format);
media_status_t AMediaMuxer_delete(AMediaMuxer*);
media_status_t AMediaMuxer_setOrientationHint(AMediaMuxer*, int degrees);
ssize_t AMediaMuxer_addTrack(AMediaMuxer*, const AMediaFormat*);
media_status_t AMediaMuxer_start(AMediaMuxer*);
media_status_t AMediaMuxer_stop(AMediaMuxer*);
media_status_t AMediaMuxer_writeSampleData(AMediaMuxer*, size_t trackIdx, const uint8_t* data, const AMediaCodecBufferInfo* info);
}
