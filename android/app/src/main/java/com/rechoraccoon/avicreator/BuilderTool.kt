package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * The Builder (the Model slot in the dock): makes new meshes and models them by touch, mouse and keyboard.
 *
 * Touch: tap a part to select it, tap more to add, tap a selected part to drop it, tap empty space to clear,
 * double tap for a loop. One finger on the selection moves it (locking to an axis when the drag runs along
 * one); anywhere else it orbits. Two fingers on the selection twist and pinch it. A held second finger snaps.
 * Press and hold the selection for the action ring, slide onto an action and keep dragging to set its amount.
 *
 * Bottom right: the part button (object, face, edge, point) and the plus button with the shape popup.
 */
class BuilderTool(
    context: Context,
    private val viewport: Viewport,
    private val hud: Hud,
    private val state: AppState,
) : ToolInput {

    val layer = Layer(context)

    private val dens = context.resources.displayMetrics.density
    private fun dp(v: Float) = v * dens
    private val w get() = viewport.width
    private val h get() = viewport.height
    private val touchRadius get() = dp(24f)

    private enum class Mode { IDLE, PENDING, MOVING, RING, OP, TWIST, DONE }

    private var mode = Mode.IDLE
    private var mouse = false
    private var downX = 0f
    private var downY = 0f
    private var lastX = 0f
    private var lastY = 0f
    private var primaryId = -1
    private var onSelection = false
    private var snapFingers = 0

    // Hold ring
    private var ringOps = IntArray(0)
    private var ringX = 0f
    private var ringY = 0f
    private var ringHot = -1
    private var loopEdge = IntArray(0)

    // The action being dragged out of the ring
    private var op = -1
    private var opX = 0f
    private var opY = 0f
    private var opSize = 0f
    private var segments = 1

    // Twist and pinch
    private var twistIds = IntArray(2)
    private var twistAngle = 0f
    private var twistSpan = 1f

    // Double tap
    private var lastTapTime = 0L
    private var lastTapX = 0f
    private var lastTapY = 0f

    // Keyboard: G, R, S, E, I, Ctrl+B, Ctrl+R follow the mouse until a click or Enter.
    private enum class KeyEdit { MOVE, ROTATE, SCALE, EXTRUDE, INSET, BEVEL, LOOP_CUT }
    private var keyEdit: KeyEdit? = null
    private var keyAxis = -1
    private var hoverX = 0f
    private var hoverY = 0f
    private var keyStartX = 0f
    private var keyStartY = 0f
    private var keyCenterX = 0f
    private var keyCenterY = 0f

    private var popupOpen = false

    init {
        BuilderCore.setup()
        updateButtons()
        hud.viewTreeObserver.addOnDrawListener {
            if (popupOpen && state.tool != Tool.MODEL) layer.post { closePopup() }
        }
    }

    // ------------------------------------------------------------------ buttons and popup

    private fun partIcon() = when (BuilderCore.part()) {
        BuilderCore.FACE -> Icon.PART_FACE
        BuilderCore.EDGE -> Icon.PART_EDGE
        BuilderCore.POINT -> Icon.PART_POINT
        else -> Icon.PART_OBJECT
    }

    private fun updateButtons() {
        hud.setToolButtons(
            Tool.MODEL,
            listOf(
                ToolButton(partIcon(), onTap = { cyclePart(1) }),
                ToolButton(Icon.PLUS, onTap = { if (popupOpen) closePopup() else openPopup() }, isOn = { popupOpen }),
            ),
        )
    }

    /** Object, face, edge, point, and around again. */
    private fun cyclePart(step: Int) {
        finishEdits()
        // Object, then face, edge and point: the order the part button shows them.
        BuilderCore.setPart(Math.floorMod(BuilderCore.part() + step, 4))
        updateButtons()
        changed()
    }

    private fun openPopup() {
        popupOpen = true
        hud.dockHidden = true
        hud.invalidate()
        layer.invalidate()
    }

    private fun closePopup() {
        if (!popupOpen) return
        popupOpen = false
        hud.dockHidden = false
        hud.invalidate()
        layer.invalidate()
    }

    // ------------------------------------------------------------------ touch and mouse

    private fun changed() {
        viewport.requestRender()
        layer.invalidate()
    }

    private fun snap(e: MotionEvent) = if (mouse) (e.metaState and KeyEvent.META_CTRL_ON != 0) else snapFingers > 0

    private val holdCheck = Runnable {
        if (mode != Mode.PENDING) return@Runnable
        loopEdge = BuilderCore.edgeAt(downX, downY, w, h, touchRadius)
        ringOps = BuilderCore.ops().filter { it != BuilderCore.OP_LOOP_CUT || loopEdge.size == 2 }.toIntArray()
        if (ringOps.isEmpty()) return@Runnable
        mode = Mode.RING
        // Keep the whole ring on screen.
        val reach = dp(RING_RADIUS + Ui.ITEM / 2f + Ui.MARGIN)
        ringX = downX.coerceIn(min(reach, w / 2f), max(w - reach, w / 2f))
        ringY = downY.coerceIn(min(reach, h / 2f), max(h - reach, h / 2f))
        ringHot = -1
        layer.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
        layer.invalidate()
    }

    override fun onPointer(e: MotionEvent): Boolean {
        mouse = e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
        if (keyEdit != null) return keyPointer(e)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (mouse && e.buttonState and MotionEvent.BUTTON_PRIMARY == 0) return false
                if (popupOpen) closePopup()
                downX = e.x; downY = e.y; lastX = e.x; lastY = e.y
                primaryId = e.getPointerId(0)
                snapFingers = 0
                onSelection = BuilderCore.onSelection(e.x, e.y, w, h, touchRadius)
                mode = Mode.PENDING
                if (onSelection) layer.postDelayed(holdCheck, HOLD_MS)
                return true
            }
            MotionEvent.ACTION_MOVE -> {
                if (mouse && e.buttonState and MotionEvent.BUTTON_SECONDARY != 0) {
                    abandon()
                    return true
                }
                val i = e.findPointerIndex(primaryId)
                if (i < 0) return true
                val x = e.getX(i)
                val y = e.getY(i)
                lastX = x; lastY = y
                when (mode) {
                    Mode.PENDING -> if (hypot(x - downX, y - downY) > dp(SLOP)) {
                        layer.removeCallbacks(holdCheck)
                        if (!onSelection) {
                            mode = Mode.IDLE
                            return false  // the camera takes the drag
                        }
                        BuilderCore.begin()
                        mode = Mode.MOVING
                        BuilderCore.drag(x - downX, y - downY, w, h, snap(e))
                        changed()
                    }
                    Mode.MOVING -> { BuilderCore.drag(x - downX, y - downY, w, h, snap(e)); changed() }
                    Mode.RING -> ringMove(x, y, snap(e))
                    Mode.OP -> { applyOp(x, y, snap(e)); changed() }
                    Mode.TWIST -> twistMove(e)
                    else -> Unit
                }
                return true
            }
            MotionEvent.ACTION_POINTER_UP -> {
                val id = e.getPointerId(e.actionIndex)
                when {
                    mode == Mode.TWIST -> { BuilderCore.end(); mode = Mode.DONE; changed() }
                    id == primaryId -> { finish(); mode = Mode.DONE }
                    else -> snapFingers = max(0, snapFingers - 1)
                }
                return true
            }
            MotionEvent.ACTION_UP -> {
                layer.removeCallbacks(holdCheck)
                when (mode) {
                    Mode.PENDING -> tap(e)
                    else -> finish()
                }
                mode = Mode.IDLE
                changed()
                return true
            }
            MotionEvent.ACTION_CANCEL -> {
                abandon()
                return true
            }
        }
        return true
    }

    override fun onMultiTouch(e: MotionEvent): Boolean = when (mode) {
        Mode.PENDING -> if (onSelection && e.pointerCount == 2) {
            layer.removeCallbacks(holdCheck)
            twistIds = intArrayOf(e.getPointerId(0), e.getPointerId(1))
            twistAngle = angleOf(e)
            twistSpan = spanOf(e).coerceAtLeast(1f)
            BuilderCore.begin()
            mode = Mode.TWIST
            true
        } else {
            layer.removeCallbacks(holdCheck)
            false
        }
        Mode.OP -> {
            if (op == BuilderCore.OP_BEVEL) {
                // Each tap of a second finger adds a segment, around to one after eight.
                segments = if (segments >= 8) 1 else segments + 1
                applyOp(lastX, lastY, false)
                changed()
            } else {
                snapFingers++
            }
            true
        }
        Mode.MOVING, Mode.TWIST -> { snapFingers++; true }
        Mode.RING, Mode.DONE -> true
        Mode.IDLE -> false
    }

    private fun tap(e: MotionEvent) {
        val now = e.eventTime
        val double = now - lastTapTime < DOUBLE_TAP_MS && hypot(e.x - lastTapX, e.y - lastTapY) < dp(24f)
        if (double) {
            BuilderCore.selectLoop(e.x, e.y, w, h, touchRadius)
            lastTapTime = 0L
        } else {
            // Touch adds to the selection with every tap; a mouse adds with Shift, like other modeling apps.
            BuilderCore.tap(e.x, e.y, w, h, touchRadius, add = !mouse || e.metaState and KeyEvent.META_SHIFT_ON != 0)
            lastTapTime = now
            lastTapX = e.x
            lastTapY = e.y
        }
    }

    /** Lifting the finger: keeps a move or action, or runs the ring's merge or delete. */
    private fun finish() {
        layer.removeCallbacks(holdCheck)
        when (mode) {
            Mode.MOVING, Mode.OP, Mode.TWIST -> BuilderCore.end()
            Mode.RING -> when (ringOps.getOrNull(ringHot)) {
                BuilderCore.OP_MERGE -> BuilderCore.merge()
                BuilderCore.OP_DELETE -> BuilderCore.delete()
                else -> Unit
            }
            else -> Unit
        }
        ringHot = -1
        changed()
    }

    /** A cancel from the system, a right click, or a second finger the camera took: puts everything back. */
    private fun abandon() {
        layer.removeCallbacks(holdCheck)
        if (mode == Mode.MOVING || mode == Mode.OP || mode == Mode.TWIST) BuilderCore.cancel()
        mode = Mode.IDLE
        ringHot = -1
        changed()
    }

    private fun finishEdits() {
        if (keyEdit != null) { BuilderCore.end(); keyEdit = null }
        if (mode == Mode.MOVING || mode == Mode.OP || mode == Mode.TWIST) BuilderCore.end()
        mode = Mode.IDLE
    }

    // ------------------------------------------------------------------ hold ring

    private fun slotCenter(i: Int, out: FloatArray) {
        val a = -PI / 2 + 2 * PI * i / ringOps.size
        out[0] = ringX + dp(RING_RADIUS) * cos(a).toFloat()
        out[1] = ringY + dp(RING_RADIUS) * sin(a).toFloat()
    }

    private val slot = FloatArray(2)

    private fun ringMove(x: Float, y: Float, snap: Boolean) {
        val dist = hypot(x - ringX, y - ringY)
        ringHot = if (dist < dp(RING_DEAD)) -1 else {
            var best = -1
            var bestD = Float.MAX_VALUE
            for (i in ringOps.indices) {
                slotCenter(i, slot)
                val d = hypot(x - slot[0], y - slot[1])
                if (d < bestD) { bestD = d; best = i }
            }
            best
        }
        // Reaching an action that takes an amount starts it; the rest of the drag sets the amount.
        val hot = ringOps.getOrNull(ringHot)
        if (hot != null && hot != BuilderCore.OP_MERGE && hot != BuilderCore.OP_DELETE) {
            slotCenter(ringHot, slot)
            if (hypot(x - slot[0], y - slot[1]) < dp(Ui.ITEM / 2f)) {
                op = hot
                opX = x
                opY = y
                segments = 1
                val sel = BuilderCore.selectionScreen(w, h)
                opSize = if (sel[2] > dp(8f)) sel[2] else dp(100f)
                BuilderCore.begin()
                mode = Mode.OP
                applyOp(x, y, snap)
            }
        }
        changed()
    }

    private fun applyOp(x: Float, y: Float, snap: Boolean) {
        val dx = x - opX
        val dy = y - opY
        when (op) {
            BuilderCore.OP_EXTRUDE -> BuilderCore.extrude(dx, dy, w, h, snap)
            BuilderCore.OP_INSET -> BuilderCore.inset(hypot(dx, dy), opSize, snap)
            BuilderCore.OP_BEVEL -> BuilderCore.bevel(hypot(dx, dy), segments, w, h, snap)
            BuilderCore.OP_LOOP_CUT -> if (loopEdge.size == 2) BuilderCore.loopCut(loopEdge[0], loopEdge[1], x, y, w, h, snap)
        }
    }

    // ------------------------------------------------------------------ twist and pinch

    private fun angleOf(e: MotionEvent): Float {
        val a = e.findPointerIndex(twistIds[0]).coerceAtLeast(0)
        val b = e.findPointerIndex(twistIds[1]).coerceAtLeast(min(1, e.pointerCount - 1))
        return atan2(e.getY(b) - e.getY(a), e.getX(b) - e.getX(a))
    }

    private fun spanOf(e: MotionEvent): Float {
        val a = e.findPointerIndex(twistIds[0]).coerceAtLeast(0)
        val b = e.findPointerIndex(twistIds[1]).coerceAtLeast(min(1, e.pointerCount - 1))
        return hypot(e.getX(b) - e.getX(a), e.getY(b) - e.getY(a))
    }

    private fun twistMove(e: MotionEvent) {
        if (e.findPointerIndex(twistIds[0]) < 0 || e.findPointerIndex(twistIds[1]) < 0) return
        var turn = angleOf(e) - twistAngle
        while (turn > PI) turn -= (2 * PI).toFloat()
        while (turn < -PI) turn += (2 * PI).toFloat()
        BuilderCore.twist(turn, spanOf(e) / twistSpan, snapFingers > 0)
        changed()
    }

    // ------------------------------------------------------------------ keyboard

    override fun onHover(x: Float, y: Float) {
        hoverX = x
        hoverY = y
        if (keyEdit != null) keyUpdate()
    }

    override fun onKey(keyCode: Int, e: KeyEvent): Boolean {
        keyEdit?.let { edit ->
            when (keyCode) {
                KeyEvent.KEYCODE_X, KeyEvent.KEYCODE_Y, KeyEvent.KEYCODE_Z -> {
                    val axis = keyCode - KeyEvent.KEYCODE_X
                    keyAxis = if (keyAxis == axis) -1 else axis
                    keyUpdate()
                    return true
                }
                KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_SPACE -> {
                    BuilderCore.end(); keyEdit = null; changed(); return true
                }
                KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD -> if (edit == KeyEdit.BEVEL) {
                    segments = min(8, segments + 1); keyUpdate(); return true
                }
                KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> if (edit == KeyEdit.BEVEL) {
                    segments = max(1, segments - 1); keyUpdate(); return true
                }
            }
            return false
        }
        val ctrl = e.isCtrlPressed
        val has = BuilderCore.hasSelection()
        val part = BuilderCore.part()
        when (keyCode) {
            KeyEvent.KEYCODE_TAB -> { cyclePart(if (e.isShiftPressed) -1 else 1); return true }
            KeyEvent.KEYCODE_A -> if (e.isShiftPressed) {
                if (popupOpen) closePopup() else openPopup()
                return true
            }
            KeyEvent.KEYCODE_G -> if (has && !ctrl) { startKey(KeyEdit.MOVE); return true }
            KeyEvent.KEYCODE_R -> when {
                ctrl -> {
                    loopEdge = BuilderCore.edgeAt(hoverX, hoverY, w, h, touchRadius)
                    if (loopEdge.size == 2) { startKey(KeyEdit.LOOP_CUT); return true }
                }
                has -> { startKey(KeyEdit.ROTATE); return true }
            }
            KeyEvent.KEYCODE_S -> if (has && !ctrl) { startKey(KeyEdit.SCALE); return true }
            KeyEvent.KEYCODE_E -> if (has && (part == BuilderCore.FACE || part == BuilderCore.EDGE)) {
                startKey(KeyEdit.EXTRUDE); return true
            }
            KeyEvent.KEYCODE_I -> if (has && part == BuilderCore.FACE) { startKey(KeyEdit.INSET); return true }
            KeyEvent.KEYCODE_B -> if (ctrl && has && part != BuilderCore.OBJECT) {
                segments = 1
                startKey(KeyEdit.BEVEL); return true
            }
            KeyEvent.KEYCODE_M -> if (has && (part == BuilderCore.EDGE || part == BuilderCore.POINT)) {
                BuilderCore.merge(); changed(); return true
            }
            KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL -> if (has) {
                BuilderCore.delete(); changed(); return true
            }
        }
        return false
    }

    private fun startKey(edit: KeyEdit) {
        finishEdits()
        keyEdit = edit
        keyAxis = -1
        keyStartX = hoverX
        keyStartY = hoverY
        val sel = BuilderCore.selectionScreen(w, h)
        keyCenterX = sel[0]
        keyCenterY = sel[1]
        opSize = if (sel[2] > dp(8f)) sel[2] else dp(100f)
        BuilderCore.begin()
        keyUpdate()
    }

    private fun keyUpdate() {
        val dx = hoverX - keyStartX
        val dy = hoverY - keyStartY
        when (keyEdit) {
            KeyEdit.MOVE -> BuilderCore.moveAxis(dx, dy, w, h, keyAxis, false)
            KeyEdit.ROTATE -> {
                val a0 = atan2(keyStartY - keyCenterY, keyStartX - keyCenterX)
                val a1 = atan2(hoverY - keyCenterY, hoverX - keyCenterX)
                BuilderCore.rotateAxis(keyAxis, a1 - a0)
            }
            KeyEdit.SCALE -> {
                val d0 = hypot(keyStartX - keyCenterX, keyStartY - keyCenterY).coerceAtLeast(1f)
                BuilderCore.scaleAxis(keyAxis, hypot(hoverX - keyCenterX, hoverY - keyCenterY) / d0)
            }
            KeyEdit.EXTRUDE -> BuilderCore.extrude(dx, dy, w, h, false)
            KeyEdit.INSET -> BuilderCore.inset(hypot(dx, dy), opSize, false)
            KeyEdit.BEVEL -> BuilderCore.bevel(hypot(dx, dy), segments, w, h, false)
            KeyEdit.LOOP_CUT -> BuilderCore.loopCut(loopEdge[0], loopEdge[1], hoverX, hoverY, w, h, false)
            null -> Unit
        }
        changed()
    }

    /** While a key edit runs, a left click keeps it and a right click puts things back. */
    private fun keyPointer(e: MotionEvent): Boolean {
        if (e.actionMasked != MotionEvent.ACTION_DOWN) return true
        if (e.buttonState and MotionEvent.BUTTON_SECONDARY != 0) BuilderCore.cancel() else BuilderCore.end()
        keyEdit = null
        mode = Mode.DONE
        changed()
        return true
    }

    override fun onCancel(): Boolean {
        if (keyEdit != null) {
            BuilderCore.cancel()
            keyEdit = null
            changed()
            return true
        }
        if (popupOpen) { closePopup(); return true }
        if (mode != Mode.IDLE) { abandon(); return true }
        if (BuilderCore.hasSelection()) { BuilderCore.clear(); changed(); return true }
        return false
    }

    // ------------------------------------------------------------------ layer: ring, axis guide, shape popup

    /** Drawn above the HUD: the hold ring, the axis guide while moving, and the plus button's popup. */
    @SuppressLint("ViewConstructor")
    inner class Layer(context: Context) : View(context) {
        private val panelFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.BLACK; style = Paint.Style.FILL }
        private val panelLine = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
        private val itemFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.FILL }
        private val guide = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
        private val r = RectF()

        // Popup tiles, three across: box, plane, cylinder / sphere, cone, mirror.
        private val tiles = listOf(Icon.BOX, Icon.PLANE, Icon.CYLINDER, Icon.SPHERE, Icon.CONE, Icon.MIRROR)
        private var pressedTile = -1
        private var dragging = false
        private var dragCenterX = 0f
        private var dragCenterY = 0f
        private var dragStart = 1f

        private fun popupRect(): RectF? {
            val anchor = hud.toolButtonPanel() ?: return null
            val pw = dp(Ui.PAD * 2 + Ui.ITEM * 3)
            val ph = dp(Ui.PAD * 2 + Ui.ITEM * 2)
            val bottom = anchor.top - dp(Ui.MARGIN)
            return RectF(anchor.right - pw, bottom - ph, anchor.right, bottom)
        }

        private fun tileRect(p: RectF, i: Int, out: RectF) {
            val l = p.left + dp(Ui.PAD) + dp(Ui.ITEM) * (i % 3)
            val t = p.top + dp(Ui.PAD) + dp(Ui.ITEM) * (i / 3)
            out.set(l, t, l + dp(Ui.ITEM), t + dp(Ui.ITEM))
        }

        private fun tileAt(x: Float, y: Float): Int {
            val p = popupRect() ?: return -1
            if (!p.contains(x, y)) return -1
            for (i in tiles.indices) {
                tileRect(p, i, r)
                if (r.contains(x, y)) return i
            }
            return -1
        }

        override fun onDraw(c: Canvas) {
            if (keyEdit != null || mode == Mode.MOVING) {
                val g = BuilderCore.guide(w, h)
                if (g.size == 4) {
                    guide.strokeWidth = dp(1f)
                    c.drawLine(g[0], g[1], g[2], g[3], guide)
                }
            }
            if (mode == Mode.RING) drawRing(c)
            if (popupOpen) drawPopup(c)
        }

        private fun panel(c: Canvas, rect: RectF) {
            val rad = dp(Ui.RADIUS)
            c.drawRoundRect(rect, rad, rad, panelFill)
            val half = dp(Ui.STROKE) / 2f
            panelLine.strokeWidth = dp(Ui.STROKE)
            r.set(rect.left + half, rect.top + half, rect.right - half, rect.bottom - half)
            c.drawRoundRect(r, rad - half, rad - half, panelLine)
        }

        private fun item(c: Canvas, rect: RectF, icon: Icon, on: Boolean) {
            if (on) c.drawRoundRect(rect, dp(Ui.INNER), dp(Ui.INNER), itemFill)
            Icons.draw(c, icon, rect, if (on) Ui.BLACK else Ui.WHITE)
        }

        private fun drawRing(c: Canvas) {
            val tile = RectF()
            for (i in ringOps.indices) {
                slotCenter(i, slot)
                val half = dp(Ui.PANEL) / 2f
                tile.set(slot[0] - half, slot[1] - half, slot[0] + half, slot[1] + half)
                panel(c, tile)
                val inner = RectF(tile.left + dp(Ui.PAD), tile.top + dp(Ui.PAD), tile.right - dp(Ui.PAD), tile.bottom - dp(Ui.PAD))
                item(c, inner, RING_ICONS[ringOps[i]], i == ringHot)
            }
            // The middle: lift here to cancel.
            panelLine.strokeWidth = dp(Ui.STROKE)
            c.drawCircle(ringX, ringY, dp(RING_DEAD) * 0.6f, panelFill)
            c.drawCircle(ringX, ringY, dp(RING_DEAD) * 0.6f, panelLine)
        }

        private fun drawPopup(c: Canvas) {
            val p = popupRect() ?: return
            panel(c, p)
            val t = RectF()
            for (i in tiles.indices) {
                tileRect(p, i, t)
                val on = i == pressedTile || (tiles[i] == Icon.MIRROR && BuilderCore.mirror())
                item(c, t, tiles[i], on)
            }
        }

        @SuppressLint("ClickableViewAccessibility")
        override fun onTouchEvent(e: MotionEvent): Boolean {
            if (!popupOpen && !dragging) return false
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    if (state.tool != Tool.MODEL) { closePopup(); return false }
                    // The plus button itself closes the popup through the HUD below.
                    if (hud.toolButtonPanel()?.contains(e.x, e.y) == true) return false
                    pressedTile = tileAt(e.x, e.y)
                    if (pressedTile < 0) {
                        closePopup()
                        return true  // a tap outside only closes, so it never selects or orbits by accident
                    }
                    invalidate()
                }
                MotionEvent.ACTION_MOVE -> {
                    val i = pressedTile
                    if (i in 0..4 && !dragging && popupRect()?.contains(e.x, e.y) == false) {
                        // Dragged out onto the model: add the shape, and size it by how far the finger goes.
                        closePopup()
                        BuilderCore.add(i)
                        updateButtons()
                        val sel = BuilderCore.selectionScreen(w, h)
                        dragCenterX = sel[0]
                        dragCenterY = sel[1]
                        dragStart = hypot(e.x - dragCenterX, e.y - dragCenterY).coerceAtLeast(dp(24f))
                        BuilderCore.begin()
                        dragging = true
                        changed()
                    } else if (dragging) {
                        val s = hypot(e.x - dragCenterX, e.y - dragCenterY) / dragStart
                        BuilderCore.scaleAxis(-1, s.coerceAtLeast(0.02f))
                        changed()
                    }
                }
                MotionEvent.ACTION_UP -> {
                    if (dragging) {
                        BuilderCore.end()
                    } else if (pressedTile >= 0 && tileAt(e.x, e.y) == pressedTile) {
                        if (tiles[pressedTile] == Icon.MIRROR) {
                            BuilderCore.setMirror(!BuilderCore.mirror())
                        } else {
                            BuilderCore.add(pressedTile)
                            updateButtons()
                            closePopup()
                        }
                    }
                    pressedTile = -1
                    dragging = false
                    changed()
                }
                MotionEvent.ACTION_CANCEL -> {
                    if (dragging) BuilderCore.cancel()
                    pressedTile = -1
                    dragging = false
                    changed()
                }
            }
            return true
        }
    }

    private companion object {
        const val HOLD_MS = 400L
        const val DOUBLE_TAP_MS = 300L
        const val SLOP = 8f          // dp a finger may wander before a tap becomes a drag
        const val RING_RADIUS = 76f  // dp from the finger to each action
        const val RING_DEAD = 32f    // dp around the middle where lifting cancels
        val RING_ICONS = arrayOf(Icon.EXTRUDE, Icon.INSET, Icon.BEVEL, Icon.LOOP_CUT, Icon.MERGE, Icon.DELETE)
    }
}
