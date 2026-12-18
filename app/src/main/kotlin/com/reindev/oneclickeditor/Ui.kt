package com.reindev.oneclickeditor

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PointF
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.Button
import android.widget.LinearLayout
import android.widget.TextView

class Pal(val dark: Boolean) {
    val bg = if (dark) 0xFF000000.toInt() else 0xFFF2F2F7.toInt()
    val card = if (dark) Color.argb(18, 255, 255, 255) else 0xFFFFFFFF.toInt()
    val text = if (dark) 0xFFFFFFFF.toInt() else 0xFF111114.toInt()
    val sub = if (dark) Color.argb(153, 235, 235, 245) else 0xFF6C6C73.toInt()
    val alt = if (dark) Color.argb(30, 255, 255, 255) else Color.argb(31, 118, 118, 128)
    val line = if (dark) Color.argb(26, 255, 255, 255) else Color.argb(36, 60, 60, 67)
    val link = if (dark) 0xFF7AA7FF.toInt() else 0xFF3B6FC4.toInt()
    val good = if (dark) 0xFF30D158.toInt() else 0xFF248A3D.toInt()
    val warn = 0xFFFF8A8A.toInt()
    val sheet = if (dark) 0xFF1C1C1E.toInt() else 0xFFF9F9FB.toInt()
    val accent = 0xFF3B6FE8.toInt()
    val g1 = 0xFF8E6BFF.toInt()
    val g2 = 0xFF4F7CFF.toInt()
}

class Ui(val ctx: Context, var pal: Pal) {
    fun dp(v: Int): Int = (v * ctx.resources.displayMetrics.density + .5f).toInt()
    fun dpf(v: Float): Float = v * ctx.resources.displayMetrics.density

    fun round(color: Int, radiusDp: Int): GradientDrawable =
        GradientDrawable().apply { setColor(color); cornerRadius = dpf(radiusDp.toFloat()) }

    fun gradient(radiusDp: Int): GradientDrawable =
        GradientDrawable(GradientDrawable.Orientation.TL_BR, intArrayOf(pal.g1, pal.g2)).apply {
            cornerRadius = dpf(radiusDp.toFloat())
        }

    fun text(s: CharSequence, sp: Float, color: Int, bold: Boolean = false, gravity: Int = Gravity.CENTER_HORIZONTAL): TextView =
        TextView(ctx).apply {
            text = s
            textSize = sp
            setTextColor(color)
            this.gravity = gravity
            if (bold) typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
            includeFontPadding = false
        }

    fun lp(w: Int = ViewGroup.LayoutParams.MATCH_PARENT, h: Int = ViewGroup.LayoutParams.WRAP_CONTENT,
           top: Int = 0, bottom: Int = 0): LinearLayout.LayoutParams =
        LinearLayout.LayoutParams(w, h).apply { topMargin = dp(top); bottomMargin = dp(bottom) }

    private fun press(v: View) {
        v.setOnTouchListener { view, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> view.animate().scaleX(.97f).scaleY(.97f).setDuration(80).start()
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> view.animate().scaleX(1f).scaleY(1f).setDuration(120).start()
            }
            false
        }
    }

    private fun button(label: String, bg: GradientDrawable, color: Int, onClick: () -> Unit): Button =
        Button(ctx).apply {
            text = label
            isAllCaps = false
            textSize = 17f
            typeface = Typeface.create(Typeface.DEFAULT, Typeface.BOLD)
            setTextColor(color)
            background = bg
            stateListAnimator = null
            minHeight = 0
            minimumHeight = 0
            setPadding(dp(16), dp(15), dp(16), dp(15))
            setOnClickListener { onClick() }
            press(this)
        }

    fun primary(label: String, onClick: () -> Unit) = button(label, gradient(16), Color.WHITE, onClick)
    fun alt(label: String, onClick: () -> Unit) = button(label, round(pal.alt, 16), pal.text, onClick)

    fun card(radiusDp: Int = 24): LinearLayout = LinearLayout(ctx).apply {
        orientation = LinearLayout.VERTICAL
        background = round(pal.card, radiusDp)
        setPadding(dp(18), dp(18), dp(18), dp(18))
        if (!pal.dark) elevation = dpf(2f)
    }

    fun divider(): View = View(ctx).apply {
        setBackgroundColor(pal.line)
        layoutParams = LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1)
    }

    fun kv(k: String, v: String): LinearLayout = LinearLayout(ctx).apply {
        orientation = LinearLayout.HORIZONTAL
        setPadding(0, dp(11), 0, dp(11))
        addView(text(k, 14f, pal.sub, gravity = Gravity.START), LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, .42f))
        addView(text(v, 15f, pal.text, true, Gravity.END), LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, .58f))
    }
}

/** Frame preview: tap the thing you want tracked. Coordinates are normalised to the picture. */
class PickView(ctx: Context, private val ui: Ui, private val bmp: Bitmap?) : View(ctx) {
    var target: PointF? = null
    var onPick: ((Float, Float) -> Unit)? = null
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = 0xFFFFD60A.toInt()
        strokeWidth = ui.dpf(3f)
    }
    private val dest = RectF()

    override fun onMeasure(wSpec: Int, hSpec: Int) {
        val w = MeasureSpec.getSize(wSpec)
        val ar = if (bmp != null && bmp.width > 0) bmp.height.toFloat() / bmp.width else 9f / 16f
        val h = minOf((w * ar).toInt(), ui.dp(430))
        setMeasuredDimension(w, h)
    }

    private fun fit(): RectF {
        val bw = bmp?.width?.toFloat() ?: 16f
        val bh = bmp?.height?.toFloat() ?: 9f
        val s = minOf(width / bw, height / bh)
        val w = bw * s
        val h = bh * s
        dest.set((width - w) / 2f, (height - h) / 2f, (width + w) / 2f, (height + h) / 2f)
        return dest
    }

    override fun onDraw(c: Canvas) {
        val r = fit()
        val clip = Path().apply { addRoundRect(r, ui.dpf(18f), ui.dpf(18f), Path.Direction.CW) }
        c.save()
        c.clipPath(clip)
        if (bmp != null) c.drawBitmap(bmp, null, r, paint) else {
            paint.color = 0xFF2A2A2E.toInt()
            c.drawRect(r, paint)
        }
        c.restore()
        target?.let {
            val x = r.left + it.x * r.width()
            val y = r.top + it.y * r.height()
            c.drawCircle(x, y, ui.dpf(22f), ring)
            c.drawCircle(x, y, ui.dpf(3f), paint.apply { color = 0xFFFFD60A.toInt() })
        }
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (e.actionMasked == MotionEvent.ACTION_UP) {
            val r = fit()
            val nx = (e.x - r.left) / r.width()
            val ny = (e.y - r.top) / r.height()
            if (nx in 0f..1f && ny in 0f..1f) {
                target = PointF(nx, ny)
                invalidate()
                onPick?.invoke(nx, ny)
            }
        }
        return true
    }
}

class BarView(ctx: Context, private val ui: Ui) : View(ctx) {
    var pct = 0
        set(v) { field = v.coerceIn(0, 100); invalidate() }
    private val p = Paint(Paint.ANTI_ALIAS_FLAG)

    override fun onMeasure(w: Int, h: Int) = setMeasuredDimension(MeasureSpec.getSize(w), ui.dp(10))

    override fun onDraw(c: Canvas) {
        val r = height / 2f
        p.shader = null
        p.color = ui.pal.alt
        c.drawRoundRect(0f, 0f, width.toFloat(), height.toFloat(), r, r, p)
        val fw = width * pct / 100f
        if (fw > 0) {
            p.shader = LinearGradient(0f, 0f, width.toFloat(), 0f, ui.pal.g1, ui.pal.g2, Shader.TileMode.CLAMP)
            c.drawRoundRect(0f, 0f, maxOf(fw, height.toFloat()), height.toFloat(), r, r, p)
        }
    }
}
