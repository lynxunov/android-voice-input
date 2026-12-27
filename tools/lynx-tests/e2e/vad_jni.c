#include <jni.h>
#include "webrtc/common_audio/vad/include/webrtc_vad.h"
JNIEXPORT jlong JNICALL Java_com_konovalov_vad_NativeVad_create(JNIEnv *e, jclass c, jint mode) {
    VadInst *v; WebRtcVad_Create(&v); WebRtcVad_Init(v); WebRtcVad_set_mode(v, mode); return (jlong)v;
}
JNIEXPORT jboolean JNICALL Java_com_konovalov_vad_NativeVad_process(JNIEnv *e, jclass c, jlong h, jshortArray f) {
    jshort *p = (*e)->GetShortArrayElements(e, f, 0);
    int r = WebRtcVad_Process((VadInst *)h, 16000, p, (*e)->GetArrayLength(e, f));
    (*e)->ReleaseShortArrayElements(e, f, p, JNI_ABORT); return r == 1;
}
JNIEXPORT void JNICALL Java_com_konovalov_vad_NativeVad_free(JNIEnv *e, jclass c, jlong h) { WebRtcVad_Free((VadInst *)h); }
