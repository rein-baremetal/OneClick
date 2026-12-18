package com.reindev.oneclickeditor

import android.Manifest
import android.app.Activity
import android.app.Dialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.PointF
import android.graphics.Typeface
import android.graphics.drawable.ColorDrawable
import android.graphics.drawable.GradientDrawable
import android.media.MediaMetadataRetriever
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.os.StatFs
import android.widget.HorizontalScrollView
import android.os.Bundle
import android.provider.OpenableColumns
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.Window
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.Switch
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import android.widget.VideoView
import androidx.core.content.FileProvider
import java.io.File

class MainActivity : Activity() {

    private companion object {
        const val REQ_PICK = 11
        const val REQ_PERM = 12
        const val REQ_CUBE = 13
        const val REQ_MUSIC = 14
        const val REQ_CLIPS = 15
        const val REQ_STYLE = 16
        const val REQ_EXT = 17
        const val MODEL = "ggml-tiny.en-q5_1.bin"
        // clip-picker feature bits, same values as MulticlipFlag in job.h
        const val MC_BESTTAKE = 1
        const val MC_STOCK = 2
        const val MC_WHIPMORPH = 4
        const val MC_LJCUT = 8
        const val MC_MULTICAM = 16
        val LOOKS = arrayOf("Auto", "Natural", "Vivid", "Cinematic", "Teal & Orange", "Warm Film", "Cool Film", "Bleach Bypass", "Faded Matte", "Mono")
        const val LINKEDIN = "https://www.linkedin.com/in/rein254"
        const val EMAIL = "reindev.official@gmail.com"
    }

    private lateinit var ui: Ui
    private lateinit var root: FrameLayout
    private lateinit var scroll: ScrollView
    private lateinit var content: LinearLayout
    private lateinit var infoBtn: TextView
    private lateinit var themeBtn: TextView
    private val prefs by lazy { getSharedPreferences("oneclick", MODE_PRIVATE) }

    // state
    private var srcUri: Uri? = null
    private var info: VideoInfo? = null
    private var preview: Bitmap? = null
    private var look = 0
    private var target: PointF? = null
    private var lookLabel = ""

    // second-wave features: opener ranking (F28), before/after reveal (F21), Adjust drawer + taste learner (F13 / F17), look + recipe codes (F23 / F24)
    private var revealOn = false
    private var hookPick = 0
    private val adj = floatArrayOf(1f, 0f, 0f, 1f, 0f)          // strength, contrast, warmth, stabilization, denoise
    private val adjApplied = floatArrayOf(1f, 0f, 0f, 1f, 0f)    // what the shown result was made with (for Undo)
    private var adjTouched = false
    private var openers: List<Triple<Float, Int, String>> = emptyList()
    private var normNote = ""
    private var confidence = -1
    private var audioNote = ""
    private var lookDna = ""
    private var recipe = ""
    private var refDna = ""          // a look code pasted from the clipboard (Look DNA)
    private var replayRecipe = ""    // a recipe pasted from the clipboard
    private var adjOpen = false
    private var sizeActual = 0L
    private var sizeTarget = 0L
    private var shrink = 1.0     // bitrate scale applied after a size target was missed
    private var outFile: File? = null
    private var job = 0
    private var redraw: () -> Unit = {}
    private var lastPct = 0
    private var lastPhase = 0
    private var pendingSave: (() -> Unit)? = null
    @Volatile private var editBusy = false
    private var pillMask = 0
    private var restartAfterCancel = false
    private var musicUri: Uri? = null
    private var cubeText = ""
    private var cubeName = ""
    private var lutMix = 0.8f
    private var tapUs = 0L
    private var category = ""
    private var doing: List<String> = emptyList()
    private var pillIds: IntArray = IntArray(0)
    private var srt = ""
    private val tel = TelState()
    private var pillRow: LinearLayout? = null
    private var doingView: TextView? = null
    private var panels: List<View> = emptyList()
    private var lastTelUi = 0L
    private var summary = ""

    // captions switch (ON by default), style cloner and multi-clip picker
    private var captionsOn = true
    private var styleText = ""
    private var styleName = ""
    private val extraClips = ArrayList<Uri>()           // clips after the first one
    private val clipStock = ArrayList<Boolean>()        // per clip (index 0 = the main clip): true = stock footage
    private var mcMask = MC_BESTTAKE or MC_LJCUT
    private var extAudioUri: Uri? = null
    private var platform = 0                 // export preset: 0 none, 1 short-form, 2 YouTube, 3 WhatsApp (<16 MB), 4 podcast loudness
    private var etaSec = -1
    private var hookNote = ""
    private val stylesDir get() = File(filesDir, "styles").also { it.mkdirs() }

    // live views on the processing screen
    private var pctView: TextView? = null
    private var phaseView: TextView? = null
    private var barView: BarView? = null

    private val lastFile get() = File(filesDir, "last.mp4")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        ui = Ui(this, Pal(prefs.getBoolean("dark", false)))
        captionsOn = prefs.getBoolean("captions", true)
        stylesDir.listFiles()?.firstOrNull { it.name == prefs.getString("style", "") }?.let { styleText = it.readText(); styleName = it.nameWithoutExtension }
        buildShell()
        applyTheme()
        Ads.init(this)
        watchThermal()
        home()
    }

    private fun watchThermal() {
        if (Build.VERSION.SDK_INT < 29) return
        try {
            val pm = getSystemService(POWER_SERVICE) as PowerManager
            Native.setThermal(pm.currentThermalStatus)
            pm.addThermalStatusListener { lvl -> Native.setThermal(lvl) }
        } catch (_: Throwable) {
        }
    }

    // ------------------------------------------------------------------ shell
    private fun buildShell() {
        root = FrameLayout(this)
        scroll = ScrollView(this).apply {
            isFillViewport = true
            overScrollMode = View.OVER_SCROLL_NEVER
        }
        content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            setPadding(ui.dp(20), ui.dp(58), ui.dp(20), ui.dp(32))
        }
        scroll.addView(content, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))
        root.addView(scroll, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))

        infoBtn = topButton("\u24D8") { showSupport() }
        themeBtn = topButton("") { toggleTheme() }
        root.addView(infoBtn, FrameLayout.LayoutParams(ui.dp(44), ui.dp(44), Gravity.TOP or Gravity.START).apply {
            leftMargin = ui.dp(14); topMargin = ui.dp(8)
        })
        root.addView(themeBtn, FrameLayout.LayoutParams(ui.dp(44), ui.dp(44), Gravity.TOP or Gravity.END).apply {
            rightMargin = ui.dp(14); topMargin = ui.dp(8)
        })
        setContentView(root)

        root.setOnApplyWindowInsetsListener { _, ins ->
            val box: IntArray = if (Build.VERSION.SDK_INT >= 30) {
                val i = ins.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
                intArrayOf(i.left, i.top, i.right, i.bottom)
            } else {
                @Suppress("DEPRECATION")
                intArrayOf(ins.systemWindowInsetLeft, ins.systemWindowInsetTop, ins.systemWindowInsetRight, ins.systemWindowInsetBottom)
            }
            val l = box[0]
            val t = box[1]
            val r = box[2]
            val b = box[3]
            scroll.setPadding(l, 0, r, b)
            (infoBtn.layoutParams as FrameLayout.LayoutParams).apply { topMargin = t + ui.dp(8); leftMargin = l + ui.dp(14) }
            (themeBtn.layoutParams as FrameLayout.LayoutParams).apply { topMargin = t + ui.dp(8); rightMargin = r + ui.dp(14) }
            content.setPadding(ui.dp(20), t + ui.dp(58), ui.dp(20), ui.dp(32))
            infoBtn.requestLayout(); themeBtn.requestLayout()
            ins
        }
    }

    private fun topButton(label: String, onClick: () -> Unit): TextView =
        TextView(this).apply {
            text = label
            textSize = 20f
            gravity = Gravity.CENTER
            setOnClickListener { onClick() }
        }

    private fun toggleTheme() {
        val dark = !ui.pal.dark
        prefs.edit().putBoolean("dark", dark).apply()
        ui.pal = Pal(dark)
        applyTheme()
        redraw()
    }

    private fun applyTheme() {
        val p = ui.pal
        root.setBackgroundColor(p.bg)
        window.setBackgroundDrawable(ColorDrawable(p.bg))
        infoBtn.setTextColor(p.link)
        infoBtn.background = ui.round(p.alt, 22)
        themeBtn.text = if (p.dark) "\u2600" else "\u263E"
        themeBtn.setTextColor(p.text)
        themeBtn.background = ui.round(p.alt, 22)
        @Suppress("DEPRECATION")
        run {
            window.statusBarColor = p.bg
            window.navigationBarColor = p.bg
        }
        if (Build.VERSION.SDK_INT >= 30) {
            val mask = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
            window.insetsController?.setSystemBarsAppearance(if (p.dark) 0 else mask, mask)
        } else {
            @Suppress("DEPRECATION")
            run {
                var f = window.decorView.systemUiVisibility
                f = if (p.dark) f and View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR.inv() else f or View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR
                if (Build.VERSION.SDK_INT >= 26) {
                    f = if (p.dark) f and View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR.inv() else f or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
                }
                window.decorView.systemUiVisibility = f
            }
        }
    }

    private fun show(screen: () -> Unit, build: LinearLayout.() -> Unit) {
        redraw = screen
        content.removeAllViews()
        content.build()
        scroll.scrollTo(0, 0)
    }

    private fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_LONG).show()

    private fun heading(t: String) = ui.text(t, 32f, ui.pal.text, true).apply { letterSpacing = -.02f }
    private fun subline(t: String) = ui.text(t, 15f, ui.pal.sub).apply { setLineSpacing(0f, 1.15f) }

    // ------------------------------------------------------------------- home
    private fun home(msg: String = "") {
        job++
        target = null
        pillMask = 0
        extraClips.clear(); clipStock.clear(); extAudioUri = null
        show({ home(msg) }) {
            addView(heading("1click Editor"), ui.lp(top = 6))
            addView(subline("Any video. Any length. Upload, wait, done."), ui.lp(top = 6, bottom = 22))

            val drop = ui.card(28)
            drop.gravity = Gravity.CENTER_HORIZONTAL
            val icon = ui.text("\u2728", 38f, Color.WHITE).apply {
                background = ui.gradient(24)
                gravity = Gravity.CENTER
            }
            drop.addView(icon, LinearLayout.LayoutParams(ui.dp(84), ui.dp(84)).apply { topMargin = ui.dp(10); bottomMargin = ui.dp(14) })
            drop.addView(ui.text("Choose a video", 20f, ui.pal.text, true))
            drop.addView(ui.text("Formats your phone can play: MP4, MOV, MKV, WebM, 3GP", 13f, ui.pal.sub), ui.lp(top = 4, bottom = 16))
            drop.addView(ui.primary("Upload video") { pickVideo() }, ui.lp())
            drop.addView(ui.alt("Combine several clips") { pickClips() }, ui.lp(top = 8))
            addView(drop, ui.lp())

            val chips = ui.card(20)
            val items = listOf("Auto colour grade", "Auto stabilise", "Object tracking", "Exact video details")
            items.forEachIndexed { i, s ->
                val row = LinearLayout(this@MainActivity).apply {
                    orientation = LinearLayout.HORIZONTAL
                    setPadding(0, ui.dp(11), 0, ui.dp(11))
                    addView(ui.text(s, 15f, ui.pal.text, gravity = Gravity.START), LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                    addView(ui.text("\u2713", 16f, ui.pal.good, true))
                }
                if (i > 0) chips.addView(ui.divider())
                chips.addView(row)
            }
            addView(chips, ui.lp(top = 14))

            if (msg.isNotEmpty()) addView(ui.text(msg, 14f, ui.pal.warn).apply { setLineSpacing(0f, 1.1f) }, ui.lp(top = 14))
            if (lastFile.exists()) {
                addView(ui.alt("Open last edited video") { openDraft() }, ui.lp(top = 16))
            }
            addView(ui.text("Edits happen on your phone. Your videos are never uploaded.", 12f, ui.pal.sub), ui.lp(top = 18))
        }
    }

    private fun pickVideo() {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "video/*"
        }
        @Suppress("DEPRECATION")
        startActivityForResult(i, REQ_PICK)
    }

    private fun pickClips() {
        val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "video/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        @Suppress("DEPRECATION")
        startActivityForResult(i, REQ_CLIPS)
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (resultCode != RESULT_OK) return
        if (requestCode == REQ_CLIPS + 100) {                 // "Add more clips" on the pick screen
            val add = ArrayList<Uri>()
            data?.clipData?.let { cd -> for (k in 0 until cd.itemCount) add.add(cd.getItemAt(k).uri) }
            if (add.isEmpty()) data?.data?.let { add.add(it) }
            add.forEach { try { contentResolver.takePersistableUriPermission(it, Intent.FLAG_GRANT_READ_URI_PERMISSION) } catch (_: Exception) {}; extraClips.add(it); clipStock.add(false) }
            pickScreen()
            return
        }
        if (requestCode == REQ_CLIPS) {
            val list = ArrayList<Uri>()
            data?.clipData?.let { cd -> for (k in 0 until cd.itemCount) list.add(cd.getItemAt(k).uri) }
            if (list.isEmpty()) data?.data?.let { list.add(it) }
            if (list.isEmpty()) return
            list.forEach { try { contentResolver.takePersistableUriPermission(it, Intent.FLAG_GRANT_READ_URI_PERMISSION) } catch (_: Exception) {} }
            onPicked(list[0], list.drop(1))
            return
        }
        val u = data?.data ?: return
        when (requestCode) {
            REQ_PICK -> onPicked(u)
            REQ_STYLE -> cloneStyle(u)
            REQ_EXT -> { extAudioUri = u; pickScreen() }
            REQ_CUBE -> {
                try {
                    val t = contentResolver.openInputStream(u)?.use { it.readBytes().toString(Charsets.UTF_8) } ?: ""
                    if (t.contains("LUT_3D_SIZE")) {
                        cubeText = t
                        cubeName = u.lastPathSegment?.substringAfterLast('/') ?: "custom.cube"
                    } else toast("That file is not a 3D .cube LUT")
                } catch (e: Exception) { toast("Could not read that LUT") }
                pickScreen()
            }
            REQ_MUSIC -> { musicUri = u; pickScreen() }
        }
    }

    // ------------------------------------------------------------ pick + probe
    private fun onPicked(uri: Uri, more: List<Uri> = emptyList()) {
        show({ }) {
            addView(heading("Reading video\u2026"), ui.lp(top = 40))
            addView(subline("Getting the exact details"), ui.lp(top = 6))
        }
        val me = ++job
        Thread {
            val r = loadInfo(uri)
            runOnUiThread {
                if (me != job) return@runOnUiThread
                if (r == null) {
                    home("Could not read that file. Try an MP4 or MOV from your gallery.")
                } else {
                    info = r.first
                    srcUri = r.second; shrink = 1.0; hookPick = 0; replayRecipe = ""; refDna = ""; adjTouched = false; openers = emptyList()
                    preview = r.third
                    look = 0
                    target = null
                    musicUri = null
                    cubeText = ""
                    cubeName = ""
                    pillMask = 0
                    extraClips.clear(); extraClips.addAll(more)
                    clipStock.clear(); repeat(1 + more.size) { clipStock.add(false) }
                    extAudioUri = null
                    pickScreen()
                }
            }
        }.start()
    }

    private fun loadInfo(uri: Uri): Triple<VideoInfo, Uri, Bitmap?>? {
        try {
            var name = "video"
            var size = 0L
            contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { c ->
                if (c.moveToFirst()) {
                    val ni = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                    val si = c.getColumnIndex(OpenableColumns.SIZE)
                    if (ni >= 0 && !c.isNull(ni)) name = c.getString(ni)
                    if (si >= 0 && !c.isNull(si)) size = c.getLong(si)
                }
            }
            var use = uri
            // Streams that cannot be seeked (some cloud providers) are copied once.
            val statSize = contentResolver.openFileDescriptor(uri, "r")?.use { it.statSize } ?: -1L
            if (statSize <= 0) {
                val tmp = File(cacheDir, "input.bin")
                contentResolver.openInputStream(uri)?.use { i -> tmp.outputStream().use { o -> i.copyTo(o) } } ?: return null
                use = Uri.fromFile(tmp)
                size = tmp.length()
            }
            val raw = contentResolver.openFileDescriptor(use, "r")?.use { Native.probe(it.fd) } ?: return null

            var rot = -1
            var bmp: Bitmap? = null
            try {
                val mr = MediaMetadataRetriever()
                mr.setDataSource(this, use)
                rot = mr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION)?.toIntOrNull() ?: -1
                val dur = mr.extractMetadata(MediaMetadataRetriever.METADATA_KEY_DURATION)?.toLongOrNull() ?: 0L
                val at = minOf(1_000_000L, dur * 100L)
                tapUs = at
                bmp = mr.getFrameAtTime(at, MediaMetadataRetriever.OPTION_CLOSEST_SYNC)
                mr.release()
            } catch (_: Exception) {
            }
            val vi = Media.parse(name, size, raw, rot) ?: return null
            return Triple(vi, use, bmp)
        } catch (e: Exception) {
            return null
        }
    }

    private fun pickScreen() {
        val inf = info ?: return
        show({ pickScreen() }) {
            addView(heading("Ready"), ui.lp(top = 6))
            addView(subline("Optional: tap the object to track. Otherwise it picks one."), ui.lp(top = 6, bottom = 18))

            val card = ui.card(24)
            card.addView(ui.text(Media.fmtClock(inf.seconds), 34f, ui.pal.text, true).apply {
                typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
            })
            card.addView(ui.text(Media.words(inf.seconds), 13f, ui.pal.sub), ui.lp(top = 2, bottom = 8))
            val rows = ArrayList<Pair<String, String>>()
            rows.add("File" to inf.name)
            rows.add("Format" to Media.container(inf.name))
            rows.add("Size" to Media.fmtSize(inf.sizeBytes))
            rows.add("Resolution" to Media.resLabel(inf.dispW, inf.dispH))
            rows.add("Aspect ratio" to Media.aspect(inf.dispW, inf.dispH))
            rows.add("Frame rate" to if (inf.fps > 0) String.format(java.util.Locale.US, "%.2f fps", inf.fps).replace(".00", "") else "Unknown")
            if (inf.seconds > 0 && inf.sizeBytes > 0) {
                rows.add("Avg bitrate" to String.format(java.util.Locale.US, "%.2f Mbps", inf.sizeBytes * 8 / inf.seconds / 1e6))
            }
            rows.add("Video codec" to Media.videoCodec(inf.mime))
            val ac = Media.audioCodec(inf.audioMime)
            rows.add("Audio" to if (ac.isEmpty()) "None" else
                ac + (if (inf.audioRate > 0) " \u00b7 ${inf.audioRate / 1000.0} kHz".replace(".0 kHz", " kHz") else "") +
                    (if (inf.audioChannels > 0) " \u00b7 ${if (inf.audioChannels == 1) "mono" else if (inf.audioChannels == 2) "stereo" else "${inf.audioChannels} ch"}" else ""))
            rows.forEachIndexed { i, (k, v) ->
                if (i > 0) card.addView(ui.divider())
                card.addView(ui.kv(k, v))
            }
            addView(card, ui.lp())

            if (!inf.decodable) {
                addView(ui.text("This phone cannot decode ${Media.videoCodec(inf.mime)}, so it cannot be edited here.", 14f, ui.pal.warn).apply {
                    setLineSpacing(0f, 1.1f)
                }, ui.lp(top = 14))
            }

            val pv = PickView(this@MainActivity, ui, preview)
            pv.target = target
            pv.onPick = { x, y -> target = PointF(x, y) }
            addView(pv, ui.lp(top = 16))

            // look chips
            addView(ui.text("Look", 13f, ui.pal.sub, gravity = Gravity.START), ui.lp(top = 18, bottom = 6))
            val hs = HorizontalScrollView(this@MainActivity).apply { isHorizontalScrollBarEnabled = false }
            val row = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.HORIZONTAL }
            LOOKS.forEachIndexed { i, nme ->
                val on = i == look
                val chip = ui.text(nme, 14f, if (on) Color.WHITE else ui.pal.text, true).apply {
                    setPadding(ui.dp(14), ui.dp(9), ui.dp(14), ui.dp(9))
                    background = if (on) ui.gradient(18) else ui.round(ui.pal.alt, 18)
                    setOnClickListener { look = i; pickScreen() }
                }
                row.addView(chip, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { rightMargin = ui.dp(8) })
            }
            hs.addView(row)
            addView(hs, ui.lp())

            val extras = ui.card(20)
            extras.addView(ui.kv(".cube LUT", if (cubeText.isEmpty()) "None" else cubeName))
            extras.addView(ui.divider())
            extras.addView(ui.kv("Music", if (musicUri == null) "None" else "Added"))
            addView(extras, ui.lp(top = 14))
            addView(ui.alt(if (cubeText.isEmpty()) "Import .cube LUT" else "Remove LUT") {
                if (cubeText.isEmpty()) {
                    val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "*/*" }
                    @Suppress("DEPRECATION") startActivityForResult(i, REQ_CUBE)
                } else { cubeText = ""; cubeName = ""; pickScreen() }
            }, ui.lp(top = 10))
            addView(ui.alt(if (musicUri == null) "Add music" else "Remove music") {
                if (musicUri == null) {
                    val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "audio/*" }
                    @Suppress("DEPRECATION") startActivityForResult(i, REQ_MUSIC)
                } else { musicUri = null; pickScreen() }
            }, ui.lp(top = 10))

            // captions switch, style cloner and multi-clip picker
            addView(smartCard(), ui.lp(top = 14))
            addView(clipsCard(), ui.lp(top = 14))

            addView(ui.primary(if (extraClips.isEmpty()) "\u2728  One-Click Enhance" else "\u2728  Edit ${1 + extraClips.size} clips together") { if (inf.decodable) startEdit() else toast("This video format is not supported on this phone.") }, ui.lp(top = 18))
            addView(ui.alt("Cancel") { home() }, ui.lp(top = 10))
        }
    }

    // ---------------------------------------------------------------- captions, style cloner, multi-clip picker
    private fun switchRow(label: String, sub: String, on: Boolean, change: (Boolean) -> Unit): LinearLayout =
        LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, ui.dp(8), 0, ui.dp(8))
            val col = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.VERTICAL }
            col.addView(ui.text(label, 15f, ui.pal.text, true, Gravity.START))
            if (sub.isNotEmpty()) col.addView(ui.text(sub, 12f, ui.pal.sub, false, Gravity.START).apply { setLineSpacing(0f, 1.1f) })
            addView(col, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            addView(Switch(this@MainActivity).apply {
                isChecked = on
                setOnCheckedChangeListener { _, v -> change(v) }
            })
        }

    private fun modelReady(): Boolean =
        File(filesDir, MODEL).let { it.exists() && it.length() > 1_000_000 } || (assets.list("")?.contains(MODEL) == true)

    /** Copies the bundled caption model to private storage once; "" when this build does not carry one. */
    private fun modelPath(): String {
        val f = File(filesDir, MODEL)
        if (f.exists() && f.length() > 1_000_000) return f.absolutePath
        return try {
            val t = File(filesDir, "$MODEL.tmp")
            assets.open(MODEL).use { i -> t.outputStream().use { o -> i.copyTo(o) } }
            if (t.renameTo(f)) f.absolutePath else ""
        } catch (_: Exception) { "" }
    }

    private fun smartCard(): LinearLayout {
        val c = ui.card(20)
        val status = if (!captionsOn) "Off: no subtitles are added"
            else if (modelReady()) "On: speech is turned into subtitles on your phone"
            else "On, but the speech model is not in this build, so captions will be skipped"
        c.addView(switchRow("Captions", status, captionsOn) { v ->
            captionsOn = v
            prefs.edit().putBoolean("captions", v).apply()
            pickScreen()
        })
        c.addView(ui.divider())
        c.addView(ui.text("Export for", 13f, ui.pal.sub, false, Gravity.START), ui.lp(top = 6))
        val phs = HorizontalScrollView(this).apply { isHorizontalScrollBarEnabled = false }
        val prow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        listOf("Original" to 0, "Reels / TikTok" to 1, "YouTube" to 2, "WhatsApp <16 MB" to 3, "Podcast -16 LUFS" to 4).forEach { (nm, id) ->
            val on = platform == id
            prow.addView(ui.text(nm, 13f, if (on) Color.WHITE else ui.pal.text, true).apply {
                setPadding(ui.dp(12), ui.dp(7), ui.dp(12), ui.dp(7))
                background = if (on) ui.gradient(16) else ui.round(ui.pal.alt, 16)
                setOnClickListener { platform = id; pickScreen() }
            }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { rightMargin = ui.dp(8); topMargin = ui.dp(6); bottomMargin = ui.dp(6) })
        }
        phs.addView(prow)
        c.addView(phs)
        c.addView(ui.divider())
        c.addView(ui.kv("Style", if (styleText.isEmpty()) "None" else styleName))
        val saved = stylesDir.listFiles { f -> f.extension == "ocstyle" }?.sortedBy { it.name } ?: emptyList()
        if (saved.isNotEmpty()) {
            val hs = HorizontalScrollView(this).apply { isHorizontalScrollBarEnabled = false }
            val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
            saved.forEach { f ->
                val on = styleText.isNotEmpty() && f.nameWithoutExtension == styleName
                row.addView(ui.text(f.nameWithoutExtension, 13f, if (on) Color.WHITE else ui.pal.text, true).apply {
                    setPadding(ui.dp(12), ui.dp(7), ui.dp(12), ui.dp(7))
                    background = if (on) ui.gradient(16) else ui.round(ui.pal.alt, 16)
                    setOnClickListener {
                        if (on) { styleText = ""; styleName = ""; prefs.edit().remove("style").apply() }
                        else { styleText = f.readText(); styleName = f.nameWithoutExtension; prefs.edit().putString("style", f.name).apply() }
                        pickScreen()
                    }
                }, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { rightMargin = ui.dp(8); topMargin = ui.dp(6) })
            }
            hs.addView(row)
            c.addView(hs, ui.lp(top = 4))
        }
        c.addView(ui.alt("Clone a style from a video") {
            val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "video/*" }
            @Suppress("DEPRECATION") startActivityForResult(i, REQ_STYLE)
        }, ui.lp(top = 10))
        c.addView(ui.text("Reads the colour, grain, pacing, camera feel and audio punch of a reference video and applies them to yours.", 12f, ui.pal.sub, false, Gravity.START), ui.lp(top = 6))
        return c
    }

    /** Style cloner: reference video -> .ocstyle saved on the phone and applied to the next edit. */
    private fun cloneStyle(uri: Uri) {
        toast("Reading the reference video\u2026")
        Thread {
            val res = try {
                val pfd = contentResolver.openFileDescriptor(uri, "r")
                if (pfd == null) "ERR|Cannot open the video" else try {
                    Native.styleFromVideo(pfd.fd, rotationOf(uri))
                } finally { pfd.close() }
            } catch (e: Throwable) { "ERR|" + (e.message ?: "Could not read the video") }
            runOnUiThread {
                if (res.startsWith("ERR|")) { toast(res.removePrefix("ERR|")); return@runOnUiThread }
                val base = (uri.lastPathSegment?.substringAfterLast('/')?.substringBeforeLast('.') ?: "Style")
                    .replace(Regex("[^A-Za-z0-9 _-]"), "").trim().take(24).ifEmpty { "Style" }
                val text = res.replaceFirst(Regex("(?m)^name=.*$"), "name=$base")
                File(stylesDir, "$base.ocstyle").writeText(text)
                styleText = text; styleName = base
                prefs.edit().putString("style", "$base.ocstyle").apply()
                toast("Style \"$base\" saved")
                if (info != null) pickScreen() else home()
            }
        }.start()
    }

    private fun rotationOf(uri: Uri): Int = try {
        val r = MediaMetadataRetriever()
        try {
            r.setDataSource(this, uri)
            ((r.extractMetadata(MediaMetadataRetriever.METADATA_KEY_VIDEO_ROTATION)?.toIntOrNull() ?: 0) % 360 + 360) % 360
        } finally { r.release() }
    } catch (_: Exception) { 0 }

    private fun nameOf(uri: Uri): String = try {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
    } catch (_: Exception) { null } ?: (uri.lastPathSegment ?: "clip")

    private fun clipsCard(): LinearLayout {
        val c = ui.card(20)
        if (extraClips.isEmpty()) {
            c.addView(ui.text("Have more footage? Combine it into one edit with best take, stock blend, whip/morph, L/J cuts or multicam sync.", 13f, ui.pal.sub, false, Gravity.START).apply { setLineSpacing(0f, 1.1f) })
            c.addView(ui.alt("Add more clips") {
                val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "video/*"; putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true) }
                @Suppress("DEPRECATION") startActivityForResult(i, REQ_CLIPS + 100)
            }, ui.lp(top = 10))
            return c
        }
        val all = listOf(srcUri!!) + extraClips
        while (clipStock.size < all.size) clipStock.add(false)
        c.addView(ui.text("Clips (${all.size})", 15f, ui.pal.text, true, Gravity.START))
        all.forEachIndexed { i, u ->
            val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; setPadding(0, ui.dp(6), 0, ui.dp(6)) }
            row.addView(ui.text("${i + 1}. " + nameOf(u), 13f, ui.pal.text, false, Gravity.START).apply { maxLines = 1; ellipsize = android.text.TextUtils.TruncateAt.MIDDLE },
                LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
            val stock = clipStock[i]
            row.addView(ui.text(if (stock) "Stock" else "My camera", 12f, if (stock) Color.WHITE else ui.pal.text, true).apply {
                setPadding(ui.dp(10), ui.dp(6), ui.dp(10), ui.dp(6))
                background = if (stock) ui.gradient(14) else ui.round(ui.pal.alt, 14)
                setOnClickListener { clipStock[i] = !clipStock[i]; pickScreen() }
            })
            if (i > 0) {
                row.addView(ui.text("\u2191", 16f, ui.pal.text, true).apply {
                    setPadding(ui.dp(12), ui.dp(4), ui.dp(8), ui.dp(4))
                    setOnClickListener { moveClip(i, -1) }
                })
                row.addView(ui.text("\u2715", 14f, ui.pal.warn, true).apply {
                    setPadding(ui.dp(8), ui.dp(4), ui.dp(4), ui.dp(4))
                    setOnClickListener { extraClips.removeAt(i - 1); clipStock.removeAt(i); pickScreen() }
                })
            }
            c.addView(row)
        }
        c.addView(ui.divider())
        fun flag(bit: Int, label: String, sub: String) = switchRow(label, sub, (mcMask and bit) != 0) { v -> mcMask = if (v) mcMask or bit else mcMask and bit.inv(); pickScreen() }
        c.addView(flag(MC_BESTTAKE, "Best take", "Keeps the cleanest of repeated lines (needs speech)"))
        c.addView(flag(MC_STOCK, "Stock blend", "Matches clips marked Stock to your camera's colour and grain"))
        c.addView(flag(MC_WHIPMORPH, "Whip / morph", "Whip-pan or morph transitions between clips"))
        c.addView(flag(MC_LJCUT, "L / J cuts", "Audio leads or trails the picture across cuts"))
        c.addView(flag(MC_MULTICAM, "Multicam sync", "Clips are the SAME moment from different angles: align by sound, cut to whoever speaks"))
        if ((mcMask and MC_MULTICAM) != 0) {
            c.addView(ui.kv("Separate audio recorder", if (extAudioUri == null) "None" else nameOf(extAudioUri!!)))
            c.addView(ui.alt(if (extAudioUri == null) "Add recorder audio" else "Remove recorder audio") {
                if (extAudioUri == null) {
                    val i = Intent(Intent.ACTION_OPEN_DOCUMENT).apply { addCategory(Intent.CATEGORY_OPENABLE); type = "audio/*" }
                    @Suppress("DEPRECATION") startActivityForResult(i, REQ_EXT)
                } else { extAudioUri = null; pickScreen() }
            }, ui.lp(top = 8))
        }
        c.addView(ui.alt("Back to one clip") { extraClips.clear(); clipStock.clear(); extAudioUri = null; pickScreen() }, ui.lp(top = 10))
        return c
    }

    private fun moveClip(i: Int, d: Int) {
        // i is an index in [main] + extras; move within the extras list (the main clip stays first)
        val a = i - 1; val b = a + d
        if (b < 0 || b >= extraClips.size) return
        extraClips[a] = extraClips[b].also { extraClips[b] = extraClips[a] }
        clipStock[i] = clipStock[i + d].also { clipStock[i + d] = clipStock[i] }
        pickScreen()
    }

    // ---------------------------------------------------------------- editing
    private fun processingScreen() {
        panels = emptyList()
        show({ processingScreen() }) {
            val ph = ui.text(if (lastPhase == 0) "Analysing\u2026" else "Editing\u2026", 30f, ui.pal.text, true)
            phaseView = ph
            addView(ph, ui.lp(top = 40))
            val pct = ui.text("$lastPct%", 44f, ui.pal.text).apply {
                typeface = Typeface.create("sans-serif-light", Typeface.NORMAL)
            }
            pctView = pct
            addView(pct, ui.lp(top = 4, bottom = 10))
            val bar = BarView(this@MainActivity, ui)
            bar.pct = lastPct
            barView = bar
            addView(bar, ui.lp(bottom = 14))

            val dv = ui.text(if (category.isEmpty()) "Looking at your footage\u2026" else "$category \u2014 " + doing.joinToString(" \u00b7 "), 13f, ui.pal.sub, gravity = Gravity.START).apply { setLineSpacing(0f, 1.15f) }
            doingView = dv
            addView(dv, ui.lp(bottom = 8))
            val pr = LinearLayout(this@MainActivity).apply { orientation = LinearLayout.HORIZONTAL }
            pillRow = pr
            val hs = HorizontalScrollView(this@MainActivity).apply { isHorizontalScrollBarEnabled = false; addView(pr) }
            addView(hs, ui.lp(bottom = 12))
            fillPills()

            val xr = XRayView(this@MainActivity, ui, tel)
            val list = listOf<View>(
                xr,
                WheelsView(this@MainActivity, ui, tel), HistView(this@MainActivity, ui, tel), VectorView(this@MainActivity, ui, tel),
                PathView(this@MainActivity, ui, tel), TrackView(this@MainActivity, ui, tel), GradeView(this@MainActivity, ui, tel),
                FxView(this@MainActivity, ui, tel),
            )
            panels = list
            list.forEach { addView(it, ui.lp(bottom = 10)) }
            addView(ui.alt("Cancel") { cancelEdit() }, ui.lp(top = 6))
        }
    }

    private fun fillPills() {
        val row = pillRow ?: return
        row.removeAllViews()
        pillIds.forEach { id ->
            val on = (pillMask shr id) and 1 == 1
            val chip = ui.text(Native.pillLabel(id), 14f, if (on) Color.WHITE else ui.pal.text, true).apply {
                setPadding(ui.dp(14), ui.dp(9), ui.dp(14), ui.dp(9))
                background = if (on) ui.gradient(18) else ui.round(ui.pal.alt, 18)
                setOnClickListener {
                    pillMask = pillMask xor (1 shl id)
                    // toggling a pill re-directs: stop and restart with the new mask
                    restartAfterCancel = true
                    Native.cancel()
                    fillPills()
                }
            }
            row.addView(chip, LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { rightMargin = ui.dp(8) })
        }
    }

    private fun updateProgress(pct: Int, phase: Int) {
        lastPct = pct
        lastPhase = phase
        pctView?.text = "$pct%"
        barView?.pct = pct
        val eta = if (phase == 1 && etaSec >= 0) (if (etaSec < 5) " \u00b7 almost done" else " \u00b7 about ${if (etaSec >= 90) "${(etaSec + 30) / 60} min" else "$etaSec s"} left") else ""
        phaseView?.text = (if (phase == 0) "Analysing\u2026" else "Editing\u2026") + eta
    }

    private fun onTelemetryUi(kind: Int, d: FloatArray, a: IntArray?, aw: Int, ah: Int, b: IntArray?, bw: Int, bh: Int) {
        if (kind == 1) {
            tel.path = d
        } else {
            tel.live = d
            if (d.size > Tel.MOTION_PX) {
                tel.motion.add(d[Tel.MOTION_PX])
                if (tel.motion.size > 240) tel.motion.removeAt(0)
            }
            thumbBitmap(a, aw, ah)?.let { tel.before = it }
            thumbBitmap(b, bw, bh)?.let { tel.after = it }
        }
        val now = System.currentTimeMillis()
        if (now - lastTelUi > 60) {
            lastTelUi = now
            panels.forEach { it.invalidate() }
        }
    }

    /** (videoBitrate + audioBitrate) x keptDurationSec / 8 + 250 MB margin. Mirrors the encoder choice in the C++ sink. */
    private fun storageNeeded(inf: VideoInfo): Long {
        val long = maxOf(inf.dispW, inf.dispH).toDouble()
        val k = if (long > 1920) 1920.0 / long else 1.0
        val w = inf.dispW * k; val h = inf.dispH * k
        val fps = if (inf.fps > 0) minOf(inf.fps, 60.0) else 30.0
        val video = minOf(25e6, maxOf(1.5e6, w * h * fps * 0.12))
        val audio = 160_000.0
        return ((video + audio) * inf.seconds / 8.0).toLong() + 250L * 1024 * 1024
    }

    private fun startEdit() {
        val uri = srcUri ?: return
        val inf = info ?: return
        if (editBusy) {
            toast("Stopping the previous edit, try again in a second")
            return
        }
        try {
            val free = StatFs(cacheDir.absolutePath).availableBytes
            val need = storageNeeded(inf)
            if (free < need) {
                toast("Not enough free space: need about ${Media.fmtSize(need)}, have ${Media.fmtSize(free)}")
                return
            }
        } catch (_: Exception) {
        }
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), REQ_PERM + 100)
        }
        editBusy = true
        val me = ++job
        lastPct = 0
        lastPhase = 0
        etaSec = -1
        hookNote = ""
        category = ""
        doing = emptyList()
        pillIds = IntArray(0)
        srt = ""
        tel.live = null; tel.path = null; tel.before = null; tel.after = null; tel.motion.clear()
        processingScreen()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        EditService.start(this)
        val tmp = File(cacheDir, "edit.mp4").also { it.delete() }
        val lk = look
        val tg = target
        val rot = inf.rotation
        val mask = pillMask
        val cube = cubeText
        val mix = lutMix
        val tus = tapUs
        val mus = musicUri
        val caps = captionsOn
        val plat = platform
        val sty = styleText
        val extras = ArrayList(extraClips)
        val stockFlags = ArrayList(clipStock)
        val mcm = mcMask
        val ext = extAudioUri
        val listener = object : Native.Listener {
            override fun onProgress(pct: Int, phase: Int) {
                runOnUiThread { if (me == job) updateProgress(pct, phase) }
            }

            override fun onTelemetry(kind: Int, data: FloatArray, a: IntArray?, aw: Int, ah: Int, b: IntArray?, bw: Int, bh: Int) {
                runOnUiThread { if (me == job) onTelemetryUi(kind, data, a, aw, ah, b, bw, bh) }
            }

            override fun onEta(sec: Int) {
                runOnUiThread { if (me == job) { etaSec = sec; updateProgress(lastPct, lastPhase) } }
            }

            override fun onDirection(category: String, doing: Array<String>, pills: IntArray) {
                runOnUiThread {
                    if (me != job) return@runOnUiThread
                    this@MainActivity.category = category
                    this@MainActivity.doing = doing.toList()
                    pillIds = pills
                    doingView?.text = "$category \u2014 " + doing.joinToString(" \u00b7 ")
                    fillPills()
                }
            }
        }
        Thread {
            val res: String = try {
                val model = if (caps) modelPath() else ""     // copies the bundled model on first use
                val mfd = if (mus != null) try { contentResolver.openFileDescriptor(mus, "r") } catch (_: Exception) { null } else null
                Native.setOptions(optionsText())
                if (extras.isEmpty()) {
                    val pfd = contentResolver.openFileDescriptor(uri, "r")
                    if (pfd == null) "ERR|Cannot open the video" else try {
                        Native.edit(pfd.fd, mfd?.fd ?: -1, tmp.absolutePath, rot, lk, mask, true,
                            tg?.x ?: -1f, tg?.y ?: -1f, tus, mix, cube, model, caps, sty, plat, 0L, listener)
                    } finally {
                        pfd.close()
                        mfd?.close()
                    }
                } else {
                    val uris = listOf(uri) + extras
                    val pfds = uris.map { try { contentResolver.openFileDescriptor(it, "r") } catch (_: Exception) { null } }
                    val efd = if (ext != null && (mcm and MC_MULTICAM) != 0) try { contentResolver.openFileDescriptor(ext, "r") } catch (_: Exception) { null } else null
                    try {
                        if (pfds.any { it == null }) "ERR|Cannot open one of the clips" else {
                            val rots = IntArray(uris.size) { if (it == 0) rot else rotationOf(uris[it]) }
                            val stock = IntArray(uris.size) { if (stockFlags.getOrElse(it) { false }) 1 else 0 }
                            Native.editMulti(IntArray(uris.size) { pfds[it]!!.fd }, rots, stock, mcm, efd?.fd ?: -1, tmp.absolutePath,
                                lk, mask, true, mix, cube, model, caps, sty, plat, 0L, listener)
                        }
                    } finally {
                        pfds.forEach { it?.close() }
                        efd?.close()
                        mfd?.close()
                    }
                }
            } catch (e: Throwable) {
                "ERR|" + (e.message ?: "Editing failed")
            }
            editBusy = false
            runOnUiThread {
                EditService.stop(this)
                if (restartAfterCancel) {
                    restartAfterCancel = false
                    tmp.delete()
                    startEdit()
                    return@runOnUiThread
                }
                if (me != job) {
                    tmp.delete()
                    return@runOnUiThread
                }
                window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
                finishEdit(res, tmp)
            }
        }.start()
    }

    private fun cancelEdit() {
        restartAfterCancel = false
        Native.cancel()
        job++
        EditService.stop(this)
        window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        pickScreen()
    }

    private fun finishEdit(res: String, tmp: File) {
        when {
            res.startsWith("OK|") -> {
                val head = res.substringBefore('\n')
                srt = if (res.contains('\n')) res.substringAfter('\n') else ""
                val p = head.split("|")
                lookLabel = p.getOrElse(1) { "" }
                val dims = p.getOrElse(2) { "" }
                val secs = p.getOrElse(4) { "" }
                val cat = p.getOrElse(5) { category }
                hookNote = p.getOrNull(6)?.takeIf { it.isNotBlank() }?.let { h -> val sc = h.substringBefore(' '); "Opening ${sc}/100: " + h.substringAfter(' ') } ?: ""
                openers = p.getOrElse(7) { "" }.split(";").filter { it.isNotBlank() }.mapNotNull { q ->
                    val a = q.split(":"); if (a.size >= 3) Triple(a[0].toFloatOrNull() ?: 0f, a[1].toIntOrNull() ?: 0, a[2]) else null }
                normNote = p.getOrElse(8) { "" }
                confidence = p.getOrElse(9) { "-1" }.toIntOrNull() ?: -1
                lookDna = p.getOrElse(10) { "" }
                recipe = p.getOrElse(11) { "" }
                audioNote = p.getOrElse(12) { "" }
                sizeActual = p.getOrElse(13) { "0" }.toLongOrNull() ?: 0L
                sizeTarget = p.getOrElse(14) { "0" }.toLongOrNull() ?: 0L
                for (i in adj.indices) adjApplied[i] = adj[i]

                summary = listOf(cat, dims, if (secs.isNotEmpty()) "$secs s" else "", hookNote).filter { it.isNotEmpty() }.joinToString(" \u00b7 ")
                val dst = lastFile
                dst.delete()
                if (!tmp.renameTo(dst)) {
                    tmp.copyTo(dst, true)
                    tmp.delete()
                }
                outFile = dst
                Ads.preload(this)
                done(fromDraft = false)
            }
            res.startsWith("CANCEL") -> {
                tmp.delete()
                pickScreen()
            }
            else -> {
                tmp.delete()
                failScreen(res)
            }
        }
    }

    private val errCodes = setOf("codec", "storage", "thermal", "memory", "plan")

    /** Every engine error code gets a plain message and the recovery actions that can actually help (JobErr -> UI). */
    private fun failScreen(raw: String) {
        val body = raw.removePrefix("ERR|").ifEmpty { "Editing failed" }
        val first = body.substringBefore('|')
        val code = if (first in errCodes) first else "codec"
        val detail = if (first in errCodes) body.substringAfter('|') else body
        val (title, advice) = when (code) {
            "storage" -> "Not enough free space" to "Free some space on your phone, then try again. Your original video is untouched."
            "thermal" -> "Your phone is too warm" to "Let it cool for a minute or two, then try again."
            "memory" -> "Ran out of memory" to "Close other apps, then try again, or pick a shorter video."
            "plan" -> "Could not plan this edit" to "Try again, or choose a different video."
            else -> "This video could not be processed" to "Some recordings (10-bit HDR, unusual codecs) can fail. Try again, or re-save the video from your gallery first."
        }
        show({ failScreen(raw) }) {
            addView(heading(title), ui.lp(top = 6))
            addView(subline(advice), ui.lp(top = 6, bottom = 10))
            addView(ui.text(detail, 12f, ui.pal.sub), ui.lp(bottom = 16))
            addView(ui.primary("Try again") { startEdit() }, ui.lp())
            if (code == "storage") addView(ui.alt("Open storage settings") {
                try { startActivity(Intent(android.provider.Settings.ACTION_INTERNAL_STORAGE_SETTINGS)) } catch (_: Throwable) { toast("Open Settings, then Storage") }
            }, ui.lp(top = 8))
            addView(ui.alt("Choose another video") { home() }, ui.lp(top = 8))
        }
    }

    private fun openDraft() {
        outFile = lastFile
        lookLabel = "Last edit"
        srcUri = null
        info = null
        done(fromDraft = true)
    }

    // ------------------------------------------------------------------- done
    private var showingOriginal = false
    private var vv: VideoView? = null

    private fun playUri(u: Uri, resumeAt: Int, play: Boolean) {
        val v = vv ?: return
        v.setVideoURI(u)
        v.setOnPreparedListener { mp ->
            mp.isLooping = true
            if (resumeAt > 0) v.seekTo(resumeAt)
            if (play) v.start()
        }
        if (resumeAt == 0 && !play) v.seekTo(1)
    }

    private fun done(fromDraft: Boolean) {
        val file = outFile ?: return
        val orig = srcUri
        showingOriginal = false
        show({ done(fromDraft) }) {
            addView(heading("Done \u2713"), ui.lp(top = 6))
            addView(subline(lookLabel), ui.lp(top = 6))
            if (summary.isNotEmpty() && !fromDraft) addView(ui.text(summary, 13f, ui.pal.sub), ui.lp(top = 4))
            if (doing.isNotEmpty() && !fromDraft) addView(ui.text(doing.joinToString(" \u00b7 "), 12f, ui.pal.sub).apply { setLineSpacing(0f, 1.15f) }, ui.lp(top = 6))
            if (confidence in 0..100 && !fromDraft) addView(ui.text(if (confidence < 75) "Mixed footage ($confidence% sure of the type): effects softened" else "Footage type: $confidence% sure", 12f, ui.pal.sub), ui.lp(top = 4))
            if (normNote.isNotEmpty() && !fromDraft) addView(ui.text(normNote, 12f, ui.pal.sub), ui.lp(top = 4))
            if (audioNote.isNotEmpty() && !fromDraft) addView(ui.text("Sound: $audioNote", 12f, ui.pal.sub), ui.lp(top = 4))
            if (!fromDraft && sizeTarget > 0 && sizeActual > 0) {   // verify the size target against the file that was really written
                val mb = { b: Long -> String.format(java.util.Locale.US, "%.1f", b / 1e6) }
                if (sizeActual <= sizeTarget) addView(ui.text("File size ${mb(sizeActual)} MB, within the ${mb(sizeTarget)} MB target", 12f, ui.pal.sub), ui.lp(top = 4))
                else {
                    addView(ui.text("File size ${mb(sizeActual)} MB is over the ${mb(sizeTarget)} MB target", 12f, ui.pal.sub), ui.lp(top = 4))
                    addView(ui.alt("Make it smaller") { shrink = (shrink * sizeTarget * 0.93 / sizeActual).coerceIn(0.3, 0.98); startEdit() }, ui.lp(top = 6))
                }
            }
            addView(View(this@MainActivity), ui.lp(h = ui.dp(12)))

            if (!fromDraft && orig != null) {
                val seg = LinearLayout(this@MainActivity).apply {
                    orientation = LinearLayout.HORIZONTAL
                    background = ui.round(ui.pal.alt, 14)
                    setPadding(ui.dp(3), ui.dp(3), ui.dp(3), ui.dp(3))
                }
                val b1 = ui.text("Edited", 14f, ui.pal.text, true).apply { gravity = Gravity.CENTER; setPadding(0, ui.dp(9), 0, ui.dp(9)) }
                val b2 = ui.text("Original", 14f, ui.pal.text, true).apply { gravity = Gravity.CENTER; setPadding(0, ui.dp(9), 0, ui.dp(9)) }
                fun style() {
                    b1.background = if (!showingOriginal) ui.round(ui.pal.card, 11) else null
                    b2.background = if (showingOriginal) ui.round(ui.pal.card, 11) else null
                }
                style()
                val swap = { toOriginal: Boolean ->
                    if (showingOriginal != toOriginal) {
                        showingOriginal = toOriginal
                        style()
                        val t = vv?.currentPosition ?: 0
                        val playing = vv?.isPlaying ?: false
                        playUri(if (toOriginal) orig else Uri.fromFile(file), t, playing)
                    }
                }
                b1.setOnClickListener { swap(false) }
                b2.setOnClickListener { swap(true) }
                seg.addView(b1, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                seg.addView(b2, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                addView(seg, ui.lp(bottom = 12))
            }

            val holder = FrameLayout(this@MainActivity).apply { background = ui.round(0xFF000000.toInt(), 22); clipToOutline = true }
            val v = VideoView(this@MainActivity)
            vv = v
            holder.addView(v, FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.CENTER))
            holder.setOnClickListener { if (v.isPlaying) v.pause() else v.start() }
            addView(holder, ui.lp(h = ui.dp(430)))
            playUri(Uri.fromFile(file), 0, false)

            if (!fromDraft && orig != null) addView(secondWave(), ui.lp(top = 14))
            addView(ui.primary("Download") { Ads.gate(this@MainActivity) { download() } }, ui.lp(top = 18))
            addView(ui.alt("Share") { Ads.gate(this@MainActivity) { share() } }, ui.lp(top = 10))
            if (srt.isNotEmpty() && !fromDraft) addView(ui.alt("Share captions (.srt)") { shareSrt() }, ui.lp(top = 10))
            if (!fromDraft && orig != null) {
                addView(ui.alt("\u21BB  Retry with another look") {
                    look = (look + 1) % LOOKS.size
                    startEdit()
                }, ui.lp(top = 10))
            }
            addView(ui.alt("New video") { vv?.stopPlayback(); home() }, ui.lp(top = 10))
        }
    }

    private fun optionsText(): String {
        val sb = StringBuilder()
        if (revealOn) sb.append("reveal=1\n")
        if (hookPick in 1..3) sb.append("hook=$hookPick\n")
        // until the person moves a slider, the learned taste (RLS over their earlier nudges) is the starting point
        val a = if (adjTouched) adj else learnedAdjust()
        sb.append("adjust=${a.joinToString(",")}\n")
        sb.append("free=${filesDir.usableSpace}\n")
        if (refDna.isNotEmpty()) sb.append("ref=$refDna\n")
        if (replayRecipe.isNotEmpty()) sb.append("recipe=$replayRecipe\n")
        if (shrink < 0.999) sb.append("bitrate=$shrink\n")
        return sb.toString()
    }

    private fun learnedAdjust(): FloatArray {
        val w = try { Native.tasteRead(prefs.getString("taste", "") ?: "").split(",").map { it.toFloatOrNull() ?: 0f } } catch (_: Throwable) { emptyList() }
        if (w.size < 5) return floatArrayOf(1f, 0f, 0f, 1f, 0f)
        return floatArrayOf((1f + w[0]).coerceIn(0f, 1.5f), w[1].coerceIn(-1f, 1f), w[2].coerceIn(-1f, 1f), (1f + w[3]).coerceIn(0f, 1f), w[4].coerceIn(-1f, 1f))
    }

    private fun teach(values: FloatArray) {   // slider values -> offsets from neutral -> taste learner
        val off = floatArrayOf(values[0] - 1f, values[1], values[2], values[3] - 1f, values[4])
        var st = prefs.getString("taste", "") ?: ""
        try { for (i in 0 until 5) st = Native.tasteUpdate(st, i, off[i]) } catch (_: Throwable) { return }
        prefs.edit().putString("taste", st).apply()
    }

    private fun adjSlider(label: String, idx: Int, lo: Float, hi: Float): LinearLayout {
        val row = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        val tv = ui.text("$label  " + String.format(java.util.Locale.US, "%.2f", adj[idx]), 13f, ui.pal.sub, false, Gravity.START)
        val sb = SeekBar(this).apply {
            max = 100
            progress = (((adj[idx] - lo) / (hi - lo)) * 100f).toInt().coerceIn(0, 100)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(s: SeekBar?, p: Int, fromUser: Boolean) {
                    if (fromUser) { adj[idx] = lo + (hi - lo) * p / 100f; adjTouched = true; tv.text = "$label  " + String.format(java.util.Locale.US, "%.2f", adj[idx]) }
                }
                override fun onStartTrackingTouch(s: SeekBar?) {}
                override fun onStopTrackingTouch(s: SeekBar?) {}
            })
        }
        row.addView(tv, ui.lp(top = 8))
        row.addView(sb, ui.lp())
        return row
    }

    private fun clip(text: String, what: String) {
        (getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("1click", text))
        toast("$what copied")
    }

    private fun secondWave(): LinearLayout {
        val box = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        if (openers.size > 1) {   // F28: three ranked openers, tap one to rebuild the edit around it
            box.addView(ui.text("Best openers", 13f, ui.pal.sub, true, Gravity.START), ui.lp(top = 2))
            openers.forEachIndexed { i, o ->
                val picked = hookPick == i + 1
                box.addView(ui.alt((if (picked) "\u2713 " else "") + "Opener ${i + 1}: " + String.format(java.util.Locale.US, "%.1f", o.first) + " s \u00b7 ${o.second}/100 \u00b7 ${o.third}") {
                    hookPick = i + 1; startEdit()
                }, ui.lp(top = 6))
            }
        }
        box.addView(ui.alt(if (revealOn) "Before/after intro: ON" else "Before/after intro: OFF") { revealOn = !revealOn; startEdit() }, ui.lp(top = 10))
        box.addView(ui.alt(if (adjOpen) "Adjust \u25B4" else "Adjust \u25BE") { adjOpen = !adjOpen; done(false) }, ui.lp(top = 10))
        if (adjOpen) {
            val learned = prefs.getString("taste", "").orEmpty().isNotEmpty()
            if (learned && !adjTouched) {   // F17: the app visibly adapts
                val l = learnedAdjust(); for (i in adj.indices) adj[i] = l[i]
                box.addView(ui.text("Starts from your learned taste", 12f, ui.pal.sub, false, Gravity.START), ui.lp(top = 8))
            }
            box.addView(adjSlider("Strength", 0, 0f, 1.5f))
            box.addView(adjSlider("Contrast", 1, -1f, 1f))
            box.addView(adjSlider("Warmth", 2, -1f, 1f))
            box.addView(adjSlider("Stabilisation", 3, 0f, 1f))
            box.addView(adjSlider("Noise reduction", 4, -1f, 1f))
            box.addView(ui.primary("Apply") { teach(adj); adjTouched = true; startEdit() }, ui.lp(top = 12))
            box.addView(ui.alt("Undo") {
                val moved = FloatArray(5) { adjApplied[it] }
                teach(moved)   // an Undo is also a signal: the person preferred the earlier values
                for (i in adj.indices) adj[i] = adjApplied[i]
                adjTouched = true; startEdit()
            }, ui.lp(top = 8))
        }
        if (lookDna.isNotEmpty()) box.addView(ui.alt("Copy this look's code") { clip(lookDna, "Look code") }, ui.lp(top = 10))
        if (recipe.isNotEmpty()) box.addView(ui.alt("Copy recipe (share this edit)") { clip(recipe, "Recipe") }, ui.lp(top = 8))
        box.addView(ui.alt("Use a look code or recipe from the clipboard") {
            val t = (getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).primaryClip?.getItemAt(0)?.text?.toString()?.trim().orEmpty()
            when {
                t.startsWith("OCR1-") -> { replayRecipe = t; refDna = ""; startEdit() }
                t.length in 300..400 -> { refDna = t; replayRecipe = ""; startEdit() }
                else -> toast("Copy a look code or recipe first")
            }
        }, ui.lp(top = 8))
        return box
    }

    private fun outName(): String {
        val base = info?.name?.substringBeforeLast('.', info?.name ?: "") ?: "1click-edit"
        val clean = base.replace(Regex("[^A-Za-z0-9 _-]"), "").trim().ifEmpty { "1click-edit" }
        return "$clean-1click.mp4"
    }

    private fun download() {
        val f = outFile ?: return
        if (Build.VERSION.SDK_INT < 29 && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) != PackageManager.PERMISSION_GRANTED) {
            pendingSave = { download() }
            requestPermissions(arrayOf(Manifest.permission.WRITE_EXTERNAL_STORAGE), REQ_PERM)
            return
        }
        Thread {
            val ok = Media.saveToGallery(this, f, outName())
            runOnUiThread { toast(if (ok) "Saved to Movies/1click Editor" else "Could not save the video") }
        }.start()
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode == REQ_PERM) {
            val ok = grantResults.isNotEmpty() && grantResults[0] == PackageManager.PERMISSION_GRANTED
            val p = pendingSave
            pendingSave = null
            if (ok && p != null) p() else toast("Storage permission is needed to save the video")
        }
    }

    private fun shareSrt() {
        try {
            val f = File(cacheDir, "captions.srt").apply { writeText(srt) }
            val u = FileProvider.getUriForFile(this, "$packageName.fileprovider", f)
            startActivity(Intent.createChooser(Intent(Intent.ACTION_SEND).apply {
                type = "text/plain"; putExtra(Intent.EXTRA_STREAM, u); addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }, "Share captions"))
        } catch (e: Exception) { toast("Could not share the captions") }
    }

    private fun share() {
        val f = outFile ?: return
        try {
            val u = FileProvider.getUriForFile(this, "$packageName.fileprovider", f)
            val i = Intent(Intent.ACTION_SEND).apply {
                type = "video/mp4"
                putExtra(Intent.EXTRA_STREAM, u)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            startActivity(Intent.createChooser(i, "Share video"))
        } catch (e: Exception) {
            toast("Could not share the video")
        }
    }

    // ---------------------------------------------------------- About & support
    private fun showSupport() {
        val p = ui.pal
        val d = Dialog(this)
        d.requestWindowFeature(Window.FEATURE_NO_TITLE)

        val sheet = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            val r = ui.dpf(30f)
            background = GradientDrawable().apply {
                setColor(p.sheet)
                cornerRadii = floatArrayOf(r, r, r, r, 0f, 0f, 0f, 0f)
            }
            setPadding(ui.dp(24), ui.dp(12), ui.dp(24), ui.dp(20))
        }
        sheet.addView(View(this).apply { background = ui.round(if (p.dark) 0xFF555555.toInt() else 0xFFC5C5CC.toInt(), 3) },
            LinearLayout.LayoutParams(ui.dp(46), ui.dp(5)).apply { gravity = Gravity.CENTER_HORIZONTAL; bottomMargin = ui.dp(14) })
        sheet.addView(ui.text("About & support", 28f, p.text, true, Gravity.START))
        sheet.addView(ui.text("What 1click Editor can do in this build, and what is still limited.", 14f, p.sub, gravity = Gravity.START), ui.lp(top = 6, bottom = 12))

        // scrollable spec list
        val list = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        fun badge(st: St): TextView {
            val col = when (st) {
                St.AUTO -> p.good
                St.PILL -> p.link
                St.PARTIAL -> 0xFFE0A030.toInt()
                St.MODEL -> 0xFFB070E0.toInt()
                St.ENGINE -> p.sub
            }
            return ui.text(st.label, 11f, col, true).apply {
                setPadding(ui.dp(8), ui.dp(3), ui.dp(8), ui.dp(3))
                background = ui.round(Color.argb(40, Color.red(col), Color.green(col), Color.blue(col)), 9)
            }
        }
        fun section(title: String, items: List<Spec>) {
            list.addView(ui.text(title, 13f, p.sub, true, Gravity.START), ui.lp(top = 14, bottom = 6))
            val c = ui.card(18)
            items.forEachIndexed { i, sp ->
                if (i > 0) c.addView(ui.divider())
                val row = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL; gravity = Gravity.CENTER_VERTICAL; setPadding(0, ui.dp(9), 0, ui.dp(9)) }
                row.addView(ui.text(sp.id, 12f, p.sub, gravity = Gravity.START), LinearLayout.LayoutParams(ui.dp(30), ViewGroup.LayoutParams.WRAP_CONTENT))
                val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
                col.addView(ui.text(sp.name, 14f, p.text, gravity = Gravity.START))
                if (sp.note.isNotEmpty()) col.addView(ui.text(sp.note, 11.5f, p.sub, gravity = Gravity.START), ui.lp(top = 2))
                row.addView(col, LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f))
                row.addView(badge(sp.st), LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT).apply { leftMargin = ui.dp(8) })
                c.addView(row)
            }
            list.addView(c, ui.lp())
        }
        list.addView(ui.text("One tap runs a three-pass engine: it analyses a small proxy, decides what suits your footage, then renders the full-size video. Auto = switched on by itself when the footage needs it. Pill = optional one-tap choice. Partial / Engine only / Needs model are explained on each line.", 12.5f, p.sub, gravity = Gravity.START).apply { setLineSpacing(0f, 1.15f) })
        section("EDITING SPECS (${Specs.core.size})", Specs.core)
        section("PHYSICS (${Specs.physics.size})", Specs.physics)
        section("SAFETY AND PERFORMANCE (${Specs.guardrails.size})", Specs.guardrails)
        section("NEWER ITEMS AND WHAT IS STILL OPEN (${Specs.roadmap.size})", Specs.roadmap)
        val sv = ScrollView(this).apply { isVerticalScrollBarEnabled = false; addView(list) }
        val screenH = resources.displayMetrics.heightPixels
        // the list takes whatever height is left (weight 1) so the support card and buttons below it are always on screen
        sheet.addView(sv, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))

        // support, pinned under the list
        sheet.addView(ui.divider(), ui.lp(top = 12))
        val privacy = Ads.privacyOptionsRequired(this)
        val card = ui.card(20)
        fun row(label: String, shown: String, action: () -> Unit, last: Boolean) {
            val col = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(0, ui.dp(8), 0, ui.dp(8))
                setOnClickListener { action() }
            }
            col.addView(ui.text(label, 13f, p.sub, gravity = Gravity.START))
            col.addView(ui.text(shown, 16f, p.link, true, Gravity.START), ui.lp(top = 3))
            card.addView(col)
            if (!last) card.addView(ui.divider())
        }
        card.setPadding(ui.dp(16), ui.dp(6), ui.dp(16), ui.dp(6))
        row("LinkedIn", "linkedin.com/in/rein254", { openUrl(LINKEDIN) }, false)
        row("Email", EMAIL, { sendMail() }, !privacy)
        if (privacy) row("Privacy", "Ad privacy settings", { Ads.showPrivacyOptions(this) }, true)
        sheet.addView(card, ui.lp(top = 10))

        val support = ui.primary("Support") { sendMail() }
        support.background = ui.round(p.accent, 22)
        support.textSize = 18f
        sheet.addView(support, ui.lp(top = 10))
        sheet.addView(ui.alt("Close") { d.dismiss() }, ui.lp(top = 8))

        sheet.setOnApplyWindowInsetsListener { v, ins ->   // keep the buttons clear of the navigation bar
            @Suppress("DEPRECATION") v.setPadding(v.paddingLeft, v.paddingTop, v.paddingRight, ui.dp(20) + ins.systemWindowInsetBottom)
            ins
        }
        d.setContentView(sheet, ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT))
        d.window?.apply {
            setBackgroundDrawable(ColorDrawable(Color.TRANSPARENT))
            setLayout(ViewGroup.LayoutParams.MATCH_PARENT, (screenH * 0.92f).toInt())   // an explicit height: a wrap-content window gives the weighted list nothing to fill
            setGravity(Gravity.BOTTOM)
            setDimAmount(.35f)
        }
        d.setCanceledOnTouchOutside(true)
        d.setOnShowListener {
            sheet.translationY = ui.dpf(400f)
            sheet.animate().translationY(0f).setDuration(240).start()
        }
        d.show()
    }

    private fun openUrl(u: String) {
        try {
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(u)))
        } catch (e: Exception) {
            toast("No app can open this link")
        }
    }

    private fun sendMail() {
        try {
            val i = Intent(Intent.ACTION_SENDTO, Uri.parse("mailto:")).apply {
                putExtra(Intent.EXTRA_EMAIL, arrayOf(EMAIL))
                putExtra(Intent.EXTRA_SUBJECT, "1click Editor support")
            }
            startActivity(i)
        } catch (e: Exception) {
            toast("No email app found: $EMAIL")
        }
    }

    override fun onDestroy() {
        if (isFinishing) Native.cancel()
        super.onDestroy()
    }
}
