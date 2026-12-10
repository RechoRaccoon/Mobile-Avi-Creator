package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.app.Activity
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.os.Build
import android.text.InputFilter
import android.text.InputType
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewTreeObserver
import android.view.WindowInsets
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.exp
import kotlin.math.hypot
import kotlin.math.ln
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * The painter. One finger (or the left mouse button) that lands on the model paints; one that lands beside it
 * orbits. Its buttons sit bottom right: the color wheel button opens the color popup (wheel, hex code, recent
 * colors, brush size) and the layers button beside it opens the layers popup. A popup hides the dock while open.
 *
 * This view lies over the whole screen to draw the popups and the brush cursor; touches that miss a popup go
 * through to the rest of the app.
 */
@SuppressLint("ViewConstructor")
class PaintTool(
    context: Context,
    private val state: AppState,
    private val hud: Hud,
    private val viewport: Viewport,
) : FrameLayout(context), ToolInput {

    private enum class Popup { COLOR, LAYERS }

    private val d = resources.displayMetrics.density
    private fun dp(v: Float) = v * d

    // ------------------------------------------------------------------ settings, kept between sessions

    private val prefs = context.getSharedPreferences("paint", Context.MODE_PRIVATE)

    /** Brush color, opaque ARGB. */
    private var color = prefs.getInt("color", 0xFFE8467C.toInt())
        set(v) {
            field = v or 0xFF000000.toInt()
            prefs.edit().putInt("color", field).apply()
            if (!editingHex) hexField.setText(hex(field))
            invalidate()
        }

    /** Brush diameter on the model, as a fraction of the model's size: zoom doesn't change what it paints. */
    private var size = prefs.getFloat("modelSize", DEFAULT_SIZE).coerceIn(MIN_SIZE, MAX_SIZE)
        set(v) {
            field = v.coerceIn(MIN_SIZE, MAX_SIZE)
            prefs.edit().putFloat("modelSize", field).apply()
            invalidate()
        }

    /** Recent colors, newest first. */
    private val recent: MutableList<Int> = prefs.getString("recent", "")!!.split(',')
        .mapNotNull { it.toLongOrNull(16)?.toInt() }.take(RECENT).toMutableList()

    private fun remember(c: Int) {
        recent.remove(c)
        recent.add(0, c)
        while (recent.size > RECENT) recent.removeAt(recent.size - 1)
        prefs.edit().putString("recent", recent.joinToString(",") { Integer.toHexString(it) }).apply()
    }

    // Hue, saturation and value of the color, kept apart so hue survives black and gray.
    private var hue = 0f
    private var sat = 0f
    private var value = 1f

    private fun fromColor(c: Int) {
        val hsv = FloatArray(3)
        Color.colorToHSV(c, hsv)
        if (hsv[2] > 0.001f && hsv[1] > 0.001f) hue = hsv[0]
        if (hsv[2] > 0.001f) sat = hsv[1]
        value = hsv[2]
    }

    private fun pushHsv() {
        color = Color.HSVToColor(floatArrayOf(hue, sat, value))
    }

    // ------------------------------------------------------------------ popup state

    private var popup: Popup? = null
    private var imeBottom = 0f

    private val hexField = EditText(context).apply {
        background = null
        setPadding(0, 0, 0, 0)
        setTextColor(Ui.WHITE)
        typeface = Typeface.MONOSPACE
        setTextSize(TypedValue.COMPLEX_UNIT_SP, 15f)
        gravity = Gravity.CENTER_VERTICAL or Gravity.START
        isSingleLine = true
        imeOptions = EditorInfo.IME_ACTION_DONE or EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_FLAG_NO_FULLSCREEN
        inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS or
            InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD
        filters = arrayOf(InputFilter.LengthFilter(6), InputFilter { src, start, end, _, _, _ ->
            val kept = StringBuilder()
            for (i in start until end) {
                val ch = src[i].uppercaseChar()
                if (ch in '0'..'9' || ch in 'A'..'F') kept.append(ch)
            }
            if (kept.length == end - start && src.subSequence(start, end).toString() == kept.toString()) null else kept
        })
        isCursorVisible = true
        highlightColor = 0x66FFFFFF
        visibility = View.GONE
        setOnEditorActionListener { _, action, _ ->
            if (action == EditorInfo.IME_ACTION_DONE) { commitHex(); true } else false
        }
        setOnFocusChangeListener { _, focused ->
            if (focused) {
                Input.keyGrab = { e -> hexKey(e) }
            } else {
                if (Input.keyGrab != null) Input.keyGrab = null
                commitHex()
            }
            this@PaintTool.invalidate()
        }
    }
    private val editingHex get() = hexField.hasFocus()

    // ------------------------------------------------------------------ paint objects

    private val panelFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.BLACK; style = Paint.Style.FILL }
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val bitmapPaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Ui.WHITE
        typeface = Typeface.MONOSPACE
        textSize = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 15f, resources.displayMetrics)
    }
    private val clip = Path()
    private var wheel: Bitmap? = null

    init {
        setWillNotDraw(false)
        addView(hexField)
        fromColor(color)
        hexField.setText(hex(color))

        hud.setToolButtons(Tool.PAINT, listOf(
            ToolButton(Icon.COLOR, { toggle(Popup.COLOR) }, isOn = { popup == Popup.COLOR }),
            ToolButton(Icon.LAYERS, { toggle(Popup.LAYERS) }, isOn = { popup == Popup.LAYERS }),
        ))
        Input.register(Tool.PAINT, this)

        // The keyboard covers the bottom of the screen: the popup moves up above it.
        if (Build.VERSION.SDK_INT >= 30) {
            (context as? Activity)?.window?.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING)
            setOnApplyWindowInsetsListener { _, insets ->
                imeBottom = insets.getInsets(WindowInsets.Type.ime()).bottom.toFloat()
                requestLayout()
                invalidate()
                insets
            }
        }
        // Another tool chosen (from the keyboard, say) while a popup is open: close it.
        viewTreeObserver.addOnPreDrawListener(object : ViewTreeObserver.OnPreDrawListener {
            override fun onPreDraw(): Boolean {
                if (state.tool != Tool.PAINT && (popup != null || cursor != null)) {
                    cursor = null
                    close()
                }
                return true
            }
        })
    }

    // ------------------------------------------------------------------ opening and closing

    private fun toggle(p: Popup) = if (popup == p) close() else open(p)

    private fun open(p: Popup) {
        if (popup == Popup.COLOR && p != Popup.COLOR) hexField.clearFocus()
        popup = p
        if (p == Popup.COLOR) {
            fromColor(color)
            hexField.setText(hex(color))
        }
        if (p == Popup.LAYERS) { layerScroll = 0f; refreshLayers() }
        hexField.visibility = if (p == Popup.COLOR) View.VISIBLE else View.GONE
        hud.dockHidden = true
        hud.invalidate()
        requestLayout()
        invalidate()
    }

    private fun close() {
        if (popup == null) return
        hexField.clearFocus()
        hideKeyboard()
        popup = null
        hexField.visibility = View.GONE
        sizePreview = false
        drag = null
        hud.dockHidden = false
        hud.invalidate()
        invalidate()
    }

    private fun hideKeyboard() {
        val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager
        imm.hideSoftInputFromWindow(windowToken, 0)
    }

    // ------------------------------------------------------------------ layout

    /** The open popup's panel: right edge on the tool buttons' right edge, just above them (and the keyboard). */
    private fun popupRect(p: Popup): RectF? {
        val anchor = hud.toolButtonPanel() ?: return null
        val w = dp(if (p == Popup.COLOR) COLOR_W else Ui.PAD * 2 + Ui.ITEM * 2)
        val h = if (p == Popup.COLOR) dp(COLOR_H) else layersHeight()
        var bottom = anchor.top - dp(Ui.MARGIN)
        if (imeBottom > 0f) bottom = min(bottom, height - imeBottom - dp(Ui.MARGIN))
        val top = max(bottom - h, hud.insetTop + dp(Ui.MARGIN))
        return RectF(anchor.right - w, top, anchor.right, top + h)
    }

    // Color popup parts, from the panel's top left, in dp. Content sits one inner radius in from the edge.
    private fun part(panel: RectF, l: Float, t: Float, w: Float, h: Float) =
        RectF(panel.left + dp(l), panel.top + dp(t), panel.left + dp(l + w), panel.top + dp(t + h))

    private fun swatchRect(p: RectF) = part(p, C, C, ROW, ROW)
    private fun hexRect(p: RectF) = part(p, C + ROW + GAP, C, COLOR_W - C * 2 - ROW - GAP, ROW)
    private fun wheelRect(p: RectF) = part(p, C, C + ROW + GAP, WHEEL, WHEEL)
    private fun barRect(p: RectF) = part(p, C + WHEEL + GAP, C + ROW + GAP, BAR, WHEEL)
    private fun recentRect(p: RectF, i: Int): RectF {
        val w = (COLOR_W - C * 2 - GAP / 2f * (RECENT - 1)) / RECENT
        return part(p, C + i * (w + GAP / 2f), C + ROW + GAP + WHEEL + GAP, w, w)
    }
    private fun sliderRect(p: RectF): RectF {
        val w = (COLOR_W - C * 2 - GAP / 2f * (RECENT - 1)) / RECENT
        return part(p, C, C + ROW + GAP + WHEEL + GAP + w + GAP, COLOR_W - C * 2, SLIDER)
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        super.onMeasure(widthMeasureSpec, heightMeasureSpec)
        hexField.measure(MeasureSpec.makeMeasureSpec(dp(100f).toInt(), MeasureSpec.EXACTLY),
            MeasureSpec.makeMeasureSpec(dp(ROW).toInt(), MeasureSpec.EXACTLY))
    }

    override fun onLayout(changed: Boolean, left: Int, top: Int, right: Int, bottom: Int) {
        val p = popupRect(Popup.COLOR) ?: run { hexField.layout(0, 0, 0, 0); return }
        val r = hexRect(p)
        // The field starts after the drawn "#".
        val l = (r.left + dp(10f) + text.measureText("#")).toInt()
        hexField.layout(l, r.top.toInt(), r.right.toInt() - dp(6f).toInt(), r.bottom.toInt())
    }

    // ------------------------------------------------------------------ drawing

    private var cursor: Pair<Float, Float>? = null
    private var sizePreview = false

    override fun onDraw(c: Canvas) {
        cursor?.let { (x, y) -> if (popup == null) brushOnModel(c, x, y) }
        when (popup) {
            Popup.COLOR -> popupRect(Popup.COLOR)?.let { drawColor(c, it) }
            Popup.LAYERS -> popupRect(Popup.LAYERS)?.let { drawLayers(c, it) }
            null -> Unit
        }
    }

    private val brushRing = Path()

    /** The brush lying on the surface under the pointer, at its real size there, like a decal. Nothing off the model. */
    private fun brushOnModel(c: Canvas, x: Float, y: Float) {
        val pts = Core.paintCursor(x, y, viewport.width, viewport.height, size) ?: return
        brushRing.rewind()
        brushRing.moveTo(pts[0], pts[1])
        for (i in 2 until pts.size step 2) brushRing.lineTo(pts[i], pts[i + 1])
        brushRing.close()
        outlined(c) { c.drawPath(brushRing, line) }
    }

    /** The brush as a flat circle, as big as it looks at the middle of the model. */
    private fun brushCircle(c: Canvas, x: Float, y: Float) {
        val r = max(Core.paintBrushPixels(viewport.height, size) / 2f, dp(1f))
        outlined(c) { c.drawCircle(x, y, r, line) }
    }

    /** White with a black edge, so it shows on any color. */
    private inline fun outlined(c: Canvas, draw: () -> Unit) {
        line.strokeWidth = dp(3f)
        line.color = Ui.BLACK
        draw()
        line.strokeWidth = dp(1.25f)
        line.color = Ui.WHITE
        draw()
    }

    private fun panel(c: Canvas, r: RectF) {
        val rad = dp(Ui.RADIUS)
        c.drawRoundRect(r, rad, rad, panelFill)
        val half = dp(Ui.STROKE) / 2f
        line.strokeWidth = dp(Ui.STROKE)
        line.color = Ui.WHITE
        c.drawRoundRect(RectF(r.left + half, r.top + half, r.right - half, r.bottom - half), rad - half, rad - half, line)
    }

    /** Corner radius for a box of any size, in proportion to an item's, so every corner has the same shape. */
    private fun corner(r: RectF) = min(r.width(), r.height()) * Ui.INNER / Ui.ITEM

    private fun outline(c: Canvas, r: RectF, width: Float = dp(1f), color: Int = Ui.WHITE) {
        line.strokeWidth = width
        line.color = color
        val h = width / 2f
        val rr = corner(r)
        c.drawRoundRect(RectF(r.left + h, r.top + h, r.right - h, r.bottom - h), rr, rr, line)
    }

    private fun drawColor(c: Canvas, p: RectF) {
        panel(c, p)

        // Current color and its hex code.
        val sw = swatchRect(p)
        fill.color = color
        c.drawRoundRect(sw, corner(sw), corner(sw), fill)
        outline(c, sw)
        val hx = hexRect(p)
        outline(c, hx, if (editingHex) dp(2f) else dp(1f))
        c.drawText("#", hx.left + dp(8f), hx.centerY() - (text.descent() + text.ascent()) / 2f, text)

        // Hue and saturation wheel, darkened by the value.
        val wr = wheelRect(p)
        val bmp = wheelBitmap(wr.width().toInt())
        c.drawBitmap(bmp, null, wr, bitmapPaint)
        fill.color = Color.argb(((1f - value) * 255f).toInt(), 0, 0, 0)
        c.drawCircle(wr.centerX(), wr.centerY(), wr.width() / 2f, fill)
        val ang = Math.toRadians(hue.toDouble())
        val mx = wr.centerX() + cos(ang).toFloat() * sat * wr.width() / 2f
        val my = wr.centerY() - sin(ang).toFloat() * sat * wr.width() / 2f
        ring(c, mx, my, dp(6f), if (value > 0.6f) Ui.BLACK else Ui.WHITE)

        // Value bar: full color at the top, black at the bottom.
        val br = barRect(p)
        fill.shader = LinearGradient(0f, br.top, 0f, br.bottom,
            Color.HSVToColor(floatArrayOf(hue, sat, 1f)), Ui.BLACK, Shader.TileMode.CLAMP)
        c.drawRoundRect(br, corner(br), corner(br), fill)
        fill.shader = null
        outline(c, br)
        val vy = br.top + (1f - value) * br.height()
        val knob = RectF(br.left - dp(2f), vy - dp(3f), br.right + dp(2f), vy + dp(3f))
        line.strokeWidth = dp(3f); line.color = Ui.BLACK
        c.drawRoundRect(knob, dp(3f), dp(3f), line)
        line.strokeWidth = dp(1.5f); line.color = Ui.WHITE
        c.drawRoundRect(knob, dp(3f), dp(3f), line)

        // Recent colors; empty slots are faint outlines.
        for (i in 0 until RECENT) {
            val r = recentRect(p, i)
            val rc = recent.getOrNull(i)
            if (rc != null) {
                fill.color = rc
                c.drawRoundRect(r, corner(r), corner(r), fill)
                outline(c, r, dp(1f), if (rc == color) Ui.WHITE else 0x80FFFFFF.toInt())
            } else {
                outline(c, r, dp(1f), 0x40FFFFFF)
            }
        }

        // Brush size: a wedge from small to large, filled up to the knob.
        val sr = sliderRect(p)
        val t = sizeToSlider(size)
        val l = sr.left + dp(KNOB)
        val rgt = sr.right - dp(KNOB)
        val cy = sr.centerY()
        val thin = dp(1.5f)
        val thick = dp(7f)
        val wedge = Path().apply {
            moveTo(l, cy - thin); lineTo(rgt, cy - thick); lineTo(rgt, cy + thick); lineTo(l, cy + thin); close()
        }
        line.strokeWidth = dp(1f); line.color = 0x80FFFFFF.toInt()
        c.drawPath(wedge, line)
        val kx = l + (rgt - l) * t
        c.save()
        c.clipRect(sr.left, sr.top, kx, sr.bottom)
        fill.color = Ui.WHITE
        c.drawPath(wedge, fill)
        c.restore()
        fill.color = Ui.BLACK
        c.drawCircle(kx, cy, dp(KNOB), fill)
        line.strokeWidth = dp(1.5f); line.color = Ui.WHITE
        c.drawCircle(kx, cy, dp(KNOB) - dp(0.75f), line)

        // While the size changes, the brush at its real size beside the popup.
        if (sizePreview) brushCircle(c, (hud.insetLeft + p.left) / 2f, height / 2f)
    }

    private fun ring(c: Canvas, x: Float, y: Float, r: Float, color: Int) {
        line.strokeWidth = dp(2f)
        line.color = color
        c.drawCircle(x, y, r, line)
    }

    private fun wheelBitmap(px: Int): Bitmap {
        wheel?.let { if (it.width == px) return it }
        val n = max(px, 1)
        val pixels = IntArray(n * n)
        val c = (n - 1) / 2f
        val r = n / 2f
        val hsv = FloatArray(3)
        for (y in 0 until n) for (x in 0 until n) {
            val dx = (x - c) / r
            val dy = (c - y) / r
            val dist = sqrt(dx * dx + dy * dy)
            val a = ((1f - dist) * r).coerceIn(0f, 1f)  // one pixel of anti-aliasing at the rim
            if (a <= 0f) continue
            var h = Math.toDegrees(atan2(dy, dx).toDouble()).toFloat()
            if (h < 0f) h += 360f
            hsv[0] = h; hsv[1] = dist.coerceAtMost(1f); hsv[2] = 1f
            pixels[y * n + x] = (Color.HSVToColor(hsv) and 0xFFFFFF) or ((a * 255f).toInt() shl 24)
        }
        return Bitmap.createBitmap(pixels, n, n, Bitmap.Config.ARGB_8888).also { wheel = it }
    }

    // ------------------------------------------------------------------ layers popup

    private var layers = 0
    private var active = 0
    private var visible = BooleanArray(0)
    private val thumbs = ArrayList<Bitmap?>()
    private var thumbVersion = -1
    private var layerScroll = 0f

    private fun refreshLayers() {
        layers = Core.layerCount()
        active = Core.activeLayer()
        visible = BooleanArray(layers) { Core.layerVisible(it) }
        val v = Core.paintVersion()
        if (v == thumbVersion && thumbs.size == layers) return
        thumbVersion = v
        val px = dp(THUMB).toInt().coerceAtLeast(1)
        thumbs.clear()
        for (i in 0 until layers) {
            val a = Core.layerThumbnail(i, px)
            thumbs.add(if (a != null && a.size == px * px) Bitmap.createBitmap(a, px, px, Bitmap.Config.ARGB_8888) else null)
        }
    }

    private fun visibleRows() = min(max(layers, 1), MAX_ROWS)

    private fun layersHeight() = dp(Ui.PAD * 2 + Ui.ITEM * (visibleRows() + 1))

    private fun listRect(p: RectF) = RectF(p.left + dp(Ui.PAD), p.top + dp(Ui.PAD), p.right - dp(Ui.PAD),
        p.top + dp(Ui.PAD) + dp(Ui.ITEM) * visibleRows())

    private fun maxLayerScroll() = max(0f, dp(Ui.ITEM) * (layers - MAX_ROWS))

    /** Row of the list (0 is the top layer) at a y, or -1. */
    private fun rowAt(p: RectF, y: Float): Int {
        val list = listRect(p)
        if (y < list.top || y >= list.bottom) return -1
        val row = ((y - list.top + layerScroll) / dp(Ui.ITEM)).toInt()
        return if (row in 0 until layers) row else -1
    }

    private fun footItem(p: RectF, i: Int): RectF {
        val l = p.left + dp(Ui.PAD) + dp(Ui.ITEM) * i
        val t = listRect(p).bottom
        return RectF(l, t, l + dp(Ui.ITEM), t + dp(Ui.ITEM))
    }

    private fun drawLayers(c: Canvas, p: RectF) {
        if (Core.paintVersion() != thumbVersion) refreshLayers()
        panel(c, p)
        val list = listRect(p)
        c.save()
        c.clipRect(list)
        val dr = drag
        // Rows top layer first. While a row is dragged, the others make room where it would land.
        var slot = 0
        for (row in 0 until layers) {
            if (dr != null && dr.moving && row == dr.row) continue
            if (dr != null && dr.moving && slot == dr.target) slot++
            drawRow(c, list.top + slot * dp(Ui.ITEM) - layerScroll, list, layers - 1 - row, lifted = false)
            slot++
        }
        c.restore()
        if (dr != null && dr.moving) {
            val top = (dr.y - dp(Ui.ITEM) / 2f).coerceIn(list.top, list.bottom - dp(Ui.ITEM))
            drawRow(c, top, list, layers - 1 - dr.row, lifted = true)
        }

        val pressedFoot = (press as? Press.Foot)?.index
        footButton(c, footItem(p, 0), Icon.PLUS, pressedFoot == 0, enabled = true)
        footButton(c, footItem(p, 1), Icon.TRASH, pressedFoot == 1, enabled = layers > 1)
    }

    private fun drawRow(c: Canvas, top: Float, list: RectF, layer: Int, lifted: Boolean) {
        val cell = RectF(list.left, top, list.left + dp(Ui.ITEM), top + dp(Ui.ITEM))
        val eye = RectF(cell.right, top, cell.right + dp(Ui.ITEM), top + dp(Ui.ITEM))
        if (lifted) {
            val both = RectF(cell.left, cell.top, eye.right, eye.bottom)
            c.drawRoundRect(both, dp(Ui.INNER), dp(Ui.INNER), panelFill)
            outline(c, both, dp(1.5f))
        }
        val on = layer == active
        if (on) {
            fill.color = Ui.WHITE
            c.drawRoundRect(cell, dp(Ui.INNER), dp(Ui.INNER), fill)
        }
        val inset = (dp(Ui.ITEM) - dp(THUMB)) / 2f
        val th = RectF(cell.left + inset, cell.top + inset, cell.right - inset, cell.bottom - inset)
        fill.color = Ui.BLACK
        c.drawRoundRect(th, corner(th), corner(th), fill)
        thumbs.getOrNull(layer)?.let { bmp ->
            c.save()
            clip.reset()
            clip.addRoundRect(th, corner(th), corner(th), Path.Direction.CW)
            c.clipPath(clip)
            bitmapPaint.alpha = if (visible.getOrElse(layer) { true }) 255 else 100
            c.drawBitmap(bmp, null, th, bitmapPaint)
            bitmapPaint.alpha = 255
            c.restore()
        }
        outline(c, th, dp(1f), if (on) Ui.BLACK else 0x60FFFFFF)
        val pressedEye = (press as? Press.Eye)?.layer == layer
        if (pressedEye) {
            fill.color = Ui.WHITE
            c.drawRoundRect(eye, dp(Ui.INNER), dp(Ui.INNER), fill)
        }
        Icons.draw(c, if (visible.getOrElse(layer) { true }) Icon.EYE else Icon.HIDE, eye,
            if (pressedEye) Ui.BLACK else Ui.WHITE)
    }

    private fun footButton(c: Canvas, r: RectF, icon: Icon, down: Boolean, enabled: Boolean) {
        if (down && enabled) {
            fill.color = Ui.WHITE
            c.drawRoundRect(r, dp(Ui.INNER), dp(Ui.INNER), fill)
        }
        Icons.draw(c, icon, r, when {
            down && enabled -> Ui.BLACK
            enabled -> Ui.WHITE
            else -> 0x50FFFFFF
        })
    }

    // ------------------------------------------------------------------ popup touch

    private sealed class Press {
        object Wheel : Press()
        object Bar : Press()
        object Slider : Press()
        class Recent(val index: Int) : Press()
        object Hex : Press()
        class Row(val row: Int) : Press()
        class Eye(val layer: Int) : Press()
        class Foot(val index: Int) : Press()
        object Panel : Press()
        object Outside : Press()
    }

    /** A layer row being moved by long press and drag. */
    private class Drag(val row: Int) {
        var y = 0f
        var target = row
        var moving = false
    }

    private var press: Press? = null
    private var drag: Drag? = null
    private var downX = 0f
    private var downY = 0f
    private var lastY = 0f
    private var scrolling = false

    private val longPress = Runnable {
        val dr = drag ?: return@Runnable
        if (scrolling) return@Runnable
        dr.moving = true
        performHapticFeedback(android.view.HapticFeedbackConstants.LONG_PRESS)
        invalidate()
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val p = popup ?: return false
        val rect = popupRect(p) ?: return false
        val x = e.x
        val y = e.y
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                // The tool buttons stay live, so a tap on one closes or switches the popup.
                if (hud.toolButtonPanel()?.contains(x, y) == true) return false
                downX = x; downY = y; lastY = y
                scrolling = false
                press = if (!rect.contains(x, y)) Press.Outside else if (p == Popup.COLOR) colorHit(rect, x, y) else layerHit(rect, x, y)
                if (press !is Press.Hex && editingHex) hexField.clearFocus()
                when (val pr = press) {
                    Press.Wheel, Press.Bar, Press.Slider -> pick(rect, pr, x, y)
                    is Press.Row -> {
                        drag = Drag(pr.row).also { it.y = y }
                        postDelayed(longPress, LONG_PRESS_MS)
                    }
                    else -> Unit
                }
                invalidate()
            }
            MotionEvent.ACTION_MOVE -> {
                when (val pr = press) {
                    Press.Wheel, Press.Bar, Press.Slider -> pick(rect, pr, x, y)
                    is Press.Row -> {
                        val dr = drag
                        if (dr != null && dr.moving) {
                            dr.y = y
                            val list = listRect(rect)
                            dr.target = ((y - list.top + layerScroll) / dp(Ui.ITEM)).toInt().coerceIn(0, layers - 1)
                        } else if (!scrolling && abs(y - downY) > dp(8f)) {
                            scrolling = true
                            removeCallbacks(longPress)
                        }
                        if (scrolling) layerScroll = (layerScroll - (y - lastY)).coerceIn(0f, maxLayerScroll())
                    }
                    else -> Unit
                }
                lastY = y
                invalidate()
            }
            MotionEvent.ACTION_UP -> {
                removeCallbacks(longPress)
                release(rect, x, y)
                press = null
                drag = null
                sizePreview = false
                invalidate()
            }
            MotionEvent.ACTION_CANCEL -> {
                removeCallbacks(longPress)
                press = null
                drag = null
                sizePreview = false
                invalidate()
            }
        }
        return true
    }

    private fun colorHit(p: RectF, x: Float, y: Float): Press {
        val wr = wheelRect(p)
        if (hypot(x - wr.centerX(), y - wr.centerY()) <= wr.width() / 2f + dp(4f)) return Press.Wheel
        if (grow(barRect(p), dp(6f)).contains(x, y)) return Press.Bar
        if (grow(sliderRect(p), dp(2f)).contains(x, y)) return Press.Slider
        if (hexRect(p).contains(x, y) || swatchRect(p).contains(x, y)) return Press.Hex
        for (i in 0 until RECENT) if (grow(recentRect(p, i), dp(2f)).contains(x, y)) return Press.Recent(i)
        return Press.Panel
    }

    private fun layerHit(p: RectF, x: Float, y: Float): Press {
        for (i in 0..1) if (footItem(p, i).contains(x, y)) return Press.Foot(i)
        val row = rowAt(p, y)
        if (row < 0) return Press.Panel
        val list = listRect(p)
        return if (x >= list.left + dp(Ui.ITEM)) Press.Eye(layers - 1 - row) else Press.Row(row)
    }

    private fun grow(r: RectF, by: Float) = RectF(r.left - by, r.top - by, r.right + by, r.bottom + by)

    private fun pick(p: RectF, pr: Press, x: Float, y: Float) {
        when (pr) {
            Press.Wheel -> {
                val wr = wheelRect(p)
                val dx = (x - wr.centerX()) / (wr.width() / 2f)
                val dy = (wr.centerY() - y) / (wr.width() / 2f)
                var h = Math.toDegrees(atan2(dy, dx).toDouble()).toFloat()
                if (h < 0f) h += 360f
                hue = h
                sat = hypot(dx, dy).coerceIn(0f, 1f)
                if (value < 0.05f) value = 1f  // picking a hue on a black wheel should show it
                pushHsv()
            }
            Press.Bar -> {
                val br = barRect(p)
                value = (1f - (y - br.top) / br.height()).coerceIn(0f, 1f)
                pushHsv()
            }
            Press.Slider -> {
                val sr = sliderRect(p)
                val l = sr.left + dp(KNOB)
                val r = sr.right - dp(KNOB)
                size = sliderToSize(((x - l) / (r - l)).coerceIn(0f, 1f))
                sizePreview = true
            }
            else -> Unit
        }
    }

    private fun release(p: RectF, x: Float, y: Float) {
        when (val pr = press) {
            Press.Outside -> if (!p.contains(x, y)) close()
            Press.Hex -> if (hexRect(p).contains(x, y) || swatchRect(p).contains(x, y)) {
                hexField.requestFocus()
                hexField.selectAll()
                val imm = context.getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager
                imm.showSoftInput(hexField, 0)
            }
            is Press.Recent -> if (grow(recentRect(p, pr.index), dp(2f)).contains(x, y)) {
                recent.getOrNull(pr.index)?.let { fromColor(it); color = it }
            }
            is Press.Row -> {
                val dr = drag
                val layer = layers - 1 - pr.row
                if (dr != null && dr.moving) {
                    val to = layers - 1 - dr.target
                    if (to != layer) Core.moveLayer(layer, to)
                } else if (!scrolling) {
                    Core.setActiveLayer(layer)
                }
                layersChanged()
            }
            is Press.Eye -> if (rowAt(p, y) >= 0 && layerHit(p, x, y).let { it is Press.Eye && it.layer == pr.layer }) {
                Core.setLayerVisible(pr.layer, !visible.getOrElse(pr.layer) { true })
                layersChanged()
            }
            is Press.Foot -> if (footItem(p, pr.index).contains(x, y)) {
                if (pr.index == 0) Core.addLayer() else if (layers > 1) Core.deleteLayer(active)
                layersChanged()
                // Keep the active layer in view.
                val row = layers - 1 - active
                val rowTop = row * dp(Ui.ITEM)
                if (rowTop < layerScroll) layerScroll = rowTop
                if (rowTop + dp(Ui.ITEM) > layerScroll + dp(Ui.ITEM) * visibleRows()) {
                    layerScroll = rowTop + dp(Ui.ITEM) - dp(Ui.ITEM) * visibleRows()
                }
                layerScroll = layerScroll.coerceIn(0f, maxLayerScroll())
            }
            else -> Unit
        }
    }

    private fun layersChanged() {
        refreshLayers()
        layerScroll = layerScroll.coerceIn(0f, maxLayerScroll())
        requestLayout()
        viewport.requestRender()
        invalidate()
    }

    /** Undo or redo may have changed the layers. */
    fun refresh() {
        if (popup == Popup.LAYERS) layersChanged()
    }

    // ------------------------------------------------------------------ hex code

    private fun hex(c: Int) = String.format("%06X", c and 0xFFFFFF)

    private fun commitHex() {
        val s = hexField.text.toString()
        val parsed = when (s.length) {
            6 -> s.toLongOrNull(16)?.toInt()
            3 -> "${s[0]}${s[0]}${s[1]}${s[1]}${s[2]}${s[2]}".toLongOrNull(16)?.toInt()
            else -> null
        }
        if (parsed != null) {
            fromColor(parsed or 0xFF000000.toInt())
            color = parsed
        }
        hexField.setText(hex(color))
        if (hexField.hasFocus()) hexField.clearFocus()
        hideKeyboard()
    }

    /** Keys while the hex field has focus all go to it, so digits don't switch tools. Esc and Enter finish. */
    private fun hexKey(e: KeyEvent): Boolean {
        when (e.keyCode) {
            KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> {
                if (e.action == KeyEvent.ACTION_UP) commitHex()
                return true
            }
        }
        return hexField.dispatchKeyEvent(e)
    }

    // ------------------------------------------------------------------ ToolInput: painting

    private var stroking = false
    private var strokeStart = 0L

    override fun onPointer(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE && e.buttonState and MotionEvent.BUTTON_PRIMARY == 0) return false
                stroking = Core.paintBegin(e.x, e.y, viewport.width, viewport.height, color, size)
                strokeStart = e.eventTime
                if (stroking) movedCursor(e)
                return stroking
            }
            MotionEvent.ACTION_MOVE -> {
                if (!stroking) return false
                for (h in 0 until e.historySize) Core.paintMove(e.getHistoricalX(h), e.getHistoricalY(h))
                Core.paintMove(e.x, e.y)
                movedCursor(e)
                return true
            }
            MotionEvent.ACTION_UP -> {
                if (!stroking) return false
                Core.paintMove(e.x, e.y)
                Core.paintEnd()
                stroking = false
                remember(color)
                movedCursor(e)
                if (e.getToolType(0) != MotionEvent.TOOL_TYPE_MOUSE) { cursor = null; invalidate() }
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                if (!stroking) return false
                // A second finger right after the first means pinch or pan, not paint: take the dab back.
                if (e.eventTime - strokeStart < UNDO_DAB_MS) Core.paintCancel() else { Core.paintEnd(); remember(color) }
                stroking = false
                if (e.getToolType(0) != MotionEvent.TOOL_TYPE_MOUSE) { cursor = null; invalidate() }
                return true
            }
        }
        return stroking
    }

    /** The brush ring follows a mouse, and a finger while it paints, since the ring can reach past the fingertip. */
    private fun movedCursor(e: MotionEvent) {
        cursor = e.x to e.y
        invalidate()
    }

    override fun onHover(x: Float, y: Float) {
        cursor = x to y
        invalidate()
    }

    override fun onKey(keyCode: Int, e: KeyEvent): Boolean {
        if (e.action != KeyEvent.ACTION_DOWN) return false
        when (keyCode) {
            KeyEvent.KEYCODE_LEFT_BRACKET -> size /= 1.2f
            KeyEvent.KEYCODE_RIGHT_BRACKET -> size *= 1.2f
            KeyEvent.KEYCODE_C -> if (e.repeatCount == 0) toggle(Popup.COLOR)
            KeyEvent.KEYCODE_L -> if (e.repeatCount == 0) toggle(Popup.LAYERS)
            else -> return false
        }
        return true
    }

    override fun onCancel(): Boolean {
        if (popup == null) return false
        close()
        return true
    }

    private companion object {
        // Brush diameter as a fraction of the model's longest side: about 3 mm to 40 cm on a 1.5 m avatar.
        const val MIN_SIZE = 0.002f
        const val MAX_SIZE = 0.25f
        const val DEFAULT_SIZE = 0.02f
        const val RECENT = 8
        const val LONG_PRESS_MS = 350L
        const val UNDO_DAB_MS = 250L
        const val MAX_ROWS = 5

        // Color popup, dp.
        const val C = 8f          // edge to content
        const val GAP = 8f
        const val ROW = 32f       // hex row height
        const val SLIDER = 24f
        const val WHEEL = 144f
        const val BAR = 24f
        const val KNOB = 10f
        const val COLOR_W = C * 2 + WHEEL + GAP + BAR
        val COLOR_H = C * 2 + ROW + GAP + WHEEL + GAP + (COLOR_W - C * 2 - GAP / 2f * (RECENT - 1)) / RECENT + GAP + SLIDER

        // Layer previews, dp.
        const val THUMB = 36f

        // Even steps in proportion, so small brushes get as much of the slider as big ones.
        fun sizeToSlider(s: Float) = (ln(s / MIN_SIZE) / ln(MAX_SIZE / MIN_SIZE)).coerceIn(0f, 1f)
        fun sliderToSize(t: Float) = MIN_SIZE * exp(ln(MAX_SIZE / MIN_SIZE) * t)
    }
}
