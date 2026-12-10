package com.rechoraccoon.avicreator

import android.view.KeyEvent
import android.view.MotionEvent
import java.util.EnumMap

/**
 * One tool's share of touch, mouse and keyboard input. Each tool registers one with [Input.register].
 * Return true when the tool used the event.
 */
interface ToolInput {
    /**
     * A single finger, a stylus, or a mouse press on the model, in viewport pixels. Mouse presses come with
     * any button (read e.buttonState) except the camera's: the middle button and anything with Alt. Return true
     * from ACTION_DOWN to own the press: the rest of it comes here, and a second finger sends ACTION_CANCEL
     * before the camera takes over. Return false and a finger orbits instead, and a mouse press does nothing. With touch, returning false
     * from a later ACTION_MOVE sends ACTION_CANCEL and hands the rest of the drag to the camera.
     */
    fun onPointer(e: MotionEvent): Boolean = false

    /**
     * A second (or later) finger landing, ACTION_POINTER_DOWN, whether or not this tool owns the press. Return true
     * to keep or take the gesture: every later event of it, up to ACTION_UP, then goes to [onPointer]. Return false
     * and the fingers move the camera.
     */
    fun onMultiTouch(e: MotionEvent): Boolean = false

    /** The mouse moving over the model with no button down. */
    fun onHover(x: Float, y: Float) {}

    /** A key the shared shortcuts didn't use, while this tool is selected. */
    fun onKey(keyCode: Int, e: KeyEvent): Boolean = false

    /** Esc: close this tool's popup or cancel what it is doing. Return true if there was something to close. */
    fun onCancel(): Boolean = false
}

object Input {
    private val tools = EnumMap<Tool, ToolInput>(Tool::class.java)

    fun register(tool: Tool, input: ToolInput) { tools[tool] = input }

    fun of(tool: Tool): ToolInput? = tools[tool]

    /** While set, every key goes here first, for example to a text field. Return false to let a key through. */
    var keyGrab: ((KeyEvent) -> Boolean)? = null
}
