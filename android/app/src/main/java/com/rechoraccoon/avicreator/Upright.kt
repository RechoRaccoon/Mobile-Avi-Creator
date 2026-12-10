package com.rechoraccoon.avicreator

import android.app.Activity
import android.graphics.Canvas
import android.os.Build
import android.provider.Settings
import android.view.OrientationEventListener
import android.view.Surface

/**
 * Which way up the user holds the phone. The app itself never rotates, so every button stays where it is on the
 * glass; instead the model view and the icons turn to stay upright. [degrees] is how far the picture turns
 * clockwise on the screen: 0 upright, 90 or 270 sideways (180, upside down, is left out as phones do).
 */
object Upright {
    var degrees = 0
        private set

    private var deviceTurn = 0
    private var listener: OrientationEventListener? = null

    /** Follows the phone's sensor while the activity runs. onChange runs on the UI thread. */
    fun start(activity: Activity, onChange: () -> Unit) {
        if (listener != null) return
        listener = object : OrientationEventListener(activity) {
            override fun onOrientationChanged(angle: Int) {
                if (angle == ORIENTATION_UNKNOWN) return
                // The nearest quarter turn, once the phone is clearly there, so it doesn't flicker at 45 degrees.
                val quarter = ((angle + 45) / 90 % 4) * 90
                val off = Math.abs(((angle - quarter + 540) % 360) - 180)
                if (off > 30 || quarter == 180) return
                deviceTurn = quarter
                update(activity, onChange)
            }
        }.also { if (it.canDetectOrientation()) it.enable() }
        update(activity, onChange)
    }

    fun stop() {
        listener?.disable()
        listener = null
    }

    /** Works out [degrees] again, for example after the auto-rotate setting changed. */
    fun update(activity: Activity, onChange: () -> Unit) {
        // With auto-rotate off in the phone's settings the picture stays as the app is.
        val auto = runCatching {
            Settings.System.getInt(activity.contentResolver, Settings.System.ACCELEROMETER_ROTATION, 1) == 1
        }.getOrDefault(true)
        // If the system turned the app anyway (some large screens ignore a fixed orientation), take that off.
        @Suppress("DEPRECATION")
        val rotation = (if (Build.VERSION.SDK_INT >= 30) activity.display?.rotation else activity.windowManager.defaultDisplay.rotation)
            ?: Surface.ROTATION_0
        val systemTurn = when (rotation) {
            Surface.ROTATION_90 -> 270
            Surface.ROTATION_180 -> 180
            Surface.ROTATION_270 -> 90
            else -> 0
        }
        val turn = if (auto) deviceTurn else 0
        val next = (turn - systemTurn + 360) % 360
        if (next == degrees) return
        degrees = next
        Core.setRoll(next)
        onChange()
    }

    /** Turns a canvas around (cx, cy) so what is drawn next stays upright for the user. Pair with save/restore. */
    fun turn(c: Canvas, cx: Float, cy: Float) {
        if (degrees != 0) c.rotate(-degrees.toFloat(), cx, cy)
    }
}
