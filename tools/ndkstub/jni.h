#pragma once
#include <stdint.h>
typedef int32_t jint; typedef int64_t jlong; typedef float jfloat; typedef unsigned char jboolean; typedef int32_t jsize;
struct _jobject {}; typedef _jobject* jobject; typedef jobject jclass; typedef jobject jstring; typedef jobject jfloatArray; typedef jobject jintArray; typedef jobject jobjectArray; typedef jobject jarray;
struct _jmethodID; typedef _jmethodID* jmethodID;
struct JNIEnv {
  const char* GetStringUTFChars(jstring, jboolean*); void ReleaseStringUTFChars(jstring, const char*);
  jstring NewStringUTF(const char*); jclass GetObjectClass(jobject); jmethodID GetMethodID(jclass, const char*, const char*);
  void CallVoidMethod(jobject, jmethodID, ...); bool ExceptionCheck(); void ExceptionClear();
  jfloatArray NewFloatArray(jsize); void SetFloatArrayRegion(jfloatArray, jsize, jsize, const jfloat*);
  jintArray NewIntArray(jsize); void SetIntArrayRegion(jintArray, jsize, jsize, const jint*);
  jsize GetArrayLength(jarray) { return 0; }
  void GetIntArrayRegion(jintArray, jsize, jsize, jint*) {}
  jclass FindClass(const char*); jobjectArray NewObjectArray(jsize, jclass, jobject); void SetObjectArrayElement(jobjectArray, jsize, jobject);
  void DeleteLocalRef(jobject);
};
#define JNIEXPORT
#define JNICALL
