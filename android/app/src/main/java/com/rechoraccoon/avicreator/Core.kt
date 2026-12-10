package com.rechoraccoon.avicreator

/** The shared C++ core: camera and rendering. */
object Core {
    init { System.loadLibrary("avicore") }

    @JvmStatic external fun surfaceCreated()
    @JvmStatic external fun resize(width: Int, height: Int)
    @JvmStatic external fun draw()
    /** dx, dy: a drag as a fraction of the view's height, as the user sees the view. Turns around the orbit pivot. */
    @JvmStatic external fun orbit(dx: Float, dy: Float)
    /** Turns the view to an absolute yaw and pitch around the orbit pivot. */
    @JvmStatic external fun orbitTo(yaw: Float, pitch: Float)
    /**
     * Picks what the next orbit turns around: the model under the point (x, y from 0 to 1, top left first), or the
     * middle of the shown meshes when it misses. Call when a drag starts.
     */
    @JvmStatic external fun orbitPivot(x: Float, y: Float)
    /** Turns the picture by 0, 90, 180 or 270 degrees clockwise, so it stays upright when the phone is held sideways. */
    @JvmStatic external fun setRoll(degrees: Int)
    @JvmStatic external fun zoom(scale: Float)
    @JvmStatic external fun pan(dx: Float, dy: Float)
    /** Zooms toward a point in viewport pixels, which stays under the cursor. */
    @JvmStatic external fun zoomAt(scale: Float, x: Float, y: Float)
    /** Reads an FBX or .blend into the viewport. Slow for big files: call off the UI thread. */
    @JvmStatic external fun loadModel(path: String): Boolean
    @JvmStatic external fun clearModel()
    /** Unpacks a .unitypackage into a project folder as model.fbx with its textures. Off the UI thread. */
    @JvmStatic external fun importPackage(packagePath: String, folder: String): Boolean
    /** Points the camera at the whole model. */
    @JvmStatic external fun frameModel()
    /** The last frame as [width, height, ARGB pixels...], rows top first. GL thread, right after draw(). */
    @JvmStatic external fun snapshot(): IntArray?
    /** [yaw, pitch, distance, targetX, targetY, targetZ] */
    @JvmStatic external fun getCamera(): FloatArray
    @JvmStatic external fun setCamera(camera: FloatArray)

    // ---- painting (UI thread unless noted)

    /**
     * Starts a stroke at a viewport point. False when the point misses the model. size is the brush diameter on the
     * model, as a fraction of the model's size, so paint is the same size on the model at any zoom.
     */
    @JvmStatic external fun paintBegin(x: Float, y: Float, width: Int, height: Int, argb: Int, size: Float): Boolean
    /** The brush lying on the surface under a viewport point, as x, y pairs of a ring; null off the model. */
    @JvmStatic external fun paintCursor(x: Float, y: Float, width: Int, height: Int, size: Float): FloatArray?
    /** The brush diameter in pixels at the middle of the model, with the camera as it is now. */
    @JvmStatic external fun paintBrushPixels(height: Int, size: Float): Float
    @JvmStatic external fun paintMove(x: Float, y: Float)
    @JvmStatic external fun paintEnd()
    /** Takes the stroke in progress back. */
    @JvmStatic external fun paintCancel()
    /** Layers are numbered bottom first and span the whole model. */
    @JvmStatic external fun layerCount(): Int
    @JvmStatic external fun activeLayer(): Int
    @JvmStatic external fun setActiveLayer(layer: Int)
    @JvmStatic external fun layerVisible(layer: Int): Boolean
    @JvmStatic external fun setLayerVisible(layer: Int, visible: Boolean)
    @JvmStatic external fun addLayer()
    @JvmStatic external fun deleteLayer(layer: Int)
    @JvmStatic external fun moveLayer(from: Int, to: Int)
    /** Goes up whenever layers or paint change. */
    @JvmStatic external fun paintVersion(): Int
    /** A size x size ARGB preview of a layer. */
    @JvmStatic external fun layerThumbnail(layer: Int, size: Int): IntArray?
    /** Any thread. Makes the model just loaded paintable and puts back its saved layers. */
    @JvmStatic external fun paintLoad(path: String): Boolean
    /** Any thread. */
    @JvmStatic external fun paintSave(path: String): Boolean
    /** Any thread, after paintLoad. Puts back the layers a .mavi file brought from Unity (its layers folder). */
    @JvmStatic external fun paintImportLayers(folder: String): Boolean
    /** Any thread. Writes the paint for Unity into a folder: the changed textures and their layers as PNGs. */
    @JvmStatic external fun paintExport(folder: String): Boolean

    // ---- history shared by every tool

    @JvmStatic external fun undo(): Boolean
    @JvmStatic external fun redo(): Boolean

    // Select and Polygon tools. kind: SELECT_MESHES or SELECT_POLYGONS; x, y from 0 to 1, top left first.
    const val SELECT_NONE = 0
    const val SELECT_MESHES = 1
    const val SELECT_POLYGONS = 2
    const val PRESS_REPLACE = 0
    const val PRESS_TOGGLE = 1
    const val PRESS_TAP = 2

    /** Which selection the overlay shows: the selecting tool that is out, or SELECT_NONE. */
    @JvmStatic external fun selectSetTool(kind: Int)
    /** Starts a press. False when a toggling press found nothing under it. */
    @JvmStatic external fun selectPress(kind: Int, how: Int, x: Float, y: Float): Boolean
    @JvmStatic external fun selectDrag(x: Float, y: Float)
    @JvmStatic external fun selectRelease()
    @JvmStatic external fun selectHover(kind: Int, x: Float, y: Float)
    @JvmStatic external fun selectClearHover()
    /** L / Shift+L: select or deselect the part under the point. */
    @JvmStatic external fun selectLinked(kind: Int, select: Boolean, x: Float, y: Float)
    @JvmStatic external fun hideSelectedMeshes()
    @JvmStatic external fun unhideAllMeshes()
    @JvmStatic external fun anyMeshSelected(): Boolean
    @JvmStatic external fun anyMeshHidden(): Boolean
    /** The selection and the hidden meshes as text, saved with the project. Empty with no model. */
    @JvmStatic external fun selectionSave(): String
    /** Any thread, after loadModel. Puts a saved selection and the hidden meshes back, without an undo step. */
    @JvmStatic external fun selectionLoad(text: String): Boolean
}
