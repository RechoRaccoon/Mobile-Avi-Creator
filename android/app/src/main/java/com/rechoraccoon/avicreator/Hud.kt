package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.text.TextPaint
import android.text.TextUtils
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs

/**
 * All of the app's UI, drawn on top of the model: the main menu button (top left), undo, redo and save
 * (top right), the tool dock (bottom), and the main menu's project list. Touches that miss the UI fall
 * through to the viewport.
 */
@SuppressLint("ViewConstructor")
class Hud(context: Context, private val state: AppState, private val host: Host) : View(context) {

    interface Host {
        fun onUndo()
        fun onRedo()
        fun onSave(): Boolean
        fun onOpenProject(project: Project)
    }

    private sealed class Target {
        object Menu : Target()
        class ToolItem(val tool: Tool) : Target()
        object Undo : Target()
        object Redo : Target()
        object Save : Target()
        class Row(val index: Int) : Target()
        object List : Target()
    }

    private val d = resources.displayMetrics.density
    private fun dp(v: Float) = v * d

    var insetLeft = 0f
    var insetTop = 0f
    var insetRight = 0f
    var insetBottom = 0f

    private var menuOpen = false
    private var projects: List<Project> = emptyList()
    private var scroll = 0f

    private var pressed: Target? = null
    private var downX = 0f
    private var downY = 0f
    private var lastY = 0f
    private var scrolling = false
    private var flashSave = false

    private val panelFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.BLACK; style = Paint.Style.FILL }
    private val panelLine = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
    private val itemFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.FILL }
    private val text = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
        typeface = Typeface.DEFAULT
        textSize = 16f * resources.displayMetrics.scaledDensity
    }

    private val tools = listOf(
        Tool.SELECT to Icon.SELECT,
        Tool.PAINT to Icon.PAINT,
        Tool.POLYGON to Icon.POLYGON,
        Tool.MODEL to Icon.MODEL,
        Tool.AVATAR to Icon.AVATAR,
    )
    private val actions = listOf(Icon.UNDO, Icon.REDO, Icon.SAVE)

    // ------------------------------------------------------------------ layout

    private fun menuPanel() = RectF(insetLeft + dp(Ui.MARGIN), insetTop + dp(Ui.MARGIN), 0f, 0f).apply {
        right = left + dp(Ui.PANEL); bottom = top + dp(Ui.PANEL)
    }

    private fun actionPanel(): RectF {
        val r = width - insetRight - dp(Ui.MARGIN)
        val t = insetTop + dp(Ui.MARGIN)
        return RectF(r - dp(Ui.PANEL), t, r, t + dp(Ui.PAD * 2 + Ui.ITEM * actions.size))
    }

    private fun dockPanel(): RectF {
        val w = dp(Ui.PAD * 2 + Ui.ITEM * tools.size)
        val cx = (insetLeft + width - insetRight) / 2f
        val b = height - insetBottom - dp(Ui.MARGIN)
        return RectF(cx - w / 2f, b - dp(Ui.PANEL), cx + w / 2f, b)
    }

    private fun itemInRow(panel: RectF, i: Int): RectF {
        val l = panel.left + dp(Ui.PAD) + dp(Ui.ITEM) * i
        val t = panel.top + dp(Ui.PAD)
        return RectF(l, t, l + dp(Ui.ITEM), t + dp(Ui.ITEM))
    }

    private fun itemInColumn(panel: RectF, i: Int): RectF {
        val l = panel.left + dp(Ui.PAD)
        val t = panel.top + dp(Ui.PAD) + dp(Ui.ITEM) * i
        return RectF(l, t, l + dp(Ui.ITEM), t + dp(Ui.ITEM))
    }

    private fun listTop() = menuPanel().bottom + dp(Ui.MARGIN)

    private fun row(i: Int): RectF {
        val t = listTop() + i * (dp(Ui.PANEL) + dp(Ui.MARGIN)) - scroll
        return RectF(insetLeft + dp(Ui.MARGIN), t, width - insetRight - dp(Ui.MARGIN), t + dp(Ui.PANEL))
    }

    private fun maxScroll(): Float {
        if (projects.isEmpty()) return 0f
        val content = projects.size * (dp(Ui.PANEL) + dp(Ui.MARGIN))
        val room = height - insetBottom - listTop()
        return (content - room).coerceAtLeast(0f)
    }

    // ------------------------------------------------------------------ drawing

    override fun onDraw(c: Canvas) {
        if (menuOpen) {
            c.drawColor(Ui.BLACK)
            c.save()
            c.clipRect(0f, listTop() - dp(Ui.MARGIN) / 2f, width.toFloat(), height.toFloat())
            for (i in projects.indices) {
                val r = row(i)
                if (r.bottom < 0f || r.top > height) continue
                val current = projects[i].id == state.project
                val down = (pressed as? Target.Row)?.index == i && !scrolling
                panel(c, r)
                val inner = RectF(r.left + dp(Ui.PAD), r.top + dp(Ui.PAD), r.right - dp(Ui.PAD), r.bottom - dp(Ui.PAD))
                if (current || down) c.drawRoundRect(inner, dp(Ui.INNER), dp(Ui.INNER), itemFill)
                text.color = if (current || down) Ui.BLACK else Ui.WHITE
                // Text starts where the menu icon starts, so the left edges line up.
                val x = inner.left + dp(Ui.ITEM) / 4f
                val name = TextUtils.ellipsize(projects[i].name, text, inner.right - x - dp(Ui.ITEM) / 4f, TextUtils.TruncateAt.END)
                val y = inner.centerY() - (text.descent() + text.ascent()) / 2f
                c.drawText(name, 0, name.length, x, y, text)
            }
            c.restore()
        }

        val menu = menuPanel()
        panel(c, menu)
        item(c, itemInRow(menu, 0), Icon.MENU, menuOpen || pressed == Target.Menu)
        if (menuOpen) return

        val act = actionPanel()
        panel(c, act)
        item(c, itemInColumn(act, 0), Icon.UNDO, pressed == Target.Undo)
        item(c, itemInColumn(act, 1), Icon.REDO, pressed == Target.Redo)
        item(c, itemInColumn(act, 2), Icon.SAVE, pressed == Target.Save || flashSave)

        val dock = dockPanel()
        panel(c, dock)
        tools.forEachIndexed { i, (tool, icon) ->
            val down = (pressed as? Target.ToolItem)?.tool == tool
            item(c, itemInRow(dock, i), icon, state.tool == tool || down)
        }
    }

    private fun panel(c: Canvas, r: RectF) {
        val rad = dp(Ui.RADIUS)
        c.drawRoundRect(r, rad, rad, panelFill)
        val half = dp(Ui.STROKE) / 2f
        panelLine.strokeWidth = dp(Ui.STROKE)
        val inset = RectF(r.left + half, r.top + half, r.right - half, r.bottom - half)
        c.drawRoundRect(inset, rad - half, rad - half, panelLine)
    }

    private fun item(c: Canvas, r: RectF, icon: Icon, on: Boolean) {
        if (on) c.drawRoundRect(r, dp(Ui.INNER), dp(Ui.INNER), itemFill)
        Icons.draw(c, icon, r, if (on) Ui.BLACK else Ui.WHITE)
    }

    // ------------------------------------------------------------------ touch

    private fun hit(x: Float, y: Float): Target? {
        val menu = menuPanel()
        if (menu.contains(x, y)) return Target.Menu
        if (menuOpen) {
            if (y >= listTop() - dp(Ui.MARGIN) / 2f) {
                for (i in projects.indices) if (row(i).contains(x, y)) return Target.Row(i)
            }
            return Target.List
        }
        val act = actionPanel()
        if (act.contains(x, y)) {
            return when (((y - act.top - dp(Ui.PAD)) / dp(Ui.ITEM)).toInt().coerceIn(0, 2)) {
                0 -> Target.Undo
                1 -> Target.Redo
                else -> Target.Save
            }
        }
        val dock = dockPanel()
        if (dock.contains(x, y)) {
            val i = ((x - dock.left - dp(Ui.PAD)) / dp(Ui.ITEM)).toInt().coerceIn(0, tools.size - 1)
            return Target.ToolItem(tools[i].first)
        }
        return null
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                pressed = hit(e.x, e.y) ?: return false
                downX = e.x; downY = e.y; lastY = e.y
                scrolling = false
                invalidate()
            }
            MotionEvent.ACTION_MOVE -> {
                val p = pressed ?: return true
                if (menuOpen && (p is Target.Row || p is Target.List)) {
                    if (!scrolling && abs(e.y - downY) > dp(8f)) scrolling = true
                    if (scrolling) {
                        scroll = (scroll - (e.y - lastY)).coerceIn(0f, maxScroll())
                        invalidate()
                    }
                }
                lastY = e.y
            }
            MotionEvent.ACTION_UP -> {
                val p = pressed
                pressed = null
                if (p != null && !scrolling) {
                    val now = hit(e.x, e.y)
                    if (same(p, now)) activate(p)
                }
                scrolling = false
                invalidate()
            }
            MotionEvent.ACTION_CANCEL -> { pressed = null; scrolling = false; invalidate() }
        }
        return true
    }

    private fun same(a: Target, b: Target?): Boolean = when (a) {
        is Target.ToolItem -> b is Target.ToolItem && b.tool == a.tool
        is Target.Row -> b is Target.Row && b.index == a.index
        else -> a == b
    }

    private fun activate(t: Target) {
        when (t) {
            Target.Menu -> setMenu(!menuOpen)
            is Target.ToolItem -> state.tool = t.tool
            Target.Undo -> host.onUndo()
            Target.Redo -> host.onRedo()
            Target.Save -> save()
            is Target.Row -> projects.getOrNull(t.index)?.let {
                host.onOpenProject(it)
                setMenu(false)
            }
            Target.List -> Unit
        }
    }

    /** Saves and flashes the save button, as tapping it does. */
    fun save() {
        if (!host.onSave()) return
        flashSave = true
        invalidate()
        postDelayed({ flashSave = false; invalidate() }, 200)
    }

    fun setMenu(open: Boolean) {
        menuOpen = open
        if (open) {
            projects = state.projects()
            scroll = 0f
        }
        invalidate()
    }

    val isMenuOpen get() = menuOpen
}
