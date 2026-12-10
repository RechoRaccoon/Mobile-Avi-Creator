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
    /** [yaw, pitch, distance, targetX, targetY, targetZ] */
    @JvmStatic external fun getCamera(): FloatArray
    @JvmStatic external fun setCamera(camera: FloatArray)
}
