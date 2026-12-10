// Bridge between the Android UI and the shared core.
#include <jni.h>

#include <string>

#include "renderer.h"
#include "scene.h"

namespace {
avi::Renderer gRenderer;
}

namespace avi {
// The one renderer, for other core code that needs the scene or an overlay pass.
Renderer& renderer() { return gRenderer; }
}

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_Core_##name

AVI_JNI(void, surfaceCreated)(JNIEnv*, jclass) { gRenderer.surfaceCreated(); }
AVI_JNI(void, resize)(JNIEnv*, jclass, jint w, jint h) { gRenderer.resize(w, h); }
AVI_JNI(void, draw)(JNIEnv*, jclass) { gRenderer.draw(); }
AVI_JNI(void, orbit)(JNIEnv*, jclass, jfloat dx, jfloat dy) { gRenderer.orbit(dx, dy); }
AVI_JNI(void, zoom)(JNIEnv*, jclass, jfloat s) { gRenderer.zoom(s); }
AVI_JNI(void, pan)(JNIEnv*, jclass, jfloat dx, jfloat dy) { gRenderer.pan(dx, dy); }
AVI_JNI(void, orbitTo)(JNIEnv*, jclass, jfloat yaw, jfloat pitch) { gRenderer.orbitTo(yaw, pitch); }
AVI_JNI(void, setRoll)(JNIEnv*, jclass, jint degrees) { gRenderer.setRoll(degrees); }
AVI_JNI(void, zoomAt)(JNIEnv*, jclass, jfloat s, jfloat x, jfloat y) { gRenderer.zoomAt(s, x, y); }

// Reads an FBX or .blend into the viewport. Slow for big files: call off the UI thread.
AVI_JNI(jboolean, loadModel)(JNIEnv* env, jclass, jstring jpath) {
    const char* c = env->GetStringUTFChars(jpath, nullptr);
    std::string path(c);
    env->ReleaseStringUTFChars(jpath, c);
    std::string error;
    std::shared_ptr<avi::Scene> scene = avi::loadModel(path, &error);
    if (!scene) return JNI_FALSE;
    gRenderer.setScene(scene);
    return JNI_TRUE;
}

AVI_JNI(jboolean, importPackage)(JNIEnv* env, jclass, jstring jpackage, jstring jfolder) {
    auto text = [&](jstring s) {
        const char* c = env->GetStringUTFChars(s, nullptr);
        std::string out(c);
        env->ReleaseStringUTFChars(s, c);
        return out;
    };
    std::string error;
    return avi::importUnityPackage(text(jpackage), text(jfolder), &error) ? JNI_TRUE : JNI_FALSE;
}

AVI_JNI(void, clearModel)(JNIEnv*, jclass) { gRenderer.setScene(nullptr); }
AVI_JNI(void, frameModel)(JNIEnv*, jclass) { gRenderer.frameScene(); }

// The last frame as [width, height, ARGB pixels...], rows top first. Render thread, right after draw().
AVI_JNI(jintArray, snapshot)(JNIEnv* env, jclass) {
    int w = 0, h = 0;
    std::vector<uint8_t> px = gRenderer.readPixels(&w, &h);
    size_t n = size_t(w) * size_t(h);
    jintArray a = env->NewIntArray(jsize(n + 2));
    if (!a) return nullptr;
    std::vector<jint> out(n + 2);
    out[0] = w;
    out[1] = h;
    for (size_t i = 0; i < n; i++) {
        const uint8_t* p = &px[i * 4];
        out[i + 2] = jint(0xFF000000u | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | uint32_t(p[2]));
    }
    env->SetIntArrayRegion(a, 0, jsize(n + 2), out.data());
    return a;
}

// Camera as [yaw, pitch, distance, targetX, targetY, targetZ].
AVI_JNI(jfloatArray, getCamera)(JNIEnv* env, jclass) {
    avi::CameraState s = gRenderer.camera();
    jfloat v[6] = {s.yaw, s.pitch, s.distance, s.target[0], s.target[1], s.target[2]};
    jfloatArray a = env->NewFloatArray(6);
    env->SetFloatArrayRegion(a, 0, 6, v);
    return a;
}

AVI_JNI(void, setCamera)(JNIEnv* env, jclass, jfloatArray a) {
    if (env->GetArrayLength(a) < 6) return;
    jfloat v[6];
    env->GetFloatArrayRegion(a, 0, 6, v);
    avi::CameraState s;
    s.yaw = v[0]; s.pitch = v[1]; s.distance = v[2];
    s.target[0] = v[3]; s.target[1] = v[4]; s.target[2] = v[5];
    gRenderer.setCamera(s);
}
