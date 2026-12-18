#pragma once
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include "NdkMediaError.h"
#include "NdkMediaFormat.h"
struct AMediaExtractor;
enum { AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC = 0 };
typedef int SeekMode;
extern "C" {
AMediaExtractor* AMediaExtractor_new();
media_status_t AMediaExtractor_delete(AMediaExtractor*);
media_status_t AMediaExtractor_setDataSourceFd(AMediaExtractor*, int fd, off64_t offset, off64_t length);
size_t AMediaExtractor_getTrackCount(AMediaExtractor*);
AMediaFormat* AMediaExtractor_getTrackFormat(AMediaExtractor*, size_t idx);
media_status_t AMediaExtractor_selectTrack(AMediaExtractor*, size_t idx);
ssize_t AMediaExtractor_readSampleData(AMediaExtractor*, uint8_t* buffer, size_t capacity);
uint32_t AMediaExtractor_getSampleFlags(AMediaExtractor*);
int AMediaExtractor_getSampleTrackIndex(AMediaExtractor*);
int64_t AMediaExtractor_getSampleTime(AMediaExtractor*);
bool AMediaExtractor_advance(AMediaExtractor*);
media_status_t AMediaExtractor_seekTo(AMediaExtractor*, int64_t seekPosUs, SeekMode mode);
}
