package com.reindev.oneclickeditor

/** Bridge to the C++ backend. All heavy work happens in C++. */
object Native {
    init {
        System.loadLibrary("oneclick")
    }

    interface Listener {
        /** phase 0 = analysing, 1 = editing */
        fun onProgress(pct: Int, phase: Int)

        /** kind 0 = live frame telemetry (see [Tel]), kind 1 = path overview. a/b are ARGB thumbnails (before / after). */
        fun onTelemetry(kind: Int, data: FloatArray, a: IntArray?, aw: Int, ah: Int, b: IntArray?, bw: Int, bh: Int)

        /** What One-Click Enhance decided: category, plain-language list, and 3-4 optional pill ids. */
        fun onDirection(category: String, doing: Array<String>, pills: IntArray)

        /** Seconds left, measured from the real render speed (sent every half second or so once 30 frames are done). */
        fun onEta(sec: Int)
    }

    external fun probe(fd: Int): String

    /** musicFd = -1 for none. cube = text of a .cube LUT or "". tapUs = timestamp of the preview frame the tap refers to. */
    external fun edit(
        fd: Int, musicFd: Int, outPath: String, rotation: Int, look: Int, pillMask: Int, oneClick: Boolean,
        tx: Float, ty: Float, tapUs: Long, lutMix: Float, cube: String, whisperModel: String,
        captions: Boolean, styleText: String, platform: Int, targetBytes: Long, cb: Listener
    ): String

    /**
     * Several clips as one edit. rots = display rotation of each clip, stock = 1 for stock footage, mask = MC_* bits
     * (1 best take, 2 stock blend, 4 whip/morph, 8 L/J cut, 16 multicam), extFd = external recorder audio or -1.
     */
    external fun editMulti(
        fds: IntArray, rots: IntArray, stock: IntArray, mask: Int, extFd: Int, outPath: String, look: Int, pillMask: Int,
        oneClick: Boolean, lutMix: Float, cube: String, whisperModel: String, captions: Boolean, styleText: String, platform: Int, targetBytes: Long, cb: Listener
    ): String

    /** Style cloner: reads a reference video and returns the .ocstyle text, or "ERR|message". */
    external fun styleFromVideo(fd: Int, rotation: Int): String

    /** Options for the NEXT edit (key=value lines): reveal, hook, adjust, recipe, ref, free. See pipeline.h. */
    external fun setOptions(text: String)

    /** Taste learner (RLS, 32 bytes of state as base64). slider 0..4 = strength, contrast, warmth, stabilization, denoise (as offsets from neutral). */
    external fun tasteUpdate(state: String, slider: Int, value: Float): String
    external fun tasteRead(state: String): String

    external fun cancel()
    external fun setThermal(level: Int)
    external fun pillLabel(id: Int): String
}
