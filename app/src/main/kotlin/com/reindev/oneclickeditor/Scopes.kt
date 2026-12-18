package com.reindev.oneclickeditor

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sqrt

/** Latest telemetry, shared by the live views. */
class TelState {
    var live: FloatArray? = null
    var path: FloatArray? = null
    var before: Bitmap? = null
    var after: Bitmap? = null
    var motion = ArrayList<Float>()
}

/** Common base: a titled rounded panel. */
abstract class Panel(ctx: Context, protected val ui: Ui, protected val st: TelState, private val title: String, private val hDp: Int) : View(ctx) {
    protected val p = Paint(Paint.ANTI_ALIAS_FLAG)
    protected val box = RectF()
    override fun onMeasure(w: Int, h: Int) = setMeasuredDimension(MeasureSpec.getSize(w), ui.dp(hDp))
    final override fun onDraw(c: Canvas) {
        p.style = Paint.Style.FILL; p.shader = null
        p.color = ui.pal.card
        c.drawRoundRect(0f, 0f, width.toFloat(), height.toFloat(), ui.dpf(18f), ui.dpf(18f), p)
        p.color = ui.pal.sub; p.textSize = ui.dpf(11f); p.isFakeBoldText = true
        c.drawText(title, ui.dpf(12f), ui.dpf(18f), p)
        p.isFakeBoldText = false
        box.set(ui.dpf(12f), ui.dpf(26f), width - ui.dpf(12f), height - ui.dpf(10f))
        draw(c, st.live)
    }
    abstract fun draw(c: Canvas, t: FloatArray?)
    protected fun f(t: FloatArray, i: Int) = if (i in t.indices) t[i] else 0f
}

/** Lift / gamma / gain / offset colour wheels. Dot position = colour push, centre = neutral. */
class WheelsView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "COLOUR WHEELS  (lift · gamma · gain · offset)", 150) {
    private val names = arrayOf("Lift", "Gamma", "Gain", "Offset")
    override fun draw(c: Canvas, t: FloatArray?) {
        val cw = box.width() / 4f
        val r = min(cw * .42f, box.height() * .36f)
        for (k in 0 until 4) {
            val cx = box.left + cw * (k + .5f)
            val cy = box.top + box.height() * .42f
            // hue ring
            p.style = Paint.Style.STROKE; p.strokeWidth = ui.dpf(5f)
            for (a in 0 until 72) {
                p.color = Color.HSVToColor(floatArrayOf(a * 5f, .85f, .95f))
                val ang = Math.toRadians(a * 5.0 - 90.0)
                val x0 = cx + (r * Math.cos(ang)).toFloat(); val y0 = cy + (r * Math.sin(ang)).toFloat()
                val x1 = cx + (r * Math.cos(ang + .09)).toFloat(); val y1 = cy + (r * Math.sin(ang + .09)).toFloat()
                c.drawLine(x0, y0, x1, y1, p)
            }
            p.style = Paint.Style.FILL; p.color = ui.pal.alt
            c.drawCircle(cx, cy, r - ui.dpf(3f), p)
            if (t != null) {
                val b = Tel.WHEELS + k * 4
                val rr = f(t, b); val gg = f(t, b + 1); val bb = f(t, b + 2)
                // chroma plane: x ~ (b - y), y ~ (r - y), scaled so +-0.25 reaches the ring
                val lum = (rr + gg + bb) / 3f
                val dx = (bb - lum) * 2.2f; val dy = -(rr - lum) * 2.2f
                val mag = sqrt(dx * dx + dy * dy)
                val s = if (mag > 1f) 1f / mag else 1f
                p.color = Color.WHITE
                p.setShadowLayer(ui.dpf(3f), 0f, 0f, Color.BLACK)
                c.drawCircle(cx + dx * s * (r - ui.dpf(5f)), cy + dy * s * (r - ui.dpf(5f)), ui.dpf(4.5f), p)
                p.clearShadowLayer()
                p.color = ui.pal.sub; p.textSize = ui.dpf(10f); p.textAlign = Paint.Align.CENTER
                c.drawText(String.format(java.util.Locale.US, "%s %+.2f", names[k], f(t, b + 3)), cx, box.bottom - ui.dpf(2f), p)
                p.textAlign = Paint.Align.LEFT
            }
        }
    }
}

/** Histogram: before (grey) and after R/G/B/Y. */
class HistView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "HISTOGRAM  (grey = before, colour = after)", 120) {
    override fun draw(c: Canvas, t: FloatArray?) {
        if (t == null) return
        fun curve(base: Int, color: Int, fill: Boolean) {
            val path = Path()
            path.moveTo(box.left, box.bottom)
            for (i in 0 until 32) {
                val x = box.left + box.width() * i / 31f
                val y = box.bottom - box.height() * f(t, base + i).coerceIn(0f, 1f)
                path.lineTo(x, y)
            }
            path.lineTo(box.right, box.bottom)
            p.style = if (fill) Paint.Style.FILL else Paint.Style.STROKE
            p.strokeWidth = ui.dpf(1.4f)
            p.color = color
            c.drawPath(path, p)
        }
        curve(Tel.HIST_BEFORE, Color.argb(70, 150, 150, 150), true)
        curve(Tel.HIST_R, Color.argb(200, 255, 80, 80), false)
        curve(Tel.HIST_G, Color.argb(200, 70, 220, 90), false)
        curve(Tel.HIST_B, Color.argb(200, 90, 140, 255), false)
        curve(Tel.HIST_Y, ui.pal.text, false)
        p.style = Paint.Style.FILL
    }
}

/** 24 x 24 Cb/Cr density with the skin-tone line. */
class VectorView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "VECTORSCOPE", 150) {
    override fun draw(c: Canvas, t: FloatArray?) {
        val s = min(box.width(), box.height())
        val cx = box.centerX(); val cy = box.centerY()
        val cell = s / 24f
        val x0 = cx - s / 2; val y0 = cy - s / 2
        p.style = Paint.Style.FILL
        if (t != null) for (v in 0 until 24) for (u in 0 until 24) {
            val d = f(t, Tel.VEC + v * 24 + u)
            if (d < .05f) continue
            // colour of that Cb/Cr cell
            val cb = (u + .5f) / 24f * 2f - 1f; val cr = (v + .5f) / 24f * 2f - 1f
            val r = (.6f + 1.5748f * cr * .5f).coerceIn(0f, 1f); val b = (.6f + 1.8556f * cb * .5f).coerceIn(0f, 1f)
            val g = ((.6f - .2126f * 1.5748f * (cr * .5f) / .7152f - .0722f * 1.8556f * (cb * .5f) / .7152f)).coerceIn(0f, 1f)
            p.color = Color.argb((60 + d * 195).toInt(), (r * 255).toInt(), (g * 255).toInt(), (b * 255).toInt())
            // Cr up on screen
            c.drawRect(x0 + u * cell, y0 + (23 - v) * cell, x0 + (u + 1) * cell, y0 + (24 - v) * cell, p)
        }
        p.style = Paint.Style.STROKE; p.strokeWidth = ui.dpf(1f); p.color = ui.pal.line
        c.drawCircle(cx, cy, s / 2f, p); c.drawCircle(cx, cy, s / 4f, p)
        c.drawLine(x0, cy, x0 + s, cy, p); c.drawLine(cx, y0, cx, y0 + s, p)
        // skin line, about 123 degrees from +Cb toward +Cr
        p.color = Color.argb(220, 255, 200, 120); p.strokeWidth = ui.dpf(1.6f)
        val a = Math.toRadians(123.0)
        c.drawLine(cx, cy, cx + (s / 2 * Math.cos(a)).toFloat(), cy - (s / 2 * Math.sin(a)).toFloat(), p)
        p.style = Paint.Style.FILL
    }
}

/** Camera path: raw (red) vs smoothed (blue), with scene cuts and the motion energy trace. */
class PathView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "CAMERA PATH  (red = shaky, blue = smoothed)", 130) {
    override fun draw(c: Canvas, t: FloatArray?) {
        val pv = st.path
        if (pv != null && pv.size > Tel.P_HDR) {
            val n = pv[Tel.P_N].toInt()
            if (n > 1 && pv.size >= Tel.P_HDR + 6 * n) {
                var lo = 1e9f; var hi = -1e9f
                for (i in 0 until n) for (a in intArrayOf(0, 2)) {
                    val v = pv[Tel.P_HDR + a * n + i]; lo = min(lo, v); hi = max(hi, v)
                }
                val span = max(hi - lo, 1e-3f)
                fun line(arr: Int, color: Int) {
                    val path = Path()
                    for (i in 0 until n) {
                        val x = box.left + box.width() * i / (n - 1f)
                        val y = box.bottom - box.height() * (pv[Tel.P_HDR + arr * n + i] - lo) / span
                        if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
                    }
                    p.style = Paint.Style.STROKE; p.strokeWidth = ui.dpf(1.5f); p.color = color
                    c.drawPath(path, p)
                }
                line(0, Color.argb(200, 255, 90, 90))
                line(2, Color.argb(240, 80, 150, 255))
                p.strokeWidth = ui.dpf(1f); p.color = ui.pal.sub
                for (i in 0 until n) if (pv[Tel.P_HDR + 4 * n + i] > .5f) {
                    val x = box.left + box.width() * i / (n - 1f)
                    c.drawLine(x, box.top, x, box.bottom, p)
                }
                p.style = Paint.Style.FILL; p.textSize = ui.dpf(11f); p.color = ui.pal.good
                c.drawText(String.format(java.util.Locale.US, "shake %.0f%% lower", pv[Tel.P_REDUCTION] * 100f), box.left, box.top + ui.dpf(10f), p)
                return
            }
        }
        // Pass 1: motion energy so far
        val m = st.motion
        if (m.size > 1) {
            var hi = 1f; for (v in m) hi = max(hi, v)
            val path = Path()
            for (i in m.indices) {
                val x = box.left + box.width() * i / max(1f, (m.size - 1f))
                val y = box.bottom - box.height() * m[i] / hi
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            p.style = Paint.Style.STROKE; p.strokeWidth = ui.dpf(1.5f); p.color = Color.argb(220, 255, 140, 60)
            c.drawPath(path, p)
            p.style = Paint.Style.FILL; p.textSize = ui.dpf(11f); p.color = ui.pal.sub
            c.drawText("measuring camera motion…", box.left, box.top + ui.dpf(10f), p)
        }
    }
}

/** Tracker view: the before thumbnail with feature points (green = inlier, red = rejected) and the tracked target. */
class TrackView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "MOTION TRACKING", 190) {
    override fun draw(c: Canvas, t: FloatArray?) {
        val b = st.before
        val bw = b?.width?.toFloat() ?: 16f; val bh = b?.height?.toFloat() ?: 9f
        val s = min(box.width() / bw, box.height() / bh)
        val w = bw * s; val h = bh * s
        val r = RectF(box.centerX() - w / 2, box.centerY() - h / 2, box.centerX() + w / 2, box.centerY() + h / 2)
        if (b != null) c.drawBitmap(b, null, r, p)
        if (t == null) return
        val nf = min(48, f(t, Tel.NFEAT).toInt())
        for (i in 0 until 48) {
            val x = f(t, Tel.FEATS + i * 3); val y = f(t, Tel.FEATS + i * 3 + 1)
            if (x == 0f && y == 0f) continue
            val inl = f(t, Tel.FEATS + i * 3 + 2) > .5f
            p.style = Paint.Style.FILL
            p.color = if (inl) Color.argb(230, 60, 230, 110) else Color.argb(230, 255, 70, 70)
            c.drawCircle(r.left + x * r.width(), r.top + y * r.height(), ui.dpf(2.5f), p)
        }
        val st2 = f(t, Tel.TRK_STATE).toInt()
        if (st2 > 0) {
            val x = r.left + f(t, Tel.TRK_X) * r.width(); val y = r.top + f(t, Tel.TRK_Y) * r.height()
            p.style = Paint.Style.STROKE; p.strokeWidth = ui.dpf(2f); p.color = 0xFFFFD60A.toInt()
            c.drawRect(x - ui.dpf(16f), y - ui.dpf(16f), x + ui.dpf(16f), y + ui.dpf(16f), p)
        }
        p.style = Paint.Style.FILL; p.textSize = ui.dpf(10f); p.color = Color.WHITE; p.setShadowLayer(ui.dpf(2f), 0f, 0f, Color.BLACK)
        c.drawText(String.format(java.util.Locale.US, "%d features · %d kept · scene %d/%d",
            nf, f(t, Tel.NINL).toInt(), f(t, Tel.SCENE).toInt() + 1, max(1, f(t, Tel.SCENES).toInt())), r.left + ui.dpf(6f), r.bottom - ui.dpf(6f), p)
        p.clearShadowLayer()
    }
}

/** Effects the engine decided to use, as chips with strength bars. */
class FxView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "ENHANCEMENTS APPLIED", 120) {
    override fun draw(c: Canvas, t: FloatArray?) {
        if (t == null) return
        val items = ArrayList<Pair<String, Float>>()
        for (i in 0 until Tel.FX_COUNT) {
            val v = f(t, Tel.FX + i)
            if (v > .02f) items.add(prettyFx(i) to v)
        }
        items.sortByDescending { it.second }
        var x = box.left; var y = box.top + ui.dpf(4f)
        val chipH = ui.dpf(22f)
        p.textSize = ui.dpf(11f)
        for ((name, v) in items.take(18)) {
            val w = p.measureText(name) + ui.dpf(18f)
            if (x + w > box.right) { x = box.left; y += chipH + ui.dpf(5f) }
            if (y + chipH > box.bottom + ui.dpf(6f)) break
            p.style = Paint.Style.FILL; p.color = ui.pal.alt
            c.drawRoundRect(x, y, x + w, y + chipH, chipH / 2, chipH / 2, p)
            p.color = Color.argb(150, 90, 130, 255)
            c.drawRoundRect(x, y, x + w * v.coerceIn(.08f, 1f), y + chipH, chipH / 2, chipH / 2, p)
            p.color = ui.pal.text
            c.drawText(name, x + ui.dpf(9f), y + chipH * .68f, p)
            x += w + ui.dpf(5f)
        }
        if (items.isEmpty()) {
            p.color = ui.pal.sub; c.drawText("Deciding what suits this footage…", box.left, box.top + ui.dpf(16f), p)
        }
    }

    private fun prettyFx(i: Int): String {
        val raw = Tel.FX_NAMES.getOrElse(i) { "fx$i" }.substringBefore(" ").substring(2)
        return raw.lowercase().replace('_', ' ').replaceFirstChar { it.uppercase() }
    }
}

/** Numbers behind the grade: exposure / contrast / saturation, clipping before vs after. */
class GradeView(ctx: Context, ui: Ui, st: TelState) : Panel(ctx, ui, st, "GRADE DECISIONS", 96) {
    override fun draw(c: Canvas, t: FloatArray?) {
        if (t == null) return
        val rows = listOf(
            "Exposure" to String.format(java.util.Locale.US, "%+.2f EV", f(t, Tel.EXPO)),
            "Contrast" to String.format(java.util.Locale.US, "x%.2f", f(t, Tel.CONTRAST)),
            "Saturation" to String.format(java.util.Locale.US, "x%.2f", f(t, Tel.SAT)),
            "Highlights" to String.format(java.util.Locale.US, "%+.2f (protect %.0f%%)", f(t, Tel.HIGHLIGHTS), f(t, Tel.HLPROT) * 100),
            "Shadows" to String.format(java.util.Locale.US, "%+.2f (protect %.0f%%)", f(t, Tel.SHADOWS), f(t, Tel.SHPROT) * 100),
            "Clipped px" to String.format(java.util.Locale.US, "%.1f%% → %.1f%%", f(t, Tel.CLIP_BEFORE) * 100, f(t, Tel.CLIP_AFTER) * 100),
        )
        p.style = Paint.Style.FILL; p.textSize = ui.dpf(11.5f)
        val cw = box.width() / 2f; val rh = box.height() / 3f
        rows.forEachIndexed { i, (k, v) ->
            val x = box.left + (i % 2) * cw; val y = box.top + (i / 2) * rh + rh * .7f
            p.color = ui.pal.sub; c.drawText(k, x, y, p)
            p.color = ui.pal.text; c.drawText(v, x + ui.dpf(66f), y, p)
        }
    }
}

/** X-Ray: draggable before / after wipe built from the two live thumbnails. */
class XRayView(ctx: Context, private val ui: Ui, private val st: TelState) : View(ctx) {
    private var pos = .5f
    private val p = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    override fun onMeasure(w: Int, h: Int) {
        val width = MeasureSpec.getSize(w)
        val b = st.before
        val ar = if (b != null && b.width > 0) b.height.toFloat() / b.width else 9f / 16f
        setMeasuredDimension(width, min((width * ar).toInt(), ui.dp(300)))
    }

    override fun onDraw(c: Canvas) {
        val a = st.before; val b = st.after ?: st.before
        val r = RectF(0f, 0f, width.toFloat(), height.toFloat())
        c.save()
        val clip = Path().apply { addRoundRect(r, ui.dpf(18f), ui.dpf(18f), Path.Direction.CW) }
        c.clipPath(clip)
        p.color = 0xFF111114.toInt(); c.drawRect(r, p)
        if (b != null) c.drawBitmap(b, null, r, p)
        val x = width * pos
        if (a != null) {
            c.save(); c.clipRect(0f, 0f, x, height.toFloat()); c.drawBitmap(a, null, r, p); c.restore()
        }
        c.restore()
        p.color = Color.WHITE; p.strokeWidth = ui.dpf(2f)
        c.drawLine(width * pos, 0f, width * pos, height.toFloat(), p)
        c.drawCircle(width * pos, height / 2f, ui.dpf(13f), p)
        p.color = Color.BLACK; p.textSize = ui.dpf(11f); p.textAlign = Paint.Align.CENTER
        c.drawText("↔", width * pos, height / 2f + ui.dpf(4f), p)
        p.textAlign = Paint.Align.LEFT
        p.color = Color.WHITE; p.setShadowLayer(ui.dpf(2f), 0f, 0f, Color.BLACK)
        c.drawText("BEFORE", ui.dpf(10f), ui.dpf(18f), p)
        p.textAlign = Paint.Align.RIGHT
        c.drawText("AFTER", width - ui.dpf(10f), ui.dpf(18f), p)
        p.textAlign = Paint.Align.LEFT; p.clearShadowLayer()
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        parent?.requestDisallowInterceptTouchEvent(true)
        pos = (e.x / max(1, width)).coerceIn(0f, 1f)
        invalidate()
        return true
    }
}

fun thumbBitmap(px: IntArray?, w: Int, h: Int): Bitmap? {
    if (px == null || w <= 0 || h <= 0 || px.size < w * h) return null
    return Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
}
