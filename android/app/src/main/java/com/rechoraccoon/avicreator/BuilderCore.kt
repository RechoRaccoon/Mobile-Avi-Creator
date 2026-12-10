package com.rechoraccoon.avicreator

/** The shared C++ Builder: meshes made in the app, their selection and edits. Positions are viewport pixels. */
object BuilderCore {
    init { System.loadLibrary("avicore") }

    const val OBJECT = 0
    const val FACE = 1
    const val EDGE = 2
    const val POINT = 3

    const val OP_EXTRUDE = 0
    const val OP_INSET = 1
    const val OP_BEVEL = 2
    const val OP_LOOP_CUT = 3
    const val OP_MERGE = 4
    const val OP_DELETE = 5
    const val OP_SUBDIVIDE = 6
    const val OP_SMOOTH = 7
    const val OP_DUPLICATE = 8
    const val OP_FILL = 9
    const val OP_BRIDGE = 10
    const val OP_CONNECT = 11
    const val OP_FLIP = 12
    const val OP_JOIN = 13
    const val OP_SEPARATE = 14

    /** Actions whose amount follows a drag; the rest happen at once through [run]. */
    fun takesAmount(op: Int) = op == OP_EXTRUDE || op == OP_INSET || op == OP_BEVEL || op == OP_LOOP_CUT ||
        op == OP_SUBDIVIDE || op == OP_SMOOTH

    const val SELECT_ALL = 0
    const val SELECT_INVERT = 1
    const val SELECT_LINKED = 2

    /** Starts drawing the Builder's meshes in the viewport. */
    @JvmStatic external fun setup()
    /** 0 box, 1 plane, 2 cylinder, 3 sphere, 4 cone. */
    @JvmStatic external fun add(shape: Int)
    @JvmStatic external fun part(): Int
    @JvmStatic external fun setPart(part: Int)
    @JvmStatic external fun mirror(): Boolean
    @JvmStatic external fun setMirror(on: Boolean)
    @JvmStatic external fun hasObjects(): Boolean
    @JvmStatic external fun hasSelection(): Boolean
    @JvmStatic external fun tap(x: Float, y: Float, w: Int, h: Int, radius: Float, add: Boolean): Boolean
    @JvmStatic external fun selectLoop(x: Float, y: Float, w: Int, h: Int, radius: Float)
    @JvmStatic external fun clear()
    @JvmStatic external fun onSelection(x: Float, y: Float, w: Int, h: Int, radius: Float): Boolean
    /** [a, b] point ids of the edge under x, y on the object being edited, or empty. */
    @JvmStatic external fun edgeAt(x: Float, y: Float, w: Int, h: Int, radius: Float): IntArray
    /** The hold ring's actions for the current selection, OP_ values in ring order. */
    @JvmStatic external fun ops(): IntArray

    @JvmStatic external fun begin()
    @JvmStatic external fun end()
    @JvmStatic external fun cancel()
    /** dx, dy: pixels from where the drag started. */
    @JvmStatic external fun drag(dx: Float, dy: Float, w: Int, h: Int, snap: Boolean)
    @JvmStatic external fun twist(radians: Float, scale: Float, snap: Boolean)
    /** rotateAxis takes the turn as seen on screen. axis 0..2 for x, y, z; -1 for none (the view for rotate, all axes for scale, free for move). */
    @JvmStatic external fun moveAxis(dx: Float, dy: Float, w: Int, h: Int, axis: Int, snap: Boolean)
    @JvmStatic external fun rotateAxis(axis: Int, radians: Float)
    @JvmStatic external fun scaleAxis(axis: Int, scale: Float)
    @JvmStatic external fun extrude(dx: Float, dy: Float, w: Int, h: Int, snap: Boolean)
    @JvmStatic external fun inset(px: Float, sizePx: Float, snap: Boolean)
    @JvmStatic external fun bevel(px: Float, segments: Int, w: Int, h: Int, snap: Boolean)
    @JvmStatic external fun loopCut(a: Int, b: Int, x: Float, y: Float, w: Int, h: Int, snap: Boolean)
    @JvmStatic external fun merge()
    @JvmStatic external fun delete()
    /** Smooth follows px over sizePx; levels is how many times faces are split. */
    @JvmStatic external fun subdivide(px: Float, sizePx: Float, levels: Int, snap: Boolean)
    @JvmStatic external fun smooth(px: Float, sizePx: Float, snap: Boolean)
    /** A one-step action (an OP_ value that doesn't take an amount), as one undo step. */
    @JvmStatic external fun run(op: Int)
    /** SELECT_ALL (or none when all is), SELECT_INVERT, SELECT_LINKED. */
    @JvmStatic external fun select(how: Int)
    /** [pivot x, y, then for x, y, z: the screen point lengthPx along the axis and 1 if it points away], or empty. */
    @JvmStatic external fun gizmo(w: Int, h: Int, lengthPx: Float): FloatArray
    /** The circle around an axis at the gizmo, radiusPx across, as n screen points. */
    @JvmStatic external fun ring(axis: Int, w: Int, h: Int, radiusPx: Float, n: Int): FloatArray
    @JvmStatic external fun undo(): Boolean
    @JvmStatic external fun redo(): Boolean

    /** [x, y, size]: the selection's middle on screen and its average radius in pixels. */
    @JvmStatic external fun selectionScreen(w: Int, h: Int): FloatArray
    /** [x0, y0, x1, y1] of the locked axis line, or empty. */
    @JvmStatic external fun guide(w: Int, h: Int): FloatArray

    @JvmStatic external fun save(): String
    @JvmStatic external fun load(text: String)
}
