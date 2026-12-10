package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.opengl.GLSurfaceView
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.PI
import kotlin.math.exp
import kotlin.math.hypot
import kotlin.math.pow
import kotlin.math.roundToInt

/**
 * The model view. Touch: the selected tool gets first say over one finger, otherwise one finger orbits around the
 * model under it;
 * pinch zooms and two fingers pan. Mouse works like Substance 3D Painter (see [mouse]), and the wheel zooms
 * toward the cursor. Draws only when something changes.
 */
@SuppressLint("ViewConstructor")
class Viewport(context: Context, private val state: AppState) : GLSurfaceView(context) {

    private var lastX = 0f
    private var lastY = 0f
    private var lastSpan = 0f
    private var lastCount = 0

    /** The tool that owns the current one-finger or left-button press, if any. */
    private var toolPress: ToolInput? = null

    private enum class Drag { NONE, ORBIT, SNAP, PAN, ZOOM }
    private var mouseDrag = Drag.NONE

    // Snapped orbit: the camera at the start of the drag and how far the mouse has moved since.
    private var snapFrom: FloatArray? = null
    private var snapX = 0f
    private var snapY = 0f

    init {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 8, 16, 0)
        preserveEGLContextOnPause = true
        setRenderer(object : Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = Core.surfaceCreated()
            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) = Core.resize(width, height)
            override fun onDrawFrame(gl: GL10?) = Core.draw()
        })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    private val tool get() = Input.of(state.tool)

    /** Called whenever a frame is asked for, so UI drawn over the model (like the Builder's gizmo) can follow. */
    var onRequestRender: (() -> Unit)? = null

    override fun requestRender() {
        super.requestRender()
        onRequestRender?.invoke()
    }

    /** Draws a frame and hands back a square crop of its middle, for a project tile. Called back on the GL thread. */
    fun capture(size: Int, onDone: (Bitmap) -> Unit) = queueEvent {
        Core.draw()
        val a = Core.snapshot() ?: return@queueEvent
        val w = a[0]
        val h = a[1]
        if (w <= 0 || h <= 0) return@queueEvent
        val frame = Bitmap.createBitmap(a, 2, w, w, h, Bitmap.Config.ARGB_8888)
        val side = minOf(w, h)
        // Held sideways, the picture lies turned on the surface: turn the crop back so the tile shows it upright.
        val turn = android.graphics.Matrix().apply { postRotate(Upright.degrees.toFloat()) }
        val square = Bitmap.createBitmap(frame, (w - side) / 2, (h - side) / 2, side, side, turn, false)
        onDone(Bitmap.createScaledBitmap(square, size, size, true))
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE) return mouse(e)

        // A press the tool took stays with it until a second finger lands that the tool doesn't claim.
        toolPress?.let { t ->
            if (e.actionMasked == MotionEvent.ACTION_POINTER_DOWN && t.onMultiTouch(e)) return true
            if (e.actionMasked != MotionEvent.ACTION_POINTER_DOWN) {
                val used = t.onPointer(e)
                // A tool may hand a drag to the camera by declining a move, for example once a tap turns into an orbit.
                if (!used && e.actionMasked == MotionEvent.ACTION_MOVE) {
                    cancel(t, e)
                    lastCount = -1  // this move only measures, so the view doesn't jump
                    camera(e)
                    return true
                }
                if (e.actionMasked == MotionEvent.ACTION_UP || e.actionMasked == MotionEvent.ACTION_CANCEL) toolPress = null
                requestRender()
                return true
            }
            cancel(t, e)
            camera(e)
            return true
        }
        val claimed = when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> tool?.onPointer(e) == true
            MotionEvent.ACTION_POINTER_DOWN -> tool?.onMultiTouch(e) == true
            else -> false
        }
        if (claimed) {
            toolPress = tool
            requestRender()
            return true
        }
        camera(e)
        return true
    }

    /**
     * Mouse navigation follows Substance 3D Painter: Alt + left orbits (with Shift it snaps every 90 degrees),
     * Alt + middle, plain middle or Ctrl + Alt + left pans, Alt + right drags a zoom. Every other press goes to
     * the selected tool, which reads the buttons itself.
     */
    private fun mouse(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val b = e.buttonState
                val left = b and MotionEvent.BUTTON_PRIMARY != 0
                val middle = b and MotionEvent.BUTTON_TERTIARY != 0
                val right = b and MotionEvent.BUTTON_SECONDARY != 0
                val ctrl = e.metaState and (KeyEvent.META_CTRL_ON or KeyEvent.META_META_ON) != 0
                mouseDrag = when {
                    middle -> Drag.PAN
                    (e.metaState and KeyEvent.META_ALT_ON != 0) && left && ctrl -> Drag.PAN
                    (e.metaState and KeyEvent.META_ALT_ON != 0) && left && (e.metaState and KeyEvent.META_SHIFT_ON != 0) -> Drag.SNAP
                    (e.metaState and KeyEvent.META_ALT_ON != 0) && left -> Drag.ORBIT
                    (e.metaState and KeyEvent.META_ALT_ON != 0) && right -> Drag.ZOOM
                    else -> {
                        if (tool?.onPointer(e) == true) toolPress = tool
                        Drag.NONE
                    }
                }
                // The view turns around the model under the cursor, or the model's middle when the cursor misses it.
                if (mouseDrag == Drag.ORBIT || mouseDrag == Drag.SNAP) orbitPivot(e.x, e.y)
                if (mouseDrag == Drag.SNAP) {
                    snapFrom = Core.getCamera()
                    snapX = 0f
                    snapY = 0f
                }
                lastX = e.x
                lastY = e.y
            }
            MotionEvent.ACTION_MOVE -> {
                toolPress?.onPointer(e)
                val (dx, dy) = seen(e.x - lastX, e.y - lastY)
                when (mouseDrag) {
                    Drag.ORBIT -> Core.orbit(dx, dy)
                    Drag.SNAP -> snapOrbit(dx, dy)
                    Drag.PAN -> Core.pan(dx, dy)
                    Drag.ZOOM -> Core.zoom(exp((dx - dy) * 3f))
                    Drag.NONE -> Unit
                }
                lastX = e.x
                lastY = e.y
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                toolPress?.onPointer(e)
                toolPress = null
                mouseDrag = Drag.NONE
                snapFrom = null
            }
        }
        requestRender()
        return true
    }

    /** Orbits as usual, then rounds the view to the nearest 90 degrees around and up. */
    private fun snapOrbit(dx: Float, dy: Float) {
        val from = snapFrom ?: return
        snapX += dx
        snapY += dy
        val quarter = (PI / 2).toFloat()
        val yaw = from[0] - snapX * PI.toFloat()
        val pitch = from[1] + snapY * PI.toFloat()
        Core.orbitTo((yaw / quarter).roundToInt() * quarter,
            ((pitch / quarter).roundToInt() * quarter).coerceIn(-quarter + 0.01f, quarter - 0.01f))
    }

    private fun orbitPivot(x: Float, y: Float) =
        Core.orbitPivot(x / width.coerceAtLeast(1), y / height.coerceAtLeast(1))

    /**
     * A move on the screen in pixels, as the user sees it with the picture turned upright (see [Upright]): across
     * and down, each as a fraction of the height of the view they see.
     */
    private fun seen(dx: Float, dy: Float): Pair<Float, Float> {
        val side = Upright.degrees == 90 || Upright.degrees == 270
        val h = (if (side) width else height).toFloat().coerceAtLeast(1f)
        return when (Upright.degrees) {
            90 -> -dy / h to dx / h
            180 -> -dx / h to -dy / h
            270 -> dy / h to -dx / h
            else -> dx / h to dy / h
        }
    }

    override fun onGenericMotionEvent(e: MotionEvent): Boolean {
        if (!e.isFromSource(InputDevice.SOURCE_CLASS_POINTER)) return super.onGenericMotionEvent(e)
        when (e.actionMasked) {
            MotionEvent.ACTION_SCROLL -> {
                val v = e.getAxisValue(MotionEvent.AXIS_VSCROLL)
                if (v != 0f) {
                    Core.zoomAt(1.15f.pow(v), e.x, e.y)
                    requestRender()
                }
            }
            MotionEvent.ACTION_HOVER_MOVE, MotionEvent.ACTION_HOVER_ENTER -> {
                tool?.onHover(e.x, e.y)
                requestRender()
            }
            // Take the buttons, so a right click is never read as the back key.
            MotionEvent.ACTION_BUTTON_PRESS, MotionEvent.ACTION_BUTTON_RELEASE -> Unit
            else -> return super.onGenericMotionEvent(e)
        }
        return true
    }

    /** Ends the tool's press and hands the fingers to the camera. */
    private fun cancel(t: ToolInput, e: MotionEvent) {
        val c = MotionEvent.obtain(e)
        c.action = MotionEvent.ACTION_CANCEL
        t.onPointer(c)
        c.recycle()
        toolPress = null
    }

    /** Drops any press in progress, for example when the tool changes mid-drag. */
    fun cancelPress() {
        val t = toolPress ?: return
        val now = android.os.SystemClock.uptimeMillis()
        val c = MotionEvent.obtain(now, now, MotionEvent.ACTION_CANCEL, lastX, lastY, 0)
        t.onPointer(c)
        c.recycle()
        toolPress = null
        requestRender()
    }

    private fun camera(e: MotionEvent) {
        val count = e.pointerCount
        var cx = 0f
        var cy = 0f
        for (i in 0 until count) { cx += e.getX(i); cy += e.getY(i) }
        cx /= count
        cy /= count
        val span = if (count >= 2) hypot(e.getX(0) - e.getX(1), e.getY(0) - e.getY(1)) else 0f

        // A one-finger drag starting (or going on after a second finger lifts) turns around the model under it.
        if (count == 1 && lastCount != 1 && e.actionMasked != MotionEvent.ACTION_UP &&
            e.actionMasked != MotionEvent.ACTION_CANCEL) orbitPivot(cx, cy)

        when (e.actionMasked) {
            MotionEvent.ACTION_MOVE -> if (count == lastCount) {
                val (dx, dy) = seen(cx - lastX, cy - lastY)
                if (count == 1) {
                    Core.orbit(dx, dy)
                } else {
                    if (lastSpan > 0f && span > 0f) Core.zoom(span / lastSpan)
                    Core.pan(dx, dy)
                }
                requestRender()
            }
        }

        // Any change in the number of fingers restarts the gesture, so the view never jumps.
        lastX = cx
        lastY = cy
        lastSpan = span
        lastCount = when (e.actionMasked) {
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> 0
            MotionEvent.ACTION_POINTER_UP -> -1  // the next move only re-measures
            else -> count
        }
    }
}
