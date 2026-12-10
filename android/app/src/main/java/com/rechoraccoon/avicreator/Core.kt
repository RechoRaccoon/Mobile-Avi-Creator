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
    /** Zooms toward a point in viewport pixels, which stays under the cursor. */
    @JvmStatic external fun zoomAt(scale: Float, x: Float, y: Float)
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
}
