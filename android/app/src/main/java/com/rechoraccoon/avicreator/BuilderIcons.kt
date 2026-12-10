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
            Icon.SUBDIVIDE -> {
                path.addRect(4f, 4f, 20f, 20f, Path.Direction.CW)
                line(12f, 4f, 12f, 20f); line(4f, 12f, 20f, 12f)
            }
            Icon.SMOOTH -> {
                path.moveTo(3f, 16f); path.cubicTo(8f, 4f, 16f, 4f, 21f, 16f)
                line(3f, 20f, 21f, 20f)
            }
            Icon.DUPLICATE -> {
                path.addRect(3.5f, 3.5f, 14.5f, 14.5f, Path.Direction.CW)
                path.moveTo(9.5f, 17.5f); path.lineTo(9.5f, 20.5f); path.lineTo(20.5f, 20.5f)
                path.lineTo(20.5f, 9.5f); path.lineTo(17.5f, 9.5f)
            }
            Icon.FILL -> {
                fillPath.moveTo(5f, 5f); fillPath.lineTo(19f, 5f); fillPath.lineTo(19f, 19f); fillPath.lineTo(5f, 19f); fillPath.close()
            }
            Icon.BRIDGE -> {
                line(3.5f, 5f, 20.5f, 5f); line(3.5f, 19f, 20.5f, 19f)
                for (x in listOf(6f, 12f, 18f)) line(x, 8f, x, 16f)
            }
            Icon.CONNECT -> {
                path.addRect(4f, 4f, 20f, 20f, Path.Direction.CW)
                line(4f, 20f, 20f, 4f)
                fillPath.addCircle(4f, 20f, 2.6f, Path.Direction.CW); fillPath.addCircle(20f, 4f, 2.6f, Path.Direction.CW)
            }
            Icon.FLIP -> {
                line(3.5f, 12f, 20.5f, 12f)
                line(9f, 9f, 9f, 3f); line(9f, 3f, 6.5f, 5.5f); line(9f, 3f, 11.5f, 5.5f)
                line(15f, 15f, 15f, 21f); line(15f, 21f, 12.5f, 18.5f); line(15f, 21f, 17.5f, 18.5f)
            }
            Icon.JOIN -> {
                path.addRect(3.5f, 7f, 12.5f, 17f, Path.Direction.CW)
                fillPath.moveTo(11.5f, 7f); fillPath.lineTo(20.5f, 7f); fillPath.lineTo(20.5f, 17f); fillPath.lineTo(11.5f, 17f); fillPath.close()
            }
            Icon.SEPARATE -> {
                path.addRect(3f, 7f, 10f, 17f, Path.Direction.CW)
                fillPath.moveTo(14f, 7f); fillPath.lineTo(21f, 7f); fillPath.lineTo(21f, 17f); fillPath.lineTo(14f, 17f); fillPath.close()
            }
            Icon.TOOLS -> {
                for (y in listOf(5f, 12f, 19f)) for (x in listOf(5f, 12f, 19f)) fillPath.addCircle(x, y, 2.2f, Path.Direction.CW)
            }
            Icon.MOVE -> {
                line(12f, 3f, 12f, 21f); line(3f, 12f, 21f, 12f)
                line(12f, 3f, 9.5f, 5.5f); line(12f, 3f, 14.5f, 5.5f); line(12f, 21f, 9.5f, 18.5f); line(12f, 21f, 14.5f, 18.5f)
                line(3f, 12f, 5.5f, 9.5f); line(3f, 12f, 5.5f, 14.5f); line(21f, 12f, 18.5f, 9.5f); line(21f, 12f, 18.5f, 14.5f)
            }
            Icon.ROTATE -> {
                oval.set(4f, 4f, 20f, 20f); path.addArc(oval, -60f, 300f)
                line(16f, 5.1f, 16f, 9.5f); line(16f, 5.1f, 20.3f, 5.1f)
            }
            Icon.SCALE -> {
                path.addRect(3.5f, 10.5f, 13.5f, 20.5f, Path.Direction.CW)
                line(11f, 13f, 20.5f, 3.5f); line(20.5f, 3.5f, 14.5f, 3.5f); line(20.5f, 3.5f, 20.5f, 9.5f)
            }
            Icon.SELECT_ALL -> {
                for (i in 0 until 4) {
                    val a = 4f + i * 4.5f
                    line(a, 4f, a + 2f, 4f); line(a, 20f, a + 2f, 20f); line(4f, a, 4f, a + 2f); line(20f, a, 20f, a + 2f)
                }
                fillPath.moveTo(8f, 8f); fillPath.lineTo(16f, 8f); fillPath.lineTo(16f, 16f); fillPath.lineTo(8f, 16f); fillPath.close()
            }
            Icon.SELECT_LINKED -> {
                oval.set(2.5f, 8f, 13.5f, 16f); path.addRoundRect(oval, 4f, 4f, Path.Direction.CW)
                oval.set(10.5f, 8f, 21.5f, 16f); path.addRoundRect(oval, 4f, 4f, Path.Direction.CW)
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
        Icon.SUBDIVIDE, Icon.SMOOTH, Icon.DUPLICATE, Icon.FILL, Icon.BRIDGE, Icon.CONNECT, Icon.FLIP, Icon.JOIN,
        Icon.SEPARATE, Icon.TOOLS, Icon.MOVE, Icon.ROTATE, Icon.SCALE, Icon.SELECT_ALL, Icon.SELECT_LINKED,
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
