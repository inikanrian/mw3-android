/*
 * loader.c - Multi-module PE32 loader for Duke Nukem Forever (x86-32):
 *   - Maps DukeForever.exe at its preferred base (0x10900000) and all game DLLs
 *     (Engine.dll, dnCommon.dll, meqon.dll, D3DDrv9.dll, MilesAudio.dll, mss32.dll,
 *     binkw32.dll, dnGame.dll, dnAI.dll, dnVehicles.dll, MilesRedist/*.asi/*.flt, etc.)
 *     at deterministic non-overlapping bases shared with the offline AOT compiler.
 *   - Resolves cross-DLL imports (both code AND global data exports, by name and ordinal)
 *     directly from each loaded module's in-memory PE Export Directory so imported global
 *     variables (GLog, GFileManager, UObject::GObjObjects, autoclass*, etc.) and direct
 *     cross-DLL calls get exact relocated guest virtual addresses.
 *   - Manages multi-module static PE TLS (dnCommon.dll + Engine.dll) via fs:[0x2C].
 *   - Supports dynamic LoadLibrary / GetProcAddress with recursive dependency loading.
 */
#define _GNU_SOURCE
#include "tmrt.h"
#ifdef AC_LAZY_JIT
#include "ac_jit.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <pthread.h>

tm_image g_image;

/* ------------------------------------------------ shim registry */
typedef struct {
    char key[320];        /* "dll!name", dll lower-case */
    char dll[64];
    tm_shim_fn fn;        /* native host shim (void(void)); NULL if lifted or missing */
    recomp_func_t lifted; /* lifted DLL export (recomp_func_t); NULL if native or missing */
    uint32_t data_va;     /* non-zero for imported data symbols (e.g. std::cout, _acmdln) */
} shim_rec;

typedef struct {
    char dll[64];
    uint32_t base;
    uint32_t size;
    uint32_t entry;
    uint32_t exp_rva;
    uint32_t exp_sz;
    int bound;
    int inited;
    int jit_added;
} loaded_dll_rec;

#define MAX_LOADED_DLLS 64
static loaded_dll_rec g_loaded_dlls[MAX_LOADED_DLLS];
static int g_nloaded_dlls;

typedef struct {
    uint32_t module_base;
    uint32_t tmpl_start;
    uint32_t tmpl_end;
    uint32_t zero_fill;
    uint32_t index_va;
    uint32_t callbacks;
} tls_mod_rec;

#define MAX_TLS_MODS 16
static tls_mod_rec g_tls_mods[MAX_TLS_MODS];
static int g_ntls_mods;

static uint32_t g_dyn_dll_next = 0x28000000u;

static pthread_mutex_t g_ldr_mu;
static pthread_once_t g_ldr_once = PTHREAD_ONCE_INIT;
static void ldr_mu_init(void) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_ldr_mu, &a);
    pthread_mutexattr_destroy(&a);
}
static void ldr_lock(void) { pthread_once(&g_ldr_once, ldr_mu_init); pthread_mutex_lock(&g_ldr_mu); }
static void ldr_unlock(void) { pthread_mutex_unlock(&g_ldr_mu); }

static const char *path_basename(const char *p) {
    if (!p) return "";
    const char *b = p;
    for (const char *q = p; *q; q++) if (*q == '\\' || *q == '/') b = q + 1;
    return b;
}

static loaded_dll_rec *find_loaded_by_name(const char *name) {
    if (!name || !*name) return NULL;
    const char *b = path_basename(name);
    size_t nl = strlen(b);
    for (int i = 0; i < g_nloaded_dlls; i++) {
        if (!strcasecmp(g_loaded_dlls[i].dll, b)) return &g_loaded_dlls[i];
        if (!strncasecmp(g_loaded_dlls[i].dll, b, nl) && !strcasecmp(g_loaded_dlls[i].dll + nl, ".dll"))
            return &g_loaded_dlls[i];
    }
    return NULL;
}

static loaded_dll_rec *find_loaded_by_base(uint32_t base) {
    for (int i = 0; i < g_nloaded_dlls; i++)
        if (g_loaded_dlls[i].base == base) return &g_loaded_dlls[i];
    return NULL;
}

uint32_t tm_loaded_module_base(const char *name) {
    loaded_dll_rec *r = find_loaded_by_name(name);
    return r ? r->base : 0;
}

const char *tm_loaded_module_name(uint32_t base) {
    loaded_dll_rec *r = find_loaded_by_base(base);
    return r ? r->dll : NULL;
}

uint32_t tm_loaded_module_for_addr(uint32_t addr) {
    for (int i = 0; i < g_nloaded_dlls; i++)
        if (addr >= g_loaded_dlls[i].base && addr < g_loaded_dlls[i].base + g_loaded_dlls[i].size)
            return g_loaded_dlls[i].base;
    return 0;
}

static shim_rec *g_shims;          /* index = (va - TM_SHIM_BASE) / STRIDE */
static uint32_t g_nshims;
static int32_t *g_shim_hash;       /* open addressing, -1 = empty */
#define HASH_SIZE (1u << 16)
static pthread_mutex_t g_shim_mu = PTHREAD_MUTEX_INITIALIZER;

static char g_known_dlls[256][64];
static int g_nknown;

static uint32_t fnv(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static void norm_dll(const char *dll, char *out, size_t cap) {
    size_t i = 0;
    for (; dll[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)dll[i]);
    out[i] = 0;
    if (!strchr(out, '.') && i + 4 < cap) strcat(out, ".dll");
}

static void shims_init(void) {
    if (g_shims) return;
    g_shims = calloc(TM_SHIM_MAX, sizeof *g_shims);
    g_shim_hash = malloc(HASH_SIZE * sizeof(int32_t));
    memset(g_shim_hash, 0xFF, HASH_SIZE * sizeof(int32_t));
}

static int shim_find(const char *key) {
    uint32_t h = fnv(key) & (HASH_SIZE - 1);
    for (;;) {
        int32_t i = g_shim_hash[h];
        if (i < 0) return -1;
        if (!strcmp(g_shims[i].key, key)) return i;
        h = (h + 1) & (HASH_SIZE - 1);
    }
}

static int shim_add(const char *dll, const char *name, tm_shim_fn fn) {
    if (g_nshims >= TM_SHIM_MAX - 1) tm_fatal("shim table full");
    shim_rec *r = &g_shims[g_nshims];
    snprintf(r->key, sizeof r->key, "%s!%s", dll, name);
    snprintf(r->dll, sizeof r->dll, "%s", dll);
    r->fn = fn;
    uint32_t h = fnv(r->key) & (HASH_SIZE - 1);
    while (g_shim_hash[h] >= 0) h = (h + 1) & (HASH_SIZE - 1);
    g_shim_hash[h] = (int32_t)g_nshims;
    return (int)g_nshims++;
}

static void known_add(const char *dll) {
    for (int i = 0; i < g_nknown; i++) if (!strcmp(g_known_dlls[i], dll)) return;
    if (g_nknown < 256) snprintf(g_known_dlls[g_nknown++], 64, "%s", dll);
}

void tm_register_shims(const tm_shim_def *defs, size_t count) {
    pthread_mutex_lock(&g_shim_mu);
    shims_init();
    for (size_t i = 0; i < count; i++) {
        char dll[64], key[320];
        norm_dll(defs[i].dll, dll, sizeof dll);
        snprintf(key, sizeof key, "%s!%s", dll, defs[i].name);
        int k = shim_find(key);
        if (k >= 0) { g_shims[k].fn = defs[i].fn; g_shims[k].lifted = NULL; g_shims[k].data_va = 0; }
        else shim_add(dll, defs[i].name, defs[i].fn);
        known_add(dll);
    }
    pthread_mutex_unlock(&g_shim_mu);
}

void tm_register_lifted_export(const char *dll_in, const char *name, recomp_func_t fn) {
    char dll[64], key[320];
    norm_dll(dll_in, dll, sizeof dll);
    snprintf(key, sizeof key, "%s!%s", dll, name);
    pthread_mutex_lock(&g_shim_mu);
    shims_init();
    int k = shim_find(key);
    if (k < 0) k = shim_add(dll, name, NULL);
    g_shims[k].fn = NULL;
    g_shims[k].lifted = fn;
    g_shims[k].data_va = 0;
    known_add(dll);
    pthread_mutex_unlock(&g_shim_mu);
}

void tm_register_data_import(const char *dll_in, const char *name, uint32_t guest_va) {
    char dll[64], key[320];
    norm_dll(dll_in, dll, sizeof dll);
    snprintf(key, sizeof key, "%s!%s", dll, name);
    pthread_mutex_lock(&g_shim_mu);
    shims_init();
    int k = shim_find(key);
    if (k < 0) k = shim_add(dll, name, NULL);
    g_shims[k].fn = NULL;
    g_shims[k].lifted = NULL;
    g_shims[k].data_va = guest_va;
    known_add(dll);
    pthread_mutex_unlock(&g_shim_mu);
}

uint32_t tm_import_va(const char *dll_in, const char *name, int create_missing) {
    char dll[64], key[320];
    norm_dll(dll_in, dll, sizeof dll);
    snprintf(key, sizeof key, "%s!%s", dll, name);
    pthread_mutex_lock(&g_shim_mu);
    shims_init();
    int k = shim_find(key);
    if (k < 0 && create_missing) k = shim_add(dll, name, NULL);
    uint32_t dva = (k >= 0) ? g_shims[k].data_va : 0;
    pthread_mutex_unlock(&g_shim_mu);
    if (k < 0) return 0;
    if (dva) return dva;
    return TM_SHIM_BASE + (uint32_t)k * TM_SHIM_STRIDE;
}

uint32_t tm_proc_address(const char *dll_in, const char *name) {
    char dll[64], key[320];
    norm_dll(dll_in, dll, sizeof dll);
    snprintf(key, sizeof key, "%s!%s", dll, name);
    pthread_mutex_lock(&g_shim_mu);
    shims_init();
    int k = shim_find(key);
    uint32_t dva = (k >= 0) ? g_shims[k].data_va : 0;
    int has_fn = (k >= 0) && (g_shims[k].fn || g_shims[k].lifted || dva);
    pthread_mutex_unlock(&g_shim_mu);
    if (!has_fn) return 0;
    if (dva) return dva;
    return TM_SHIM_BASE + (uint32_t)k * TM_SHIM_STRIDE;
}

const char *tm_import_name(uint32_t va) {
    if (va >= TM_SHIM_BASE && va < TM_SHIM_BASE + g_nshims * TM_SHIM_STRIDE && (va - TM_SHIM_BASE) % TM_SHIM_STRIDE == 0)
        return g_shims[(va - TM_SHIM_BASE) / TM_SHIM_STRIDE].key;
    if (va >= g_image.iat_lo && va < g_image.iat_hi) return tm_import_name(rd32(va));
    return NULL;
}

int tm_module_known(const char *dll_in) {
    char dll[64];
    norm_dll(dll_in, dll, sizeof dll);
    for (int i = 0; i < g_nknown; i++) if (!strcmp(g_known_dlls[i], dll)) return 1;
    return 0;
}

uint32_t tm_module_handle(const char *dll_in) {
    char dll[64];
    norm_dll(dll_in, dll, sizeof dll);
    for (int i = 0; i < g_nknown; i++) if (!strcmp(g_known_dlls[i], dll)) return TM_HMOD_BASE + (uint32_t)i * 0x10000u;
    return 0;
}

const char *tm_module_name(uint32_t h) {
    if (h < TM_HMOD_BASE) return NULL;
    uint32_t i = (h - TM_HMOD_BASE) / 0x10000u;
    return (int)i < g_nknown && (h & 0xFFFF) == 0 ? g_known_dlls[i] : NULL;
}

/* Called for an import nobody implemented: stop with the caller named. */
static __thread uint32_t t_missing_va;
static void missing_import(void) {
 const char *n=tm_import_name(t_missing_va); const char *at=n?strrchr(n,64):0;
 TM_WARN("stub missing %s from %08X",n?n:"?",g_cur_func);
 if(n&&strstr(n,"SteamAPI_Restart")) RETC(0); if(n&&strstr(n,"SteamAPI_Init")) RETC(1); if(n&&strstr(n,"AIL_startup")) RETC(1); if(at) RET(0,atoi(at+1)/4); RETC(0);
}

uintptr_t tm_lookup_import_tagged(uint32_t va) {
    if (va >= g_image.iat_lo && va < g_image.iat_hi) va = rd32(va);
    if (va >= TM_SHIM_BASE && va < TM_SHIM_BASE + g_nshims * TM_SHIM_STRIDE && (va - TM_SHIM_BASE) % TM_SHIM_STRIDE == 0) {
        shim_rec *r = &g_shims[(va - TM_SHIM_BASE) / TM_SHIM_STRIDE];
        if (r->lifted) {
            if (tm_log_level >= TM_LOG_TRACE) tm_log(TM_LOG_TRACE, "-> %s from %08X", r->key, g_cur_func);
            return (uintptr_t)r->lifted;
        }
        if (r->fn) {
            if (tm_log_level >= TM_LOG_TRACE) tm_log(TM_LOG_TRACE, "-> %s from %08X", r->key, g_cur_func);
            return (uintptr_t)r->fn | 1u;
        }
        t_missing_va = va;
        return (uintptr_t)missing_import | 1u;
    }
    return 0;
}

#ifdef AC_LAZY_JIT
int tm_lookup_import_jit(uint32_t va, tm_shim_fn *out_shim, uint32_t *out_export_va) {
    if (va >= g_image.iat_lo && va < g_image.iat_hi) va = rd32(va);
    if (va >= TM_SHIM_BASE && va < TM_SHIM_BASE + g_nshims * TM_SHIM_STRIDE && (va - TM_SHIM_BASE) % TM_SHIM_STRIDE == 0) {
        shim_rec *r = &g_shims[(va - TM_SHIM_BASE) / TM_SHIM_STRIDE];
        if (r->lifted) {
            if (tm_log_level >= TM_LOG_TRACE) tm_log(TM_LOG_TRACE, "-> %s from %08X", r->key, g_cur_func);
            *out_shim = NULL;
            *out_export_va = (uint32_t)((uintptr_t)r->lifted >> 1);
            return 2;
        }
        if (r->fn) {
            if (tm_log_level >= TM_LOG_TRACE) tm_log(TM_LOG_TRACE, "-> %s from %08X", r->key, g_cur_func);
            *out_shim = r->fn;
            *out_export_va = 0;
            return 1;
        }
        t_missing_va = va;
        *out_shim = missing_import;
        *out_export_va = 0;
        return 1;
    }
    return 0;
}

static int tm_shim_is_lockfree(const char *key) {
    if (!key) return 0;
    if (strncmp(key, "d3d9bridge.dll!", 15) == 0) return 1;
    if (strncmp(key, "com.ixaudio2", 12) == 0) return 1;
    if (strncmp(key, "com.idirectsound", 16) == 0) return 1;
    const char *bang = strchr(key, '!');
    if (!bang) return 0;
    const char *fn = bang + 1;
    if (strncmp(key, "kernel32.dll!", 13) == 0) {
        return !strcmp(fn, "EnterCriticalSection") || !strcmp(fn, "LeaveCriticalSection")
            || !strcmp(fn, "TryEnterCriticalSection") || !strcmp(fn, "InitializeCriticalSection")
            || !strcmp(fn, "InitializeCriticalSectionAndSpinCount") || !strcmp(fn, "InitializeCriticalSectionEx")
            || !strcmp(fn, "DeleteCriticalSection") || !strcmp(fn, "SetCriticalSectionSpinCount")
            || !strcmp(fn, "InterlockedIncrement") || !strcmp(fn, "InterlockedDecrement")
            || !strcmp(fn, "InterlockedExchange") || !strcmp(fn, "InterlockedExchangeAdd")
            || !strcmp(fn, "InterlockedCompareExchange")
            || !strcmp(fn, "TlsGetValue") || !strcmp(fn, "TlsSetValue")
            || !strcmp(fn, "FlsGetValue") || !strcmp(fn, "FlsSetValue")
            || !strcmp(fn, "GetLastError") || !strcmp(fn, "SetLastError")
            || !strcmp(fn, "GetCurrentThreadId") || !strcmp(fn, "GetCurrentProcessId")
            || !strcmp(fn, "GetCurrentThread") || !strcmp(fn, "GetCurrentProcess")
            || !strcmp(fn, "QueryPerformanceCounter") || !strcmp(fn, "QueryPerformanceFrequency")
            || !strcmp(fn, "GetTickCount") || !strcmp(fn, "GetTickCount64")
            || !strcmp(fn, "Sleep") || !strcmp(fn, "SleepEx") || !strcmp(fn, "SwitchToThread")
            || !strcmp(fn, "SetEvent") || !strcmp(fn, "ResetEvent")
            || !strcmp(fn, "ReleaseSemaphore") || !strcmp(fn, "ReleaseMutex")
            || !strcmp(fn, "WaitForSingleObject") || !strcmp(fn, "WaitForSingleObjectEx")
            || !strcmp(fn, "WaitForMultipleObjects")
            || !strcmp(fn, "ReadFile") || !strcmp(fn, "ReadFileEx")
            || !strcmp(fn, "WriteFile") || !strcmp(fn, "WriteFileEx")
            || !strcmp(fn, "SetFilePointer") || !strcmp(fn, "SetFilePointerEx")
            || !strcmp(fn, "HeapAlloc") || !strcmp(fn, "HeapFree")
            || !strcmp(fn, "HeapReAlloc") || !strcmp(fn, "HeapSize");
    }
    if (strncmp(key, "winmm.dll!", 10) == 0) {
        return !strcmp(fn, "timeGetTime");
    }
    if (strncmp(key, "msvcr100.dll!", 13) == 0 || strncmp(key, "msvcr90.dll!", 12) == 0 || strncmp(key, "msvcr80.dll!", 12) == 0 || strncmp(key, "msvcrt.dll!", 11) == 0) {
        return !strcmp(fn, "memcpy") || !strcmp(fn, "memset") || !strcmp(fn, "memmove") || !strcmp(fn, "memcmp")
            || !strcmp(fn, "strlen") || !strcmp(fn, "strcpy") || !strcmp(fn, "strncpy")
            || !strcmp(fn, "strcmp") || !strcmp(fn, "strncmp") || !strcmp(fn, "_stricmp") || !strcmp(fn, "_strnicmp")
            || !strcmp(fn, "strchr") || !strcmp(fn, "strrchr")
            || !strcmp(fn, "malloc") || !strcmp(fn, "free") || !strcmp(fn, "calloc") || !strcmp(fn, "realloc")
            || !strcmp(fn, "??2@YAPAXI@Z") || !strcmp(fn, "??3@YAXPAX@Z")
            || !strcmp(fn, "??_U@YAPAXI@Z") || !strcmp(fn, "??_V@YAXPAX@Z")
            || !strcmp(fn, "_ftol2") || !strcmp(fn, "_ftol2_sse")
            || !strcmp(fn, "sin") || !strcmp(fn, "cos") || !strcmp(fn, "tan")
            || !strcmp(fn, "asin") || !strcmp(fn, "acos") || !strcmp(fn, "atan") || !strcmp(fn, "atan2")
            || !strcmp(fn, "sqrt") || !strcmp(fn, "pow") || !strcmp(fn, "exp") || !strcmp(fn, "log") || !strcmp(fn, "log10")
            || !strcmp(fn, "floor") || !strcmp(fn, "ceil") || !strcmp(fn, "fmod") || !strcmp(fn, "fabs")
            || !strcmp(fn, "abs") || !strcmp(fn, "labs")
            || strncmp(fn, "_CI", 3) == 0 || strncmp(fn, "__libm_sse2_", 12) == 0;
    }
    return 0;
}

int tm_lookup_import_jit_cacheable(uint32_t va, tm_shim_fn *out_shim, uint32_t *out_export_va) {
    if (va >= TM_SHIM_BASE && va < TM_SHIM_BASE + g_nshims * TM_SHIM_STRIDE && (va - TM_SHIM_BASE) % TM_SHIM_STRIDE == 0) {
        shim_rec *r = &g_shims[(va - TM_SHIM_BASE) / TM_SHIM_STRIDE];
        if (r->lifted) {
            *out_shim = NULL;
            *out_export_va = (uint32_t)((uintptr_t)r->lifted >> 1);
            return 2;
        }
        if (r->fn) {
            *out_shim = r->fn;
            *out_export_va = 0;
            return tm_shim_is_lockfree(r->key) ? 3 : 1;
        }
    }
    return 0;
}
#endif

#ifndef RECOMP_REG_ABI
recomp_func_t recomp_lookup_import(uint32_t va) {
    uintptr_t t = tm_lookup_import_tagged(va);
    return (recomp_func_t)(t & ~(uintptr_t)1);
}
#endif

/* ------------------------------------------------ PE Export Directory lookup */
static uint32_t pe_export_lookup_at(uint32_t base, uint32_t exp_rva, uint32_t exp_sz, const char *name_or_ord) {
    if (!base || !exp_rva || !name_or_ord || !*name_or_ord) return 0;
    uint32_t ed = base + exp_rva;
    uint32_t ord_base = rd32(ed + 16);
    uint32_t nfuncs   = rd32(ed + 20);
    uint32_t nnames   = rd32(ed + 24);
    uint32_t funcs    = base + rd32(ed + 28);
    uint32_t names    = base + rd32(ed + 32);
    uint32_t ords     = base + rd32(ed + 36);
    uint32_t frva = 0;

    if (name_or_ord[0] == '#') {
        uint32_t ord = (uint32_t)strtoul(name_or_ord + 1, NULL, 10);
        if (ord < ord_base) return 0;
        uint32_t idx = ord - ord_base;
        if (idx >= nfuncs) return 0;
        frva = rd32(funcs + 4u * idx);
    } else {
        /* Binary search (PE spec guarantees AddressOfNames is sorted ASCII lexicographically). */
        uint32_t lo = 0, hi = nnames;
        int found = 0;
        while (lo < hi) {
            uint32_t mid = lo + ((hi - lo) >> 1);
            const char *nm = (const char *)G2H(base + rd32(names + 4u * mid));
            int cmp = strcmp(nm, name_or_ord);
            if (cmp == 0) {
                uint32_t idx = rd16(ords + 2u * mid);
                if (idx < nfuncs) frva = rd32(funcs + 4u * idx);
                found = 1;
                break;
            }
            if (cmp < 0) lo = mid + 1;
            else hi = mid;
        }
        /* Linear fallback in case a DLL has an unsorted export name table. */
        if (!found) {
            for (uint32_t i = 0; i < nnames; i++) {
                const char *nm = (const char *)G2H(base + rd32(names + 4u * i));
                if (!strcmp(nm, name_or_ord)) {
                    uint32_t idx = rd16(ords + 2u * i);
                    if (idx < nfuncs) frva = rd32(funcs + 4u * idx);
                    break;
                }
            }
        }
    }
    if (!frva) return 0;
    /* Forwarded export check (RVA falls inside export directory): resolve "MOD.SYM" if ever hit. */
    if (exp_sz && frva >= exp_rva && frva < exp_rva + exp_sz) {
        const char *fwd = (const char *)G2H(base + frva);
        const char *dot = strchr(fwd, '.');
        if (dot && dot > fwd && (size_t)(dot - fwd) < 60) {
            char fdll[64];
            memcpy(fdll, fwd, (size_t)(dot - fwd));
            fdll[dot - fwd] = 0;
            uint32_t fbase = tm_loaded_module_base(fdll);
            if (fbase) return tm_loaded_module_export(fbase, dot + 1);
            return tm_proc_address(fdll, dot + 1);
        }
        return 0;
    }
    return base + frva;
}

uint32_t tm_loaded_module_export(uint32_t base, const char *name_or_ord) {
    if (!base || !name_or_ord) return 0;
    if (base == g_image.image_base) {
        uint32_t pe = base + rd32(base + 0x3C);
        uint32_t dd = pe + 24 + 96;
        return pe_export_lookup_at(base, rd32(dd), rd32(dd + 4), name_or_ord);
    }
    loaded_dll_rec *r = find_loaded_by_base(base);
    if (!r) return 0;
    return pe_export_lookup_at(r->base, r->exp_rva, r->exp_sz, name_or_ord);
}

/* ------------------------------------------------ PE loading */
static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static int register_tls_for_module(uint32_t base, uint32_t tls_rva, const char *modname) {
    if (!tls_rva) return -1;
    if (g_ntls_mods >= MAX_TLS_MODS) {
        TM_WARN("static TLS table full (skipping %s)", modname);
        return -1;
    }
    uint32_t t = base + tls_rva;
    int slot = g_ntls_mods++;
    tls_mod_rec *m = &g_tls_mods[slot];
    m->module_base = base;
    m->tmpl_start  = rd32(t + 0);
    m->tmpl_end    = rd32(t + 4);
    m->index_va    = rd32(t + 8);
    m->callbacks   = rd32(t + 12);
    m->zero_fill   = rd32(t + 16);
    if (m->index_va) wr32(m->index_va, (uint32_t)slot);
    TM_INFO("static TLS[%d] for %s: template %08X-%08X (%u bytes) zero %u idx_va %08X cb %08X",
            slot, modname, m->tmpl_start, m->tmpl_end,
            m->tmpl_end >= m->tmpl_start ? (m->tmpl_end - m->tmpl_start) : 0u,
            m->zero_fill, m->index_va, m->callbacks);
    return slot;
}

int tm_load_image(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { TM_ERR("cannot open %s", path); return -1; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)fsz);
    if (!file || fread(file, 1, (size_t)fsz, f) != (size_t)fsz) { fclose(f); free(file); TM_ERR("read failed"); return -1; }
    fclose(f);
    if (fsz < 0x400 || file[0] != 'M' || file[1] != 'Z') { free(file); TM_ERR("not an MZ image"); return -1; }
    uint32_t pe = le32(file + 0x3C);
    if (le32(file + pe) != 0x00004550u || le16(file + pe + 4) != 0x14C) { free(file); TM_ERR("not a PE32 x86 image"); return -1; }
    uint16_t nsec = le16(file + pe + 6), optsz = le16(file + pe + 20);
    const uint8_t *opt = file + pe + 24;
    if (le16(opt) != 0x10B) { free(file); TM_ERR("not PE32"); return -1; }
    g_image.entry = le32(opt + 16);
    g_image.image_base = le32(opt + 28);
    g_image.size_of_image = le32(opt + 56);
    uint32_t size_hdr = le32(opt + 60);
    const uint8_t *dd = opt + 96;
    uint32_t rsrc_rva = le32(dd + 16), rsrc_sz = le32(dd + 20);
    uint32_t tls_rva = le32(dd + 9 * 8), iat_rva = le32(dd + 12 * 8), iat_sz = le32(dd + 12 * 8 + 4);
    g_image.entry += g_image.image_base;
    uint32_t base = g_image.image_base;
    if (!tm_vm_alloc(base, g_image.size_of_image, 0x3000, 4)) { free(file); TM_ERR("image range %08X busy", base); return -1; }
    tm_vm_mark_image(base, g_image.size_of_image);
    memcpy(G2H(base), file, size_hdr);
    const uint8_t *sh = opt + optsz;
    for (int i = 0; i < nsec; i++, sh += 40) {
        uint32_t vsz = le32(sh + 8), va = le32(sh + 12), rsz = le32(sh + 16), roff = le32(sh + 20);
        uint32_t n = rsz;
        if (va + n > g_image.size_of_image) n = g_image.size_of_image > va ? g_image.size_of_image - va : 0;
        if (roff + n > (uint32_t)fsz) n = (uint32_t)fsz > roff ? (uint32_t)fsz - roff : 0;
        memcpy(G2H(base + va), file + roff, n);
        char nm[9] = {0}; memcpy(nm, sh, 8);
        TM_INFO("section %-8s %08X vsize %08X raw %08X", nm, base + va, vsz, rsz);
    }
    free(file);
    if (tls_rva) {
        uint32_t t = base + tls_rva;
        g_image.tls_dir = t;
        g_image.tls_tmpl_start = rd32(t + 0);
        g_image.tls_tmpl_end = rd32(t + 4);
        g_image.tls_index_va = rd32(t + 8);
        g_image.tls_callbacks = rd32(t + 12);
        g_image.tls_zero_fill = rd32(t + 16);
        register_tls_for_module(base, tls_rva, path_basename(path));
    }
    g_image.rsrc_va = rsrc_rva ? base + rsrc_rva : 0;
    g_image.rsrc_size = rsrc_sz;
    g_image.iat_lo = iat_rva ? base + iat_rva : 0;
    g_image.iat_hi = iat_rva ? base + iat_rva + iat_sz : 0;
    snprintf(g_image.path, sizeof g_image.path, "%s", path);
    snprintf(g_image.dir, sizeof g_image.dir, "%s", path);
    char *slash = strrchr(g_image.dir, '/');
    if (slash) *slash = 0;
    TM_INFO("image %s base %08X size %08X entry %08X", path, base, g_image.size_of_image, g_image.entry);
    return 0;
}

/* Locate a guest DLL file case-insensitively across System/, MilesRedist/, or resolved Windows path. */
static int find_ci_in_dir(const char *dir, const char *name, char *out, size_t cap) {
    char direct[1400];
    snprintf(direct, sizeof direct, "%s/%s", dir, name);
    struct stat st;
    if (stat(direct, &st) == 0 && S_ISREG(st.st_mode)) {
        snprintf(out, cap, "%s", direct);
        return 1;
    }
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcasecmp(de->d_name, name)) {
            snprintf(out, cap, "%s/%s", dir, de->d_name);
            closedir(d);
            return 1;
        }
    }
    closedir(d);
    return 0;
}

static int locate_guest_dll_file(const char *name, char *out, size_t cap) {
    const char *b = path_basename(name);
    if (!b || !*b) return 0;
    char want[128];
    snprintf(want, sizeof want, "%s", b);
    /* 1. Same directory as DukeForever.exe (System/) */
    if (g_image.dir[0] && find_ci_in_dir(g_image.dir, want, out, cap)) return 1;
    /* 2. Add .dll suffix if caller passed bare name (e.g. LoadLibraryW("D3DDrv9")) */
    if (!strchr(want, '.')) {
        char with_dll[140];
        snprintf(with_dll, sizeof with_dll, "%s.dll", want);
        if (g_image.dir[0] && find_ci_in_dir(g_image.dir, with_dll, out, cap)) return 1;
    }
    /* 3. MilesRedist/ under game root */
    if (g_game_dir[0]) {
        char mr[1200];
        snprintf(mr, sizeof mr, "%s/MilesRedist", g_game_dir);
        if (find_ci_in_dir(mr, want, out, cap)) return 1;
        snprintf(mr, sizeof mr, "%s/System", g_game_dir);
        if (find_ci_in_dir(mr, want, out, cap)) return 1;
    }
    /* 4. Full Windows path translation (e.g. ..\MilesRedist\mssmp3.asi) */
    char host[2048];
    if (tm_path_to_host(name, host, sizeof host) == 0) {
        struct stat st;
        if (stat(host, &st) == 0 && S_ISREG(st.st_mode)) {
            snprintf(out, cap, "%s", host);
            return 1;
        }
    }
    return 0;
}

static const tm_lifted_module *find_table_module(const char *name) {
    const char *b = path_basename(name);
    size_t nl = strlen(b);
    for (const tm_lifted_module *m = tm_lifted_modules; m->dll; m++) {
        if (!strcasecmp(m->dll, b)) return m;
        if (!strncasecmp(m->dll, b, nl) && !strcasecmp(m->dll + nl, ".dll")) return m;
    }
    return NULL;
}

/* DLLs that MUST stay native-shimmed even if a Windows copy exists in System/. */
static int is_force_native_dll(const char *name) {
    const char *b = path_basename(name);
    if (!strcasecmp(b, "steam_api.dll") || !strcasecmp(b, "steam_api")) return 1;
    if (!strcasecmp(b, "d3d9.dll") || !strcasecmp(b, "d3d9")) return 1;
    if (!strncasecmp(b, "d3dx9", 5)) return 1;
    if (!strcasecmp(b, "dsound.dll") || !strcasecmp(b, "dsound")) return 1;
    if (!strncasecmp(b, "xinput", 6)) return 1;
    if (!strncasecmp(b, "msvcr", 5) || !strncasecmp(b, "msvcp", 5)) return 1;
    return 0;
}

/* Map and relocate one guest PE32 DLL without binding imports or running DllMain yet. */
static loaded_dll_rec *map_guest_dll_only(const char *name, uint32_t forced_base) {
    loaded_dll_rec *ex = find_loaded_by_name(name);
    if (ex) return ex;
    if (is_force_native_dll(name)) return NULL;

    char path[2048];
    if (!locate_guest_dll_file(name, path, sizeof path)) return NULL;

    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc((size_t)fsz);
    if (!file || fread(file, 1, (size_t)fsz, f) != (size_t)fsz) { fclose(f); free(file); return NULL; }
    fclose(f);

    uint32_t pe = fsz >= 0x400 && file[0] == 'M' && file[1] == 'Z' ? le32(file + 0x3C) : 0;
    if (!pe || pe + 0x100 > (uint32_t)fsz || le32(file + pe) != 0x00004550u || le16(file + pe + 4) != 0x14C) {
        free(file);
        TM_WARN("guest DLL %s: not a PE32 x86 image", path);
        return NULL;
    }
    uint16_t nsec = le16(file + pe + 6), optsz = le16(file + pe + 20);
    const uint8_t *opt = file + pe + 24;
    uint32_t entry_rva = le32(opt + 16), pref = le32(opt + 28), size = le32(opt + 56), size_hdr = le32(opt + 60);
    const uint8_t *dd = opt + 96;
    uint32_t exp_rva = le32(dd + 0), exp_sz = le32(dd + 4);
    uint32_t rel_rva = le32(dd + 5 * 8), rel_sz = le32(dd + 5 * 8 + 4);
    uint32_t tls_rva = le32(dd + 9 * 8);

    uint32_t base = forced_base;
    if (!base) {
        const tm_lifted_module *tm = find_table_module(name);
        if (tm) base = tm->base;
        else {
            base = g_dyn_dll_next;
            g_dyn_dll_next = (g_dyn_dll_next + size + 0x000FFFFFu) & ~0x000FFFFFu;
        }
    }
    if (!tm_vm_alloc(base, size, 0x3000, 4)) {
        free(file);
        TM_ERR("guest DLL %s: range %08X (size %X) busy", name, base, size);
        return NULL;
    }
    tm_vm_mark_image(base, size);
    memcpy(G2H(base), file, size_hdr);
    const uint8_t *sh = opt + optsz;
    for (int i = 0; i < nsec; i++, sh += 40) {
        uint32_t vsz = le32(sh + 8), va = le32(sh + 12), rsz = le32(sh + 16), roff = le32(sh + 20);
        uint32_t n = rsz;
        if (va + n > g_image.size_of_image) n = g_image.size_of_image > va ? g_image.size_of_image - va : 0;
        if (roff + n > (uint32_t)fsz) n = (uint32_t)fsz > roff ? (uint32_t)fsz - roff : 0;
        memcpy(G2H(base + va), file + roff, n);
    }
    free(file);

    /* Apply HIGHLOW base relocations if mapped away from ImageBase. */
    uint32_t delta = base - pref, nrel = 0;
    if (delta && rel_rva) {
        for (uint32_t b = base + rel_rva, end = b + rel_sz; b + 8 <= end;) {
            uint32_t page = rd32(b), bsz = rd32(b + 4);
            if (bsz < 8) break;
            for (uint32_t e = b + 8; e + 2 <= b + bsz; e += 2) {
                uint16_t w = rd16(e);
                if ((w >> 12) == 3) { uint32_t a = base + page + (w & 0xFFF); wr32(a, rd32(a) + delta); nrel++; }
            }
            b += bsz;
        }
    }

    if (g_nloaded_dlls >= MAX_LOADED_DLLS) tm_fatal("too many loaded guest DLLs");
    loaded_dll_rec *rec = &g_loaded_dlls[g_nloaded_dlls++];
    memset(rec, 0, sizeof *rec);
    snprintf(rec->dll, sizeof rec->dll, "%s", path_basename(path));
    rec->base = base;
    rec->size = size;
    rec->entry = entry_rva ? (base + entry_rva) : 0;
    rec->exp_rva = exp_rva;
    rec->exp_sz = exp_sz;

    /* Static TLS directory (already relocated above!). */
    if (tls_rva) {
        int slot = register_tls_for_module(base, tls_rva, rec->dll);
        /* If loaded dynamically after main thread TEB exists, attach slot to current thread too. */
        uint32_t teb = tm_thread_teb();
        if (slot >= 0 && teb) {
            uint32_t arr = rd32(teb + 0x2C);
            if (arr && !rd32(arr + (uint32_t)slot * 4u)) {
                tls_mod_rec *m = &g_tls_mods[slot];
                uint32_t tsize = m->tmpl_end >= m->tmpl_start ? (m->tmpl_end - m->tmpl_start) : 0;
                uint32_t block = tm_galloc(tsize + m->zero_fill + 16);
                if (tsize) memcpy(G2H(block), G2H(m->tmpl_start), tsize);
                if (m->zero_fill) memset(G2H(block + tsize), 0, m->zero_fill);
                wr32(arr + (uint32_t)slot * 4u, block);
            }
        }
    }

    TM_INFO("mapped guest DLL %-18s at %08X (size %06X, %u relocs, entry %08X)",
            rec->dll, base, size, nrel, rec->entry);
    return rec;
}

/* Bind IAT of image at `base`. Cross-DLL imports resolve directly to real guest VAs! */
static int bind_imports_at(uint32_t base, int allow_dyn_load, uint32_t *lo_out, uint32_t *hi_out, int *missing_out) {
    uint32_t pe = base + rd32(base + 0x3C);
    uint32_t opt = pe + 24;
    uint32_t imp = rd32(opt + 96 + 8);
    int bound = 0, missing = 0;
    uint32_t lo = 0xFFFFFFFFu, hi = 0;

    if (imp) for (uint32_t d = base + imp; rd32(d + 12); d += 20) {
        const char *dll = (const char *)G2H(base + rd32(d + 12));
        uint32_t ilt = rd32(d) ? base + rd32(d) : base + rd32(d + 16);
        uint32_t iat = base + rd32(d + 16);

        uint32_t guest_mod = tm_loaded_module_base(dll);
        if (!guest_mod && allow_dyn_load && !is_force_native_dll(dll) && !tm_module_known(dll)) {
            guest_mod = tm_load_guest_dll(dll);
        }

        for (uint32_t k = 0;; k++) {
            uint32_t ent = rd32(ilt + 4 * k);
            if (!ent) break;
            char name[256];
            if (ent & 0x80000000u) snprintf(name, sizeof name, "#%u", ent & 0xFFFF);
            else snprintf(name, sizeof name, "%s", (const char *)G2H(base + ent + 2));

            uint32_t va = 0;
            if (guest_mod) {
                va = tm_loaded_module_export(guest_mod, name);
                if (!va) {
                    if (missing < 40) TM_WARN("  missing guest export: %s!%s", dll, name);
                    missing++;
                    va = tm_import_va(dll, name, 1);
                }
            } else {
                va = tm_import_va(dll, name, 1);
                if (!tm_proc_address(dll, name)) {
                    if (missing < 40) TM_WARN("  missing import: %s!%s", dll, name);
                    missing++;
                }
            }
            wr32(iat + 4 * k, va);
            if (iat + 4 * k < lo) lo = iat + 4 * k;
            if (iat + 4 * k + 4 > hi) hi = iat + 4 * k + 4;
            bound++;
        }
    }
    if (lo_out) *lo_out = lo;
    if (hi_out) *hi_out = hi;
    if (missing_out) *missing_out = missing;
    return bound;
}

int tm_bind_imports(void) {
    uint32_t lo, hi; int missing;
    int bound = bind_imports_at(g_image.image_base, 0, &lo, &hi, &missing);
    if (bound) {
        if (!g_image.iat_lo || lo < g_image.iat_lo) g_image.iat_lo = lo;
        if (hi > g_image.iat_hi) g_image.iat_hi = hi;
    }
    TM_INFO("bound %d EXE imports (%d missing)", bound, missing);
    return missing;
}

void tm_map_lifted_modules(void) {
    ldr_lock();
    for (const tm_lifted_module *m = tm_lifted_modules; m->dll; m++) {
        if (!m->preload) continue;
        map_guest_dll_only(m->dll, m->base);
    }
    ldr_unlock();
}

void tm_bind_all_imports(void) {
    ldr_lock();
    for (int i = 0; i < g_nloaded_dlls; i++) {
        if (g_loaded_dlls[i].bound) continue;
        int miss = 0;
        int bound = bind_imports_at(g_loaded_dlls[i].base, 0, NULL, NULL, &miss);
        g_loaded_dlls[i].bound = 1;
        TM_INFO("bound %-18s: %d imports (%d missing)", g_loaded_dlls[i].dll, bound, miss);
    }
    tm_bind_imports();
    ldr_unlock();
}

void tm_register_jit_modules(void) {
#ifdef AC_LAZY_JIT
    ldr_lock();
    for (int i = 0; i < g_nloaded_dlls; i++) {
        if (!g_loaded_dlls[i].jit_added) {
            ac_jit_add_image(g_loaded_dlls[i].base, (const uint8_t *)G2H(g_loaded_dlls[i].base), g_loaded_dlls[i].size);
            g_loaded_dlls[i].jit_added = 1;
        }
    }
    ldr_unlock();
#endif
}

void tm_init_lifted_modules(void) {
    for (int i = 0; i < g_nloaded_dlls; i++) {
        if (g_loaded_dlls[i].inited) continue;
        g_loaded_dlls[i].inited = 1;
        if (!g_loaded_dlls[i].entry) continue;
        TM_INFO("DllMain(%s, DLL_PROCESS_ATTACH) at %08X", g_loaded_dlls[i].dll, g_loaded_dlls[i].entry);
        uint32_t ok = tm_call_guest(g_loaded_dlls[i].entry, 3, g_loaded_dlls[i].base, 1, 0);
        if (!ok) TM_WARN("guest DLL %s: DllMain returned FALSE", g_loaded_dlls[i].dll);
    }
}

void tm_load_lifted_modules(void) {
    tm_map_lifted_modules();
    tm_bind_all_imports();
    tm_register_jit_modules();
    tm_init_lifted_modules();
}

/* Dynamic LoadLibrary for guest PE32 DLLs (D3DDrv9.dll, MilesAudio.dll, dnGame.dll, mssmp3.asi, etc.). */
uint32_t tm_load_guest_dll(const char *name) {
    if (!name || !*name) return 0;
    if (is_force_native_dll(name)) return 0;
    ldr_lock();
    loaded_dll_rec *rec = find_loaded_by_name(name);
    if (rec && rec->inited) {
        uint32_t b = rec->base;
        ldr_unlock();
        return b;
    }
    if (!rec) {
        rec = map_guest_dll_only(name, 0);
        if (!rec) { ldr_unlock(); return 0; }
    }
    if (!rec->bound) {
        rec->bound = 1;
        int miss = 0;
        int bound = bind_imports_at(rec->base, 1, NULL, NULL, &miss);
        TM_INFO("dynamic bound %-18s: %d imports (%d missing)", rec->dll, bound, miss);
    }
#ifdef AC_LAZY_JIT
    if (!rec->jit_added) {
        ac_jit_add_image(rec->base, (const uint8_t *)G2H(rec->base), rec->size);
        rec->jit_added = 1;
    }
#endif
    uint32_t base = rec->base;
    uint32_t entry = rec->entry;
    int need_init = !rec->inited;
    rec->inited = 1;
    ldr_unlock();

    if (need_init && entry) {
        TM_INFO("dynamic DllMain(%s, DLL_PROCESS_ATTACH) at %08X", rec->dll, entry);
        uint32_t ok = tm_call_guest(entry, 3, base, 1, 0);
        if (!ok) TM_WARN("dynamic guest DLL %s: DllMain returned FALSE", rec->dll);
    }
    return base;
}

/* ------------------------------------------------ multi-module static TLS */
int tm_tls_thread_init(uint32_t teb) {
    uint32_t arr = tm_galloc(64 * 4);
    if (!arr) return -1;
    memset(G2H(arr), 0, 64 * 4);
    for (int i = 0; i < g_ntls_mods; i++) {
        tls_mod_rec *m = &g_tls_mods[i];
        uint32_t tsize = m->tmpl_end >= m->tmpl_start ? (m->tmpl_end - m->tmpl_start) : 0;
        uint32_t total = tsize + m->zero_fill;
        uint32_t block = tm_galloc(total + 16);
        if (!block) return -1;
        if (tsize) memcpy(G2H(block), G2H(m->tmpl_start), tsize);
        if (m->zero_fill) memset(G2H(block + tsize), 0, m->zero_fill);
        wr32(arr + (uint32_t)i * 4u, block);
    }
    wr32(teb + 0x2C, arr);
    return 0;
}

void tm_tls_callbacks(uint32_t reason) {
    for (int i = 0; i < g_ntls_mods; i++) {
        tls_mod_rec *m = &g_tls_mods[i];
        if (!m->callbacks) continue;
        for (uint32_t p = m->callbacks; rd32(p); p += 4) {
            uint32_t cb = rd32(p);
            TM_INFO("TLS[%d] callback %08X reason %u", i, cb, reason);
            tm_call_guest(cb, 3, m->module_base, reason, 0);
        }
    }
}
