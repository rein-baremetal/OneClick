package com.reindev.oneclickeditor

import android.content.ContentValues
import android.content.Context
import android.media.MediaScannerConnection
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import java.io.File
import java.util.Locale

/** What the C++ probe found, plus file facts from Android. */
class VideoInfo(
    val name: String,
    val sizeBytes: Long,
    val width: Int,
    val height: Int,
    val durationUs: Long,
    val fps: Double,
    val rotation: Int,
    val mime: String,
    val audioMime: String,
    val audioRate: Int,
    val audioChannels: Int,
    val decodable: Boolean,
) {
    val dispW get() = if (rotation % 180 != 0) height else width
    val dispH get() = if (rotation % 180 != 0) width else height
    val seconds get() = durationUs / 1e6
}

object Media {
    fun parse(name: String, size: Long, raw: String, rotationOverride: Int): VideoInfo? {
        if (raw.isBlank()) return null
        val m = HashMap<String, String>()
        raw.lines().forEach { l ->
            val i = l.indexOf('=')
            if (i > 0) m[l.substring(0, i)] = l.substring(i + 1)
        }
        val w = m["width"]?.toIntOrNull() ?: 0
        val h = m["height"]?.toIntOrNull() ?: 0
        if (w <= 0 || h <= 0) return null
        val rot = if (rotationOverride >= 0) rotationOverride else (m["rotation"]?.toIntOrNull() ?: 0)
        return VideoInfo(
            name, size, w, h,
            m["durationUs"]?.toLongOrNull() ?: 0L,
            m["fps"]?.toDoubleOrNull() ?: 0.0,
            ((rot % 360) + 360) % 360,
            m["mime"] ?: "",
            m["audioMime"] ?: "",
            m["audioRate"]?.toIntOrNull() ?: 0,
            m["audioChannels"]?.toIntOrNull() ?: 0,
            m["decodable"] == "1",
        )
    }

    fun fmtClock(sec: Double): String {
        val ms = Math.round(sec * 1000)
        val h = ms / 3600000
        val mi = (ms / 60000) % 60
        val s = (ms / 1000) % 60
        val r = ms % 1000
        return String.format(Locale.US, "%d:%02d:%02d.%03d", h, mi, s, r)
    }

    fun words(sec: Double): String {
        val t = Math.round(sec)
        val h = t / 3600
        val m = (t % 3600) / 60
        val s = t % 60
        val p = ArrayList<String>()
        if (h > 0) p.add("$h hr")
        if (m > 0) p.add("$m min")
        if (s > 0 || p.isEmpty()) p.add("$s sec")
        return p.joinToString(" ")
    }

    fun fmtSize(b: Long): String = when {
        b <= 0 -> "Unknown"
        b >= 1L shl 30 -> String.format(Locale.US, "%.2f GB", b / 1073741824.0)
        b >= 1L shl 20 -> String.format(Locale.US, "%.1f MB", b / 1048576.0)
        else -> String.format(Locale.US, "%.0f KB", b / 1024.0)
    }

    fun gcd(a: Int, b: Int): Int = if (b == 0) a else gcd(b, a % b)

    fun resLabel(w: Int, h: Int): String {
        val s = minOf(w, h)
        val tag = when {
            s >= 2160 -> "4K"
            s >= 1440 -> "2K"
            s >= 1080 -> "Full HD"
            s >= 720 -> "HD"
            s >= 480 -> "SD"
            else -> "Low res"
        }
        return "$w \u00d7 $h \u00b7 $tag"
    }

    fun aspect(w: Int, h: Int): String {
        val g = gcd(w, h).coerceAtLeast(1)
        var a = w / g
        var b = h / g
        if (a > 40 || b > 40) {
            val r = w.toDouble() / h
            val common = listOf(16 to 9, 9 to 16, 4 to 3, 3 to 4, 1 to 1, 21 to 9, 3 to 2, 2 to 3)
            val best = common.minByOrNull { Math.abs(it.first.toDouble() / it.second - r) }!!
            a = best.first
            b = best.second
        }
        val kind = if (w > h) "Landscape" else if (h > w) "Portrait" else "Square"
        return "$a:$b \u00b7 $kind"
    }

    fun videoCodec(mime: String): String = when (mime) {
        "video/avc" -> "H.264 / AVC"
        "video/hevc" -> "H.265 / HEVC"
        "video/x-vnd.on2.vp9" -> "VP9"
        "video/x-vnd.on2.vp8" -> "VP8"
        "video/av01" -> "AV1"
        "video/mp4v-es" -> "MPEG-4 Visual"
        "video/3gpp" -> "H.263"
        "video/mpeg2" -> "MPEG-2"
        "" -> "Unknown"
        else -> mime.removePrefix("video/")
    }

    fun audioCodec(mime: String): String = when (mime) {
        "audio/mp4a-latm" -> "AAC"
        "audio/mpeg" -> "MP3"
        "audio/opus" -> "Opus"
        "audio/vorbis" -> "Vorbis"
        "audio/ac3" -> "AC-3"
        "audio/eac3" -> "E-AC-3"
        "audio/3gpp" -> "AMR-NB"
        "audio/amr-wb" -> "AMR-WB"
        "audio/raw" -> "PCM"
        "" -> ""
        else -> mime.removePrefix("audio/")
    }

    private val containers = mapOf(
        "mp4" to "MP4 \u00b7 MPEG-4", "m4v" to "M4V \u00b7 MPEG-4", "mov" to "MOV \u00b7 QuickTime",
        "mkv" to "MKV \u00b7 Matroska", "webm" to "WebM", "3gp" to "3GP", "3g2" to "3G2",
        "ts" to "TS \u00b7 MPEG-TS", "mts" to "MTS \u00b7 AVCHD",
    )

    fun container(name: String): String {
        val ext = name.substringAfterLast('.', "").lowercase(Locale.US)
        return containers[ext] ?: if (ext.isEmpty()) "Video" else ext.uppercase(Locale.US)
    }

    /** Saves a finished video to Movies/1click Editor. Returns true on success. */
    fun saveToGallery(ctx: Context, f: File, name: String): Boolean {
        return try {
            if (Build.VERSION.SDK_INT >= 29) {
                val cv = ContentValues().apply {
                    put(MediaStore.Video.Media.DISPLAY_NAME, name)
                    put(MediaStore.Video.Media.MIME_TYPE, "video/mp4")
                    put(MediaStore.Video.Media.RELATIVE_PATH, "Movies/1click Editor")
                    put(MediaStore.Video.Media.IS_PENDING, 1)
                }
                val uri = ctx.contentResolver.insert(MediaStore.Video.Media.EXTERNAL_CONTENT_URI, cv) ?: return false
                ctx.contentResolver.openOutputStream(uri)?.use { o -> f.inputStream().use { it.copyTo(o) } }
                val done = ContentValues().apply { put(MediaStore.Video.Media.IS_PENDING, 0) }
                ctx.contentResolver.update(uri, done, null, null)
                true
            } else {
                @Suppress("DEPRECATION")
                val dir = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_MOVIES), "1click Editor")
                dir.mkdirs()
                val dst = File(dir, name)
                f.copyTo(dst, true)
                MediaScannerConnection.scanFile(ctx, arrayOf(dst.path), arrayOf("video/mp4"), null)
                true
            }
        } catch (e: Exception) {
            false
        }
    }
}
