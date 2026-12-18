cmake_minimum_required(VERSION 3.22.1)
project(oneclick LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Offline speech captions (Spec 31, F08): whisper.cpp is linked by default and CI bundles ggml-tiny.en-q5_1.bin as an app asset
# (copied to the files dir on first launch by Kotlin).
option(OC_WHISPER "Link whisper.cpp for offline captions" ON)   # captions are ON by default; the PC test build passes -DOC_WHISPER=OFF

add_library(oneclick SHARED
    grade.cpp motion.cpp tracker.cpp analyser.cpp
    engine.cpp fx_basic.cpp fx_optics.cpp fx_atmos.cpp fx_subject.cpp fx_temporal.cpp fx_scenic.cpp fx_chain.cpp multiclip.cpp style.cpp
    audio.cpp audio_adv.cpp timeline.cpp director.cpp live.cpp job.cpp
    normalize.cpp hooks.cpp colorsci.cpp solvers.cpp fx_finish.cpp
    pipeline.cpp jni_bridge.cpp)

# whisper.cpp is linked on 64-bit phones only (arm64-v8a). The 32-bit build keeps working without it and says so in the app.
if(OC_WHISPER AND (NOT ANDROID OR ANDROID_ABI STREQUAL "arm64-v8a"))
  include(FetchContent)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  set(GGML_OPENMP OFF CACHE BOOL "" FORCE)
  set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
  set(GGML_LLAMAFILE OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(whisper GIT_REPOSITORY https://github.com/ggml-org/whisper.cpp.git GIT_TAG v1.7.4)
  set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(whisper)
  target_link_libraries(oneclick whisper)
  target_compile_definitions(oneclick PRIVATE OC_WHISPER=1)
endif()

target_compile_options(oneclick PRIVATE -O3 -Wall -ffunction-sections -fdata-sections)

# 16 KB page size support (required by Google Play for Android 15+ devices)
target_link_options(oneclick PRIVATE -Wl,-z,max-page-size=16384 -Wl,--gc-sections)

find_library(log-lib log)
target_link_libraries(oneclick mediandk android ${log-lib})
