package com.rechoraccoon.avicreator

import android.app.Activity
import android.os.Build
import android.os.Bundle
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout

class MainActivity : Activity(), Hud.Host {

    private lateinit var state: AppState
    private lateinit var viewport: Viewport
    private lateinit var hud: Hud

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        state = AppState(filesDir).also { it.load() }
        state.camera?.let { Core.setCamera(it) }

        viewport = Viewport(this)
        hud = Hud(this, state, this)
        val root = FrameLayout(this)
        root.setBackgroundColor(Ui.BLACK)
        root.addView(viewport)
        root.addView(hud)
        setContentView(root)

        goFullscreen()
        hud.setOnApplyWindowInsetsListener { v, insets ->
            readInsets(insets)
            v.invalidate()
            insets
        }

        // No project open yet: start on the project list.
        if (state.project == null) hud.setMenu(true)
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
    }

    override fun onPause() {
        viewport.onPause()
        super.onPause()
    }

    @Deprecated("Activity back handling")
    override fun onBackPressed() {
        if (hud.isMenuOpen && state.project != null) hud.setMenu(false)
        else @Suppress("DEPRECATION") super.onBackPressed()
    }

    // ------------------------------------------------------------------ Hud.Host

    override fun onUndo() = Unit  // nothing is undoable until editing tools exist

    override fun onRedo() = Unit

    override fun onSave(): Boolean {
        state.camera = Core.getCamera()
        return state.save()
    }

    override fun onOpenProject(project: Project) {
        state.project = project.id
    }
}
