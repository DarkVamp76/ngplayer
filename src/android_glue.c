/* Android: what the touch layout of main.c needs from the system, through JNI (the Java side is NgActivity.java):
 * the safe-area insets (status bar, navigation bar, display cutout) and the system file dialog. */
#ifdef __ANDROID__
#include <jni.h>
#include <SDL.h>

/* 0 = filled in (pixels, the SDL window of Android is counted in pixels), 1 = not known */
int android_safe_insets(float *l, float *t, float *r, float *b) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act = (jobject)SDL_AndroidGetActivity();
    int rc = 1;
    if (!env || !act) return 1;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID m = (*env)->GetMethodID(env, cls, "getInsets", "()[I");
    if (m) {
        jintArray a = (jintArray)(*env)->CallObjectMethod(env, act, m);
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        else if (a) { jint v[4]; (*env)->GetIntArrayRegion(env, a, 0, 4, v); *l = (float)v[0]; *t = (float)v[1]; *r = (float)v[2]; *b = (float)v[3]; rc = 0; (*env)->DeleteLocalRef(env, a); }
    }
    (*env)->DeleteLocalRef(env, cls); (*env)->DeleteLocalRef(env, act);
    return rc;
}

void android_pick_files(void) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
    jobject act = (jobject)SDL_AndroidGetActivity();
    if (!env || !act) return;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID m = (*env)->GetMethodID(env, cls, "pickFiles", "()V");
    if (m) { (*env)->CallVoidMethod(env, act, m); if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env); }
    (*env)->DeleteLocalRef(env, cls); (*env)->DeleteLocalRef(env, act);
}
#endif
