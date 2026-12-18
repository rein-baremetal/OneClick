#pragma once
#include <stdint.h>
#include "NdkMediaError.h"
struct AMediaFormat;
extern "C" {
AMediaFormat* AMediaFormat_new();
media_status_t AMediaFormat_delete(AMediaFormat*);
bool AMediaFormat_getInt32(AMediaFormat*, const char*, int32_t*);
bool AMediaFormat_getInt64(AMediaFormat*, const char*, int64_t*);
bool AMediaFormat_getFloat(AMediaFormat*, const char*, float*);
bool AMediaFormat_getString(AMediaFormat*, const char*, const char**);
void AMediaFormat_setString(AMediaFormat*, const char*, const char*);
void AMediaFormat_setInt32(AMediaFormat*, const char*, int32_t);
void AMediaFormat_setInt64(AMediaFormat*, const char*, int64_t);
}
