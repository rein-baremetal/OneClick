package com.reindev.oneclickeditor

/** Honest status of each spec item in this build. */
enum class St(val label: String) {
    AUTO("Auto"),           // the director switches it on by itself when the footage calls for it
    PILL("Pill"),           // optional one-tap pill
    PARTIAL("Partial"),     // works, with a stated limit
    MODEL("Needs model"),   // compiled behind a flag / needs a downloaded model
    ENGINE("Engine only"),  // implemented in C++, no screen in the app drives it yet
}

class Spec(val id: String, val name: String, val st: St, val note: String = "")

object Specs {
    val core = listOf(
        Spec("01", "Stabiliser (path smoothing, crop solver)", St.AUTO, "Similarity-model path, Gaussian smoothing, reset at cuts"),
        Spec("02", "Object tracker (tap to follow)", St.PARTIAL, "ZNCC with 0.9x / 1.1x scale templates, 3-level pyramid for fast motion, forward-backward confidence check"),
        Spec("03", "Scene-cut detection", St.AUTO),
        Spec("04", "Shot match (exposure / colour across scenes)", St.AUTO),
        Spec("05", "Speed ramp", St.AUTO, "Sports / action"),
        Spec("06", "Smart reframe 9:16", St.PILL, "Talking head pill"),
        Spec("07", "Dead-air trim", St.AUTO, "'Keep Pauses' pill turns it off"),
        Spec("08", "Best-take picker", St.PARTIAL, "Switch on the clip picker; picks between repeated takes inside the audio only"),
        Spec("09", "Punch-in zoom", St.AUTO),
        Spec("10", "Deflicker", St.AUTO),
        Spec("11", "Super-resolution", St.PARTIAL, "Edge-aware sharpen, not a neural upscaler"),
        Spec("12", "Motion blur", St.AUTO),
        Spec("13", "Cinema bokeh / rack focus", St.PILL),
        Spec("14", "Split diopter", St.AUTO),
        Spec("15", "Tilt-shift", St.AUTO),
        Spec("16", "Anamorphic flare / streaks", St.AUTO),
        Spec("17", "Pro-mist glow", St.AUTO),
        Spec("18", "Chromatic aberration", St.AUTO),
        Spec("19", "Halation + 35mm grain + gate weave", St.PILL, "35mm Film pill"),
        Spec("20", "Light wrap, skin protect, tracked vignette", St.AUTO),
        Spec("21", "Drone orbit", St.PILL, "Synthetic parallax, not real depth"),
        Spec("22", "Dolly / push-in", St.AUTO),
        Spec("23", "Day-for-night", St.AUTO, "Only on bright daylight scenes"),
        Spec("24", "Golden-hour warmth", St.AUTO),
        Spec("25", "Object eraser", St.PARTIAL, "Blemish / dust healer only, no selection UI"),
        Spec("26", "Planar pin (track-attached text)", St.AUTO, "Uses the tapped target"),
        Spec("27", "Whip, morph and loop transitions", St.PARTIAL, "Loop on one clip; whip/morph are switches on the clip picker"),
        Spec("28", "Stock blend", St.PARTIAL, "Mark a clip Stock: colour + grain matched to your camera; no re-lighting"),
        Spec("29", "Multicam audio sync", St.PARTIAL, "Switch on the clip picker: GCC-PHAT sync + cut to the active speaker; checked on offset test audio, not real multicam footage"),
        Spec("30", "Voice isolate, foley, LUFS -14, rumble filter, true-peak ceiling", St.AUTO, "Loudness verified with ffmpeg ebur128; 75 Hz rumble filter and -1 dBTP ceiling added"),
        Spec("31", "Whisper captions (switch, ON by default)", St.PARTIAL, "Tiny English model is bundled by the release build; line-level captions, English only"),
        Spec("31b", "Style cloner (.ocstyle)", St.PARTIAL, "Five pillars from a reference video: colour curve, grain/halation, pacing, camera feel, audio punch"),
        Spec("31c", "Scenic finish (local contrast, sky, foliage)", St.AUTO, "Checked on real handheld garden footage"),
        Spec("32", "Safe zones", St.AUTO),
        Spec("33", "WhatsApp pre-compensator", St.AUTO),
        Spec("34", "3-second hook", St.PARTIAL, "Automatic only on clips longer than 12 s; picking one of the three ranked openers works on any clip"),
        Spec("35", "Ken Burns", St.AUTO, "Scenic footage"),
        Spec("36", "Doc highlight", St.AUTO),
        Spec("37", "L / J cut", St.PARTIAL, "Switch on the clip picker"),
        Spec("38", "Heat haze", St.AUTO),
        Spec("39", "Dehaze + fur clarity", St.AUTO),
        Spec("40", "Tracer / strobe trail", St.PILL, "Strobe Trail pill"),
        Spec("41", "0.25x replay", St.AUTO, "Sports; block-flow slow-mo, ghosts on fast fine detail"),
    )

    val physics = listOf(
        Spec("P01", "God rays", St.PILL, "Sunbeams pill"),
        Spec("P02", "Shimmer", St.AUTO),
        Spec("P03", "Shockwave", St.PILL),
        Spec("P04", "Particles", St.AUTO),
        Spec("P05", "Fire glow", St.AUTO),
        Spec("P06", "Wet-ground reflection", St.AUTO),
        Spec("P07", "Thin film", St.AUTO),
        Spec("P08", "Cloth sway", St.AUTO),
        Spec("P09", "Water caustics", St.PILL),
        Spec("P10", "Rayleigh / aerial perspective", St.AUTO),
        Spec("P11", "Breathing", St.AUTO),
        Spec("P12", "Subsurface skin", St.AUTO),
        Spec("P13", "Starburst", St.AUTO),
        Spec("P14", "Dispersion", St.AUTO),
        Spec("P15", "Vortex", St.AUTO),
        Spec("P16", "Chladni patterns", St.AUTO, "Audio-reactive"),
        Spec("P17", "Spring / overshoot", St.AUTO),
        Spec("P18", "Bass boom", St.AUTO),
        Spec("P19", "Orbit parallax", St.AUTO),
        Spec("P20", "Panini projection", St.AUTO),
    )

    val guardrails = listOf(
        Spec("G1", "O(1) ring buffer (7 frames)", St.AUTO),
        Spec("G2", "Zero-copy buffers + NEON", St.PARTIAL, "Compiler auto-vectorised; no hand-written NEON"),
        Spec("G3", "Thermal thread throttling", St.AUTO, "Reads the phone's thermal status"),
        Spec("G4", "Bounded queue + 15 Hz telemetry", St.AUTO),
        Spec("G5", "Foreground service, wake lock, storage guard", St.PARTIAL, "No resume of an interrupted job: it restarts"),
        Spec("G6", "64-bit timestamps + hardware codec fallback", St.AUTO),
        Spec("G7", "Conflict and budget arbitrator", St.AUTO),
    )

    /** Items from the later spec documents (OneClick PDFs, solver list, launch fixes). Status is what the code does today, checked on the PC against real clips where a clip can show it. */
    val roadmap = listOf(
        Spec("R01", "Tracker pyramid + forward-backward check", St.AUTO, "1/4 -> 1/2 -> full pyramid rescues fast motion (rider lock 71% -> 96% on the bike clip; garden clip unchanged). The forward-backward error only lowers confidence: as a hard reject it dropped the lock to 64%"),
        Spec("R02", "Loudness profiles (-14 social / -16 podcast)", St.PILL, "\"Export for\" chips on the pick screen"),
        Spec("R03", "Probe + normalise odd files (HDR, VFR, rotation)", St.PARTIAL, "HLG / PQ -> SDR BT.709 tone-map and variable-frame-rate -> constant retime are built and unit-tested on synthetic streams; no real HDR or VFR phone clip was available, and 10-bit sources are read as 8-bit"),
        Spec("R04", "Honest ETA from measured speed", St.AUTO, "Shown after the first 30 frames; simple average (the RLS fit exists in the solver library but is not wired to the timer)"),
        Spec("R05", "Platform presets + target-size export", St.PILL, "Reels/TikTok, YouTube, WhatsApp <16 MB (size solved from the bitrate), podcast; free-space check refuses an export that cannot fit"),
        Spec("R05b", "Before / after reveal render", St.PILL, "\"Before/after intro\" switch on the result screen: the first ~2 s wipe from the original to the edit (same plan, original = untouched source)"),
        Spec("R06", "Top-3 hook ranker with reasons", St.PILL, "Up to three ranked openers (take-quality utility); tap one on the result screen to rebuild the edit around it. Short clips get shorter windows"),
        Spec("R07", "Adjust drawer, Undo, taste learner", St.PILL, "Five sliders + Undo; every Apply / Undo nudges a 32-byte RLS taste learner that sets the starting sliders next time. Decision chips are still a read-only list"),
        Spec("R08", "One-tap caption model download", St.ENGINE, "Not needed while the model is bundled"),
        Spec("R09", "Oklab / ICtCp colour pipeline, optimal-transport colour match", St.PARTIAL, "Wasserstein transport in Oklab (256-byte Look DNA, copy / paste look code) blended with the wheel match: clip-to-clip colour distance 0.163 -> 0.058. Chroma is moved at a third of the luma strength so blue sky is not repainted. ICtCp, Planckian white balance, entropy exposure and the Oklab skin ellipse are built and tested but only the transport drives the grade"),
        Spec("R10", "HPSS, Wiener denoise, multi-band compressor, de-esser", St.PARTIAL, "Built and tested on real speech: gust-gated rumble filter, de-ess and 3-band levelling run on speech clips. The minimum-statistics Wiener denoiser matched the old denoiser (7.9 vs 7.9 dB SNR gain) rather than beating it, so the old one still does the main cleanup; HPSS and the mid/side widener are built but not used by the edit"),
        Spec("R11", "Vulkan / fused NEON epilogue, SoC quirk table", St.PARTIAL, "Still CPU C++, no Vulkan. Added: bright-tile early exit for halation / streaks / rays, chroma despeckle for night footage, encoder-aware pre-dither"),
        Spec("R12", "Code obfuscation / decoy logic", St.PARTIAL, "No control-flow obfuscation. Recipes are CRC32C-guarded and refused if damaged; release builds use R8 + symbol stripping"),
        Spec("R13", "Embedded solvers (50 list)", St.PARTIAL, "Built + known-answer tested: Bayesian confidence, Nelder-Mead, Viterbi, Nash J/L cut, RLS taste + throughput, min-jerk, UCB1, Lagrangian bits, Dempster-Shafer (guards denoise), Hungarian, comb tempo, RDP, BLAKE3 -> Xoshiro frame seeds, golden section, ring depth, storage estimate. Wired into the edit: confidence, Dempster-Shafer denoise guard, frame seeds, recipes, storage check, taste. The rest are library only"),
        Spec("R15", "Failure recovery messages", St.AUTO, "Every engine error carries a code (codec, storage, thermal, memory, plan) that maps to a plain message and the actions that can help: try again, open storage settings, choose another video. Safe-preset fallback after a codec error is not built"),
        Spec("R16", "Size target verified on the written file", St.AUTO, "After export the real file size is compared with the target; if over, \"Make it smaller\" re-exports at a scaled bitrate"),
        Spec("R17", "Mixed-footage softening", St.PARTIAL, "Classification confidence below 75% (the bike + talking-head test scores 64%, single-subject clips 95-100%) scales category-specific effects down instead of committing hard. Thresholds come from three test clips only"),
        Spec("R14", "Edit fixes found on the owner's bike clip", St.AUTO, "5 s clip had become 14 s of slow motion with tracer and vortex overlays and heavy blur: replay only on clips >= 10 s, no tracer / vortex unless tapped, blur follows a 180-degree shutter reduced by the blur already in the picture, interpolated frames use reliability-gated vectors (no wrong-content tiles)"),
    )
}
