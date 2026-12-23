/* JNI host for Battlefield: Bad Company 2 (PC DX9, ARM64 Lazy JIT / Self-Build AOT). */
#define _GNU_SOURCE
#include "tmrt.h"
#ifdef AC_LAZY_JIT
#include "ac_jit.h"
#endif
#include <jni.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <pthread.h>
#include <dlfcn.h>
#include <signal.h>
#include <ucontext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_status[512] = "";
#define TAIL_LINES 60
static char g_tail[TAIL_LINES][256];
static int g_tail_n;
static char g_paths[4][1024];
static FILE *g_logfile;
static size_t g_log_bytes;
#define MAX_LOG_BYTES (8u * 1024u * 1024u)

static void log_sink(int level, const char *line) {
    int prio = level == TM_LOG_ERR ? ANDROID_LOG_ERROR : level == TM_LOG_WARN ? ANDROID_LOG_WARN : ANDROID_LOG_INFO;
    __android_log_print(prio, "BFBC2Recomp", "[%u] %s", tm_thread_id(), line);
    pthread_mutex_lock(&g_mu);
    snprintf(g_tail[g_tail_n % TAIL_LINES], 256, "%s", line);
    g_tail_n++;
    if (g_logfile && g_log_bytes < MAX_LOG_BYTES) {
        int w = fprintf(g_logfile, "[%u] %s\n", tm_thread_id(), line);
        if (w > 0) g_log_bytes += (size_t)w;
        fflush(g_logfile);
    }
    pthread_mutex_unlock(&g_mu);
}
static void status_sink(const char *line) {
    pthread_mutex_lock(&g_mu);
    snprintf(g_status, sizeof g_status, "%s", line);
    pthread_mutex_unlock(&g_mu);
}

static void on_signal(int sig, siginfo_t *si, void *uc) {
#if defined(__aarch64__)
    { ucontext_t *u=(ucontext_t*)uc;
      TM_ERR("host pc=%p lr=%p x0=%p x1=%p x2=%p x3=%p",
        (void*)u->uc_mcontext.pc,(void*)u->uc_mcontext.regs[30],
        (void*)u->uc_mcontext.regs[0],(void*)u->uc_mcontext.regs[1],
        (void*)u->uc_mcontext.regs[2],(void*)u->uc_mcontext.regs[3]);
      Dl_info di; 
      if (dladdr((void*)u->uc_mcontext.pc,&di)) TM_ERR("pc in %s+%p sym=%s",di.dli_fname,(void*)((char*)u->uc_mcontext.pc-(char*)di.dli_fbase),di.dli_sname?di.dli_sname:"?");
      { uintptr_t fp=u->uc_mcontext.regs[29];
        for(int i=0;i<8 && fp>0x10000;i++){ uintptr_t *f=(uintptr_t*)fp; uintptr_t ret=f[1];
          if(dladdr((void*)ret,&di)) TM_ERR("frame%d lr in %s+%p sym=%s",i,di.dli_fname,(void*)(ret-(uintptr_t)di.dli_fbase),di.dli_sname?di.dli_sname:"?");
          else TM_ERR("frame%d lr=%p (jit?)",i,(void*)ret);
          if(f[0]<=fp) break; fp=f[0]; } }
      if (dladdr((void*)u->uc_mcontext.regs[30],&di)) TM_ERR("lr in %s+%p sym=%s",di.dli_fname,(void*)((char*)u->uc_mcontext.regs[30]-(char*)di.dli_fbase),di.dli_sname?di.dli_sname:"?"); }
#endif
    uintptr_t a = (uintptr_t)si->si_addr, b = (uintptr_t)g_mem_base;
    char msg[256];
    uint32_t fn = tm_cpu_bound() ? g_cur_func : 0;
    if (a >= b && a < b + 0x100000000ull)
        snprintf(msg, sizeof msg, "signal %d at guest address %08X in guest function %08X", sig, (unsigned)(a - b), fn);
    else
        snprintf(msg, sizeof msg, "signal %d at host address %p in guest function %08X", sig, si->si_addr, fn);
    status_sink(msg);
    TM_ERR("CRASH: %s", msg);
    tm_dump_state(msg);
    sleep(30);
    _exit(128 + sig);
}

static void fatal_hold(const char *why) {
    (void)why;
    for (;;) pause();
}

extern const char *acGetVulkanDriverSummary(void);
extern int acIsMaliGpu(void);
extern void acMarkVkBootOk(void);

static void *boot(void *arg) {
    (void)arg;
    tm_path_set_roots(g_paths[1], g_paths[2], g_paths[3]);
    char lp[1100]; snprintf(lp, sizeof lp, "%s/bfbc2recomp.log", g_paths[2]);
    g_logfile = fopen(lp, "w");
    g_log_bytes = 0;
    TM_INFO("%s", acGetVulkanDriverSummary());
    int r = tm_run(g_paths[0]);
    tm_status("Guest entry returned %d", r);
    TM_INFO("Guest entry returned %d — exiting cleanly for restart", r);
    fflush(stdout); fflush(stderr);
    if (g_logfile) fflush(g_logfile);
    _exit(0);
    return NULL;
}

static void rumble_init(JNIEnv *env, jclass c);
extern void acLoadCustomVulkanDriver(const char *tempDir);
extern void dxvkAndroidSetRenderSize(uint32_t width, uint32_t height);
void tm_user32_set_screen(int w, int h);
void tm_user32_set_fill(int on);
JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeStart(JNIEnv *env, jclass c, jstring exe, jstring game, jstring user, jstring temp) {
    (void)c;
    jstring s[4] = { exe, game, user, temp };
    for (int i = 0; i < 4; i++) {
        const char *u = (*env)->GetStringUTFChars(env, s[i], NULL);
        snprintf(g_paths[i], 1024, "%s", u);
        (*env)->ReleaseStringUTFChars(env, s[i], u);
    }
    acLoadCustomVulkanDriver(g_paths[3]);
    setenv("DXVK_LOG_PATH", g_paths[2], 1);
    char cache_dir[1100];
    snprintf(cache_dir, sizeof cache_dir, "%s/dxvk_cache", g_paths[2]);
    setenv("DXVK_STATE_CACHE_PATH", cache_dir, 1);

    /* Mobile GPU DXVK9 configuration: Mali requires d3d9.floatEmulation = True (prevents NaN blackouts in HDR/bloom),
     * synchronous occlusion queries prevent flickering geometry on Mali, and compiler threads stay capped at 2. */
    if (acIsMaliGpu()) setenv("AC_SYNC_QUERY", "1", 0);
    if (!getenv("DXVK_CONFIG_FILE")) {
        char cp[1100]; snprintf(cp, sizeof cp, "%s/dxvk-bfbc2.conf", g_paths[2]);
        FILE *cf = fopen(cp, "w");
        if (cf) {
            long phys_pages = sysconf(_SC_PHYS_PAGES);
            long page_sz = sysconf(_SC_PAGESIZE);
            uint64_t ram_mb = (phys_pages > 0 && page_sz > 0) ? ((uint64_t)phys_pages * (uint64_t)page_sz) >> 20 : 8192;
            int max_vram = (ram_mb <= 6500) ? 512 : 2048;
            fprintf(cf,
                "d3d9.invariantPosition = True\n"
                "d3d9.maxFrameLatency = 2\n"
                "d3d9.floatEmulation = %s\n"
                "d3d9.maxAvailableMemory = %d\n"
                "d3d9.evictManagedOnUnlock = %s\n"
                "dxvk.numCompilerThreads = 2\n",
                acIsMaliGpu() ? "True" : "False",
                max_vram,
                (ram_mb <= 6500) ? "True" : "False");
            fclose(cf);
            setenv("DXVK_CONFIG_FILE", cp, 1);
        }
    }
    {
        char ep[1100]; snprintf(ep, sizeof ep, "%s/stderr.log", g_paths[2]);
        if (freopen(ep, "w", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
    }
    tm_log_sink = log_sink;
    tm_status_sink = status_sink;
    {
        int rw = 0, rh = 0;
        const char *rs = getenv("TM_RENDER_SIZE");
        if (rs && sscanf(rs, "%dx%d", &rw, &rh) == 2 && rw >= 320 && rh >= 200) {
            tm_user32_set_screen(rw, rh);
            tm_user32_set_fill(1);
            dxvkAndroidSetRenderSize((uint32_t)rw, (uint32_t)rh);
        }
    }
    rumble_init(env, c);
    tm_fatal_hook = fatal_hold;
    if (getenv("TM_TRACE")) tm_log_level = TM_LOG_TRACE;
    struct sigaction sa; memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal; sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL); sigaction(SIGILL, &sa, NULL); sigaction(SIGFPE, &sa, NULL);
    pthread_attr_t a; pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256u << 20);
    pthread_t t; pthread_create(&t, &a, boot, NULL);
    pthread_attr_destroy(&a);
}

JNIEXPORT jstring JNICALL Java_ch_plum_bfbc2_MainActivity_nativeStatus(JNIEnv *env, jclass c) {
    (void)c;
    pthread_mutex_lock(&g_mu);
    jstring r = (*env)->NewStringUTF(env, g_status);
    pthread_mutex_unlock(&g_mu);
    return r;
}

JNIEXPORT jstring JNICALL Java_ch_plum_bfbc2_MainActivity_nativeLogTail(JNIEnv *env, jclass c) {
    (void)c;
    static char buf[TAIL_LINES * 258];
    pthread_mutex_lock(&g_mu);
    size_t k = 0;
    int start = g_tail_n > TAIL_LINES ? g_tail_n - TAIL_LINES : 0;
    for (int i = start; i < g_tail_n; i++) k += (size_t)snprintf(buf + k, sizeof buf - k, "%s\n", g_tail[i % TAIL_LINES]);
    buf[k] = 0;
    pthread_mutex_unlock(&g_mu);
    return (*env)->NewStringUTF(env, buf);
}

void ac_d3d9_set_window(void *window, int available);
uint32_t tm_gfx_present_count(void);
void tm_user32_set_screen(int w, int h);
void tm_user32_set_fill(int on);

JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeSetSurface(JNIEnv *env, jclass c, jobject surface) {
    (void)c;
    ANativeWindow *w = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    if (w) {
        int ww = ANativeWindow_getWidth(w), hh = ANativeWindow_getHeight(w);
        ANativeWindow_setBuffersGeometry(w, ww, hh, WINDOW_FORMAT_RGBA_8888);
        int rw = ww, rh = hh;
        const char *rs = getenv("TM_RENDER_SIZE");
        if (rs && sscanf(rs, "%dx%d", &rw, &rh) == 2 && rw >= 320 && rh >= 200) {
            /* Keep Win32 client rect matched to the active D3D9 render resolution for 1:1 mouse/touch */
        } else {
            rw = ww; rh = hh;
        }
        tm_user32_set_screen(rw, rh);
        tm_user32_set_fill(1);
        __android_log_print(ANDROID_LOG_INFO, "BFBC2Recomp", "surface %dx%d (client %dx%d)", ww, hh, rw, rh);
        int32_t (*set_rate)(ANativeWindow *, float, int8_t) = (int32_t (*)(ANativeWindow *, float, int8_t))dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate");
        const char *hz = getenv("TM_REFRESH_HZ");
        float rate = hz && *hz ? (float)atof(hz) : 60.0f;
        if (set_rate && rate > 0) set_rate(w, rate, 0);
    }
    ac_d3d9_set_window(w, w != NULL);
    if (w) ANativeWindow_release(w);
}

JNIEXPORT jint JNICALL Java_ch_plum_bfbc2_MainActivity_nativePresentCount(JNIEnv *env, jclass c) {
    (void)env; (void)c;
    uint32_t cnt = tm_gfx_present_count();
    if (cnt > 0) acMarkVkBootOk();
    return (jint)cnt;
}

JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativePad(JNIEnv *env, jclass c, jint index, jboolean connected, jint buttons, jint lt, jint rt, jint lx, jint ly, jint rx, jint ry) {
    (void)env; (void)c;
    tm_input_pad_slot(index, connected ? 1 : 0, (uint32_t)buttons, lt, rt, lx, ly, rx, ry);
}

static JavaVM *g_vm;
static jclass g_activity_class;
static jmethodID g_on_rumble;
static pthread_key_t g_jni_key;
static void jni_detach(void *p) { (void)p; if (g_vm) (*g_vm)->DetachCurrentThread(g_vm); }
static void rumble_sink(int pad, int low, int high) {
    if (!g_vm || !g_on_rumble) return;
    JNIEnv *e = NULL;
    if ((*g_vm)->GetEnv(g_vm, (void **)&e, JNI_VERSION_1_6) != JNI_OK) {
        if ((*g_vm)->AttachCurrentThread(g_vm, &e, NULL) != JNI_OK) return;
        pthread_setspecific(g_jni_key, (void *)1);
    }
    (*e)->CallStaticVoidMethod(e, g_activity_class, g_on_rumble, pad, low, high);
    if ((*e)->ExceptionCheck(e)) (*e)->ExceptionClear(e);
}
static void rumble_init(JNIEnv *env, jclass c) {
    if (g_vm) return;
    (*env)->GetJavaVM(env, &g_vm);
    g_activity_class = (jclass)(*env)->NewGlobalRef(env, c);
    g_on_rumble = (*env)->GetStaticMethodID(env, c, "onRumble", "(III)V");
    if ((*env)->ExceptionCheck(env)) { (*env)->ExceptionClear(env); g_on_rumble = NULL; }
    pthread_key_create(&g_jni_key, jni_detach);
    tm_rumble_sink = rumble_sink;
}

void tm_gfx_set_max_fps(int fps);
JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeSetMaxFps(JNIEnv *env, jclass c, jint fps) {
    (void)env; (void)c;
    tm_gfx_set_max_fps(fps);
}

JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeMouse(JNIEnv *env, jclass c, jfloat nx, jfloat ny, jint buttons, jint wheel) {
    (void)env; (void)c;
    tm_input_mouse(nx, ny, buttons, wheel);
}

extern void tm_input_mouse_delta(int dx, int dy);
JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeMouseDelta(JNIEnv *env, jclass c, jint dx, jint dy) {
    (void)env; (void)c;
    tm_input_mouse_delta(dx, dy);
}

JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeKey(JNIEnv *env, jclass c, jint vk, jboolean down) {
    (void)env; (void)c;
    tm_input_key(vk, down ? 1 : 0);
}

void tm_wsi_pause(int paused, int wait_ms);
void tm_audio_pause(int paused);
JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativePause(JNIEnv *env, jclass c, jboolean paused) {
    (void)env; (void)c;
    __android_log_print(ANDROID_LOG_INFO, "BFBC2Recomp", "%s", paused ? "pause" : "resume");
    tm_wsi_pause(paused ? 1 : 0, 500);
    tm_audio_pause(paused ? 1 : 0);
}

JNIEXPORT void JNICALL Java_ch_plum_bfbc2_MainActivity_nativeSetEnv(JNIEnv *env, jclass c, jstring k, jstring v) {
    (void)c;
    const char *ks = (*env)->GetStringUTFChars(env, k, NULL), *vs = (*env)->GetStringUTFChars(env, v, NULL);
    setenv(ks, vs, 1);
    __android_log_print(ANDROID_LOG_INFO, "BFBC2Recomp", "env %s=%s", ks, vs);
    (*env)->ReleaseStringUTFChars(env, k, ks); (*env)->ReleaseStringUTFChars(env, v, vs);
}

JNIEXPORT jboolean JNICALL Java_ch_plum_bfbc2_MainActivity_nativeIsLazyJit(JNIEnv *env, jclass c) {
    (void)env; (void)c;
#if defined(AC_LAZY_JIT) && !defined(AC_AOT_BUNDLE)
    return JNI_TRUE;
#else
    return JNI_FALSE;
#endif
}

JNIEXPORT jlongArray JNICALL Java_ch_plum_bfbc2_MainActivity_nativeJitStats(JNIEnv *env, jclass c) {
    (void)c;
    jlong vals[2] = { 0, 0 };
#ifdef AC_LAZY_JIT
    uint64_t comp = 0, cached = 0;
    ac_jit_stats(&comp, &cached);
    vals[0] = (jlong)comp;
    vals[1] = (jlong)cached;
#endif
    jlongArray arr = (*env)->NewLongArray(env, 2);
    if (arr) (*env)->SetLongArrayRegion(env, arr, 0, 2, vals);
    return arr;
}

JNIEXPORT jint JNICALL Java_ch_plum_bfbc2_MainActivity_nativeClearJitCache(JNIEnv *env, jclass c, jstring dir) {
    (void)c;
#ifdef AC_LAZY_JIT
    const char *ds = (*env)->GetStringUTFChars(env, dir, NULL);
    int n = ac_jit_clear_cache(ds);
    (*env)->ReleaseStringUTFChars(env, dir, ds);
    return (jint)n;
#else
    (void)env; (void)dir;
    return 0;
#endif
}

JNIEXPORT jstring JNICALL Java_ch_plum_bfbc2_MainActivity_nativeVulkanDriverSummary(JNIEnv *env, jclass c) {
    (void)c;
    return (*env)->NewStringUTF(env, acGetVulkanDriverSummary());
}
