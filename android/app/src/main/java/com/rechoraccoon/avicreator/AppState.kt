package com.rechoraccoon.avicreator

import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.InputStream
import java.util.UUID
import java.util.zip.ZipInputStream

enum class Tool { SELECT, PAINT, POLYGON, MODEL, AVATAR }

/**
 * A project folder: project.json, the imported model (model.fbx or model.blend; a Unity package is unpacked
 * into model.fbx, textures/ and materials.txt; a .mavi file from Unity into scene.bin, manifest.json, textures/
 * and layers/), thumb.png for its tile, and paint.bin for its layers.
 */
class Project(val id: String, val name: String, val dir: File) {
    val model get() = File(dir, "scene.bin").takeIf { it.exists() }
        ?: File(dir, "model.blend").takeIf { it.exists() } ?: File(dir, "model.fbx")
    /** Sent from Unity by the Mobile Avi Creator package, so it can be sent back. */
    val fromUnity get() = File(dir, "manifest.json").exists()
    val thumbnail get() = File(dir, "thumb.png")
    /** The painter's layers. */
    val paint get() = File(dir, "paint.bin")
}

/** Everything the save button keeps, written to disk in one piece so a save is never half done. */
class AppState(private val dir: File) {
    var tool = Tool.SELECT
        set(value) {
            if (field == value) return
            field = value
            onToolChanged?.invoke(value)
        }
    /** Runs whenever the selected tool changes, from the dock, a key or a load. */
    var onToolChanged: ((Tool) -> Unit)? = null
    var project: String? = null
    var camera: FloatArray? = null

    private val file get() = File(dir, "state.json")
    private val projectsDir get() = File(dir, "projects")

    /** The user's projects, newest first. Each lives in its own folder with a project.json. */
    fun projects(): List<Project> {
        val folders = projectsDir.listFiles { f -> f.isDirectory } ?: return emptyList()
        return folders.sortedByDescending { it.lastModified() }.map { f ->
            val name = runCatching { JSONObject(File(f, "project.json").readText()).optString("name") }.getOrNull()
            Project(f.name, if (name.isNullOrEmpty()) f.name else name, f)
        }
    }

    fun project(id: String): Project? = projects().firstOrNull { it.id == id }

    /**
     * Copies a picked model file (extension fbx, blend, unitypackage or mavi) into a new project folder, unpacking a
     * Unity package or .mavi file on the way. Slow for big files: call off the UI thread. Returns null if anything fails,
     * leaving nothing behind.
     */
    fun createProject(name: String, extension: String, source: InputStream): Project? {
        val id = UUID.randomUUID().toString()
        val dir = File(projectsDir, id)
        val project = Project(id, name, dir)
        val ok = runCatching {
            dir.mkdirs()
            val target = File(dir, when (extension) {
                "unitypackage" -> "source.unitypackage"
                "mavi" -> "source.mavi"
                else -> "model.$extension"
            })
            source.use { input -> target.outputStream().use { out -> input.copyTo(out); out.fd.sync() } }
            if (extension == "unitypackage") {
                val unpacked = Core.importPackage(target.path, dir.path)
                target.delete()
                if (!unpacked) error("package")
            }
            if (extension == "mavi") {
                unzip(target, dir)
                target.delete()
                if (!File(dir, "scene.bin").exists()) error("mavi")
            }
            writeAtomic(File(dir, "project.json"), JSONObject().put("version", 1).put("name", name).toString(2)) || error("write")
        }.isSuccess
        if (!ok) { dir.deleteRecursively(); return null }
        return project
    }

    /** Unpacks a zip into a folder, refusing entries that would land outside it. */
    private fun unzip(zip: File, dir: File) {
        val root = dir.canonicalPath + File.separator
        ZipInputStream(zip.inputStream().buffered()).use { input ->
            while (true) {
                val entry = input.nextEntry ?: break
                val out = File(dir, entry.name).canonicalFile
                if (!out.path.startsWith(root)) error("zip")
                if (entry.isDirectory) { out.mkdirs(); continue }
                out.parentFile?.mkdirs()
                out.outputStream().use { input.copyTo(it) }
            }
        }
    }

    fun deleteProject(project: Project) { project.dir.deleteRecursively() }

    fun load() {
        val json = runCatching { JSONObject(file.readText()) }.getOrNull() ?: return
        tool = runCatching { Tool.valueOf(json.getString("tool")) }.getOrDefault(Tool.SELECT)
        project = json.optString("project").ifEmpty { null }
        camera = json.optJSONArray("camera")?.let { a ->
            if (a.length() == 6) FloatArray(6) { a.getDouble(it).toFloat() } else null
        }
    }

    fun save(): Boolean {
        val json = JSONObject()
        json.put("version", 1)
        json.put("tool", tool.name)
        project?.let { json.put("project", it) }
        camera?.let { c -> json.put("camera", JSONArray().apply { c.forEach { put(it.toDouble()) } }) }
        return writeAtomic(file, json.toString(2))
    }

    private fun writeAtomic(target: File, text: String): Boolean = runCatching {
        target.parentFile?.mkdirs()
        val tmp = File(target.parentFile, target.name + ".tmp")
        tmp.outputStream().use { out ->
            out.write(text.toByteArray())
            out.fd.sync()
        }
        if (!tmp.renameTo(target)) error("rename failed")
    }.isSuccess
}
