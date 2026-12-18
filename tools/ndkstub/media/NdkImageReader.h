#pragma once
#include <stdint.h>
#include "NdkImage.h"
#include <android/native_window.h>
struct AImageReader;
struct AImageReader_ImageListener { void* context; void (*onImageAvailable)(void* context, AImageReader* reader); };
extern "C" {
media_status_t AImageReader_new(int32_t width, int32_t height, int32_t format, int32_t maxImages, AImageReader** reader);
void AImageReader_delete(AImageReader*);
media_status_t AImageReader_getWindow(AImageReader*, ANativeWindow**);
media_status_t AImageReader_setImageListener(AImageReader*, AImageReader_ImageListener*);
media_status_t AImageReader_acquireNextImage(AImageReader*, AImage**);
}
