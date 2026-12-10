package com.rechoraccoon.avicreator

import android.opengl.GLSurfaceView
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.ViewConfiguration
import kotlin.math.hypot

/**
 * Touch, mouse and keys of the Select tool (whole meshes) and the Polygon tool (connected parts), like Avi Tools.
 *
 * Touch: a tap adds the part under it, or takes it away when it is already selected. A tap on empty space
 * deselects everything. A drag orbits the camera.
 *
 * Mouse: a click selects only what is under it and dragging on adds what it crosses; Shift+click adds or takes
 * away, and dragging on does the same. A click on empty space deselects everything. Hovering lightens the
 * unselected part under the cursor.
 *
 * Keys: L / Shift+L select / deselect the part under the cursor. Select tool: H hides the selected meshes,
 * Alt+H shows every mesh again.
 */
class SelectInput(private val kind: Int, private val view: GLSurfaceView) : ToolInput {

    private enum class State { IDLE, WAITING, DRAGGING }  // WAITING: a finger is down, not yet a tap or an orbit

    private var state = State.IDLE
    private var downX = 0f
    private var downY = 0f
    private var hoverX = -1f
    private var hoverY = -1f
    private val slop = ViewConfiguration.get(view.context).scaledTouchSlop.toFloat()

    private fun nx(x: Float) = x / view.width.coerceAtLeast(1)
    private fun ny(y: Float) = y / view.height.coerceAtLeast(1)

    override fun onPointer(e: MotionEvent): Boolean {
        val mouse = e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (mouse) {
                    val shift = e.metaState and KeyEvent.META_SHIFT_ON != 0
                    val how = if (shift) Core.PRESS_TOGGLE else Core.PRESS_REPLACE
                    Core.selectPress(kind, how, nx(e.x), ny(e.y))
                    state = State.DRAGGING
                    changed()
                } else {
                    downX = e.x
                    downY = e.y
                    state = State.WAITING
                }
                return true
            }
            MotionEvent.ACTION_MOVE -> when (state) {
                State.DRAGGING -> { Core.selectDrag(nx(e.x), ny(e.y)); changed() }
                State.WAITING -> if (hypot(e.x - downX, e.y - downY) > slop) {
                    // Not a tap: the drag goes to the camera.
                    state = State.IDLE
                    return false
                }
                State.IDLE -> return false
            }
            MotionEvent.ACTION_UP -> {
                if (state == State.WAITING) Core.selectPress(kind, Core.PRESS_TAP, nx(downX), ny(downY))
                Core.selectRelease()
                state = State.IDLE
                changed()
            }
            MotionEvent.ACTION_CANCEL -> {
                Core.selectRelease()
                state = State.IDLE
                changed()
            }
        }
        return true
    }

    override fun onHover(x: Float, y: Float) {
        hoverX = x
        hoverY = y
        Core.selectHover(kind, nx(x), ny(y))
    }

    override fun onKey(keyCode: Int, e: KeyEvent): Boolean {
        if (e.isCtrlPressed || e.isMetaPressed) return false
        when (keyCode) {
            KeyEvent.KEYCODE_L -> {
                if (e.isAltPressed) return false
                if (hoverX >= 0f) Core.selectLinked(kind, !e.isShiftPressed, nx(hoverX), ny(hoverY))
            }
            KeyEvent.KEYCODE_H -> {
                if (kind != Core.SELECT_MESHES || e.isShiftPressed) return false
                if (e.isAltPressed) Core.unhideAllMeshes() else Core.hideSelectedMeshes()
            }
            else -> return false
        }
        changed()
        return true
    }

    private fun changed() {
        view.requestRender()
        onChanged?.invoke()
    }

    companion object {
        /** Runs after every selection change, for the UI to refresh (the Hide Mesh button). */
        var onChanged: (() -> Unit)? = null
    }
}
