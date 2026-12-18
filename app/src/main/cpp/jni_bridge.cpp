#include <jni.h>

#include <string>

#include "pipeline.h"

namespace {
std::string str(JNIEnv* env, jstring s) {
  if (!s) return "";
  const char* p = env->GetStringUTFChars(s, nullptr);
  std::string r(p ? p : "");
  if (p) env->ReleaseStringUTFChars(s, p);
  return r;
}
}  // namespace

namespace {
// Builds the C++ callbacks that forward to Kotlin's Native.Listener (shared by edit and editMulti).
oc::EditCallbacks makeCallbacks(JNIEnv* env, jobject cb) {
  jclass cls = env->GetObjectClass(cb);
  jmethodID mProg = env->GetMethodID(cls, "onProgress", "(II)V");
  jmethodID mTel = env->GetMethodID(cls, "onTelemetry", "(I[F[III[III)V");
  jmethodID mDir = env->GetMethodID(cls, "onDirection", "(Ljava/lang/String;[Ljava/lang/String;[I)V");
  jmethodID mEta = env->GetMethodID(cls, "onEta", "(I)V");
  auto clear = [=] { if (env->ExceptionCheck()) env->ExceptionClear(); };

  oc::EditCallbacks ecb;
  ecb.progress = [=](int pct, int phase) { if (mProg) { env->CallVoidMethod(cb, mProg, (jint)pct, (jint)phase); clear(); } };
  ecb.eta = [=](int sec) { if (mEta) { env->CallVoidMethod(cb, mEta, (jint)sec); clear(); } };
  ecb.telemetry = [=](int kind, const std::vector<float>& v, const oc::Thumb* a, const oc::Thumb* b) {
    if (!mTel) return;
    jfloatArray fa = env->NewFloatArray((jsize)v.size());
    env->SetFloatArrayRegion(fa, 0, (jsize)v.size(), v.data());
    auto mk = [=](const oc::Thumb* t) -> jintArray {
      if (!t || t->argb.empty()) return nullptr;
      jintArray ia = env->NewIntArray((jsize)t->argb.size());
      env->SetIntArrayRegion(ia, 0, (jsize)t->argb.size(), t->argb.data());
      return ia;
    };
    jintArray ia = mk(a), ib = mk(b);
    env->CallVoidMethod(cb, mTel, (jint)kind, fa, ia, (jint)(a ? a->w : 0), (jint)(a ? a->h : 0), ib, (jint)(b ? b->w : 0), (jint)(b ? b->h : 0));
    clear();
    env->DeleteLocalRef(fa);
    if (ia) env->DeleteLocalRef(ia);
    if (ib) env->DeleteLocalRef(ib);
  };
  ecb.direction = [=](const oc::Direction& d) {
    if (!mDir) return;
    jclass sc = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray((jsize)d.doing.size(), sc, nullptr);
    for (size_t i = 0; i < d.doing.size(); i++) { jstring s = env->NewStringUTF(d.doing[i].c_str()); env->SetObjectArrayElement(arr, (jsize)i, s); env->DeleteLocalRef(s); }
    jintArray pills = env->NewIntArray((jsize)d.pills.size());
    env->SetIntArrayRegion(pills, 0, (jsize)d.pills.size(), d.pills.data());
    jstring cat = env->NewStringUTF(d.category.c_str());
    env->CallVoidMethod(cb, mDir, cat, arr, pills);
    clear();
    env->DeleteLocalRef(cat); env->DeleteLocalRef(arr); env->DeleteLocalRef(pills); env->DeleteLocalRef(sc);
  };
  return ecb;
}
}  // namespace

extern "C" {

JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_probe(JNIEnv* env, jobject, jint fd) {
  return env->NewStringUTF(oc::probe(fd).c_str());
}

// Callback interface (Kotlin: Native.Listener):
//   onProgress(pct: Int, phase: Int)
//   onTelemetry(kind: Int, data: FloatArray, a: IntArray?, aw: Int, ah: Int, b: IntArray?, bw: Int, bh: Int)
//   onDirection(category: String, doing: Array<String>, pills: IntArray)
JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_edit(
    JNIEnv* env, jobject, jint fd, jint musicFd, jstring outPath, jint rotation, jint look, jint pillMask, jboolean oneClick,
    jfloat tx, jfloat ty, jlong tapUs, jfloat lutMix, jstring cube, jstring whisperModel, jboolean captions, jstring styleText, jint platform, jlong targetBytes, jobject cb) {
  oc::EditRequest rq; rq.platform = platform; rq.targetBytes = targetBytes; rq.captions = captions; rq.styleText = str(env, styleText);
  rq.inFd = fd; rq.musicFd = musicFd; rq.outPath = str(env, outPath); rq.rotation = rotation; rq.look = look; rq.pillMask = pillMask;
  rq.oneClick = oneClick; rq.tapX = tx; rq.tapY = ty; rq.tapUs = tapUs; rq.lutMix = lutMix; rq.cube = str(env, cube);
  rq.whisperModel = str(env, whisperModel);

  oc::EditCallbacks ecb = makeCallbacks(env, cb);
  return env->NewStringUTF(oc::edit(rq, ecb).c_str());
}

JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_editMulti(
    JNIEnv* env, jobject, jintArray fds, jintArray rots, jintArray stock, jint mask, jint extFd, jstring outPath, jint look, jint pillMask,
    jboolean oneClick, jfloat lutMix, jstring cube, jstring whisperModel, jboolean captions, jstring styleText, jint platform, jlong targetBytes, jobject cb) {
  oc::EditRequest rq; rq.platform = platform; rq.targetBytes = targetBytes;
  auto vec = [&](jintArray a) { std::vector<int> v; if (!a) return v; const jsize n = env->GetArrayLength(a); v.resize((size_t)n); if (n) env->GetIntArrayRegion(a, 0, n, v.data()); return v; };
  rq.clipFds = vec(fds); rq.clipRot = vec(rots); rq.clipStock = vec(stock); rq.multiMask = (unsigned)mask; rq.extAudioFd = extFd;
  rq.outPath = str(env, outPath); rq.look = look; rq.pillMask = pillMask; rq.oneClick = oneClick; rq.lutMix = lutMix; rq.cube = str(env, cube);
  rq.whisperModel = str(env, whisperModel); rq.captions = captions; rq.styleText = str(env, styleText);
  oc::EditCallbacks ecb = makeCallbacks(env, cb);
  return env->NewStringUTF(oc::edit(rq, ecb).c_str());
}

JNIEXPORT void JNICALL Java_com_reindev_oneclickeditor_Native_setOptions(JNIEnv* env, jobject, jstring text) { oc::setOptions(str(env, text)); }
JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_tasteUpdate(JNIEnv* env, jobject, jstring state, jint slider, jfloat value) {
  return env->NewStringUTF(oc::tasteUpdate(str(env, state), slider, value).c_str());
}
JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_tasteRead(JNIEnv* env, jobject, jstring state) {
  return env->NewStringUTF(oc::tasteRead(str(env, state)).c_str());
}

JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_styleFromVideo(JNIEnv* env, jobject, jint fd, jint rotation) {
  return env->NewStringUTF(oc::styleFromVideo(fd, rotation).c_str());
}

JNIEXPORT void JNICALL Java_com_reindev_oneclickeditor_Native_cancel(JNIEnv*, jobject) { oc::requestCancel(); }
JNIEXPORT void JNICALL Java_com_reindev_oneclickeditor_Native_setThermal(JNIEnv*, jobject, jint level) { oc::setThermalLevel(level); }

JNIEXPORT jstring JNICALL Java_com_reindev_oneclickeditor_Native_pillLabel(JNIEnv* env, jobject, jint id) {
  return env->NewStringUTF(oc::pillLabel(id));
}

}  // extern "C"
