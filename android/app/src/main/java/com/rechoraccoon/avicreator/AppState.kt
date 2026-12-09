package com.rechoraccoon.avicreator

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

enum class Tool { SELECT, PAINT, POLYGON, MODEL, AVATAR }

class Project(val id: String, val name: String)

/** Everything the save button keeps, written to disk in one piece so a save is never half done. */
class AppState(private val dir: File) {
    var tool = Tool.SELECT
    var project: String? = null
    var camera: FloatArray? = null

    private val file get() = File(dir, "state.json")
    private val projectsDir get() = File(dir, "projects")

    /** The user's projects, newest first. Each lives in its own folder with a project.json. */
    fun projects(): List<Project> {
        val folders = projectsDir.listFiles { f -> f.isDirectory } ?: return emptyList()
        return folders.sortedByDescending { it.lastModified() }.map { f ->
            val name = runCatching { JSONObject(File(f, "project.json").readText()).optString("name") }.getOrNull()
            Project(f.name, if (name.isNullOrEmpty()) f.name else name)
        }
    }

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
