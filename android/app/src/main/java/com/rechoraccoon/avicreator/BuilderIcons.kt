package com.rechoraccoon.avicreator

import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF

/** The Builder's icons, drawn like [Icons]: strokes on a 24 unit grid filling half the button. */
object BuilderIcons {
    private val path = Path()
    private val fillPath = Path()
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val oval = RectF()

    /** Draws the icon if it is one of the Builder's. Returns false for any other icon. */
    fun draw(c: Canvas, icon: Icon, box: RectF, color: Int): Boolean {
        if (icon !in OWN) return false
        val s = box.width() * 0.5f / 24f
        c.save()
        c.translate(box.centerX() - 12f * s, box.centerY() - 12f * s)
        c.scale(s, s)
        stroke.color = color
        stroke.strokeWidth = 1.75f
        fill.color = color
        path.reset()
        fillPath.reset()
        when (icon) {
            Icon.PART_OBJECT -> { cubeOutline(); hexagon(fillPath) }
            Icon.PART_FACE -> {
                cubeOutline()
                fillPath.moveTo(4f, 7.5f); fillPath.lineTo(12f, 3f); fillPath.lineTo(20f, 7.5f); fillPath.lineTo(12f, 12f); fillPath.close()
            }
            Icon.PART_EDGE -> {
                cubeOutline()
                c.drawPath(path, stroke)
                path.reset()
                stroke.strokeWidth = 4f
                line(12f, 12f, 12f, 21f)
            }
            Icon.PART_POINT -> {
                cubeOutline()
                for ((x, y) in listOf(12f to 3f, 20f to 7.5f, 20f to 16.5f, 12f to 21f, 4f to 16.5f, 4f to 7.5f, 12f to 12f)) {
                    fillPath.addCircle(x, y, 2.4f, Path.Direction.CW)
                }
            }
            Icon.BOX -> cubeOutline()
            Icon.PLANE -> {
                path.moveTo(2.5f, 14f); path.lineTo(12f, 9f); path.lineTo(21.5f, 14f); path.lineTo(12f, 19f); path.close()
            }
            Icon.CYLINDER -> {
                ellipse(12f, 6.5f, 7f, 2.5f)
                line(5f, 6.5f, 5f, 17.5f); line(19f, 6.5f, 19f, 17.5f)
                oval.set(5f, 15f, 19f, 20f); path.addArc(oval, 0f, 180f)
            }
            Icon.SPHERE -> {
                path.addCircle(12f, 12f, 8.5f, Path.Direction.CW)
                oval.set(3.5f, 9.5f, 20.5f, 14.5f); path.addArc(oval, 0f, 180f)
            }
            Icon.CONE -> {
                path.moveTo(5f, 17.5f); path.lineTo(12f, 3.5f); path.lineTo(19f, 17.5f)
                ellipse(12f, 17.5f, 7f, 2.5f)
            }
            Icon.MIRROR -> {
                path.moveTo(9.5f, 6f); path.lineTo(9.5f, 18f); path.lineTo(3f, 18f); path.close()
                path.moveTo(14.5f, 6f); path.lineTo(14.5f, 18f); path.lineTo(21f, 18f); path.close()
                for (y in listOf(2.5f, 7f, 11.5f, 16f, 20.5f)) line(12f, y, 12f, y + 1.5f)
            }
            Icon.EXTRUDE -> {
                path.addRect(5f, 15f, 19f, 20.5f, Path.Direction.CW)
                line(12f, 12f, 12f, 3.5f); line(12f, 3.5f, 8.5f, 7f); line(12f, 3.5f, 15.5f, 7f)
            }
            Icon.INSET -> {
                path.addRect(4f, 4f, 20f, 20f, Path.Direction.CW)
                path.addRect(9f, 9f, 15f, 15f, Path.Direction.CW)
                line(4f, 4f, 9f, 9f); line(20f, 4f, 15f, 9f); line(20f, 20f, 15f, 15f); line(4f, 20f, 9f, 15f)
            }
            Icon.BEVEL -> {
                path.moveTo(4f, 20f); path.lineTo(4f, 4f); path.lineTo(13f, 4f)
                path.quadTo(20f, 4f, 20f, 11f); path.lineTo(20f, 20f); path.close()
            }
            Icon.LOOP_CUT -> {
                path.addRect(4f, 6f, 20f, 18f, Path.Direction.CW)
                line(12f, 2.5f, 12f, 21.5f)
            }
            Icon.MERGE -> {
                line(3.5f, 5f, 11f, 10.5f); line(3.5f, 19f, 11f, 13.5f); line(20.5f, 12f, 16.5f, 12f)
                fillPath.addCircle(13.5f, 12f, 2.5f, Path.Direction.CW)
            }
            Icon.DELETE -> {
                line(4f, 6.5f, 20f, 6.5f)
                path.moveTo(9f, 6.5f); path.lineTo(9f, 3.5f); path.lineTo(15f, 3.5f); path.lineTo(15f, 6.5f)
                path.moveTo(6f, 6.5f); path.lineTo(7f, 20.5f); path.lineTo(17f, 20.5f); path.lineTo(18f, 6.5f)
                line(10f, 10f, 10f, 17f); line(14f, 10f, 14f, 17f)
            }
            else -> Unit
        }
        c.drawPath(fillPath, fill)
        c.drawPath(path, stroke)
        c.restore()
        return true
    }

    private val OWN = setOf(
        Icon.PART_OBJECT, Icon.PART_FACE, Icon.PART_EDGE, Icon.PART_POINT,
        Icon.BOX, Icon.PLANE, Icon.CYLINDER, Icon.SPHERE, Icon.CONE, Icon.MIRROR,
        Icon.EXTRUDE, Icon.INSET, Icon.BEVEL, Icon.LOOP_CUT, Icon.MERGE, Icon.DELETE,
    )

    private fun hexagon(p: Path) {
        p.moveTo(12f, 3f); p.lineTo(20f, 7.5f); p.lineTo(20f, 16.5f)
        p.lineTo(12f, 21f); p.lineTo(4f, 16.5f); p.lineTo(4f, 7.5f); p.close()
    }

    private fun cubeOutline() {
        hexagon(path)
        path.moveTo(4f, 7.5f); path.lineTo(12f, 12f); path.lineTo(20f, 7.5f)
        path.moveTo(12f, 12f); path.lineTo(12f, 21f)
    }

    private fun ellipse(cx: Float, cy: Float, rx: Float, ry: Float) {
        oval.set(cx - rx, cy - ry, cx + rx, cy + ry)
        path.addOval(oval, Path.Direction.CW)
    }

    private fun line(x0: Float, y0: Float, x1: Float, y1: Float) { path.moveTo(x0, y0); path.lineTo(x1, y1) }
}
