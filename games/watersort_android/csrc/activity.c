/*
 * The bridge between MainActivity and the game thread. The UI thread posts the
 * surface, input and lifecycle here; `wsa_sync` applies them on the game thread,
 * which is the only one that touches the GPU and the audio stream.
 */
#ifdef __ANDROID__
#include <jni.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <android/log.h>
#include <android/native_window_jni.h>

#include "wsa.h"
#ifdef WSA_TV
#include "wsa_protos.h"
#endif

/* The Blood runtime and the exported game loop. */
extern int32_t blood_thread_enter(void);
extern void blood_thread_leave(void);
extern int32_t blood_last_trap_code(void);
extern const char *blood_last_trap_msg(void);
extern int32_t wsa_game_run(void);

#define WSA_LOG(...) __android_log_print(ANDROID_LOG_INFO, "watersort", __VA_ARGS__)
#define WSA_EVENTS 256u

typedef struct {
    float kind, x, y, code;
} WsaEvent;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;

/* Guarded by mu. */
static ANativeWindow *posted_window;
static int posted_width, posted_height;
static uint32_t posted_serial, applied_serial;
static int running, quitting, active;
static WsaEvent events[WSA_EVENTS];
static uint32_t event_head, event_count;
static uint64_t vsyncs;

/* Owned by the game thread. */
static ANativeWindow *window;
static int width, height;
static uint64_t mixer;
static int is_tv;
static uint64_t drawn_at;

/* ------------------------------------------------------------------ */
/* Called by the game                                                  */
/* ------------------------------------------------------------------ */

static void release_window(uint64_t dev) {
    if (!window) return;
    wsa_gpu_detach(dev);
    ANativeWindow_release(window);
    window = NULL;
}

/* 0 = quit, 1 = nothing to draw, 2 = draw, 3 = draw on a new surface. */
uint32_t wsa_sync(uint64_t dev) {
    uint32_t state = 2u;
    pthread_mutex_lock(&mu);
    if (quitting) {
        wsa_audio_pause();
        release_window(dev);
        applied_serial = posted_serial;
        pthread_cond_broadcast(&changed);
        pthread_mutex_unlock(&mu);
        return 0u;
    }
    if (applied_serial != posted_serial) {
        release_window(dev);
        if (posted_window) {
            window = posted_window;
            ANativeWindow_acquire(window);
            width = posted_width;
            height = posted_height;
            if (!wsa_gpu_attach(dev, window, (uint32_t)width, (uint32_t)height)) {
                WSA_LOG("cannot create a %dx%d surface", width, height);
                release_window(dev);
            } else {
                WSA_LOG("surface %dx%d", width, height);
                state = 3u;
            }
        }
        applied_serial = posted_serial;
        pthread_cond_broadcast(&changed);
    }
    if (active) {
        wsa_audio_play(mixer);
    } else {
        wsa_audio_pause();
    }
    if (!active || !window) state = 1u;
    pthread_mutex_unlock(&mu);
    return state;
}

/* Sleeps until something is posted, or for 100 ms. */
void wsa_wait(void) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_nsec += 100000000L;
    if (until.tv_nsec >= 1000000000L) {
        until.tv_sec += 1;
        until.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&mu);
    if (!quitting && applied_serial == posted_serial) pthread_cond_timedwait(&changed, &mu, &until);
    pthread_mutex_unlock(&mu);
}

uint32_t wsa_width(void) { return (uint32_t)width; }
uint32_t wsa_height(void) { return (uint32_t)height; }

void wsa_audio_bind(uint64_t dev) {
    if (!dev) wsa_audio_pause();
    mixer = dev;
}

/* Writes {x, y, code} and returns the event kind, or 0 when there is none. */
uint32_t wsa_next_event(float *out, size_t len) {
    uint32_t kind = 0u;
    pthread_mutex_lock(&mu);
    if (event_count > 0 && len >= 3) {
        WsaEvent e = events[event_head];
        event_head = (event_head + 1u) % WSA_EVENTS;
        event_count -= 1u;
        out[0] = e.x;
        out[1] = e.y;
        out[2] = e.code;
        kind = (uint32_t)e.kind;
    }
    pthread_mutex_unlock(&mu);
    return kind;
}

uint32_t wsa_is_tv(void) { return (uint32_t)is_tv; }

/* A TV waits for every second display refresh, which is a steady 30 frames per
 * second at 60 Hz. Anything posted by MainActivity ends the wait early. */
void wsa_pace(void) {
    if (!is_tv) return;
    pthread_mutex_lock(&mu);
    while (active && !quitting && applied_serial == posted_serial && vsyncs < drawn_at + 2u) {
        pthread_cond_wait(&changed, &mu);
    }
    drawn_at = vsyncs;
    pthread_mutex_unlock(&mu);
}

/* Nanoseconds from an arbitrary start. */
uint64_t wsa_now(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}

/* Files live in the app's own folder, which is the working directory. */
static int file_path(char *path, size_t size, const uint8_t *name, size_t len) {
    if (len == 0 || len >= size || memchr(name, '/', len)) return 0;
    memcpy(path, name, len);
    path[len] = 0;
    return 1;
}

uint64_t wsa_file_size(const uint8_t *name, size_t len) {
    char path[64];
    struct stat info;
    if (!file_path(path, sizeof path, name, len) || stat(path, &info) != 0) return 0u;
    return (uint64_t)info.st_size;
}

uint64_t wsa_read(const uint8_t *name, size_t len, uint8_t *out, size_t out_len) {
    char path[64];
    if (!file_path(path, sizeof path, name, len)) return 0u;
    FILE *file = fopen(path, "rb");
    if (!file) return 0u;
    size_t got = fread(out, 1, out_len, file);
    fclose(file);
    return (uint64_t)got;
}

/* Replaces the file in one step, so that a crash leaves the old one. */
uint32_t wsa_write(const uint8_t *name, size_t len, const uint8_t *data, size_t data_len) {
    char path[64], next[72];
    if (!file_path(path, sizeof path, name, len)) return 0u;
    snprintf(next, sizeof next, "%s.tmp", path);
    FILE *file = fopen(next, "wb");
    if (!file) return 0u;
    int whole = fwrite(data, 1, data_len, file) == data_len;
    if (fclose(file) != 0 || !whole) return 0u;
    return rename(next, path) == 0 ? 1u : 0u;
}

void wsa_log(const uint8_t *text, size_t len) {
    WSA_LOG("%.*s", (int)len, (const char *)text);
}

/* ------------------------------------------------------------------ */
/* Called by MainActivity                                              */
/* ------------------------------------------------------------------ */

static void native_surface(JNIEnv *env, jclass cls, jobject surface, jint w, jint h) {
    (void)cls;
    ANativeWindow *next = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    pthread_mutex_lock(&mu);
    if (posted_window) ANativeWindow_release(posted_window);
    posted_window = next;
    posted_width = w;
    posted_height = h;
    posted_serial += 1u;
    pthread_cond_broadcast(&changed);
    /* The surface must be unused by the time surfaceDestroyed returns. */
    while (!next && running && applied_serial != posted_serial) pthread_cond_wait(&changed, &mu);
    pthread_mutex_unlock(&mu);
}

static void native_input(JNIEnv *env, jclass cls, jint kind, jint code, jfloat x, jfloat y) {
    (void)env;
    (void)cls;
    pthread_mutex_lock(&mu);
    if (event_count < WSA_EVENTS) {
        WsaEvent *e = &events[(event_head + event_count) % WSA_EVENTS];
        e->kind = (float)kind;
        e->x = x;
        e->y = y;
        e->code = (float)code;
        event_count += 1u;
    }
    pthread_mutex_unlock(&mu);
}

static void native_active(JNIEnv *env, jclass cls, jboolean value) {
    (void)env;
    (void)cls;
    pthread_mutex_lock(&mu);
    active = value == JNI_TRUE;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&mu);
}

static void native_stop(JNIEnv *env, jclass cls) {
    (void)env;
    (void)cls;
    pthread_mutex_lock(&mu);
    quitting = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&mu);
}

static void native_vsync(JNIEnv *env, jclass cls) {
    (void)env;
    (void)cls;
    pthread_mutex_lock(&mu);
    vsyncs += 1u;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&mu);
}

/* Runs the game on the calling Java thread until it quits. */
static void native_run(JNIEnv *env, jclass cls, jstring directory, jboolean tv) {
    (void)cls;
    is_tv = tv == JNI_TRUE;
    const char *path = (*env)->GetStringUTFChars(env, directory, NULL);
    if (!path) return;
    if (chdir(path) != 0) WSA_LOG("cannot enter %s", path);
    (*env)->ReleaseStringUTFChars(env, directory, path);

    pthread_mutex_lock(&mu);
    running = 1;
    pthread_mutex_unlock(&mu);

    blood_thread_enter();
    int32_t status = wsa_game_run();
    if (blood_last_trap_code() != 0) WSA_LOG("trap %d: %s", blood_last_trap_code(), blood_last_trap_msg());
    WSA_LOG("game ended with status %d", status);
    blood_thread_leave();

    pthread_mutex_lock(&mu);
    running = 0;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&mu);
}

/* Called from the exported JNI_OnLoad. */
int32_t wsa_register(uint64_t vm_handle) {
    JavaVM *vm = (JavaVM *)(uintptr_t)vm_handle;
    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return JNI_ERR;
    jclass cls = (*env)->FindClass(env, "dev/bloody/watersort/MainActivity");
    if (!cls) return JNI_ERR;
    static const JNINativeMethod methods[] = {
        {"nativeSurface", "(Landroid/view/Surface;II)V", (void *)native_surface},
        {"nativeInput", "(IIFF)V", (void *)native_input},
        {"nativeActive", "(Z)V", (void *)native_active},
        {"nativeStop", "()V", (void *)native_stop},
        {"nativeVsync", "()V", (void *)native_vsync},
        {"nativeRun", "(Ljava/lang/String;Z)V", (void *)native_run},
    };
    if ((*env)->RegisterNatives(env, cls, methods, 6) != 0) return JNI_ERR;
    return JNI_VERSION_1_6;
}
#endif
