# 1click Editor (Android)
<img width="720" height="3357" alt="Screenshot_20261218_114058_1click Editor" src="https://github.com/user-attachments/assets/af0c9f3e-6e84-42a9-9e05-19e83aa23ec0" />

One tap runs a three-pass engine: (1) analyse a small proxy, (2) decide what suits the footage, (3) render full-size with a 7-frame ring buffer. While it runs the app shows live colour wheels, histogram, vectorscope, camera path, tracker points, a before/after X-Ray wipe and the enhancements chosen. 3-4 optional pills (e.g. 9:16, Cinema Bokeh, 35mm Film) appear for the detected footage type.

- **Frontend:** Kotlin, plain views (`MainActivity`, `Scopes`, `Specs`, `EditService`).
- **Backend:** C++17 (`app/src/main/cpp`). Everything except `pipeline.cpp` / `jni_bridge.cpp` is platform independent: `grade`, `motion`, `tracker`, `analyser`, `engine`, `fx_*`, `audio`, `timeline`, `director`, `live`, `job`.
- `pipeline.cpp` = MediaCodec / AImageReader / muxer adapters; `jni_bridge.cpp` = `probe`, `edit`, `cancel`, `setThermal`, `pillLabel`.
- `.cube` LUT import, music pick, look chips, foreground service + wake lock, storage guard, thermal throttling.
- `OC_WHISPER`: captions need `-DOC_WHISPER=ON` and a whisper model file (not enabled by default).

## Tests (PC, no Android needed)
`cd tools/pctest && make check` builds and runs the video-free checks (also a gate in the release workflow): `solvertest` (known-answer tests: BLAKE3 vector, CRC32C, Hungarian optimum, Viterbi, RDP, Dempster-Shafer, RLS, comb tempo, rate allocation ...), `normtest` (HLG / PQ -> SDR curves, VFR detection, constant-rate retiming and seek consistency) and `ottest` (Look DNA, transport curves, base64 round trip). `make realtest EXTRA=-DHAVE_MULTI` builds the full-engine driver: `./realtest clip.mp4 [clip2.mp4 ...] -o out.mp4 --long 960 [--reveal] [--hook 1..3] [--ot 0..1]`. `advaudio_test` needs a 44.1 kHz mono float file at `/home/claude/w/speech.f32` (edit the path).

`tools/pctest` has the synthetic clip generators and drivers (`drive`, `fxtest`, `audiotest`, `tltest`, `jobtest`). Build one with `g++ -std=c++17 -O2 -I../../app/src/main/cpp X.cpp <engine .cpp files> -lpthread`. `tools/ndkstub` has stub NDK headers used only for a syntax check of `pipeline.cpp`.

## Honest status
- Tested on a PC against real clips (three handheld/portrait phone clips supplied by the owner, no synthetic video): classification, stabiliser (independent phase-correlation check: shake -40% on a 4K garden walk), scenic finish, multi-clip assembly of mixed aspect/frame-rate clips, style extract and apply, multicam sync planner (offset test audio), loudness / true peak / rumble filter.
- **Not compiled or run:** all Kotlin, and `pipeline.cpp` / `jni_bridge.cpp` against the real NDK. Expect to fix small build errors on the first Actions run.
- **Captions:** switch on the pick screen, ON by default, remembered. The release workflow downloads the tiny English Whisper model into the app assets and Kotlin copies it on first use. The real clips have no audio, so Whisper inference has not been run here; it is built on first CI run.
- Also in this build: time-left estimate, "Export for" presets (Reels/TikTok, YouTube, WhatsApp under 16 MB, podcast loudness), and a first-3-seconds hook score with a reason. Checked on the real clips: WhatsApp preset gave a 14.7 MB file at 720x1280; hook scores were 100 (cyclist), 48 (garden walk), 42 "static opening" (rain). The tracker now tries 0.9x / 1.1x templates; it made no measurable difference on the test clips.
- Still missing: checkpoint resume (an interrupted job restarts), Vulkan, control-flow obfuscation, decision chips as live switches, and most of the 50 solvers as *drivers* of the edit (they exist as tested library code; see R13). Each item carries its real status under "Roadmap" in the About & support sheet.
- **Not run on real footage:** HDR tone-mapping and VFR retiming (no HDR / VFR phone clip was available; they are unit-tested on synthetic HLG / PQ ramps and a synthetic late-frame stream). Kotlin was parsed with kotlinc (no syntax errors) but never built against the Android SDK.
- Multi-clip: best take only compares takes inside one audio stream; stock blend matches colour and grain only; multicam was checked on offset test audio, not real multicam footage; phone render speed is unmeasured (PC: ~65 ms/frame at 540x960, ~170 ms/frame at 1280x720 with the scenic chain).

## Build (same steps as your guide)
1. Upload everything in this folder (including `.github`) to your GitHub repo, commit.
2. Actions > **Release (Play Store bundle)** > Run workflow > `1.0.0`.
3. First run has **test ads** and creates the signing key: download `OneClick-release` and `upload-keystore`, then follow Part B of your guide.
4. For real ads create an **Interstitial** ad unit in AdMob and add the secrets `ADMOB_APP_ID` and `ADMOB_INTERSTITIAL_ID` (this app uses an interstitial, not a banner), then run the workflow again.

Package name: `com.reindev.oneclickeditor` (never change it after the first Play upload).

## Changes in this version (second pass, after the owner's BEFORE / AFTER bike clip)
**What went wrong:** a 5.4 s clip came out as 13.9 s of slow motion with a cyan tracer line, wake vortices, heavy synthetic blur and wrong-content tiles on the slowed frames. Fixed (R14): 0.25x replay only on clips of 10 s or more, tracer / vortex only when their pills are tapped, blur uses a 180-degree shutter reduced by the blur already in the picture, and the slow-motion interpolator now uses reliability-gated block vectors (forward-backward + match quality) with a plain cross-fade fallback. The same clip now exports at 6.7 s (5.4 s + a 1.3 s ramp).

**Added:** HDR (HLG / PQ) -> SDR tone-map and VFR -> CFR retime (`normalize.cpp`, probed from the container before any work), top-3 hook ranker (`hooks.cpp`) and opener picking, before/after reveal render, tracker pyramid + forward-backward check, Oklab Look DNA + optimal-transport colour match + copy / paste look code (`colorsci.cpp`), recipes with CRC32C (`recipe.h`), Adjust drawer + Undo + 32-byte taste learner, gust-gated rumble filter + de-ess + 3-band levelling + adaptive 6-28 ms crossfades (`audio_adv.cpp`), backlight fill light, night chroma despeckle, encoder-aware pre-dither, bright-tile early exit (`fx_finish.cpp`), BLAKE3 -> Xoshiro256** frame seeds, free-space check, Bayesian classification confidence and a Dempster-Shafer denoise guard (`solvers.cpp`).

**Measured on the PC:** bike clip rider lock 71% -> 96%; two-clip colour distance (Oklab) 0.163 -> 0.058 with the sky kept blue; speech denoise SNR gain about equal to the old denoiser (so it was not swapped in); all solver and normalisation checks pass.

## Earlier changes (first pass)
- **Captions switch** (default ON) with honest status text; model bundled by CI.
- **Multi-clip picker**: pick several clips, reorder, mark each My camera / Stock, switches for Best take, Stock blend, Whip/morph, L/J cut, Multicam sync (+ optional separate recorder audio). Engine side: `multiclip.cpp` (one frame source over all clips: rotation, cover-scale, nearest-frame rate conversion) and `planMulticam`.
- **Style cloner**: reference video -> `.ocstyle` (colour curve, grain/halation, pacing, camera feel, audio punch), saved on the phone, applied through the normal director so nothing conflicts.
- **Scenic finish** (`fx_scenic.cpp`) tuned on the garden clip; static scenic clips are no longer classed as "Walking".
- Bug fixes found by running real clips: jello metric was really pan speed; rolling-shutter deskew was applied to every clip; motion/shake thresholds depended on resolution; arbitrator was not idempotent; 64-scene cap in shot match; stabiliser strength did not affect smoothing; audio items listed on silent clips.
- Audio: 75 Hz zero-phase rumble filter, 4x-oversampled true-peak ceiling (-1 dBTP), loudness target taken from the style or the director.
- Telemetry capped at 15 Hz by time; error-name table; test harness `tools/pctest` (realtest + measure_real.py) runs the whole engine on real video via ffmpeg.

## Earlier changes (bug-fix pass)
- Encoder finish could hang forever if the phone's encoder never signalled the end: now stops after 15 s with a clear error.
- Editing no longer creates a second decoder just to read the frame rate (fixes failures on phones with few hardware decoders).
- Cancelling and starting again quickly can no longer run two edits at once; cancelled edits delete their temp file.
- "Open last edited video" no longer reuses the previous video's file name.
- Numbers (frame rate, bitrate) always use a dot, whatever the phone language.
- Safer window-insets code; bigger bottom padding on the About & support sheet for gesture-navigation phones.
- Verified on a PC: the stabiliser cuts frame-to-frame shake by about 60% and the tracking square stays on the moving object.
