package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.ceil

/**
 * A button a tool puts in the bottom right corner while it is selected. Several buttons of one tool sit side
 * by side in one panel.
 */
class ToolButton(
    val icon: Icon,
    val onTap: () -> Unit,
    /** Press and hold. Null when holding does nothing beyond a tap. */
    val onHold: (() -> Unit)? = null,
    /** Drawn filled while true, like a selected tool. */
    val isOn: () -> Boolean = { false },
)

/**
 * All of the app's UI, drawn on top of the model. In the editor: the main menu button (top left), undo, redo
 * and save (top right), the tool dock (bottom left) and the selected tool's buttons (bottom right). The main
 * menu is a two column grid of project tiles ending in a plus tile. Touches that miss the UI fall through to
 * the viewport.
 */
@SuppressLint("ViewConstructor")
class Hud(context: Context, private val state: AppState, private val host: Host) : View(context) {

    interface Host {
        fun onUndo()
        fun onRedo()
        fun onSave(): Boolean
        fun onOpenProject(project: Project)
        fun onCreateProject()
    }

    private sealed class Target {
        object Menu : Target()
        class ToolItem(val tool: Tool) : Target()
        object Undo : Target()
        object Redo : Target()
        object Save : Target()
        class ToolButtonItem(val index: Int) : Target()
        class Tile(val index: Int) : Target()
        object Create : Target()
        object Grid : Target()
    }

    private val d = resources.displayMetrics.density
    private fun dp(v: Float) = v * d

    var insetLeft = 0f
    var insetTop = 0f
    var insetRight = 0f
    var insetBottom = 0f

    /** Set by a tool whose popup needs the space, such as the painter's color popup. */
    var dockHidden = false
        set(v) { field = v; invalidate() }

    private val toolButtons = HashMap<Tool, List<ToolButton>>()

    private var menuOpen = false
    private var projects: List<Project> = emptyList()
    private val thumbnails = HashMap<String, Bitmap?>()
    private var scroll = 0f

    private var pressed: Target? = null
    private var held = false
    private var downX = 0f
    private var downY = 0f
    private var lastY = 0f
    private var scrolling = false
    private var flashSave = false

    private val panelFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.BLACK; style = Paint.Style.FILL }
    private val panelLine = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
    private val itemFill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.FILL }
    private val itemLine = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = Ui.WHITE; style = Paint.Style.STROKE }
    private val imagePaint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val clip = Path()

    private val tools = listOf(
        Tool.SELECT to Icon.SELECT,
        Tool.PAINT to Icon.PAINT,
        Tool.POLYGON to Icon.POLYGON,
        Tool.MODEL to Icon.MODEL,
        Tool.AVATAR to Icon.AVATAR,
    )
    private val actions = listOf(Icon.UNDO, Icon.REDO, Icon.SAVE)

    private val holdCheck = Runnable {
        val p = pressed as? Target.ToolButtonItem ?: return@Runnable
        if (scrolling) return@Runnable
        val b = currentToolButtons().getOrNull(p.index) ?: return@Runnable
        val hold = b.onHold ?: return@Runnable
        held = true
        hold()
        invalidate()
    }

    // ------------------------------------------------------------------ tool buttons

    /** What a tool shows in the bottom right corner while it is selected. An empty list shows nothing. */
    fun setToolButtons(tool: Tool, buttons: List<ToolButton>) {
        toolButtons[tool] = buttons
        invalidate()
    }

    private fun currentToolButtons(): List<ToolButton> = toolButtons[state.tool].orEmpty()

    /** The panel holding the selected tool's buttons, for anchoring its popups. Null when it has none. */
    fun toolButtonPanel(): RectF? {
        val n = currentToolButtons().size
        if (n == 0) return null
        val r = width - insetRight - dp(Ui.MARGIN)
        val b = height - insetBottom - dp(Ui.MARGIN)
        return RectF(r - dp(Ui.PAD * 2 + Ui.ITEM * n), b - dp(Ui.PANEL), r, b)
    }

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
        val l = insetLeft + dp(Ui.MARGIN)
        val b = height - insetBottom - dp(Ui.MARGIN)
        return RectF(l, b - dp(Ui.PANEL), l + dp(Ui.PAD * 2 + Ui.ITEM * tools.size), b)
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

    private fun gridTop() = insetTop + dp(Ui.MARGIN)

    private fun tileSize() = (width - insetLeft - insetRight - dp(Ui.MARGIN) * 3) / 2f

    /** Tile i of the grid; the plus tile is the one after the last project. */
    private fun tile(i: Int): RectF {
        val s = tileSize()
        val l = insetLeft + dp(Ui.MARGIN) + (i % 2) * (s + dp(Ui.MARGIN))
        val t = gridTop() + (i / 2) * (s + dp(Ui.MARGIN)) - scroll
        return RectF(l, t, l + s, t + s)
    }

    private fun maxScroll(): Float {
        val rows = ceil((projects.size + 1) / 2f)
        val content = rows * (tileSize() + dp(Ui.MARGIN)) + dp(Ui.MARGIN)
        val room = height - insetBottom - insetTop
        return (content - room).coerceAtLeast(0f)
    }

    // ------------------------------------------------------------------ drawing

    override fun onDraw(c: Canvas) {
        if (menuOpen) {
            drawGrid(c)
            return
        }

        val menu = menuPanel()
        panel(c, menu)
        item(c, itemInRow(menu, 0), Icon.MENU, pressed == Target.Menu)

        val act = actionPanel()
        panel(c, act)
        item(c, itemInColumn(act, 0), Icon.UNDO, pressed == Target.Undo)
        item(c, itemInColumn(act, 1), Icon.REDO, pressed == Target.Redo)
        item(c, itemInColumn(act, 2), Icon.SAVE, pressed == Target.Save || flashSave)

        if (!dockHidden) {
            val dock = dockPanel()
            panel(c, dock)
            tools.forEachIndexed { i, (tool, icon) ->
                val down = (pressed as? Target.ToolItem)?.tool == tool
                item(c, itemInRow(dock, i), icon, state.tool == tool || down)
            }
        }

        toolButtonPanel()?.let { p ->
            panel(c, p)
            currentToolButtons().forEachIndexed { i, b ->
                val down = (pressed as? Target.ToolButtonItem)?.index == i
                item(c, itemInRow(p, i), b.icon, b.isOn() || down)
            }
        }
    }

    private fun drawGrid(c: Canvas) {
        c.drawColor(Ui.BLACK)
        for (i in 0..projects.size) {
            val r = tile(i)
            if (r.bottom < 0f || r.top > height) continue
            panel(c, r)
            val inner = RectF(r.left + dp(Ui.PAD), r.top + dp(Ui.PAD), r.right - dp(Ui.PAD), r.bottom - dp(Ui.PAD))
            val down = !scrolling && when (val p = pressed) {
                is Target.Tile -> p.index == i
                Target.Create -> i == projects.size
                else -> false
            }
            if (i == projects.size) {
                if (down) c.drawRoundRect(inner, dp(Ui.INNER), dp(Ui.INNER), itemFill)
                val box = RectF(inner.centerX() - dp(Ui.ITEM) / 2f, inner.centerY() - dp(Ui.ITEM) / 2f,
                    inner.centerX() + dp(Ui.ITEM) / 2f, inner.centerY() + dp(Ui.ITEM) / 2f)
                Icons.draw(c, Icon.PLUS, box, if (down) Ui.BLACK else Ui.WHITE)
                continue
            }
            thumbnail(projects[i])?.let { bmp ->
                c.save()
                clip.reset()
                clip.addRoundRect(inner, dp(Ui.INNER), dp(Ui.INNER), Path.Direction.CW)
                c.clipPath(clip)
                Upright.turn(c, inner.centerX(), inner.centerY())
                // Cover the tile, cropping the longer side.
                val scale = maxOf(inner.width() / bmp.width, inner.height() / bmp.height)
                val w = bmp.width * scale
                val h = bmp.height * scale
                c.drawBitmap(bmp, null, RectF(inner.centerX() - w / 2f, inner.centerY() - h / 2f,
                    inner.centerX() + w / 2f, inner.centerY() + h / 2f), imagePaint)
                c.restore()
            }
            if (down) {
                itemLine.strokeWidth = dp(Ui.STROKE) * 2f
                val half = itemLine.strokeWidth / 2f
                c.drawRoundRect(RectF(inner.left + half, inner.top + half, inner.right - half, inner.bottom - half),
                    dp(Ui.INNER) - half, dp(Ui.INNER) - half, itemLine)
            }
        }
    }

    private fun thumbnail(p: Project): Bitmap? = thumbnails.getOrPut(p.id) {
        if (p.thumbnail.exists()) runCatching { BitmapFactory.decodeFile(p.thumbnail.path) }.getOrNull() else null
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
        if (menuOpen) {
            for (i in 0..projects.size) {
                if (tile(i).contains(x, y)) return if (i == projects.size) Target.Create else Target.Tile(i)
            }
            return Target.Grid
        }
        if (menuPanel().contains(x, y)) return Target.Menu
        val act = actionPanel()
        if (act.contains(x, y)) {
            return when (((y - act.top - dp(Ui.PAD)) / dp(Ui.ITEM)).toInt().coerceIn(0, 2)) {
                0 -> Target.Undo
                1 -> Target.Redo
                else -> Target.Save
            }
        }
        if (!dockHidden) {
            val dock = dockPanel()
            if (dock.contains(x, y)) {
                val i = ((x - dock.left - dp(Ui.PAD)) / dp(Ui.ITEM)).toInt().coerceIn(0, tools.size - 1)
                return Target.ToolItem(tools[i].first)
            }
        }
        toolButtonPanel()?.let { p ->
            if (p.contains(x, y)) {
                val n = currentToolButtons().size
                return Target.ToolButtonItem(((x - p.left - dp(Ui.PAD)) / dp(Ui.ITEM)).toInt().coerceIn(0, n - 1))
            }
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
                held = false
                if (pressed is Target.ToolButtonItem) postDelayed(holdCheck, HOLD_MS)
                invalidate()
            }
            MotionEvent.ACTION_MOVE -> {
                val p = pressed ?: return true
                if (menuOpen) {
                    if (!scrolling && abs(e.y - downY) > dp(8f)) scrolling = true
                    if (scrolling) {
                        scroll = (scroll - (e.y - lastY)).coerceIn(0f, maxScroll())
                        invalidate()
                    }
                } else if (p is Target.ToolButtonItem && !same(p, hit(e.x, e.y))) {
                    removeCallbacks(holdCheck)
                }
                lastY = e.y
            }
            MotionEvent.ACTION_UP -> {
                removeCallbacks(holdCheck)
                val p = pressed
                pressed = null
                if (p != null && !scrolling && !held) {
                    if (same(p, hit(e.x, e.y))) activate(p)
                }
                scrolling = false
                held = false
                invalidate()
            }
            MotionEvent.ACTION_CANCEL -> {
                removeCallbacks(holdCheck)
                pressed = null; scrolling = false; held = false
                invalidate()
            }
        }
        return true
    }

    private fun same(a: Target, b: Target?): Boolean = when (a) {
        is Target.ToolItem -> b is Target.ToolItem && b.tool == a.tool
        is Target.Tile -> b is Target.Tile && b.index == a.index
        is Target.ToolButtonItem -> b is Target.ToolButtonItem && b.index == a.index
        else -> a == b
    }

    private fun activate(t: Target) {
        when (t) {
            Target.Menu -> setMenu(true)
            is Target.ToolItem -> state.tool = t.tool
            Target.Undo -> host.onUndo()
            Target.Redo -> host.onRedo()
            Target.Save -> save()
            is Target.ToolButtonItem -> currentToolButtons().getOrNull(t.index)?.onTap?.invoke()
            is Target.Tile -> projects.getOrNull(t.index)?.let { host.onOpenProject(it) }
            Target.Create -> host.onCreateProject()
            Target.Grid -> Unit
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
            thumbnails.clear()
            scroll = 0f
        }
        invalidate()
    }

    val isMenuOpen get() = menuOpen

    private companion object {
        const val HOLD_MS = 500L
    }
}
