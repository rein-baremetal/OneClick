#pragma once
#include <stdint.h>
#include "NdkMediaError.h"
struct AImage;
enum { AIMAGE_FORMAT_YUV_420_888 = 0x23 };
extern "C" {
void AImage_delete(AImage*);
media_status_t AImage_getWidth(const AImage*, int32_t*);
media_status_t AImage_getHeight(const AImage*, int32_t*);
media_status_t AImage_getPlaneRowStride(const AImage*, int planeIdx, int32_t*);
media_status_t AImage_getPlanePixelStride(const AImage*, int planeIdx, int32_t*);
media_status_t AImage_getPlaneData(const AImage*, int planeIdx, uint8_t** data, int* dataLength);
}
