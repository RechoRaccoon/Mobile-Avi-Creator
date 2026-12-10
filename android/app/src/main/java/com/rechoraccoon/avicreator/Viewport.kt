package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.opengl.GLSurfaceView
import android.view.InputDevice
import android.view.MotionEvent
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.hypot
import kotlin.math.pow

/**
 * The model view. Touch: the selected tool gets first say over one finger, otherwise one finger orbits;
 * pinch zooms and two fingers pan. Mouse: the left button goes to the tool, right drag or Alt + left drag
 * orbits, middle drag pans, the wheel zooms toward the cursor. Draws only when something changes.
 */
@SuppressLint("ViewConstructor")
class Viewport(context: Context, private val state: AppState) : GLSurfaceView(context) {

    private var lastX = 0f
    private var lastY = 0f
    private var lastSpan = 0f
    private var lastCount = 0

    /** The tool that owns the current one-finger or left-button press, if any. */
    private var toolPress: ToolInput? = null

    private enum class Drag { NONE, ORBIT, PAN }
    private var mouseDrag = Drag.NONE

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

    private fun mouse(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val b = e.buttonState
                mouseDrag = when {
                    b and MotionEvent.BUTTON_SECONDARY != 0 -> Drag.ORBIT
                    b and MotionEvent.BUTTON_TERTIARY != 0 -> Drag.PAN
                    e.isAltPressed -> Drag.ORBIT
                    tool?.onPointer(e) == true -> { toolPress = tool; Drag.NONE }
                    else -> Drag.ORBIT
                }
                lastX = e.x
                lastY = e.y
            }
            MotionEvent.ACTION_MOVE -> {
                toolPress?.onPointer(e)
                val h = height.toFloat().coerceAtLeast(1f)
                val dx = (e.x - lastX) / h
                val dy = (e.y - lastY) / h
                when (mouseDrag) {
                    Drag.ORBIT -> Core.orbit(dx, dy)
                    Drag.PAN -> Core.pan(dx, dy)
                    Drag.NONE -> Unit
                }
                lastX = e.x
                lastY = e.y
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                toolPress?.onPointer(e)
                toolPress = null
                mouseDrag = Drag.NONE
            }
        }
        requestRender()
        return true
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

        when (e.actionMasked) {
            MotionEvent.ACTION_MOVE -> if (count == lastCount) {
                val h = height.toFloat().coerceAtLeast(1f)
                val dx = (cx - lastX) / h
                val dy = (cy - lastY) / h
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
