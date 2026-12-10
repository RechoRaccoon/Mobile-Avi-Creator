package com.rechoraccoon.avicreator

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/**
 * One measurement system for every piece of UI, so corners and edges line up everywhere.
 * Panels have the outer radius; items inside a panel sit one pad in and use the inner radius,
 * so their corners are concentric with the panel's.
 */
object Ui {
    const val ITEM = 48f      // dp, a square button
    const val PAD = 4f        // dp, panel edge to item
    const val MARGIN = 12f    // dp, screen edge to panel, and panel to panel
    const val RADIUS = 12f    // dp, panel corners
    const val INNER = RADIUS - PAD
    const val STROKE = 1.5f   // dp, panel outline
    const val PANEL = ITEM + PAD * 2

    const val BLACK = 0xFF000000.toInt()
    const val WHITE = 0xFFFFFFFF.toInt()
}

enum class Icon {
    MENU, SELECT, PAINT, POLYGON, MODEL, AVATAR, UNDO, REDO, SAVE, PLUS, HIDE, EYE, COLOR, LAYERS, TRASH,
    // Builder: what a tap selects, the shapes it adds, mirror, and the hold ring's actions (BuilderIcons).
    PART_OBJECT, PART_FACE, PART_EDGE, PART_POINT, BOX, PLANE, CYLINDER, SPHERE, CONE, MIRROR,
    EXTRUDE, INSET, BEVEL, LOOP_CUT, MERGE, DELETE,
    SUBDIVIDE, SMOOTH, DUPLICATE, FILL, BRIDGE, CONNECT, FLIP, JOIN, SEPARATE,
    TOOLS, MOVE, ROTATE, SCALE, SELECT_ALL, SELECT_LINKED,
    // Avatar: send the project back to Unity.
    SEND,
}

/** Icons drawn as strokes on a 24 unit grid. */
object Icons {
    private val path = Path()
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }

    /** Draws an icon in its box, turned to stay upright however the phone is held (see [Upright]). */
    fun draw(c: Canvas, icon: Icon, box: RectF, color: Int) {
        c.save()
        Upright.turn(c, box.centerX(), box.centerY())
        if (!BuilderIcons.draw(c, icon, box, color)) drawPlain(c, icon, box, color)
        c.restore()
    }

    private fun drawPlain(c: Canvas, icon: Icon, box: RectF, color: Int) {
        val s = box.width() * 0.5f / 24f  // the icon fills half of its button
        c.save()
        c.translate(box.centerX() - 12f * s, box.centerY() - 12f * s)
        c.scale(s, s)
        stroke.color = color
        stroke.strokeWidth = 1.75f
        fill.color = color
        path.reset()
        when (icon) {
            Icon.MENU -> {
                line(4f, 7f, 20f, 7f); line(4f, 12f, 20f, 12f); line(4f, 17f, 20f, 17f)
            }
            Icon.SELECT -> {
                path.moveTo(6f, 3.5f); path.lineTo(6f, 19f); path.lineTo(10f, 15.2f)
                path.lineTo(12.8f, 21f); path.lineTo(15f, 20f); path.lineTo(12.3f, 14.2f)
                path.lineTo(17.8f, 14.2f); path.close()
            }
            Icon.PAINT -> {
                line(20f, 4f, 13.5f, 10.5f)
                path.moveTo(14.5f, 11.5f); path.lineTo(12.5f, 9.5f)
                path.quadTo(9f, 9.5f, 8.5f, 13.5f)
                path.quadTo(8f, 17.5f, 4f, 19.5f)
                path.quadTo(12f, 21f, 14f, 15f)
                path.quadTo(14.8f, 12.8f, 14.5f, 11.5f); path.close()
            }
            Icon.POLYGON -> {
                path.moveTo(12f, 4.5f); path.lineTo(20f, 18.5f); path.lineTo(4f, 18.5f); path.close()
                dot(12f, 4.5f); dot(20f, 18.5f); dot(4f, 18.5f)
            }
            Icon.MODEL -> {
                path.moveTo(12f, 3f); path.lineTo(20f, 7.5f); path.lineTo(20f, 16.5f)
                path.lineTo(12f, 21f); path.lineTo(4f, 16.5f); path.lineTo(4f, 7.5f); path.close()
                path.moveTo(4f, 7.5f); path.lineTo(12f, 12f); path.lineTo(20f, 7.5f)
                path.moveTo(12f, 12f); path.lineTo(12f, 21f)
            }
            Icon.AVATAR -> {
                path.addCircle(12f, 8f, 3.5f, Path.Direction.CW)
                path.moveTo(5f, 20f); path.quadTo(5f, 14f, 12f, 14f); path.quadTo(19f, 14f, 19f, 20f)
            }
            Icon.PLUS -> {
                line(12f, 5f, 12f, 19f); line(5f, 12f, 19f, 12f)
            }
            Icon.HIDE -> {
                // An eye with a dash through it.
                path.moveTo(3f, 12f); path.quadTo(12f, 3.5f, 21f, 12f); path.quadTo(12f, 20.5f, 3f, 12f); path.close()
                path.addCircle(12f, 12f, 3f, Path.Direction.CW)
                line(4.5f, 19.5f, 19.5f, 4.5f)
            }
            Icon.EYE -> {
                path.moveTo(3f, 12f); path.quadTo(12f, 3.5f, 21f, 12f); path.quadTo(12f, 20.5f, 3f, 12f); path.close()
                path.addCircle(12f, 12f, 3f, Path.Direction.CW)
            }
            Icon.COLOR -> {
                // A color wheel: a ring cut into six segments around a hub.
                path.addCircle(12f, 12f, 8.5f, Path.Direction.CW)
                path.addCircle(12f, 12f, 3f, Path.Direction.CW)
                for (k in 0 until 6) {
                    val a = Math.PI / 3.0 * k + Math.PI / 6.0
                    val cs = Math.cos(a).toFloat()
                    val sn = Math.sin(a).toFloat()
                    line(12f + cs * 3f, 12f + sn * 3f, 12f + cs * 8.5f, 12f + sn * 8.5f)
                }
            }
            Icon.LAYERS -> {
                path.moveTo(12f, 4f); path.lineTo(20.5f, 8.5f); path.lineTo(12f, 13f); path.lineTo(3.5f, 8.5f); path.close()
                path.moveTo(3.5f, 12.5f); path.lineTo(12f, 17f); path.lineTo(20.5f, 12.5f)
                path.moveTo(3.5f, 16.5f); path.lineTo(12f, 21f); path.lineTo(20.5f, 16.5f)
            }
            Icon.TRASH -> {
                line(4f, 6.5f, 20f, 6.5f)
                path.moveTo(9.5f, 6.5f); path.lineTo(9.5f, 4f); path.lineTo(14.5f, 4f); path.lineTo(14.5f, 6.5f)
                path.moveTo(6f, 6.5f); path.lineTo(7f, 20f); path.lineTo(17f, 20f); path.lineTo(18f, 6.5f)
                line(10f, 10f, 10f, 16.5f); line(14f, 10f, 14f, 16.5f)
            }
            Icon.SEND -> {
                // An arrow rising out of a tray.
                line(12f, 15f, 12f, 4f)
                path.moveTo(7.5f, 8.5f); path.lineTo(12f, 4f); path.lineTo(16.5f, 8.5f)
                path.moveTo(4f, 14f); path.lineTo(4f, 20f); path.lineTo(20f, 20f); path.lineTo(20f, 14f)
            }
            Icon.UNDO -> arrowBack(false)
            Icon.REDO -> arrowBack(true)
            Icon.SAVE -> {
                path.moveTo(4f, 4f); path.lineTo(16f, 4f); path.lineTo(20f, 8f)
                path.lineTo(20f, 20f); path.lineTo(4f, 20f); path.close()
                path.moveTo(8f, 4f); path.lineTo(8f, 9f); path.lineTo(15f, 9f); path.lineTo(15f, 4f)
                path.moveTo(7.5f, 20f); path.lineTo(7.5f, 14f); path.lineTo(16.5f, 14f); path.lineTo(16.5f, 20f)
            }
            else -> Unit  // BuilderIcons drew it above
        }
        c.drawPath(path, stroke)
        c.restore()
    }

    private fun line(x0: Float, y0: Float, x1: Float, y1: Float) { path.moveTo(x0, y0); path.lineTo(x1, y1) }

    private fun dot(x: Float, y: Float) = path.addCircle(x, y, 1.2f, Path.Direction.CW)

    private fun arrowBack(mirror: Boolean) {
        fun x(v: Float) = if (mirror) 24f - v else v
        path.moveTo(x(9f), 5f); path.lineTo(x(4f), 10f); path.lineTo(x(9f), 15f)
        path.moveTo(x(4f), 10f); path.lineTo(x(14f), 10f)
        path.quadTo(x(20f), 10f, x(20f), 15f)
        path.quadTo(x(20f), 20f, x(14f), 20f)
        path.lineTo(x(11f), 20f)
    }
}
