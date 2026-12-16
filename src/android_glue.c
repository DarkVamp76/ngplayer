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

#ifdef __ANDROID__
#include <string.h>
/* NewStringUTF wants valid (modified) UTF-8; labels come from module files and may be anything: invalid text becomes ASCII with '?' */
static void clean_utf8(const char *in, char *out, size_t n) {
    size_t o = 0; const unsigned char *p = (const unsigned char *)(in ? in : "");
    while (*p && o + 5 < n) {
        int len = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : 0, ok = len > 0;
        for (int k = 1; ok && k < len; k++) if ((p[k] & 0xC0) != 0x80) ok = 0;
        if (ok && len == 1 && *p < 0x20) ok = 0;
        if (ok) { memcpy(out + o, p, (size_t)len); o += (size_t)len; p += len; } else { out[o++] = '?'; p++; }
    }
    out[o] = 0;
}

void android_media_update(const char *title, const char *artist, const char *album, int playing, double pos, double dur) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv(); jobject act = (jobject)SDL_AndroidGetActivity();
    if (!env || !act) return;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID m = (*env)->GetMethodID(env, cls, "mediaUpdate", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;ZJJ)V");
    if (m) {
        char a[400], b[300], c[300]; clean_utf8(title, a, sizeof a); clean_utf8(artist, b, sizeof b); clean_utf8(album, c, sizeof c);
        jstring ja = (*env)->NewStringUTF(env, a), jb = (*env)->NewStringUTF(env, b), jc = (*env)->NewStringUTF(env, c);
        (*env)->CallVoidMethod(env, act, m, ja, jb, jc, (jboolean)(playing != 0), (jlong)(pos * 1000.0), (jlong)(dur * 1000.0));
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        (*env)->DeleteLocalRef(env, ja); (*env)->DeleteLocalRef(env, jb); (*env)->DeleteLocalRef(env, jc);
    }
    (*env)->DeleteLocalRef(env, cls); (*env)->DeleteLocalRef(env, act);
}

int android_media_poll(void) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv(); jobject act = (jobject)SDL_AndroidGetActivity();
    int r = -1;
    if (!env || !act) return -1;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID m = (*env)->GetMethodID(env, cls, "mediaPoll", "()I");
    if (m) { r = (int)(*env)->CallIntMethod(env, act, m); if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); r = -1; } }
    (*env)->DeleteLocalRef(env, cls); (*env)->DeleteLocalRef(env, act);
    return r;
}
#endif

#ifdef __ANDROID__
/* HTTP(S) GET into a file (called from the download threads): 0 = ok, 22 = HTTP error, -1 = other */
int android_http_get(const char *url, const char *out, int timeout_s) {
    JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv(); jobject act = (jobject)SDL_AndroidGetActivity();
    int r = -1;
    if (!env || !act) return -1;
    jclass cls = (*env)->GetObjectClass(env, act);
    jmethodID m = (*env)->GetStaticMethodID(env, cls, "httpGet", "(Ljava/lang/String;Ljava/lang/String;I)I");
    if (m) {
        jstring ju = (*env)->NewStringUTF(env, url), jo = (*env)->NewStringUTF(env, out);
        r = (int)(*env)->CallStaticIntMethod(env, cls, m, ju, jo, (jint)timeout_s);
        if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); r = -1; }
        (*env)->DeleteLocalRef(env, ju); (*env)->DeleteLocalRef(env, jo);
    }
    (*env)->DeleteLocalRef(env, cls); (*env)->DeleteLocalRef(env, act);
    return r;
}
#endif
