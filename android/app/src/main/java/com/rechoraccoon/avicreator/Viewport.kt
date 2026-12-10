package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.opengl.GLSurfaceView
import android.view.MotionEvent
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.hypot

/** The model view. One finger orbits, pinch zooms, two fingers pan. Draws only when something changes. */
@SuppressLint("ViewConstructor")
class Viewport(context: Context) : GLSurfaceView(context) {

    private var lastX = 0f
    private var lastY = 0f
    private var lastSpan = 0f
    private var lastCount = 0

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

    /** Draws a frame and hands back a square crop of its middle, for a project tile. Called back on the GL thread. */
    fun capture(size: Int, onDone: (Bitmap) -> Unit) = queueEvent {
        Core.draw()
        val a = Core.snapshot() ?: return@queueEvent
        val w = a[0]
        val h = a[1]
        if (w <= 0 || h <= 0) return@queueEvent
        val frame = Bitmap.createBitmap(a, 2, w, w, h, Bitmap.Config.ARGB_8888)
        val side = minOf(w, h)
        val square = Bitmap.createBitmap(frame, (w - side) / 2, (h - side) / 2, side, side)
        onDone(Bitmap.createScaledBitmap(square, size, size, true))
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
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
        return true
    }
}
