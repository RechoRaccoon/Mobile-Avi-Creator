package com.rechoraccoon.avicreator

import android.app.Activity
import android.content.Intent
import android.graphics.Bitmap
import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.util.concurrent.Executors
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class MainActivity : Activity(), Hud.Host {

    private lateinit var state: AppState
    private lateinit var viewport: Viewport
    private lateinit var hud: Hud
    private lateinit var paint: PaintTool
    private lateinit var builder: BuilderTool
    private val io = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    /** A .mavi file built for Unity, waiting for the user to pick where it goes. */
    private var pendingExport: File? = null
    private var exporting = false

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        state = AppState(filesDir).also { it.load() }

        viewport = Viewport(this, state)
        hud = Hud(this, state, this)
        paint = PaintTool(this, state, hud, viewport)
        val root = FrameLayout(this)
        root.setBackgroundColor(Ui.BLACK)
        root.addView(viewport)
        root.addView(hud)
        root.addView(paint)
        builder = BuilderTool(this, viewport, hud, state)
        Input.register(Tool.MODEL, builder)
        root.addView(builder.layer)
        setContentView(root)

        setUpSelection()

        goFullscreen()
        hud.setOnApplyWindowInsetsListener { v, insets ->
            readInsets(insets)
            v.invalidate()
            insets
        }

        // Reopen the last project as it was saved; with none, start on the project grid. A project saved before
        // views were kept per project takes the camera the app kept for it.
        val last = state.project?.let { state.project(it) }
        if (last == null) {
            state.project = null
            hud.setMenu(true)
        } else {
            load(last, fallbackCamera = state.camera, thumbnail = false)
        }
    }

    /**
     * Select tool: picks whole meshes, and its button hides the selected ones (hold to show every mesh again).
     * Polygon tool: picks connected parts, which also keep painting inside them.
     */
    private fun setUpSelection() {
        Input.register(Tool.SELECT, SelectInput(Core.SELECT_MESHES, viewport))
        Input.register(Tool.POLYGON, SelectInput(Core.SELECT_POLYGONS, viewport))
        hud.setToolButtons(Tool.SELECT, listOf(ToolButton(
            Icon.HIDE,
            onTap = { Core.hideSelectedMeshes(); viewport.requestRender() },
            onHold = { Core.unhideAllMeshes(); viewport.requestRender() },
        )))
        SelectInput.onChanged = { hud.invalidate() }
        fun overlayFor(tool: Tool) = when (tool) {
            Tool.SELECT -> Core.SELECT_MESHES
            Tool.POLYGON, Tool.PAINT -> Core.SELECT_POLYGONS  // painting shows the area it is held to, as in Avi Tools
            else -> Core.SELECT_NONE
        }
        state.onToolChanged = { tool ->
            Core.selectSetTool(overlayFor(tool))
            viewport.requestRender()
        }
        Core.selectSetTool(overlayFor(state.tool))
    }

    /**
     * Loads a project's model off the UI thread, with everything its last save kept: the camera, what is selected
     * and hidden, the paint and the Builder's meshes. With no saved camera it takes fallbackCamera, or frames the
     * whole model. A model that will not load sends the user back to the grid.
     */
    private fun load(project: Project, fallbackCamera: FloatArray? = null, thumbnail: Boolean, onFail: () -> Unit = {}) {
        Core.clearModel()
        BuilderCore.load(runCatching { builderFile(project).readText() }.getOrDefault(""))
        val view = runCatching { JSONObject(viewFile(project).readText()) }.getOrNull()
        val camera = view?.optJSONArray("camera")?.let { a ->
            if (a.length() == 6) FloatArray(6) { a.getDouble(it).toFloat() } else null
        } ?: fallbackCamera
        val selection = view?.optString("selection").orEmpty()
        viewport.requestRender()
        io.execute {
            val ok = Core.loadModel(project.model.path)
            if (ok) { if (camera != null) Core.setCamera(camera) else Core.frameModel() }
            if (ok && selection.isNotEmpty()) Core.selectionLoad(selection)
            // A project from Unity starts with the layers Unity sent, until it has its own save.
            if (ok && !Core.paintLoad(project.paint.path) && project.fromUnity) Core.paintImportLayers(project.dir.path)
            main.post {
                if (!ok) {
                    if (state.project == project.id) state.project = null
                    onFail()
                    hud.setMenu(true)
                    return@post
                }
                setAvatarButtons(project)
                viewport.requestRender()
                if (thumbnail) saveThumbnail(project)
            }
        }
    }

    /** Avatar tool: a project that came from Unity gets a button that sends it back. */
    private fun setAvatarButtons(project: Project) {
        hud.setToolButtons(Tool.AVATAR,
            if (project.fromUnity) listOf(ToolButton(Icon.SEND, onTap = { sendToUnity(project) })) else emptyList())
    }

    /** Saves, packs the paint and builder meshes into a .mavi file, then asks where to put it. */
    private fun sendToUnity(project: Project) {
        if (exporting) return
        exporting = true
        saveAll()
        io.execute {  // after the save's own writes, which are queued on the same thread
            val file = runCatching { packForUnity(project) }.getOrNull()
            main.post {
                exporting = false
                if (file == null) return@post
                pendingExport = file
                val pick = Intent(Intent.ACTION_CREATE_DOCUMENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType("application/octet-stream")
                    .putExtra(Intent.EXTRA_TITLE, "${project.name}.mavi")
                @Suppress("DEPRECATION")
                runCatching { startActivityForResult(pick, SAVE_MAVI) }
            }
        }
    }

    /** What Unity's Receive from Phone reads: manifest.json, builder.txt and paint/. IO thread. */
    private fun packForUnity(project: Project): File {
        val paintDir = File(cacheDir, "mavi-paint")
        paintDir.deleteRecursively()
        if (!Core.paintExport(paintDir.path)) error("paint")
        val out = File(cacheDir, "send.mavi")
        ZipOutputStream(out.outputStream().buffered()).use { zip ->
            fun add(name: String, file: File) {
                zip.putNextEntry(ZipEntry(name))
                file.inputStream().use { it.copyTo(zip) }
                zip.closeEntry()
            }
            add("manifest.json", File(project.dir, "manifest.json"))
            builderFile(project).takeIf { it.exists() }?.let { add("builder.txt", it) }
            paintDir.listFiles()?.sortedBy { it.name }?.forEach { add("paint/" + it.name, it) }
        }
        paintDir.deleteRecursively()
        return out
    }

    /** A project's tile cover: the view at its last save. */
    private fun saveThumbnail(project: Project) {
        viewport.capture(THUMB) { bmp -> io.execute { writePng(bmp, project.thumbnail) } }
    }

    private fun writeText(text: String, target: File) {
        runCatching {
            val tmp = File(target.parentFile, target.name + ".tmp")
            tmp.outputStream().use { it.write(text.toByteArray()); it.fd.sync() }
            tmp.renameTo(target)
        }
    }

    private fun writePng(bmp: Bitmap, target: File) {
        runCatching {
            val tmp = File(target.parentFile, target.name + ".tmp")
            tmp.outputStream().use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it); it.fd.sync() }
            tmp.renameTo(target)
        }
    }

    @Suppress("DEPRECATION")
    private fun goFullscreen() {
        if (Build.VERSION.SDK_INT >= 28) {
            window.attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            window.insetsController?.let {
                it.hide(WindowInsets.Type.systemBars())
                it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else {
            window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
                View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or
                View.SYSTEM_UI_FLAG_LAYOUT_STABLE or View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }

    /** Keeps the UI clear of camera cutouts and rounded screen corners. */
    @Suppress("DEPRECATION")
    private fun readInsets(insets: WindowInsets) {
        if (Build.VERSION.SDK_INT >= 30) {
            val i = insets.getInsets(WindowInsets.Type.displayCutout() or WindowInsets.Type.systemBars())
            hud.insetLeft = i.left.toFloat(); hud.insetTop = i.top.toFloat()
            hud.insetRight = i.right.toFloat(); hud.insetBottom = i.bottom.toFloat()
        } else if (Build.VERSION.SDK_INT >= 28) {
            val c = insets.displayCutout
            hud.insetLeft = (c?.safeInsetLeft ?: 0).toFloat(); hud.insetTop = (c?.safeInsetTop ?: 0).toFloat()
            hud.insetRight = (c?.safeInsetRight ?: 0).toFloat(); hud.insetBottom = (c?.safeInsetBottom ?: 0).toFloat()
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) goFullscreen()
    }

    override fun onResume() {
        super.onResume()
        viewport.onResume()
        // The app stays in portrait; held sideways, the model view and the icons turn instead of the buttons moving.
        Upright.start(this) {
            viewport.requestRender()
            hud.invalidate()
            paint.invalidate()
            builder.layer.invalidate()
        }
    }

    override fun onPause() {
        Upright.stop()
        viewport.onPause()
        super.onPause()
    }

    @Deprecated("Activity back handling")
    override fun onBackPressed() {
        if (hud.isMenuOpen && state.project != null) hud.setMenu(false)
        else @Suppress("DEPRECATION") super.onBackPressed()
    }

    // ------------------------------------------------------------------ keyboard

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (Input.keyGrab?.invoke(e) == true) return true
        if (e.action == KeyEvent.ACTION_DOWN && shortcut(e)) return true
        // Esc is ours alone, so it never falls back to the back key and leaves the app.
        if (e.keyCode == KeyEvent.KEYCODE_ESCAPE) return true
        return super.dispatchKeyEvent(e)
    }

    /** Shared shortcuts first, then the selected tool's keys. */
    private fun shortcut(e: KeyEvent): Boolean {
        val code = e.keyCode
        if (code == KeyEvent.KEYCODE_ESCAPE) {
            if (e.repeatCount == 0) escape()
            return true
        }
        if (hud.isMenuOpen) return false

        val ctrl = e.isCtrlPressed || e.isMetaPressed
        if (ctrl && !e.isAltPressed) when (code) {
            KeyEvent.KEYCODE_Z -> { if (e.isShiftPressed) onRedo() else onUndo(); return true }
            KeyEvent.KEYCODE_Y -> { onRedo(); return true }
            KeyEvent.KEYCODE_S -> { if (e.repeatCount == 0) hud.save(); return true }
        }

        // 1 to 5 pick tools in dock order.
        val tools = Tool.values()
        val index = code - KeyEvent.KEYCODE_1
        if (!ctrl && !e.isAltPressed && !e.isShiftPressed && index in tools.indices) {
            if (e.repeatCount == 0) setTool(tools[index])
            return true
        }

        return Input.of(state.tool)?.onKey(code, e) == true
    }

    /** Esc closes the tool's popup or cancels what it is doing, otherwise goes back from the project list. */
    private fun escape() {
        if (!hud.isMenuOpen && Input.of(state.tool)?.onCancel() == true) {
            viewport.requestRender()
            hud.invalidate()
            return
        }
        if (hud.isMenuOpen && state.project != null) hud.setMenu(false)
    }

    private fun setTool(tool: Tool) {
        if (tool == state.tool) return
        viewport.cancelPress()
        state.tool = tool
        hud.invalidate()
    }

    // ------------------------------------------------------------------ Hud.Host

    override fun onUndo() {
        // The Builder keeps its own history; the other tools share the core's.
        if (state.tool == Tool.MODEL) { if (BuilderCore.undo()) changed() } else if (Core.undo()) changed()
    }

    override fun onRedo() {
        if (state.tool == Tool.MODEL) { if (BuilderCore.redo()) changed() } else if (Core.redo()) changed()
    }

    private fun changed() {
        viewport.requestRender()
        paint.refresh()
        hud.invalidate()
    }

    /** Meshes made with the Builder, kept beside the project's model. */
    private fun builderFile(project: Project) = File(project.dir, "builder.txt")

    /** The project's camera, and what is selected and hidden on its model. */
    private fun viewFile(project: Project) = File(project.dir, "view.json")

    /** Keeps everything about the open project: paint, Builder meshes, camera, selection and hidden meshes. */
    private fun saveAll(): Boolean {
        val camera = Core.getCamera()
        state.camera = camera
        state.project?.let { id ->
            state.project(id)?.let { p ->
                saveThumbnail(p)
                io.execute { Core.paintSave(p.paint.path) }
                val text = BuilderCore.save()
                io.execute { writeText(text, builderFile(p)) }
                val view = JSONObject()
                    .put("version", 1)
                    .put("camera", JSONArray().apply { camera.forEach { put(it.toDouble()) } })
                    .put("selection", Core.selectionSave())
                    .toString(2)
                io.execute { writeText(view, viewFile(p)) }
            }
        }
        return state.save()
    }

    override fun onSave(): Boolean = saveAll()

    override fun onOpenProject(project: Project) {
        state.project = project.id
        hud.setMenu(false)
        load(project, thumbnail = false)
    }

    override fun onCreateProject() {
        val pick = Intent(Intent.ACTION_OPEN_DOCUMENT)
            .addCategory(Intent.CATEGORY_OPENABLE)
            .setType("*/*")  // .fbx, .blend and .unitypackage have no MIME types every file app agrees on
        @Suppress("DEPRECATION")
        runCatching { startActivityForResult(pick, PICK_MODEL) }
    }

    @Deprecated("Activity result handling")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        @Suppress("DEPRECATION")
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode == SAVE_MAVI) {
            val file = pendingExport ?: return
            pendingExport = null
            val uri = data?.data
            io.execute {
                if (resultCode == RESULT_OK && uri != null) runCatching {
                    contentResolver.openOutputStream(uri, "wt")?.use { out -> file.inputStream().use { it.copyTo(out) } }
                }
                file.delete()
            }
            return
        }
        if (requestCode != PICK_MODEL || resultCode != RESULT_OK) return
        val uri = data?.data ?: return
        io.execute {
            val file = displayName(uri) ?: ""
            val extension = file.substringAfterLast('.', "").lowercase()
            if (extension !in MODEL_TYPES) return@execute
            val input = runCatching { contentResolver.openInputStream(uri) }.getOrNull() ?: return@execute
            val project = state.createProject(file.substringBeforeLast('.'), extension, input) ?: return@execute
            main.post {
                state.project = project.id
                hud.setMenu(false)
                // Creating a project is its first save, so its tile gets a cover straight away.
                load(project, thumbnail = true, onFail = { state.deleteProject(project) })
            }
        }
    }

    private fun displayName(uri: android.net.Uri): String? = runCatching {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) else null
        }
    }.getOrNull() ?: uri.lastPathSegment?.substringAfterLast('/')

    private companion object {
        const val PICK_MODEL = 1
        const val SAVE_MAVI = 2
        val MODEL_TYPES = setOf("fbx", "blend", "unitypackage", "mavi")
        const val THUMB = 512
    }
}
