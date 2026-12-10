// Bridge between the Android UI and the shared core.
#include <jni.h>

#include "renderer.h"

namespace {
avi::Renderer gRenderer;
}

#define AVI_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_com_rechoraccoon_avicreator_Core_##name

AVI_JNI(void, surfaceCreated)(JNIEnv*, jclass) { gRenderer.surfaceCreated(); }
AVI_JNI(void, resize)(JNIEnv*, jclass, jint w, jint h) { gRenderer.resize(w, h); }
AVI_JNI(void, draw)(JNIEnv*, jclass) { gRenderer.draw(); }
AVI_JNI(void, orbit)(JNIEnv*, jclass, jfloat dx, jfloat dy) { gRenderer.orbit(dx, dy); }
AVI_JNI(void, zoom)(JNIEnv*, jclass, jfloat s) { gRenderer.zoom(s); }
AVI_JNI(void, pan)(JNIEnv*, jclass, jfloat dx, jfloat dy) { gRenderer.pan(dx, dy); }
AVI_JNI(void, zoomAt)(JNIEnv*, jclass, jfloat s, jfloat x, jfloat y) { gRenderer.zoomAt(s, x, y); }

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
