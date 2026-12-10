package com.rechoraccoon.avicreator

/** The shared C++ core: camera and rendering. */
object Core {
    init { System.loadLibrary("avicore") }

    @JvmStatic external fun surfaceCreated()
    @JvmStatic external fun resize(width: Int, height: Int)
    @JvmStatic external fun draw()
    @JvmStatic external fun orbit(dx: Float, dy: Float)
    @JvmStatic external fun zoom(scale: Float)
    @JvmStatic external fun pan(dx: Float, dy: Float)
    /** Reads an FBX into the viewport. Slow for big files: call off the UI thread. */
    @JvmStatic external fun loadModel(path: String): Boolean
    @JvmStatic external fun clearModel()
    /** Points the camera at the whole model. */
    @JvmStatic external fun frameModel()
    /** The last frame as [width, height, ARGB pixels...], rows top first. GL thread, right after draw(). */
    @JvmStatic external fun snapshot(): IntArray?
    /** [yaw, pitch, distance, targetX, targetY, targetZ] */
    @JvmStatic external fun getCamera(): FloatArray
    @JvmStatic external fun setCamera(camera: FloatArray)

    // Select and Polygon tools. kind: SELECT_MESHES or SELECT_POLYGONS; x, y from 0 to 1, top left first.
    const val SELECT_NONE = 0
    const val SELECT_MESHES = 1
    const val SELECT_POLYGONS = 2
    const val PRESS_REPLACE = 0
    const val PRESS_TOGGLE = 1
    const val PRESS_TAP = 2

    /** Which selection the overlay shows: the selecting tool that is out, or SELECT_NONE. */
    @JvmStatic external fun selectSetTool(kind: Int)
    /** Starts a press. False when a toggling press found nothing under it. */
    @JvmStatic external fun selectPress(kind: Int, how: Int, x: Float, y: Float): Boolean
    @JvmStatic external fun selectDrag(x: Float, y: Float)
    @JvmStatic external fun selectRelease()
    @JvmStatic external fun selectHover(kind: Int, x: Float, y: Float)
    @JvmStatic external fun selectClearHover()
    /** L / Shift+L: select or deselect the part under the point. */
    @JvmStatic external fun selectLinked(kind: Int, select: Boolean, x: Float, y: Float)
    @JvmStatic external fun hideSelectedMeshes()
    @JvmStatic external fun unhideAllMeshes()
    @JvmStatic external fun anyMeshSelected(): Boolean
    @JvmStatic external fun anyMeshHidden(): Boolean
    /** Selection history; false when there was nothing to undo / redo. */
    @JvmStatic external fun selectUndo(): Boolean
    @JvmStatic external fun selectRedo(): Boolean
}
