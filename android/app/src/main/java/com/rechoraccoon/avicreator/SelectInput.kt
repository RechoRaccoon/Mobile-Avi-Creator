package com.rechoraccoon.avicreator

import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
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
class SelectInput(private val kind: Int, private val view: View) : ToolInput {

    private enum class State { IDLE, WAITING, DRAGGING }  // WAITING: a finger is down that may still be a tap

    private var state = State.IDLE
    private var downX = 0f
    private var downY = 0f
    private var hoverX = -1f
    private var hoverY = -1f
    private val slop = ViewConfiguration.get(view.context).scaledTouchSlop.toFloat()

    override fun onPointer(e: MotionEvent): Boolean {
        val mouse = e.getToolType(0) == MotionEvent.TOOL_TYPE_MOUSE
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                if (mouse) {
                    Core.selectPress(kind, if (e.isShiftPressed) Core.PRESS_TOGGLE else Core.PRESS_REPLACE, e.x, e.y)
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
                State.DRAGGING -> { Core.selectDrag(e.x, e.y); changed() }
                State.WAITING -> if (hypot(e.x - downX, e.y - downY) > slop) {
                    // Not a tap: the drag goes to the camera.
                    state = State.IDLE
                    return false
                }
                State.IDLE -> return false
            }
            MotionEvent.ACTION_UP -> {
                if (state == State.WAITING) Core.selectPress(kind, Core.PRESS_TAP, downX, downY)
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
        Core.selectHover(kind, x, y)
    }

    override fun onKey(keyCode: Int, e: KeyEvent): Boolean {
        if (e.isCtrlPressed || e.isMetaPressed) return false
        when (keyCode) {
            KeyEvent.KEYCODE_L -> {
                if (e.isAltPressed) return false
                if (hoverX >= 0f) Core.selectLinked(kind, !e.isShiftPressed, hoverX, hoverY)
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

    /** Called when the tool is switched away from, so no hover highlight or drag is left behind. */
    fun deactivate() {
        Core.selectRelease()
        Core.selectClearHover()
        state = State.IDLE
    }

    private fun changed() {
        (view as? android.opengl.GLSurfaceView)?.requestRender()
        onChanged?.invoke()
    }

    companion object {
        /** Runs after every selection change, for the UI to refresh (the Hide Mesh button, undo / redo). */
        var onChanged: (() -> Unit)? = null
    }
}
