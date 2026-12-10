package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * The Builder (the Model slot in the dock): makes new meshes and models them by touch, mouse and keyboard.
 *
 * Touch: tap a part to select it, tap more to add, tap a selected part to drop it, tap empty space to clear,
 * double tap for a loop. One finger on the selection moves it (locking to an axis when the drag runs along
 * one); anywhere else it orbits. Two fingers on the selection twist and pinch it. A held second finger snaps.
 * Press and hold the selection for the action ring, slide onto an action and keep dragging to set its amount.
 * The selection carries a thin gizmo: drag an axis handle to move, rotate or scale along it, or its middle
 * to move freely (move, rotate) or scale evenly.
 *
 * Bottom right: the part button (object, face, edge, point), the tools button and the plus button. The tools
 * popup holds the gizmo's mode, select all and linked, and every action for the selection. An action that takes
 * an amount waits on the tools button for the next drag anywhere (or can be dragged straight out of the popup).
 *
 * Keyboard follows Blender (number keys stay with the dock): Tab cycles parts; G R S (then X Y Z) move, rotate, scale;
 * E extrude, I inset, Ctrl+B bevel, Ctrl+R loop cut, W subdivide, Shift+W smooth, Shift+D duplicate, F fill,
 * Ctrl+E bridge, J connect, Alt+N flip, Ctrl+J join, P separate, M merge, X or Delete delete, A all, Alt+A none,
 * Ctrl+I invert, L or Ctrl+L linked, Shift+A add.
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

    private enum class Mode { IDLE, PENDING, MOVING, RING, OP, TWIST, GIZMO, DONE }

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
    private enum class KeyEdit { MOVE, ROTATE, SCALE, EXTRUDE, INSET, BEVEL, LOOP_CUT, SUBDIVIDE, SMOOTH }
    private var keyEdit: KeyEdit? = null
    private var keyAxis = -1
    private var hoverX = 0f
    private var hoverY = 0f
    private var keyStartX = 0f
    private var keyStartY = 0f
    private var keyCenterX = 0f
    private var keyCenterY = 0f

    // Popups above the bottom right buttons.
    private enum class Popup { NONE, SHAPES, TOOLS }
    private var popup = Popup.NONE
    private val popupOpen get() = popup != Popup.NONE

    // The gizmo on the selection.
    private enum class Gizmo { MOVE, ROTATE, SCALE }
    private var gizmoMode = Gizmo.MOVE
    private var gizmoAxis = -1          // 0..2, or -1 for its middle (or the view ring when rotating)
    private var gizmoX = 0f             // the pivot on screen when the drag began
    private var gizmoY = 0f
    private var gizmoDirX = 0f          // the dragged axis on screen, per pixel of gizmo length
    private var gizmoDirY = 0f
    private var gizmoStart = 1f

    // An action picked in the tools popup, waiting for the next drag. ARM_MOVE moves (after a duplicate).
    private var armed = -1
    private var usingArmed = false

    init {
        BuilderCore.setup()
        updateButtons()
        viewport.onRequestRender = { if (state.tool == Tool.MODEL) layer.postInvalidate() }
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
                ToolButton(
                    armedIcon(),
                    onTap = {
                        when {
                            armed >= 0 -> disarm()
                            popup == Popup.TOOLS -> closePopup()
                            else -> openPopup(Popup.TOOLS)
                        }
                    },
                    isOn = { popup == Popup.TOOLS || armed >= 0 },
                ),
                ToolButton(
                    Icon.PLUS,
                    onTap = { if (popup == Popup.SHAPES) closePopup() else openPopup(Popup.SHAPES) },
                    isOn = { popup == Popup.SHAPES },
                ),
            ),
        )
    }

    private fun armedIcon() = when (armed) {
        -1 -> Icon.TOOLS
        ARM_MOVE -> Icon.MOVE
        else -> OP_ICONS[armed]
    }

    private fun arm(op: Int) {
        armed = op
        updateButtons()
        changed()
    }

    private fun disarm() {
        if (armed < 0) return
        armed = -1
        updateButtons()
        changed()
    }

    /** Runs a one-step action, or for one that takes an amount, waits for the next drag. */
    private fun pick(op: Int) {
        finishEdits()
        when {
            BuilderCore.takesAmount(op) -> arm(op)
            op == BuilderCore.OP_DUPLICATE -> { BuilderCore.run(op); arm(ARM_MOVE) }
            else -> { BuilderCore.run(op); updateButtons() }
        }
        changed()
    }

    /** Object, face, edge, point, and around again. */
    private fun cyclePart(step: Int) {
        finishEdits()
        // Object, then face, edge and point: the order the part button shows them.
        setPart(Math.floorMod(BuilderCore.part() + step, 4))
    }

    private fun setPart(part: Int) {
        finishEdits()
        armed = -1
        BuilderCore.setPart(part)
        updateButtons()
        changed()
    }

    private fun openPopup(which: Popup) {
        finishEdits()
        armed = -1
        popup = which
        updateButtons()
        hud.dockHidden = true
        hud.invalidate()
        layer.invalidate()
    }

    private fun closePopup() {
        if (!popupOpen) return
        popup = Popup.NONE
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
        val reach = ringRadius() + dp(Ui.ITEM / 2f + Ui.MARGIN)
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
                if (armed >= 0) return startArmed(e)
                if (gizmoHit(e.x, e.y)) {
                    BuilderCore.begin()
                    mode = Mode.GIZMO
                    changed()
                    return true
                }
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
                    Mode.GIZMO -> gizmoMove(x, y, snap(e))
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
            if (op == BuilderCore.OP_BEVEL || op == BuilderCore.OP_SUBDIVIDE) {
                // Each tap of a second finger adds a bevel segment (up to eight) or a subdivide level (up to four).
                val most = if (op == BuilderCore.OP_BEVEL) 8 else 4
                segments = if (segments >= most) 1 else segments + 1
                applyOp(lastX, lastY, false)
                changed()
            } else {
                snapFingers++
            }
            true
        }
        Mode.MOVING, Mode.TWIST, Mode.GIZMO -> { snapFingers++; true }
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
            Mode.MOVING, Mode.OP, Mode.TWIST, Mode.GIZMO -> BuilderCore.end()
            Mode.RING -> ringOps.getOrNull(ringHot)?.let { if (!BuilderCore.takesAmount(it)) pick(it) }
            else -> Unit
        }
        ringHot = -1
        if (usingArmed) { usingArmed = false; disarm() }  // an armed action is used once
        changed()
    }

    /** The first press after picking an action: it starts there, and the drag sets its amount. */
    private fun startArmed(e: MotionEvent): Boolean {
        if (!BuilderCore.hasSelection()) { disarm(); return false }
        usingArmed = true
        downX = e.x; downY = e.y; lastX = e.x; lastY = e.y
        primaryId = e.getPointerId(0)
        snapFingers = 0
        when (armed) {
            ARM_MOVE -> { BuilderCore.begin(); mode = Mode.MOVING }
            BuilderCore.OP_LOOP_CUT -> {
                loopEdge = BuilderCore.edgeAt(e.x, e.y, w, h, touchRadius)
                if (loopEdge.size != 2) { usingArmed = false; return false }  // not on an edge: the finger orbits and the cut keeps waiting
                startOp(armed, e.x, e.y, false)
            }
            else -> startOp(armed, e.x, e.y, false)
        }
        changed()
        return true
    }

    /** A cancel from the system, a right click, or a second finger the camera took: puts everything back. */
    private fun abandon() {
        layer.removeCallbacks(holdCheck)
        if (mode == Mode.MOVING || mode == Mode.OP || mode == Mode.TWIST || mode == Mode.GIZMO) BuilderCore.cancel()
        usingArmed = false  // the camera took the press: the action keeps waiting
        mode = Mode.IDLE
        ringHot = -1
        changed()
    }

    private fun finishEdits() {
        if (keyEdit != null) { BuilderCore.end(); keyEdit = null }
        if (mode == Mode.MOVING || mode == Mode.OP || mode == Mode.TWIST || mode == Mode.GIZMO) BuilderCore.end()
        mode = Mode.IDLE
    }

    // ------------------------------------------------------------------ gizmo

    private fun gizmoShown() = BuilderCore.hasSelection() && !popupOpen && keyEdit == null && armed < 0 &&
        (mode == Mode.IDLE || mode == Mode.PENDING || mode == Mode.GIZMO || mode == Mode.DONE)

    private fun gizmoLength() = dp(GIZMO_LENGTH)

    /** Is x, y on a handle? If so remembers which, for [gizmoMove]. */
    private fun gizmoHit(x: Float, y: Float): Boolean {
        if (!gizmoShown()) return false
        val g = BuilderCore.gizmo(w, h, gizmoLength())
        if (g.size < 11) return false
        val cx = g[0]
        val cy = g[1]
        var best = dp(GIZMO_GRAB)
        var axis = -2
        if (gizmoMode == Gizmo.ROTATE) {
            for (k in 0..2) {
                val ring = BuilderCore.ring(k, w, h, gizmoLength(), RING_POINTS)
                val d = polylineDistance(ring, x, y)
                if (d < best) { best = d; axis = k }
            }
            val view = abs(hypot(x - cx, y - cy) - gizmoLength() - dp(GIZMO_VIEW_RING))
            if (axis == -2 && view < best) axis = -1
        } else {
            for (k in 0..2) {
                val ex = g[2 + k * 3]
                val ey = g[3 + k * 3]
                if (hypot(ex - cx, ey - cy) < dp(GIZMO_MIN)) continue  // pointing at the viewer: no room to drag
                val d = hypot(x - ex, y - ey)
                if (d < best) { best = d; axis = k }
            }
            if (hypot(x - cx, y - cy) < min(best, dp(GIZMO_GRAB))) axis = -1
        }
        if (axis == -2) return false
        gizmoAxis = axis
        gizmoX = cx
        gizmoY = cy
        downX = x; downY = y; lastX = x; lastY = y
        snapFingers = 0
        if (axis >= 0) {
            gizmoDirX = (g[2 + axis * 3] - cx) / gizmoLength()
            gizmoDirY = (g[3 + axis * 3] - cy) / gizmoLength()
        }
        gizmoStart = if (axis >= 0) ((x - cx) * gizmoDirX + (y - cy) * gizmoDirY).let { if (abs(it) < 1f) 1f else it } else 1f
        return true
    }

    private fun gizmoMove(x: Float, y: Float, snap: Boolean) {
        val dx = x - downX
        val dy = y - downY
        when (gizmoMode) {
            Gizmo.MOVE -> if (gizmoAxis >= 0) BuilderCore.moveAxis(dx, dy, w, h, gizmoAxis, snap)
                else BuilderCore.drag(dx, dy, w, h, snap)
            Gizmo.SCALE -> {
                var s = if (gizmoAxis >= 0) ((x - gizmoX) * gizmoDirX + (y - gizmoY) * gizmoDirY) / gizmoStart
                    else 2f.pow((dx - dy) / dp(GIZMO_LENGTH * 2))
                if (snap) s = (s * 10f).roundToInt() / 10f
                BuilderCore.scaleAxis(gizmoAxis, if (abs(s) < 0.01f) 0.01f else s)
            }
            Gizmo.ROTATE -> {
                var a = atan2(y - gizmoY, x - gizmoX) - atan2(downY - gizmoY, downX - gizmoX)
                while (a > PI) a -= (2 * PI).toFloat()
                while (a < -PI) a += (2 * PI).toFloat()
                if (snap) a = ((a / SNAP_ANGLE).roundToInt() * SNAP_ANGLE)
                BuilderCore.rotateAxis(gizmoAxis, a)
            }
        }
        changed()
    }

    private fun polylineDistance(p: FloatArray, x: Float, y: Float): Float {
        var best = Float.MAX_VALUE
        val n = p.size / 2
        for (i in 0 until n) {
            val ax = p[i * 2]; val ay = p[i * 2 + 1]
            val bx = p[(i + 1) % n * 2]; val by = p[(i + 1) % n * 2 + 1]
            val ex = bx - ax; val ey = by - ay
            val l = ex * ex + ey * ey
            val t = if (l > 0f) (((x - ax) * ex + (y - ay) * ey) / l).coerceIn(0f, 1f) else 0f
            best = min(best, hypot(x - (ax + ex * t), y - (ay + ey * t)))
        }
        return best
    }

    // ------------------------------------------------------------------ hold ring

    /** Far enough out that the actions' tiles never touch, however many there are. */
    private fun ringRadius() = max(dp(RING_RADIUS), dp(Ui.PANEL + 4f) * ringOps.size / (2 * PI).toFloat())

    private fun slotCenter(i: Int, out: FloatArray) {
        val a = -PI / 2 + 2 * PI * i / ringOps.size
        out[0] = ringX + ringRadius() * cos(a).toFloat()
        out[1] = ringY + ringRadius() * sin(a).toFloat()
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
        if (hot != null && BuilderCore.takesAmount(hot)) {
            slotCenter(ringHot, slot)
            if (hypot(x - slot[0], y - slot[1]) < dp(Ui.ITEM / 2f)) startOp(hot, x, y, snap)
        }
        changed()
    }

    private fun startOp(which: Int, x: Float, y: Float, snap: Boolean) {
        op = which
        opX = x
        opY = y
        segments = 1
        val sel = BuilderCore.selectionScreen(w, h)
        opSize = if (sel[2] > dp(8f)) sel[2] else dp(100f)
        BuilderCore.begin()
        mode = Mode.OP
        applyOp(x, y, snap)
    }

    private fun applyOp(x: Float, y: Float, snap: Boolean) {
        val dx = x - opX
        val dy = y - opY
        when (op) {
            BuilderCore.OP_EXTRUDE -> BuilderCore.extrude(dx, dy, w, h, snap)
            BuilderCore.OP_INSET -> BuilderCore.inset(hypot(dx, dy), opSize, snap)
            BuilderCore.OP_BEVEL -> BuilderCore.bevel(hypot(dx, dy), segments, w, h, snap)
            BuilderCore.OP_LOOP_CUT -> if (loopEdge.size == 2) BuilderCore.loopCut(loopEdge[0], loopEdge[1], x, y, w, h, snap)
            BuilderCore.OP_SUBDIVIDE -> BuilderCore.subdivide(hypot(dx, dy), opSize, segments, snap)
            BuilderCore.OP_SMOOTH -> BuilderCore.smooth(hypot(dx, dy), opSize, snap)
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
                KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_NUMPAD_ADD -> if (edit == KeyEdit.BEVEL || edit == KeyEdit.SUBDIVIDE) {
                    segments = min(if (edit == KeyEdit.BEVEL) 8 else 4, segments + 1); keyUpdate(); return true
                }
                KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT -> if (edit == KeyEdit.BEVEL || edit == KeyEdit.SUBDIVIDE) {
                    segments = max(1, segments - 1); keyUpdate(); return true
                }
            }
            return false
        }
        val ctrl = e.isCtrlPressed
        val shift = e.isShiftPressed
        val alt = e.isAltPressed
        val has = BuilderCore.hasSelection()
        val part = BuilderCore.part()
        val ops = if (has) BuilderCore.ops() else IntArray(0)
        fun can(op: Int) = op in ops
        fun runKey(op: Int): Boolean {
            if (!can(op)) return false
            pick(op)
            if (armed == ARM_MOVE) { armed = -1; updateButtons(); startKey(KeyEdit.MOVE) }
            return true
        }
        when (keyCode) {
            KeyEvent.KEYCODE_TAB -> { cyclePart(if (shift) -1 else 1); return true }
            KeyEvent.KEYCODE_A -> {
                when {
                    shift -> if (popup == Popup.SHAPES) closePopup() else openPopup(Popup.SHAPES)
                    alt -> BuilderCore.clear()
                    else -> BuilderCore.select(BuilderCore.SELECT_ALL)
                }
                changed(); return true
            }
            KeyEvent.KEYCODE_I -> when {
                ctrl -> { BuilderCore.select(BuilderCore.SELECT_INVERT); changed(); return true }
                has && part == BuilderCore.FACE -> { startKey(KeyEdit.INSET); return true }
            }
            KeyEvent.KEYCODE_L -> if (has) { BuilderCore.select(BuilderCore.SELECT_LINKED); changed(); return true }
            KeyEvent.KEYCODE_G -> if (has && !ctrl) { startKey(KeyEdit.MOVE); return true }
            KeyEvent.KEYCODE_R -> when {
                ctrl -> {
                    loopEdge = BuilderCore.edgeAt(hoverX, hoverY, w, h, touchRadius)
                    if (loopEdge.size == 2) { startKey(KeyEdit.LOOP_CUT); return true }
                }
                has -> { startKey(KeyEdit.ROTATE); return true }
            }
            KeyEvent.KEYCODE_S -> if (has && !ctrl) { startKey(KeyEdit.SCALE); return true }
            KeyEvent.KEYCODE_E -> when {
                ctrl -> if (runKey(BuilderCore.OP_BRIDGE)) return true
                has && (part == BuilderCore.FACE || part == BuilderCore.EDGE) -> { startKey(KeyEdit.EXTRUDE); return true }
            }
            KeyEvent.KEYCODE_B -> if (ctrl && has && part != BuilderCore.OBJECT) {
                segments = 1
                startKey(KeyEdit.BEVEL); return true
            }
            KeyEvent.KEYCODE_W -> when {
                shift && can(BuilderCore.OP_SMOOTH) -> { startKey(KeyEdit.SMOOTH); return true }
                !shift && can(BuilderCore.OP_SUBDIVIDE) -> { segments = 1; startKey(KeyEdit.SUBDIVIDE); return true }
            }
            KeyEvent.KEYCODE_D -> if (shift && runKey(BuilderCore.OP_DUPLICATE)) return true
            KeyEvent.KEYCODE_F -> if (runKey(BuilderCore.OP_FILL)) return true
            KeyEvent.KEYCODE_J -> if (if (ctrl) runKey(BuilderCore.OP_JOIN) else runKey(BuilderCore.OP_CONNECT)) return true
            KeyEvent.KEYCODE_N -> if (alt && runKey(BuilderCore.OP_FLIP)) return true
            KeyEvent.KEYCODE_P -> if (runKey(BuilderCore.OP_SEPARATE)) return true
            KeyEvent.KEYCODE_M -> if (runKey(BuilderCore.OP_MERGE)) return true
            KeyEvent.KEYCODE_X, KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_FORWARD_DEL -> if (runKey(BuilderCore.OP_DELETE)) return true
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
            KeyEdit.SUBDIVIDE -> BuilderCore.subdivide(hypot(dx, dy), opSize, segments, false)
            KeyEdit.SMOOTH -> BuilderCore.smooth(hypot(dx, dy), opSize, false)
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
        if (armed >= 0) { disarm(); return true }
        if (mode != Mode.IDLE) { abandon(); return true }
        if (BuilderCore.hasSelection()) { BuilderCore.clear(); changed(); return true }
        return false
    }

    // ------------------------------------------------------------------ layer: gizmo, ring, axis guide, popups

    /** A tile in the tools popup. */
    private class ToolTile(val icon: Icon, val isOn: () -> Boolean = { false }, val run: () -> Unit, val op: Int = -1)

    private fun toolTiles(): List<ToolTile> {
        val out = ArrayList<ToolTile>()
        if (BuilderCore.hasSelection()) {
            out += ToolTile(Icon.MOVE, { gizmoMode == Gizmo.MOVE }, { gizmoMode = Gizmo.MOVE; closePopup() })
            out += ToolTile(Icon.ROTATE, { gizmoMode == Gizmo.ROTATE }, { gizmoMode = Gizmo.ROTATE; closePopup() })
            out += ToolTile(Icon.SCALE, { gizmoMode == Gizmo.SCALE }, { gizmoMode = Gizmo.SCALE; closePopup() })
        }
        if (BuilderCore.hasObjects()) out += ToolTile(Icon.SELECT_ALL, run = { BuilderCore.select(BuilderCore.SELECT_ALL); changed() })
        if (BuilderCore.hasSelection() && BuilderCore.part() != BuilderCore.OBJECT) {
            out += ToolTile(Icon.SELECT_LINKED, run = { BuilderCore.select(BuilderCore.SELECT_LINKED); changed() })
        }
        if (BuilderCore.hasSelection()) {
            for (op in BuilderCore.ops()) out += ToolTile(OP_ICONS[op], run = { closePopup(); pick(op) }, op = op)
        }
        return out
    }

    /** Drawn above the HUD: the gizmo, the hold ring, the axis guide while moving, and the popups. */
    @SuppressLint("ViewConstructor")
    inner class Layer(context: Context) : View(context) {
        private val panelFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.BLACK; style = Paint.Style.FILL }
        private val panelLine = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
        private val itemFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.FILL }
        private val guide = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
        private val halo = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Ui.BLACK; style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Ui.WHITE; style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND; strokeJoin = Paint.Join.ROUND
        }
        private val dotFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val gizmoPath = Path()
        private val r = RectF()

        // Shape popup tiles, three across: box, plane, cylinder / sphere, cone, mirror.
        private val shapes = listOf(Icon.BOX, Icon.PLANE, Icon.CYLINDER, Icon.SPHERE, Icon.CONE, Icon.MIRROR)
        private var tools: List<ToolTile> = emptyList()
        private var pressedTile = -1
        private var dragging = false    // a shape dragged out onto the model, being sized
        private var opDrag = false      // an action dragged out of the tools popup, being set
        private var dragCenterX = 0f
        private var dragCenterY = 0f
        private var dragStart = 1f

        private fun columns() = if (popup == Popup.TOOLS) 4 else 3
        private fun count() = if (popup == Popup.TOOLS) tools.size else shapes.size

        private fun popupRect(): RectF? {
            val anchor = hud.toolButtonPanel() ?: return null
            if (count() == 0) return null
            val cols = min(columns(), count())
            val rows = (count() + columns() - 1) / columns()
            val pw = dp(Ui.PAD * 2 + Ui.ITEM * cols)
            val ph = dp(Ui.PAD * 2 + Ui.ITEM * rows)
            val bottom = anchor.top - dp(Ui.MARGIN)
            return RectF(anchor.right - pw, bottom - ph, anchor.right, bottom)
        }

        private fun tileRect(p: RectF, i: Int, out: RectF) {
            val cols = min(columns(), count())
            val l = p.left + dp(Ui.PAD) + dp(Ui.ITEM) * (i % cols)
            val t = p.top + dp(Ui.PAD) + dp(Ui.ITEM) * (i / cols)
            out.set(l, t, l + dp(Ui.ITEM), t + dp(Ui.ITEM))
        }

        private fun tileAt(x: Float, y: Float): Int {
            val p = popupRect() ?: return -1
            if (!p.contains(x, y)) return -1
            for (i in 0 until count()) {
                tileRect(p, i, r)
                if (r.contains(x, y)) return i
            }
            return -1
        }

        override fun onDraw(c: Canvas) {
            if (state.tool != Tool.MODEL) return
            if (gizmoShown()) drawGizmo(c)
            if (keyEdit != null || mode == Mode.MOVING) {
                val g = BuilderCore.guide(w, h)
                if (g.size == 4) {
                    guide.strokeWidth = dp(1f)
                    c.drawLine(g[0], g[1], g[2], g[3], guide)
                }
            }
            if (mode == Mode.RING) drawRing(c)
            if (popupOpen) {
                if (popup == Popup.TOOLS) tools = toolTiles()
                drawPopup(c)
            }
        }

        // ---- gizmo: thin white lines with a black edge, so they read on light and dark surfaces alike

        private fun stroke(c: Canvas, path: Path, hot: Boolean) {
            halo.strokeWidth = dp(if (hot) 5f else 3.5f)
            line.strokeWidth = dp(if (hot) 2.5f else 1.5f)
            c.drawPath(path, halo)
            c.drawPath(path, line)
        }

        /** Handles toward the viewer are filled, those pointing away are hollow, so depth reads without color. */
        private fun handle(c: Canvas, x: Float, y: Float, square: Boolean, away: Boolean, hot: Boolean) {
            val rad = dp(if (hot) 6.5f else 5f)
            gizmoPath.reset()
            if (square) gizmoPath.addRect(x - rad, y - rad, x + rad, y + rad, Path.Direction.CW)
            else gizmoPath.addCircle(x, y, rad, Path.Direction.CW)
            dotFill.color = if (away) Ui.BLACK else Ui.WHITE
            c.drawPath(gizmoPath, dotFill)
            stroke(c, gizmoPath, hot)
        }

        private fun drawGizmo(c: Canvas) {
            val g = BuilderCore.gizmo(w, h, gizmoLength())
            if (g.size < 11) return
            val cx = g[0]
            val cy = g[1]
            val active = mode == Mode.GIZMO
            if (gizmoMode == Gizmo.ROTATE) {
                for (k in 0..2) {
                    val p = BuilderCore.ring(k, w, h, gizmoLength(), RING_POINTS)
                    if (p.size < 4) continue
                    gizmoPath.reset()
                    gizmoPath.moveTo(p[0], p[1])
                    for (i in 1 until p.size / 2) gizmoPath.lineTo(p[i * 2], p[i * 2 + 1])
                    gizmoPath.close()
                    stroke(c, gizmoPath, active && gizmoAxis == k)
                }
                gizmoPath.reset()
                gizmoPath.addCircle(cx, cy, gizmoLength() + dp(GIZMO_VIEW_RING), Path.Direction.CW)
                stroke(c, gizmoPath, active && gizmoAxis == -1)
                handle(c, cx, cy, square = false, away = false, hot = false)
                return
            }
            for (k in 0..2) {
                val ex = g[2 + k * 3]
                val ey = g[3 + k * 3]
                if (hypot(ex - cx, ey - cy) < dp(GIZMO_MIN)) continue
                gizmoPath.reset()
                gizmoPath.moveTo(cx, cy)
                gizmoPath.lineTo(ex, ey)
                val hot = active && gizmoAxis == k
                stroke(c, gizmoPath, hot)
                handle(c, ex, ey, square = gizmoMode == Gizmo.SCALE, away = g[4 + k * 3] > 0.5f, hot = hot)
            }
            // The middle: a ring, free move or even scale.
            gizmoPath.reset()
            gizmoPath.addCircle(cx, cy, dp(7f), Path.Direction.CW)
            stroke(c, gizmoPath, active && gizmoAxis == -1)
        }

        // ---- ring and popups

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
                item(c, inner, OP_ICONS[ringOps[i]], i == ringHot)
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
            for (i in 0 until count()) {
                tileRect(p, i, t)
                if (popup == Popup.TOOLS) {
                    val tile = tools[i]
                    item(c, t, tile.icon, i == pressedTile || tile.isOn())
                } else {
                    val on = i == pressedTile || (shapes[i] == Icon.MIRROR && BuilderCore.mirror())
                    item(c, t, shapes[i], on)
                }
            }
        }

        @SuppressLint("ClickableViewAccessibility")
        override fun onTouchEvent(e: MotionEvent): Boolean {
            if (!popupOpen && !dragging && !opDrag) return false
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    if (state.tool != Tool.MODEL) { closePopup(); return false }
                    // The bottom right buttons open and close the popups through the HUD below.
                    if (hud.toolButtonPanel()?.contains(e.x, e.y) == true) return false
                    if (popup == Popup.TOOLS) tools = toolTiles()
                    pressedTile = tileAt(e.x, e.y)
                    if (pressedTile < 0) {
                        closePopup()
                        return true  // a tap outside only closes, so it never selects or orbits by accident
                    }
                    invalidate()
                }
                MotionEvent.ACTION_MOVE -> {
                    val i = pressedTile
                    val outside = popupRect()?.contains(e.x, e.y) == false
                    if (opDrag) {
                        applyOp(e.x, e.y, false)
                        changed()
                    } else if (dragging) {
                        val s = hypot(e.x - dragCenterX, e.y - dragCenterY) / dragStart
                        BuilderCore.scaleAxis(-1, s.coerceAtLeast(0.02f))
                        changed()
                    } else if (outside && popup == Popup.TOOLS && i >= 0) {
                        // An action dragged out onto the model starts there; the rest of the drag sets its amount.
                        val op = tools.getOrNull(i)?.op ?: -1
                        if (op >= 0 && BuilderCore.takesAmount(op) && op != BuilderCore.OP_LOOP_CUT) {
                            closePopup()
                            startOp(op, e.x, e.y, false)
                            opDrag = true
                            changed()
                        }
                    } else if (outside && popup == Popup.SHAPES && i in 0..4) {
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
                    }
                }
                MotionEvent.ACTION_UP -> {
                    if (dragging || opDrag) {
                        BuilderCore.end()
                        mode = Mode.IDLE
                    } else if (pressedTile >= 0 && tileAt(e.x, e.y) == pressedTile) {
                        if (popup == Popup.TOOLS) {
                            tools.getOrNull(pressedTile)?.run?.invoke()
                        } else if (shapes[pressedTile] == Icon.MIRROR) {
                            BuilderCore.setMirror(!BuilderCore.mirror())
                        } else {
                            BuilderCore.add(pressedTile)
                            updateButtons()
                            closePopup()
                        }
                    }
                    pressedTile = -1
                    dragging = false
                    opDrag = false
                    changed()
                }
                MotionEvent.ACTION_CANCEL -> {
                    if (dragging || opDrag) BuilderCore.cancel()
                    mode = Mode.IDLE
                    pressedTile = -1
                    dragging = false
                    opDrag = false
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
        const val RING_RADIUS = 76f  // dp from the finger to each action, at least
        const val RING_DEAD = 32f    // dp around the middle where lifting cancels
        const val GIZMO_LENGTH = 64f // dp from the pivot to each axis handle
        const val GIZMO_GRAB = 22f   // dp a finger may be from a handle and still take it
        const val GIZMO_MIN = 12f    // dp an axis must reach on screen to be offered
        const val GIZMO_VIEW_RING = 14f  // dp outside the axis rings, the ring that turns around the view
        const val RING_POINTS = 40
        const val ARM_MOVE = 100
        const val SNAP_ANGLE = (PI / 12).toFloat()
        // By OP_ number.
        val OP_ICONS = arrayOf(
            Icon.EXTRUDE, Icon.INSET, Icon.BEVEL, Icon.LOOP_CUT, Icon.MERGE, Icon.DELETE,
            Icon.SUBDIVIDE, Icon.SMOOTH, Icon.DUPLICATE, Icon.FILL, Icon.BRIDGE, Icon.CONNECT, Icon.FLIP,
            Icon.JOIN, Icon.SEPARATE,
        )
    }
}
