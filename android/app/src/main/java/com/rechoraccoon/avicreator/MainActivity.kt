package com.rechoraccoon.avicreator

import android.annotation.SuppressLint
import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.ContentValues
import android.content.Intent
import android.graphics.Color
import android.graphics.Rect
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.MediaStore
import android.provider.OpenableColumns
import android.util.Base64
import android.view.HapticFeedbackConstants
import android.view.InputDevice
import android.view.KeyEvent
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.webkit.ConsoleMessage
import android.webkit.JavascriptInterface
import android.webkit.JsPromptResult
import android.webkit.JsResult
import android.webkit.RenderProcessGoneDetail
import android.webkit.ValueCallback
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.EditText
import android.widget.FrameLayout
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.IOException
import java.io.OutputStream
import java.util.concurrent.ConcurrentHashMap

/** Full screen host for web/: serves it from the assets, picks files, and writes exports to Downloads. */
class MainActivity : Activity() {
    private lateinit var web: WebView
    private lateinit var frame: FrameLayout
    private var chooser: ValueCallback<Array<Uri>>? = null
    private var shared: Uri? = null
    private var ready = false
    private var insetCss = ""
    private val saves = ConcurrentHashMap<String, Save>()

    private class Save(val uri: Uri, val out: OutputStream)

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        frame = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        setContentView(frame)
        if (Build.VERSION.SDK_INT >= 30) window.setDecorFitsSystemWindows(false)
        frame.setOnApplyWindowInsetsListener { _, insets -> onInsets(insets); insets }
        // Strokes may start at the very edge, so the back gesture stays out of the way.
        frame.addOnLayoutChangeListener { v, l, t, r, b, _, _, _, _ -> v.systemGestureExclusionRects = listOf(Rect(0, 0, r - l, b - t)) }
        hideBars()
        if (intent.getBooleanExtra("inspect", false)) WebView.setWebContentsDebuggingEnabled(true) // for tools/test/android.js, over adb
        if (state == null) take(intent)
        start()
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun start() {
        ready = false
        web = WebView(this).apply {
            setBackgroundColor(Color.BLACK)
            overScrollMode = View.OVER_SCROLL_NEVER
            isVerticalScrollBarEnabled = false
            isHorizontalScrollBarEnabled = false
            isLongClickable = false
            setOnLongClickListener { true }
            isHapticFeedbackEnabled = true
            settings.apply {
                javaScriptEnabled = true
                domStorageEnabled = true
                allowFileAccess = false
                textZoom = 100
                setSupportZoom(false)
            }
            addJavascriptInterface(Host(), "AndroidHost")
            webViewClient = Client()
            webChromeClient = Chrome()
        }
        frame.addView(web, FrameLayout.LayoutParams(-1, -1))
        web.requestFocus() // so a keyboard works before the first touch
        web.loadUrl("$ORIGIN/index.html")
    }

    private fun hideBars() {
        if (Build.VERSION.SDK_INT >= 30) {
            window.insetsController?.apply {
                systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                hide(WindowInsets.Type.systemBars())
            }
        } else {
            @Suppress("DEPRECATION")
            window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }

    /** Tells the page how far the camera cutout reaches in, and lifts it above the keyboard. */
    private fun onInsets(insets: WindowInsets) {
        val d = resources.displayMetrics.density
        val cut = insets.displayCutout
        insetCss = listOf("st" to cut?.safeInsetTop, "sb" to cut?.safeInsetBottom, "sl" to cut?.safeInsetLeft, "sr" to cut?.safeInsetRight)
            .joinToString("") { (k, v) -> "document.documentElement.style.setProperty('--$k','${(v ?: 0) / d}px');" }
        if (Build.VERSION.SDK_INT >= 30) frame.setPadding(0, 0, 0, insets.getInsets(WindowInsets.Type.ime()).bottom)
        if (ready) web.evaluateJavascript(insetCss, null)
    }

    override fun onWindowFocusChanged(focus: Boolean) {
        super.onWindowFocusChanged(focus)
        if (focus) hideBars()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        take(intent)
        if (ready) openShared()
    }

    private fun take(i: Intent?) {
        shared = when (i?.action) {
            Intent.ACTION_VIEW -> i.data
            Intent.ACTION_SEND ->
                if (Build.VERSION.SDK_INT >= 33) i.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)
                else @Suppress("DEPRECATION") i.getParcelableExtra(Intent.EXTRA_STREAM)
            else -> null
        } ?: shared
    }

    private fun openShared() {
        val uri = shared ?: return
        web.evaluateJavascript("appOpen('$ORIGIN/shared?${System.nanoTime()}',${JSONObject.quote(nameOf(uri))})", null)
    }

    private fun nameOf(uri: Uri): String {
        try {
            contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use {
                if (it.moveToFirst()) it.getString(0)?.let { n -> return n }
            }
        } catch (_: Exception) {
        }
        return uri.lastPathSegment ?: "avatar.zip"
    }

    @Deprecated("Deprecated in Java")
    /** Some phones send a right click as Back as well; the app uses that button to orbit. */
    override fun dispatchKeyEvent(e: KeyEvent): Boolean =
        (e.keyCode == KeyEvent.KEYCODE_BACK && e.isFromSource(InputDevice.SOURCE_MOUSE)) || super.dispatchKeyEvent(e)

    override fun onBackPressed() {
        if (ready) web.evaluateJavascript("appBack()", null) else moveTaskToBack(true)
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(request: Int, result: Int, data: Intent?) {
        super.onActivityResult(request, result, data)
        if (request != PICK) return
        val picked = ArrayList<Uri>()
        if (result == RESULT_OK && data != null) {
            val clip = data.clipData
            if (clip != null) for (i in 0 until clip.itemCount) clip.getItemAt(i).uri?.let(picked::add)
            else data.data?.let(picked::add)
        }
        chooser?.onReceiveValue(if (picked.isEmpty()) null else picked.toTypedArray())
        chooser = null
    }

    override fun onDestroy() {
        saves.keys.toList().forEach(::abort)
        frame.removeAllViews()
        web.destroy()
        super.onDestroy()
    }

    private inner class Client : WebViewClient() {
        override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest) = !request.url.toString().startsWith(ORIGIN)

        override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse {
            val url = request.url
            if (url.host != HOST) return answer(403)
            val path = url.path.orEmpty().trimStart('/').ifEmpty { "index.html" }
            return try {
                if (path == "shared") {
                    val stream = shared?.let { contentResolver.openInputStream(it) } ?: return answer(404)
                    shared = null
                    WebResourceResponse("application/octet-stream", null, 200, "OK", NO_CACHE, stream)
                } else {
                    val type = TYPES[path.substringAfterLast('.')] ?: "application/octet-stream"
                    WebResourceResponse(type, if (type.startsWith("image")) null else "utf-8", 200, "OK", NO_CACHE, assets.open(path))
                }
            } catch (_: Exception) {
                answer(404)
            }
        }

        private fun answer(code: Int) =
            WebResourceResponse("text/plain", "utf-8", code, "Unavailable", emptyMap(), ByteArrayInputStream(ByteArray(0)))

        /** Android reclaimed the page's memory: everything is saved, so load it again. */
        override fun onRenderProcessGone(view: WebView, detail: RenderProcessGoneDetail): Boolean {
            frame.removeView(view)
            view.destroy()
            chooser = null
            start()
            return true
        }
    }

    private inner class Chrome : WebChromeClient() {
        override fun onShowFileChooser(view: WebView, callback: ValueCallback<Array<Uri>>, params: FileChooserParams): Boolean {
            chooser?.onReceiveValue(null)
            chooser = callback
            val types = params.acceptTypes.filter { it.isNotBlank() }
            val pick = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type = if (types.isNotEmpty() && types.all { it.startsWith("image/") }) "image/*" else "*/*"
                putExtra(Intent.EXTRA_ALLOW_MULTIPLE, params.mode == FileChooserParams.MODE_OPEN_MULTIPLE)
            }
            try {
                @Suppress("DEPRECATION")
                startActivityForResult(pick, PICK)
            } catch (_: ActivityNotFoundException) {
                chooser = null
                return false
            }
            return true
        }

        override fun onJsConfirm(view: WebView, url: String, message: String, result: JsResult): Boolean {
            dialog(message, { result.confirm() }, { result.cancel() })
            return true
        }

        override fun onJsAlert(view: WebView, url: String, message: String, result: JsResult): Boolean {
            dialog(message, { result.confirm() }, { result.cancel() })
            return true
        }

        override fun onJsPrompt(view: WebView, url: String, message: String, value: String?, result: JsPromptResult): Boolean {
            val edit = EditText(this@MainActivity).apply {
                setText(value)
                setSingleLine()
                selectAll()
            }
            val pad = (20 * resources.displayMetrics.density).toInt()
            val box = FrameLayout(this@MainActivity).apply {
                setPadding(pad, pad / 2, pad, 0)
                addView(edit)
            }
            dialog(message, { result.confirm(edit.text.toString()) }, { result.cancel() }, box)
            edit.requestFocus()
            return true
        }

        private fun dialog(message: String, yes: () -> Unit, no: () -> Unit, content: View? = null) {
            val d = AlertDialog.Builder(this@MainActivity, R.style.Dialog)
                .setTitle(message)
                .setPositiveButton(android.R.string.ok) { _, _ -> yes() }
                .setNegativeButton(android.R.string.cancel) { _, _ -> no() }
                .setOnCancelListener { no() }
                .apply { if (content != null) setView(content) }
                .create()
            if (content != null) d.window?.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE)
            d.show()
        }

        override fun onConsoleMessage(message: ConsoleMessage): Boolean {
            android.util.Log.println(
                if (message.messageLevel() == ConsoleMessage.MessageLevel.ERROR) android.util.Log.ERROR else android.util.Log.INFO,
                "AviCreator", "${message.message()} (${message.sourceId()}:${message.lineNumber()})",
            )
            return true
        }
    }

    private fun abort(id: String) {
        val s = saves.remove(id) ?: return
        try { s.out.close() } catch (_: IOException) { }
        try { contentResolver.delete(s.uri, null, null) } catch (_: Exception) { }
    }

    /** What web/js/host.js calls. Runs on a WebView thread, not the main one. */
    private inner class Host {
        @JavascriptInterface
        fun haptic() = runOnUiThread { web.performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK) }

        @JavascriptInterface
        fun ready() = runOnUiThread {
            ready = true
            web.evaluateJavascript(insetCss, null)
            openShared()
        }

        @JavascriptInterface
        fun exit() = runOnUiThread { moveTaskToBack(true) }

        @JavascriptInterface
        fun saveBegin(name: String, mime: String): String? = try {
            val values = ContentValues().apply {
                put(MediaStore.MediaColumns.DISPLAY_NAME, name)
                put(MediaStore.MediaColumns.MIME_TYPE, mime)
                put(MediaStore.MediaColumns.RELATIVE_PATH, "Download/Avi Creator")
                put(MediaStore.MediaColumns.IS_PENDING, 1)
            }
            val uri = contentResolver.insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, values)!!
            val id = System.nanoTime().toString()
            saves[id] = Save(uri, contentResolver.openOutputStream(uri)!!.buffered(1 shl 18))
            id
        } catch (e: Exception) {
            android.util.Log.e("AviCreator", "save", e)
            null
        }

        @JavascriptInterface
        fun saveChunk(id: String, base64: String): Boolean = try {
            saves.getValue(id).out.write(Base64.decode(base64, Base64.DEFAULT))
            true
        } catch (e: Exception) {
            android.util.Log.e("AviCreator", "save", e)
            false
        }

        @JavascriptInterface
        fun saveAbort(id: String) = abort(id)

        @JavascriptInterface
        fun saveEnd(id: String): String? {
            val s = saves[id] ?: return null
            return try {
                s.out.close()
                contentResolver.update(s.uri, ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }, null, null)
                saves.remove(id)
                s.uri.toString()
            } catch (e: Exception) {
                android.util.Log.e("AviCreator", "save", e)
                abort(id)
                null
            }
        }

        @JavascriptInterface
        fun share(uri: String) = runOnUiThread {
            val u = Uri.parse(uri)
            val send = Intent(Intent.ACTION_SEND).apply {
                type = contentResolver.getType(u) ?: "application/octet-stream"
                putExtra(Intent.EXTRA_STREAM, u)
                clipData = android.content.ClipData.newRawUri(null, u)
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            startActivity(Intent.createChooser(send, null))
        }
    }

    private companion object {
        const val HOST = "app.local"
        const val ORIGIN = "https://$HOST"
        const val PICK = 1
        val NO_CACHE = mapOf("Cache-Control" to "no-store")
        val TYPES = mapOf(
            "html" to "text/html", "js" to "text/javascript", "css" to "text/css",
            "png" to "image/png", "svg" to "image/svg+xml", "json" to "application/json",
        )
    }
}
