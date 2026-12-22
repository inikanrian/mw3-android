/*
 * misc.c - advapi32, shell32, ole32/oleaut32, rpcrt4, version, userenv,
 * iphlpapi, setupapi, gdi32 basics, and platform services that do not exist
 * on Android (Uplay, Steam, OpenVR) answered truthfully as "not available".
 */
#define _GNU_SOURCE
#include "tmrt.h"
#include "tmcom.h"
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static void random_bytes(void *p, size_t n) {
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { ssize_t r = read(fd, p, n); (void)r; close(fd); }
}

/* ------------------------------------------------------------ advapi32 */
/* No registry keys exist on this host: the game must use its defaults. */
/* A tiny registry with what the GOG installer of Assassin's Creed writes:
 *   HKLM\SOFTWARE\Ubisoft\Assassin's Creed            InstallDir, Language
 *   HKLM\SOFTWARE\Ubisoft\Assassin's Creed\GameUpdate  installdir, language
 * Language (English, French, German, Italian, Spanish, Polish, Czech, Russian, Japanese, Korean)
 * comes from AC_LANGUAGE (the app's language setting); it selects the text and the voice archive
 * DataPC_StreamedSounds<code>.forge. Every other key reads as absent. */
#define HKEY_AC       0x7F7A0001u
#define HKEY_ACGU     0x7F7A0002u
#define HKEY_LAUNCHER 0x7F7A0003u
static const char *ac_language(void) { const char *l = getenv("AC_LANGUAGE"); return l && *l ? l : "German"; }
static const char *ac_language_code(void) {
    static const char *map[][2] = {
        { "English", "us" }, { "French", "fr" }, { "German", "de" },
        { "Italian", "it" }, { "Spanish", "es" }, { "Portuguese", "pt" }, { "Russian", "ru" },
        { "Polish", "pl" }, { "Czech", "cz" }, { "Japanese", "jp" },
        { "Korean", "kr" }, { "Portuguese", "br" }
    };
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) if (!strcasecmp(map[i][0], ac_language())) return map[i][1];
    return "us";
}
static uint32_t lookup_ubisoft_hkey(uint32_t root, const char *k) {
    if (!k) return 0;
    if (root == 0x80000002u || root == 0x80000001u) {
        const char *p = k;
        if (!strncasecmp(p, "SOFTWARE\\Wow6432Node\\", 22)) p += 22;
        else if (!strncasecmp(p, "SOFTWARE\\", 9)) p += 9;
        if (!strcasecmp(p, "Ubisoft\\Far Cry 3") ||
            !strcasecmp(p, "Ubisoft\\Assassin's Creed") ||
            !strcasecmp(p, "Ubisoft\\Assassin's Creed II")) return HKEY_AC;
        if (!strcasecmp(p, "Ubisoft\\Far Cry 3\\GameUpdate") ||
            !strcasecmp(p, "Ubisoft\\Assassin's Creed\\GameUpdate") ||
            !strcasecmp(p, "Ubisoft\\Assassin's Creed II\\GameUpdate")) return HKEY_ACGU;
        if (!strcasecmp(p, "Ubisoft\\Launcher")) return HKEY_LAUNCHER;
    }
    return 0;
}
static const char *lookup_ubisoft_val(uint32_t h, const char *n) {
    if (!n) return NULL;
    if (h == HKEY_AC && !strcasecmp(n, "InstallDir")) return g_win_game_dir;
    if (h == HKEY_AC && !strcasecmp(n, "Language")) return ac_language();
    if (h == HKEY_ACGU && !strcasecmp(n, "installdir")) return g_win_game_dir;
    if (h == HKEY_ACGU && !strcasecmp(n, "language")) return ac_language_code();
    if (h == HKEY_LAUNCHER && !strcasecmp(n, "InstallDir")) return "C:\\UbisoftLauncher";
    return NULL;
}
static void shim_RegOpenKeyA(void) {
    const char *k = ARGS(1) ? ARGS(1) : "";
    uint32_t h = lookup_ubisoft_hkey(ARG(0), k);
    TM_INFO("RegOpenKeyA(%08X, %s) -> %s", ARG(0), k, h ? "found" : "not found");
    if (!h) { if (ARG(2)) wr32(ARG(2), 0); RET(2, 3); }
    if (ARG(2)) wr32(ARG(2), h);
    RET(0, 3);
}
static void shim_RegOpenKeyW(void) {
    char k[512] = "";
    if (ARG(1)) tm_w2u(ARG(1), k, sizeof k);
    uint32_t h = lookup_ubisoft_hkey(ARG(0), k);
    TM_INFO("RegOpenKeyW(%08X, %s) -> %s", ARG(0), k, h ? "found" : "not found");
    if (!h) { if (ARG(2)) wr32(ARG(2), 0); RET(2, 3); }
    if (ARG(2)) wr32(ARG(2), h);
    RET(0, 3);
}
static void shim_RegOpenKeyExA(void) {
    const char *k = ARGS(1) ? ARGS(1) : "";
    uint32_t h = lookup_ubisoft_hkey(ARG(0), k);
    TM_INFO("RegOpenKeyExA(%08X, %s) -> %s", ARG(0), k, h ? "found" : "not found");
    if (!h) RET(2, 5);
    if (ARG(4)) wr32(ARG(4), h);
    RET(0, 5);
}
static void shim_RegOpenKeyExW(void) {
    char k[512] = "";
    if (ARG(1)) tm_w2u(ARG(1), k, sizeof k);
    uint32_t h = lookup_ubisoft_hkey(ARG(0), k);
    TM_INFO("RegOpenKeyExW(%08X, %s) -> %s", ARG(0), k, h ? "found" : "not found");
    if (!h) RET(2, 5);
    if (ARG(4)) wr32(ARG(4), h);
    RET(0, 5);
}
/* RegQueryValueExA(hkey, name, reserved, type*, data*, cbData*) */
static void shim_RegQueryValueExA(void) {
    uint32_t h = ARG(0), type = ARG(3), data = ARG(4), cb = ARG(5);
    const char *n = ARGS(1) ? ARGS(1) : "";
    const char *v = lookup_ubisoft_val(h, n);
    TM_INFO("RegQueryValueExA(%s) -> %s", n, v ? v : "(absent)");
    if (!v) RET(2, 6);
    uint32_t need = (uint32_t)strlen(v) + 1;
    if (type) wr32(type, 1);                                  /* REG_SZ */
    if (!data) { if (cb) wr32(cb, need); RET(0, 6); }
    if (!cb || rd32(cb) < need) { if (cb) wr32(cb, need); RET(234, 6); }   /* ERROR_MORE_DATA */
    memcpy(G2H(data), v, need); wr32(cb, need);
    RET(0, 6);
}
static void shim_RegQueryValueExW(void) {
    uint32_t h = ARG(0), type = ARG(3), data = ARG(4), cb = ARG(5);
    char n[256] = "";
    if (ARG(1)) tm_w2u(ARG(1), n, sizeof n);
    const char *v = lookup_ubisoft_val(h, n);
    TM_INFO("RegQueryValueExW(%s) -> %s", n, v ? v : "(absent)");
    if (!v) RET(2, 6);
    uint32_t wchars = (uint32_t)strlen(v) + 1;
    uint32_t need = wchars * 2u;
    if (type) wr32(type, 1);                                  /* REG_SZ */
    if (!data) { if (cb) wr32(cb, need); RET(0, 6); }
    if (!cb || rd32(cb) < need) { if (cb) wr32(cb, need); RET(234, 6); }   /* ERROR_MORE_DATA */
    tm_u2w(v, data, (int)wchars); wr32(cb, need);
    RET(0, 6);
}
static void shim_RegEnumValueW(void) { RET(259, 8); }
static void shim_RegCloseKey(void) { RET(0, 1); }
static void shim_CryptAcquireContextW(void) { if (ARG(0)) wr32(ARG(0), 0x7800); RET(1, 5); }
static void shim_CryptReleaseContext(void) { RET(1, 2); }
static void shim_CryptGenRandom(void) { random_bytes(G2H(ARG(2)), ARG(1)); RET(1, 3); }
static void shim_GetUserNameW(void) {
    uint32_t buf = ARG(0), n = ARG(1);
    if (rd32(n) < 7) { wr32(n, 7); tm_set_last_error(122); RET(0, 2); }
    tm_u2w("Player", buf, (int)rd32(n)); wr32(n, 7); RET(1, 2);
}
static void shim_RegisterEventSourceA(void) { RET(0x7810, 2); }
static void shim_DeregisterEventSource(void) { RET(1, 1); }
static void shim_ReportEventA(void) { RET(1, 9); }
static void shim_OpenProcessToken(void) { wr32(ARG(2), 0x7820); RET(1, 3); }
static void shim_AllocateAndInitializeSid(void) { wr32(ARG(10), tm_galloc(32)); RET(1, 11); }
static void shim_FreeSid(void) { RET(0, 1); }
static void shim_SetEntriesInAclW(void) { if (ARG(3)) wr32(ARG(3), 0); RET(0, 4); }
static void shim_GetSecurityInfo(void) { RET(0, 8); }
static void shim_SetSecurityInfo(void) { RET(0, 7); }

/* ------------------------------------------------------------ shell32 */
/* SHGetFolderPathW(hwnd, csidl, token, flags, path) */
static void shim_SHGetFolderPathW(void) {
    uint32_t csidl = ARG(1) & 0xFF, out = ARG(4);
    const char *p;
    switch (csidl) {
    case 0x05: p = "C:\\Users\\Player\\Documents"; break;          /* CSIDL_PERSONAL */
    case 0x1A: p = "C:\\Users\\Player\\AppData\\Roaming"; break;   /* APPDATA */
    case 0x1C: p = "C:\\Users\\Player\\AppData\\Local"; break;     /* LOCAL_APPDATA */
    case 0x23: p = "C:\\ProgramData"; break;                       /* COMMON_APPDATA */
    case 0x2E: p = "C:\\Users\\Public\\Documents"; break;          /* COMMON_DOCUMENTS */
    case 0x28: p = "C:\\Users\\Player"; break;                     /* PROFILE */
    case 0x10: p = "C:\\Users\\Player\\Desktop"; break;
    case 0x27: p = "C:\\Users\\Player\\Pictures"; break;
    case 0x0E: p = "C:\\Users\\Player\\Videos"; break;
    case 0x24: p = "C:\\Windows"; break;
    case 0x25: p = "C:\\Windows\\System32"; break;
    case 0x26: p = "C:\\Program Files"; break;
    default: TM_WARN("SHGetFolderPathW csidl %X unknown", csidl); RET(0x80070002u, 5);
    }
    tm_u2w(p, out, 260);
    {
        char host[2048]; tm_path_to_host(p, host, sizeof host);
        for (char *q = host + 1; *q; q++) if (*q == '/') { *q = 0; mkdir(host, 0755); *q = '/'; }
        mkdir(host, 0755);
    }
    TM_INFO("SHGetFolderPathW(%X) = %s", csidl, p);
    RET(0, 5);
}
static void shim_ShellExecuteW(void) { TM_WARN("ShellExecuteW ignored"); RET(2, 6); }
static void shim_ShellExecuteExW(void) { RET(0, 1); }
static void shim_SHFileOperationW(void) { RET(1, 1); }
static void shim_SHParseDisplayName(void) { RET(0x80004001u, 5); }
static void shim_CommandLineToArgvW(void) {
    /* split the guest command line (no quotes inside arguments) */
    uint32_t cl = ARG(0), outn = ARG(1);
    char s[4096]; tm_w2u(cl, s, sizeof s);
    char *argv[64]; int argc = 0;
    char *p = s;
    while (*p && argc < 64) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') { argv[argc++] = ++p; while (*p && *p != '"') p++; }
        else { argv[argc++] = p; while (*p && *p != ' ') p++; }
        if (*p) *p++ = 0;
    }
    size_t total = 4 * (size_t)(argc + 1);
    for (int i = 0; i < argc; i++) total += (strlen(argv[i]) + 1) * 2;
    uint32_t blk = tm_galloc((uint32_t)total);
    uint32_t sp = blk + 4 * (uint32_t)(argc + 1);
    for (int i = 0; i < argc; i++) { wr32(blk + 4 * (uint32_t)i, sp); int n = tm_u2w(argv[i], sp, 4096); sp += (uint32_t)(n + 1) * 2; }
    wr32(blk + 4 * (uint32_t)argc, 0);
    if (outn) wr32(outn, (uint32_t)argc);
    RET(blk, 2);
}

/* ------------------------------------------------------------ ole32 / oleaut32 / rpcrt4 */
static void shim_CoInitialize(void) { RET(0, 1); }
static void shim_CoInitializeEx(void) { RET(0, 2); }
static void shim_CoUninitialize(void) { RET(0, 0); }
static void shim_CoSetProxyBlanket(void) { RET(0, 8); }
uint32_t ac_dsound_create_instance(uint32_t out);

/* Minimal IDxDiagProvider / IDxDiagContainer for systemdetection.dll */
static tm_com_class c_dxdiag_prov, c_dxdiag_cont;
static void dxd_qi(void) { if (ARG(2)) wr32(ARG(2), 0); RET(E_NOINTERFACE, 3); }
static void dxd_addref(void) { RET(tm_com_addref(ARG(0)), 1); }
static void dxd_release(void) { RET(tm_com_release(ARG(0), NULL), 1); }
static void dxdp_init(void) { RET(0, 2); }
static void dxdp_get_root(void) {
    uint32_t c = tm_com_new(&c_dxdiag_cont, NULL);
    if (ARG(1)) wr32(ARG(1), c);
    RET(0, 2);
}
static void dxdc_num_children(void) { if (ARG(1)) wr32(ARG(1), 0); RET(0, 2); }
static void dxdc_enum_child(void)   { RET(E_FAIL, 4); }
static void dxdc_get_child(void) {
    uint32_t c = tm_com_new(&c_dxdiag_cont, NULL);
    if (ARG(2)) wr32(ARG(2), c);
    RET(0, 3);
}
static void dxdc_num_props(void)  { if (ARG(1)) wr32(ARG(1), 0); RET(0, 2); }
static void dxdc_enum_prop(void)  { RET(E_FAIL, 4); }
static void dxdc_get_prop(void) {
    char name[128]; tm_w2u(ARG(1), name, sizeof name);
    uint32_t v = ARG(2);
    if (v) memset(G2H(v), 0, 16);
    if (!strcasecmp(name, "dwDirectXVersionMajor")) {
        if (v) { wr16(v, 19 /* VT_UI4 */); wr32(v + 8, 9); }
        RET(0, 3);
    }
    if (!strcasecmp(name, "dwDirectXVersionMinor")) {
        if (v) { wr16(v, 19 /* VT_UI4 */); wr32(v + 8, 0); }
        RET(0, 3);
    }
    if (!strcasecmp(name, "szDirectXVersionLetter")) {
        if (v) {
            uint32_t b = tm_galloc(8); wr32(b, 2); wr16(b + 4, 'c'); wr16(b + 6, 0);
            wr16(v, 8 /* VT_BSTR */); wr32(v + 8, b + 4);
        }
        RET(0, 3);
    }
    RET(E_FAIL, 3);
}
static tm_shim_fn dxdp_methods[] = { dxd_qi, dxd_addref, dxd_release, dxdp_init, dxdp_get_root };
static tm_shim_fn dxdc_methods[] = { dxd_qi, dxd_addref, dxd_release, dxdc_num_children, dxdc_enum_child, dxdc_get_child, dxdc_num_props, dxdc_enum_prop, dxdc_get_prop };
static tm_com_class c_dxdiag_prov = { "IDxDiagProvider", 5, dxdp_methods, NULL, 0xFC02, 0, 0 };
static tm_com_class c_dxdiag_cont = { "IDxDiagContainer", 9, dxdc_methods, NULL, 0xFC03, 0, 0 };

static void shim_CoCreateInstance(void) {
    uint32_t c = ARG(0);
    if (c) {
        static const uint8_t clsid_ds8[16] = { 0x3f,0xcc,0x01,0x39, 0xb5,0x84, 0xa4,0x4f, 0xba,0x35,0xaa,0x81,0x72,0xb8,0xa0,0x9b };
        static const uint8_t clsid_ds[16]  = { 0x46,0xd9,0xd4,0x47, 0xe8,0x62, 0xcf,0x11, 0x93,0xbc,0x44,0x45,0x53,0x54,0x00,0x00 };
        static const uint8_t clsid_xa2[16] = { 0x85,0x86,0x50,0x5a, 0x54,0xa2, 0xba,0x4f, 0x9b,0x82,0x9a,0x24,0xb0,0x03,0x06,0xaf };
        static const uint8_t clsid_xa2d[16]= { 0x35,0xea,0x05,0xdb, 0x29,0x03, 0x4b,0x4d, 0xa5,0x3a,0x6d,0xea,0xd0,0x3d,0x38,0x52 };
        const void *g = G2H(c);
        if (!memcmp(g, clsid_ds8, 16) || !memcmp(g, clsid_ds, 16)) {
            RET(ac_dsound_create_instance(ARG(4)), 5);
        }
        if (!memcmp(g, clsid_xa2, 16) || !memcmp(g, clsid_xa2d, 16)) {
            extern uint32_t fc3_xaudio2_create_instance(uint32_t out_pp);
            RET(fc3_xaudio2_create_instance(ARG(4)), 5);
        }
        if (rd32(c) == 0xA65B8071u && rd16(c + 4) == 0x3BFEu && rd16(c + 6) == 0x4213u) {
            if (!c_dxdiag_prov.vtable) { tm_com_class_init(&c_dxdiag_prov); tm_com_class_init(&c_dxdiag_cont); }
            if (ARG(4)) wr32(ARG(4), tm_com_new(&c_dxdiag_prov, NULL));
            RET(0, 5);
        }
        TM_INFO("CoCreateInstance({%08X-%04X-%04X-...}) -> class not registered", rd32(c), rd16(c + 4), rd16(c + 6));
    }
    if (ARG(4)) wr32(ARG(4), 0);
    RET(0x80040154u, 5);
}
static void shim_CoCreateGuid(void) { random_bytes(G2H(ARG(0)), 16); RET(0, 1); }
static void shim_CoTaskMemFree(void) { tm_gfree(ARG(0)); RET(0, 1); }
static void shim_CLSIDFromString(void) { memset(G2H(ARG(1)), 0, 16); RET(0x800401F3u, 2); }
static void shim_SysAllocString(void) {
    uint32_t s = ARG(0);
    if (!s) RET(0, 1);
    uint32_t n = (uint32_t)tm_wcslen(s);
    uint32_t b = tm_galloc(4 + 2 * n + 2);
    wr32(b, 2 * n); memcpy(G2H(b + 4), G2H(s), 2 * n + 2);
    RET(b + 4, 1);
}
static void shim_SysFreeString(void) { if (ARG(0)) tm_gfree(ARG(0) - 4); RET(0, 1); }
static void shim_UuidCreate(void) { random_bytes(G2H(ARG(0)), 16); RET(0, 1); }
static void shim_UuidToStringA(void) {
    uint8_t *u = G2H(ARG(0));
    char s[40];
    snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             u[3], u[2], u[1], u[0], u[5], u[4], u[7], u[6], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
    wr32(ARG(1), tm_gstrdup(s));
    RET(0, 2);
}
static void shim_RpcStringFreeA(void) { tm_gfree(rd32(ARG(0))); wr32(ARG(0), 0); RET(0, 1); }

/* ------------------------------------------------------------ version / userenv / iphlpapi / setupapi */
/* Version resources: only the game EXE has one we can read (RT_VERSION #1 of
 * the mapped image). Other files report ERROR_RESOURCE_TYPE_NOT_FOUND. */
uint32_t tm_find_resource_entry(uint32_t type, uint32_t name);
static int is_game_exe_name(const char *p) {
    const char *b = p; for (const char *q = p; *q; q++) if (*q == '\\' || *q == '/') b = q + 1;
    return !strcasecmp(b, "dishonored.exe") || !strcasecmp(b, "PhysXLoader.dll") || !strcasecmp(b, "PhysXCore.dll");
}
static int is_game_exe(uint32_t wpath) {
    char p[1024]; tm_w2u(wpath, p, sizeof p);
    return is_game_exe_name(p);
}
static void shim_GetFileVersionInfoSizeA(void) {
    const char *p = ARGS(0);
    uint32_t e = (p && is_game_exe_name(p)) ? tm_find_resource_entry(16, 1) : 0;
    if (ARG(1)) wr32(ARG(1), 0);
    if (!e) { tm_set_last_error(1813); RET(0, 2); }
    RET(rd32(e + 4), 2);
}
static void shim_GetFileVersionInfoA(void) {
    const char *p = ARGS(0);
    uint32_t e = (p && is_game_exe_name(p)) ? tm_find_resource_entry(16, 1) : 0;
    if (!e) { tm_set_last_error(1813); RET(0, 4); }
    uint32_t n = rd32(e + 4); if (n > ARG(2)) n = ARG(2);
    memcpy(G2H(ARG(3)), G2H(g_image.image_base + rd32(e)), n);
    RET(1, 4);
}
static int ver_find(uint32_t node, const char *path, uint32_t *val, uint32_t *len);
static void shim_VerQueryValueA(void) {
    const char *sub = ARGS(1);
    uint32_t v = 0, l = 0;
    int ok = sub ? ver_find(ARG(0), sub, &v, &l) : 0;
    TM_INFO("VerQueryValueA(%s) -> %s", sub ? sub : "", ok ? "found" : "missing");
    if (ok) { if (ARG(2)) wr32(ARG(2), v); if (ARG(3)) wr32(ARG(3), l); }
    RET(ok, 4);
}
static void shim_GetFileVersionInfoSizeW(void) {
    uint32_t e = is_game_exe(ARG(0)) ? tm_find_resource_entry(16, 1) : 0;
    if (ARG(1)) wr32(ARG(1), 0);
    if (!e) { tm_set_last_error(1813); RET(0, 2); }
    RET(rd32(e + 4), 2);
}
static void shim_GetFileVersionInfoW(void) {
    uint32_t e = is_game_exe(ARG(0)) ? tm_find_resource_entry(16, 1) : 0;
    if (!e) { tm_set_last_error(1813); RET(0, 4); }
    uint32_t n = rd32(e + 4); if (n > ARG(2)) n = ARG(2);
    memcpy(G2H(ARG(3)), G2H(g_image.image_base + rd32(e)), n);
    RET(1, 4);
}
/* Walk a VS_VERSIONINFO node tree: wLength, wValueLength, wType, szKey, value, children. */
static int ver_find(uint32_t node, const char *path, uint32_t *val, uint32_t *len) {
    uint16_t wlen = rd16(node), vlen = rd16(node + 2), type = rd16(node + 4);
    uint32_t k = node + 6; while (rd16(k)) k += 2; k += 2;
    uint32_t v = (k + 3) & ~3u;
    uint32_t vbytes = type == 1 ? vlen * 2u : vlen;
    while (*path == '\\') path++;
    if (!*path) { *val = v; *len = vlen; return 1; }
    char comp[128]; size_t n = 0;
    while (path[n] && path[n] != '\\' && n < sizeof comp - 1) { comp[n] = path[n]; n++; }
    comp[n] = 0;
    uint32_t c = (v + vbytes + 3) & ~3u, end = node + wlen;
    while (c + 6 < end) {
        uint16_t cl = rd16(c);
        if (!cl) break;
        char key[128]; tm_w2u(c + 6, key, sizeof key);
        if (!strcasecmp(key, comp)) return ver_find(c, path + n, val, len);
        c = (c + cl + 3) & ~3u;
    }
    return 0;
}
static void shim_VerQueryValueW(void) {
    char sub[256]; tm_w2u(ARG(1), sub, sizeof sub);
    uint32_t v = 0, l = 0;
    int ok = ver_find(ARG(0), sub, &v, &l);
    TM_INFO("VerQueryValueW(%s) -> %s", sub, ok ? "found" : "missing");
    if (ok) { if (ARG(2)) wr32(ARG(2), v); if (ARG(3)) wr32(ARG(3), l); }
    RET(ok, 4);
}
static void shim_GetUserProfileDirectoryW(void) {
    uint32_t buf = ARG(1), n = ARG(2);
    if (rd32(n) < 17) { wr32(n, 17); RET(0, 3); }
    tm_u2w("C:\\Users\\Player", buf, 17); wr32(n, 16); RET(1, 3);
}
/* Offline: no network adapter. LAN game (TM_NET_LAN=1): one adapter with the device's
   Wi-Fi address, so the engine announces and binds the right address. IP_ADAPTER_INFO
   (32-bit layout, 648 bytes): Next 0, ComboIndex 4, AdapterName[260] 8, Description[132]
   268, AddressLength 400, Address[8] 404, Index 412, Type 416, DhcpEnabled 420,
   CurrentIpAddress 424, IpAddressList 428 (IP_ADDR_STRING: Next, IpAddress[16],
   IpMask[16], Context = 40 bytes), GatewayList 468, DhcpServer 508, HaveWins 548, ... */
static void shim_GetAdaptersInfo(void) {
    uint32_t buf = ARG(0), lenp = ARG(1), a, m; char ifn[32];
    if (!tm_net_lan() || !tm_net_local_ip(&a, &m, ifn, sizeof ifn)) RET(232, 2);   /* ERROR_NO_DATA */
    if (!lenp) RET(87, 2);
    if (!buf || rd32(lenp) < 648) { wr32(lenp, 648); RET(111, 2); }               /* ERROR_BUFFER_OVERFLOW */
    memset(G2H(buf), 0, 648);
    snprintf((char *)G2H(buf + 8), 260, "{%s}", ifn);
    snprintf((char *)G2H(buf + 268), 132, "Wi-Fi (%s)", ifn);
    wr32(buf + 400, 6);
    uint8_t mac[6] = { 0x02, 0x54, 0x4D, (uint8_t)(ntohl(a) >> 16), (uint8_t)(ntohl(a) >> 8), (uint8_t)ntohl(a) };
    memcpy(G2H(buf + 404), mac, 6);
    wr32(buf + 412, 1); wr32(buf + 416, 71);                                       /* IF_TYPE_IEEE80211 */
    struct in_addr ia = { a }, im = { m };
    snprintf((char *)G2H(buf + 428 + 4), 16, "%s", inet_ntoa(ia));
    snprintf((char *)G2H(buf + 428 + 20), 16, "%s", inet_ntoa(im));
    snprintf((char *)G2H(buf + 468 + 4), 16, "0.0.0.0");
    TM_INFO("GetAdaptersInfo: %s %s/%s", ifn, (char *)G2H(buf + 432), (char *)G2H(buf + 448));
    RET(0, 2);
}
static void shim_GetAdaptersAddresses(void) { RET(232, 5); }
static void shim_GetBestInterface(void) { RET(1168, 2); }    /* ERROR_NOT_FOUND */
static void shim_GetIfEntry(void) { RET(1168, 1); }
static void shim_SetupDiGetClassDevsExW(void) { RET(0xFFFFFFFFu, 7); }
static void shim_SetupDiEnumDeviceInterfaces(void) { tm_set_last_error(259); RET(0, 5); }
static void shim_SetupDiGetDeviceInterfaceDetailW(void) { RET(0, 6); }
static void shim_SetupDiOpenDevRegKey(void) { RET(0xFFFFFFFFu, 6); }

/* ------------------------------------------------------------ gdi32 */
static void shim_CreateDCA(void) { RET(0x7900, 4); }
static void shim_DeleteDC(void) { RET(1, 1); }
static void shim_ExtEscape(void) { RET(0, 6); }
static void shim_GetDIBits(void) { RET(0, 7); }

/* ------------------------------------------------------------ comdlg32 */
static void shim_GetOpenFileNameW(void) { RET(0, 1); }
static void shim_GetSaveFileNameW(void) { RET(0, 1); }
static void shim_CommDlgExtendedError(void) { RET(0, 0); }

/* ------------------------------------------------------------ Steamworks (cdecl) */
static uint32_t steam_obj(void);
static void shim_SteamAPI_Init(void) { TM_INFO("SteamAPI_Init called"); RETC(1); }
static void shim_SteamAPI_IsSteamRunning(void) { RETC(1); }
static void shim_SteamAPI_Shutdown(void) { RETC(0); }
static void shim_SteamAPI_RunCallbacks(void) { RETC(0); }
static void shim_SteamAPI_RegisterCallback(void) { RETC(0); }
static void shim_SteamAPI_UnregisterCallback(void) { RETC(0); }
static void shim_SteamAPI_RegisterCallResult(void) { RETC(0); }
static void shim_SteamAPI_UnregisterCallResult(void) { RETC(0); }
static void shim_SteamAPI_GetHSteamUser(void) { RETC(0); }
static void shim_SteamAPI_GetHSteamPipe(void) { RETC(0); }
static void shim_SteamInternal_CreateInterface(void) { TM_INFO("CreateInterface %s", ARGS(0)?ARGS(0):"?"); RETC(steam_obj()); }


/* fake Steam interfaces, generated */
static uint32_t sm_buf(void){ static uint32_t b; if(!b){ b=tm_galloc(1024); memset(G2H(b),0,1024);} return b; }
static uint32_t sm_str(void){ static uint32_t v; if(!v)v=tm_gstrdup("Player"); return v; }
static void utils_0(void){ TM_INFO("SteamUtils m0"); RET(1,0); }
static void utils_1(void){ TM_INFO("SteamUtils m1"); RET(1,0); }
static void utils_2(void){ TM_INFO("SteamUtils m2"); RET(1,0); }
static void utils_3(void){ TM_INFO("SteamUtils m3"); RET(1,0); }
static void utils_4(void){ TM_INFO("SteamUtils m4"); RET(sm_str(),0); }
static void utils_5(void){ TM_INFO("SteamUtils m5"); RET(1,3); }
static void utils_6(void){ TM_INFO("SteamUtils m6"); RET(1,3); }
static void utils_7(void){ TM_INFO("SteamUtils m7"); RET(1,2); }
static void utils_8(void){ TM_INFO("SteamUtils m8"); RET(100,0); }
static void utils_9(void){ TM_INFO("SteamUtils m9"); RET(24960,0); }
static void utils_10(void){ TM_INFO("SteamUtils m10"); RET(1,1); }
static void utils_11(void){ TM_INFO("SteamUtils m11"); RET(1,3); }
static void utils_12(void){ TM_INFO("SteamUtils m12"); RET(1,2); }
static void utils_13(void){ TM_INFO("SteamUtils m13"); RET(1,6); }
static void utils_14(void){ TM_INFO("SteamUtils m14"); RET(1,0); }
static void utils_15(void){ TM_INFO("SteamUtils m15"); RET(1,0); }
static void utils_16(void){ TM_INFO("SteamUtils m16"); RET(1,1); }
static void utils_17(void){ TM_INFO("SteamUtils m17"); RET(0,0); }
static void utils_18(void){ TM_INFO("SteamUtils m18"); RET(1,0); }
static void utils_19(void){ TM_INFO("SteamUtils m19"); RET64(1,1); }
static void utils_20(void){ TM_INFO("SteamUtils m20"); RET(1,5); }
static void utils_21(void){ TM_INFO("SteamUtils m21"); RET(1,0); }
static void utils_22(void){ TM_INFO("SteamUtils m22"); RET(1,2); }
static void utils_23(void){ TM_INFO("SteamUtils m23"); RET(sm_str(),0); }
static tm_shim_fn utils_methods[]={utils_0,utils_1,utils_2,utils_3,utils_4,utils_5,utils_6,utils_7,utils_8,utils_9,utils_10,utils_11,utils_12,utils_13,utils_14,utils_15,utils_16,utils_17,utils_18,utils_19,utils_20,utils_21,utils_22,utils_23};
static const char *utils_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23"};
static tm_com_class c_utils={"ISteamUtils",24,utils_methods,utils_names,0x53540000+5,0,0};
static void shim_SteamUtils(void){ TM_INFO("SteamUtils called"); static uint32_t o; if(!o)o=tm_com_new(&c_utils,NULL); RETC(o); }
static void user_0(void){ TM_INFO("SteamUser m0"); RET(1,0); }
static void user_1(void){ TM_INFO("SteamUser m1"); RET(1,0); }
static void user_2(void){ TM_INFO("SteamUser m2"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),1); }
static void user_3(void){ TM_INFO("SteamUser m3"); RET(1,7); }
static void user_4(void){ TM_INFO("SteamUser m4"); RET(1,2); }
static void user_5(void){ TM_INFO("SteamUser m5"); RET(1,4); }
static void user_6(void){ TM_INFO("SteamUser m6"); RET(1,2); }
static void user_7(void){ TM_INFO("SteamUser m7"); RET(1,0); }
static void user_8(void){ TM_INFO("SteamUser m8"); RET(1,0); }
static void user_9(void){ TM_INFO("SteamUser m9"); RET(1,3); }
static void user_10(void){ TM_INFO("SteamUser m10"); RET(1,9); }
static void user_11(void){ TM_INFO("SteamUser m11"); RET(1,6); }
static void user_12(void){ TM_INFO("SteamUser m12"); RET(1,0); }
static void user_13(void){ TM_INFO("SteamUser m13"); RET(1,3); }
static void user_14(void){ TM_INFO("SteamUser m14"); RET(1,4); }
static void user_15(void){ TM_INFO("SteamUser m15"); RET(1,2); }
static void user_16(void){ TM_INFO("SteamUser m16"); RET(1,1); }
static void user_17(void){ TM_INFO("SteamUser m17"); RET(1,3); }
static void user_18(void){ TM_INFO("SteamUser m18"); RET(1,0); }
static void user_19(void){ TM_INFO("SteamUser m19"); RET(1,4); }
static void user_20(void){ TM_INFO("SteamUser m20"); RET(1,2); }
static void user_21(void){ TM_INFO("SteamUser m21"); RET(1,3); }
static void user_22(void){ TM_INFO("SteamUser m22"); RET(1,2); }
static void user_23(void){ TM_INFO("SteamUser m23"); RET(1,0); }
static tm_shim_fn user_methods[]={user_0,user_1,user_2,user_3,user_4,user_5,user_6,user_7,user_8,user_9,user_10,user_11,user_12,user_13,user_14,user_15,user_16,user_17,user_18,user_19,user_20,user_21,user_22,user_23};
static const char *user_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23"};
static tm_com_class c_user={"ISteamUser",24,user_methods,user_names,0x53540000+4,0,0};
static void shim_SteamUser(void){ TM_INFO("SteamUser called"); static uint32_t o; if(!o)o=tm_com_new(&c_user,NULL); RETC(o); }
static void friends_0(void){ TM_INFO("SteamFriends m0"); RET(sm_str(),0); }
static void friends_1(void){ TM_INFO("SteamFriends m1"); RET(1,1); }
static void friends_2(void){ TM_INFO("SteamFriends m2"); RET(1,0); }
static void friends_3(void){ TM_INFO("SteamFriends m3"); RET(1,1); }
static void friends_4(void){ TM_INFO("SteamFriends m4"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),3); }
static void friends_5(void){ TM_INFO("SteamFriends m5"); RET(1,2); }
static void friends_6(void){ TM_INFO("SteamFriends m6"); RET(1,2); }
static void friends_7(void){ TM_INFO("SteamFriends m7"); RET(sm_str(),2); }
static void friends_8(void){ TM_INFO("SteamFriends m8"); RET(1,3); }
static void friends_9(void){ TM_INFO("SteamFriends m9"); RET(1,3); }
static void friends_10(void){ TM_INFO("SteamFriends m10"); RET(1,2); }
static void friends_11(void){ TM_INFO("SteamFriends m11"); RET(sm_str(),2); }
static void friends_12(void){ TM_INFO("SteamFriends m12"); RET(1,0); }
static void friends_13(void){ TM_INFO("SteamFriends m13"); RET(1,1); }
static void friends_14(void){ TM_INFO("SteamFriends m14"); RET(sm_str(),1); }
static void friends_15(void){ TM_INFO("SteamFriends m15"); RET(1,1); }
static void friends_16(void){ TM_INFO("SteamFriends m16"); RET(1,3); }
static void friends_17(void){ TM_INFO("SteamFriends m17"); RET(1,3); }
static void friends_18(void){ TM_INFO("SteamFriends m18"); RET(1,0); }
static void friends_19(void){ TM_INFO("SteamFriends m19"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),2); }
static void friends_20(void){ TM_INFO("SteamFriends m20"); RET(sm_str(),2); }
static void friends_21(void){ TM_INFO("SteamFriends m21"); RET(sm_str(),2); }
static void friends_22(void){ TM_INFO("SteamFriends m22"); RET(1,5); }
static void friends_23(void){ TM_INFO("SteamFriends m23"); RET(1,2); }
static void friends_24(void){ TM_INFO("SteamFriends m24"); RET(1,2); }
static void friends_25(void){ TM_INFO("SteamFriends m25"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),4); }
static void friends_26(void){ TM_INFO("SteamFriends m26"); RET(1,4); }
static void friends_27(void){ TM_INFO("SteamFriends m27"); RET(1,3); }
static void friends_28(void){ TM_INFO("SteamFriends m28"); RET(1,1); }
static void friends_29(void){ TM_INFO("SteamFriends m29"); RET(1,3); }
static void friends_30(void){ TM_INFO("SteamFriends m30"); RET(1,1); }
static void friends_31(void){ TM_INFO("SteamFriends m31"); RET(1,2); }
static void friends_32(void){ TM_INFO("SteamFriends m32"); RET(1,2); }
static void friends_33(void){ TM_INFO("SteamFriends m33"); RET(1,2); }
static void friends_34(void){ TM_INFO("SteamFriends m34"); RET(1,2); }
static void friends_35(void){ TM_INFO("SteamFriends m35"); RET(1,2); }
static void friends_36(void){ TM_INFO("SteamFriends m36"); RET(1,2); }
static void friends_37(void){ TM_INFO("SteamFriends m37"); RET(1,3); }
static void friends_38(void){ TM_INFO("SteamFriends m38"); RET(1,2); }
static void friends_39(void){ TM_INFO("SteamFriends m39"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),3); }
static void friends_40(void){ TM_INFO("SteamFriends m40"); RET(1,2); }
static void friends_41(void){ TM_INFO("SteamFriends m41"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),4); }
static void friends_42(void){ TM_INFO("SteamFriends m42"); RET(1,0); }
static void friends_43(void){ TM_INFO("SteamFriends m43"); RET(1,2); }
static void friends_44(void){ TM_INFO("SteamFriends m44"); RET(1,0); }
static void friends_45(void){ TM_INFO("SteamFriends m45"); RET(sm_str(),3); }
static void friends_46(void){ TM_INFO("SteamFriends m46"); RET(1,2); }
static void friends_47(void){ TM_INFO("SteamFriends m47"); RET(sm_str(),3); }
static void friends_48(void){ TM_INFO("SteamFriends m48"); RET(1,2); }
static void friends_49(void){ TM_INFO("SteamFriends m49"); RET(1,3); }
static void friends_50(void){ TM_INFO("SteamFriends m50"); RET(1,0); }
static void friends_51(void){ TM_INFO("SteamFriends m51"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),2); }
static void friends_52(void){ TM_INFO("SteamFriends m52"); RET(1,2); }
static void friends_53(void){ TM_INFO("SteamFriends m53"); RET(1,2); }
static void friends_54(void){ TM_INFO("SteamFriends m54"); RET(1,2); }
static void friends_55(void){ TM_INFO("SteamFriends m55"); RET(1,2); }
static void friends_56(void){ TM_INFO("SteamFriends m56"); RET(1,1); }
static tm_shim_fn friends_methods[]={friends_0,friends_1,friends_2,friends_3,friends_4,friends_5,friends_6,friends_7,friends_8,friends_9,friends_10,friends_11,friends_12,friends_13,friends_14,friends_15,friends_16,friends_17,friends_18,friends_19,friends_20,friends_21,friends_22,friends_23,friends_24,friends_25,friends_26,friends_27,friends_28,friends_29,friends_30,friends_31,friends_32,friends_33,friends_34,friends_35,friends_36,friends_37,friends_38,friends_39,friends_40,friends_41,friends_42,friends_43,friends_44,friends_45,friends_46,friends_47,friends_48,friends_49,friends_50,friends_51,friends_52,friends_53,friends_54,friends_55,friends_56};
static const char *friends_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23","m24","m25","m26","m27","m28","m29","m30","m31","m32","m33","m34","m35","m36","m37","m38","m39","m40","m41","m42","m43","m44","m45","m46","m47","m48","m49","m50","m51","m52","m53","m54","m55","m56"};
static tm_com_class c_friends={"ISteamFriends",57,friends_methods,friends_names,0x53540000+7,0,0};
static void shim_SteamFriends(void){ TM_INFO("SteamFriends called"); static uint32_t o; if(!o)o=tm_com_new(&c_friends,NULL); RETC(o); }
static void apps_0(void){ TM_INFO("SteamApps m0"); RET(1,0); }
static void apps_1(void){ TM_INFO("SteamApps m1"); RET(1,0); }
static void apps_2(void){ TM_INFO("SteamApps m2"); RET(1,0); }
static void apps_3(void){ TM_INFO("SteamApps m3"); RET(1,0); }
static void apps_4(void){ TM_INFO("SteamApps m4"); RET(sm_str(),0); }
static void apps_5(void){ TM_INFO("SteamApps m5"); RET(sm_str(),0); }
static void apps_6(void){ TM_INFO("SteamApps m6"); RET(1,1); }
static void apps_7(void){ TM_INFO("SteamApps m7"); RET(1,1); }
static void apps_8(void){ TM_INFO("SteamApps m8"); RET(1,1); }
static void apps_9(void){ TM_INFO("SteamApps m9"); RET(1,0); }
static void apps_10(void){ TM_INFO("SteamApps m10"); RET(1,0); }
static void apps_11(void){ TM_INFO("SteamApps m11"); RET(1,5); }
static void apps_12(void){ TM_INFO("SteamApps m12"); RET(1,1); }
static void apps_13(void){ TM_INFO("SteamApps m13"); RET(1,1); }
static void apps_14(void){ TM_INFO("SteamApps m14"); RET(1,1); }
static void apps_15(void){ TM_INFO("SteamApps m15"); RET(1,2); }
static void apps_16(void){ TM_INFO("SteamApps m16"); RET(1,1); }
static void apps_17(void){ TM_INFO("SteamApps m17"); RET(1,3); }
static void apps_18(void){ TM_INFO("SteamApps m18"); RET(1,3); }
static void apps_19(void){ TM_INFO("SteamApps m19"); RET(1,1); }
static void apps_20(void){ TM_INFO("SteamApps m20"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),1); }
static void apps_21(void){ TM_INFO("SteamApps m21"); RET(sm_str(),1); }
static void apps_22(void){ TM_INFO("SteamApps m22"); RET(1,3); }
static void apps_23(void){ TM_INFO("SteamApps m23"); RET(1,0); }
static void apps_24(void){ TM_INFO("SteamApps m24"); RET(1,0); }
static void apps_25(void){ TM_INFO("SteamApps m25"); RET(1,1); }
static tm_shim_fn apps_methods[]={apps_0,apps_1,apps_2,apps_3,apps_4,apps_5,apps_6,apps_7,apps_8,apps_9,apps_10,apps_11,apps_12,apps_13,apps_14,apps_15,apps_16,apps_17,apps_18,apps_19,apps_20,apps_21,apps_22,apps_23,apps_24,apps_25};
static const char *apps_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23","m24","m25"};
static tm_com_class c_apps={"ISteamApps",26,apps_methods,apps_names,0x53540000+4,0,0};
static void shim_SteamApps(void){ TM_INFO("SteamApps called"); static uint32_t o; if(!o)o=tm_com_new(&c_apps,NULL); RETC(o); }
static void networking_0(void){ TM_INFO("SteamNetworking m0"); RET(1,6); }
static void networking_1(void){ RET(0,2); }
static void networking_2(void){ RET(0,5); }
static void networking_3(void){ TM_INFO("SteamNetworking m3"); RET(1,2); }
static void networking_4(void){ TM_INFO("SteamNetworking m4"); RET(1,2); }
static void networking_5(void){ TM_INFO("SteamNetworking m5"); RET(1,3); }
static void networking_6(void){ TM_INFO("SteamNetworking m6"); RET(1,3); }
static void networking_7(void){ TM_INFO("SteamNetworking m7"); RET(1,1); }
static void networking_8(void){ TM_INFO("SteamNetworking m8"); RET(1,4); }
static void networking_9(void){ TM_INFO("SteamNetworking m9"); RET(1,5); }
static void networking_10(void){ TM_INFO("SteamNetworking m10"); RET(1,3); }
static void networking_11(void){ TM_INFO("SteamNetworking m11"); RET(1,2); }
static void networking_12(void){ TM_INFO("SteamNetworking m12"); RET(1,2); }
static void networking_13(void){ TM_INFO("SteamNetworking m13"); RET(1,4); }
static void networking_14(void){ TM_INFO("SteamNetworking m14"); RET(1,2); }
static void networking_15(void){ TM_INFO("SteamNetworking m15"); RET(1,4); }
static void networking_16(void){ TM_INFO("SteamNetworking m16"); RET(1,3); }
static void networking_17(void){ TM_INFO("SteamNetworking m17"); RET(1,5); }
static void networking_18(void){ TM_INFO("SteamNetworking m18"); RET(1,5); }
static void networking_19(void){ TM_INFO("SteamNetworking m19"); RET(1,3); }
static void networking_20(void){ TM_INFO("SteamNetworking m20"); RET(1,1); }
static void networking_21(void){ TM_INFO("SteamNetworking m21"); RET(1,1); }
static tm_shim_fn networking_methods[]={networking_0,networking_1,networking_2,networking_3,networking_4,networking_5,networking_6,networking_7,networking_8,networking_9,networking_10,networking_11,networking_12,networking_13,networking_14,networking_15,networking_16,networking_17,networking_18,networking_19,networking_20,networking_21};
static const char *networking_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21"};
static tm_com_class c_networking={"ISteamNetworking",22,networking_methods,networking_names,0x53540000+10,0,0};
static void shim_SteamNetworking(void){ static uint32_t o; if(!o)o=tm_com_new(&c_networking,NULL); RETC(o); }
static void matchmaking_0(void){ TM_INFO("SteamMatchmaking m0"); RET(1,0); }
static void matchmaking_1(void){ TM_INFO("SteamMatchmaking m1"); RET(1,7); }
static void matchmaking_2(void){ TM_INFO("SteamMatchmaking m2"); RET(1,6); }
static void matchmaking_3(void){ TM_INFO("SteamMatchmaking m3"); RET(1,5); }
static void matchmaking_4(void){ TM_INFO("SteamMatchmaking m4"); RET(1,0); }
static void matchmaking_5(void){ TM_INFO("SteamMatchmaking m5"); RET(1,3); }
static void matchmaking_6(void){ TM_INFO("SteamMatchmaking m6"); RET(1,3); }
static void matchmaking_7(void){ TM_INFO("SteamMatchmaking m7"); RET(1,2); }
static void matchmaking_8(void){ TM_INFO("SteamMatchmaking m8"); RET(1,1); }
static void matchmaking_9(void){ TM_INFO("SteamMatchmaking m9"); RET(1,1); }
static void matchmaking_10(void){ TM_INFO("SteamMatchmaking m10"); RET(1,1); }
static void matchmaking_11(void){ TM_INFO("SteamMatchmaking m11"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),2); }
static void matchmaking_12(void){ TM_INFO("SteamMatchmaking m12"); RET(1,2); }
static void matchmaking_13(void){ TM_INFO("SteamMatchmaking m13"); RET(1,2); }
static void matchmaking_14(void){ TM_INFO("SteamMatchmaking m14"); RET(1,2); }
static void matchmaking_15(void){ TM_INFO("SteamMatchmaking m15"); RET(1,4); }
static void matchmaking_16(void){ TM_INFO("SteamMatchmaking m16"); RET(1,2); }
static void matchmaking_17(void){ TM_INFO("SteamMatchmaking m17"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),4); }
static void matchmaking_18(void){ TM_INFO("SteamMatchmaking m18"); RET(sm_str(),3); }
static void matchmaking_19(void){ TM_INFO("SteamMatchmaking m19"); RET(1,4); }
static void matchmaking_20(void){ TM_INFO("SteamMatchmaking m20"); RET(1,2); }
static void matchmaking_21(void){ TM_INFO("SteamMatchmaking m21"); RET(1,6); }
static void matchmaking_22(void){ TM_INFO("SteamMatchmaking m22"); RET(1,3); }
static void matchmaking_23(void){ TM_INFO("SteamMatchmaking m23"); RET(sm_str(),5); }
static void matchmaking_24(void){ TM_INFO("SteamMatchmaking m24"); RET(1,4); }
static void matchmaking_25(void){ TM_INFO("SteamMatchmaking m25"); RET(1,4); }
static void matchmaking_26(void){ TM_INFO("SteamMatchmaking m26"); RET(1,6); }
static void matchmaking_27(void){ TM_INFO("SteamMatchmaking m27"); RET(1,2); }
static void matchmaking_28(void){ TM_INFO("SteamMatchmaking m28"); RET(1,6); }
static void matchmaking_29(void){ TM_INFO("SteamMatchmaking m29"); RET(1,5); }
static void matchmaking_30(void){ TM_INFO("SteamMatchmaking m30"); RET(1,3); }
static void matchmaking_31(void){ TM_INFO("SteamMatchmaking m31"); RET(1,2); }
static void matchmaking_32(void){ TM_INFO("SteamMatchmaking m32"); RET(1,3); }
static void matchmaking_33(void){ TM_INFO("SteamMatchmaking m33"); RET(1,3); }
static void matchmaking_34(void){ TM_INFO("SteamMatchmaking m34"); if(ARG(0)){wr32(ARG(0),1);wr32(ARG(0)+4,0x01100001);} RET(ARG(0),3); }
static void matchmaking_35(void){ TM_INFO("SteamMatchmaking m35"); RET(1,4); }
static void matchmaking_36(void){ TM_INFO("SteamMatchmaking m36"); RET(1,4); }
static tm_shim_fn matchmaking_methods[]={matchmaking_0,matchmaking_1,matchmaking_2,matchmaking_3,matchmaking_4,matchmaking_5,matchmaking_6,matchmaking_7,matchmaking_8,matchmaking_9,matchmaking_10,matchmaking_11,matchmaking_12,matchmaking_13,matchmaking_14,matchmaking_15,matchmaking_16,matchmaking_17,matchmaking_18,matchmaking_19,matchmaking_20,matchmaking_21,matchmaking_22,matchmaking_23,matchmaking_24,matchmaking_25,matchmaking_26,matchmaking_27,matchmaking_28,matchmaking_29,matchmaking_30,matchmaking_31,matchmaking_32,matchmaking_33,matchmaking_34,matchmaking_35,matchmaking_36};
static const char *matchmaking_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23","m24","m25","m26","m27","m28","m29","m30","m31","m32","m33","m34","m35","m36"};
static tm_com_class c_matchmaking={"ISteamMatchmaking",37,matchmaking_methods,matchmaking_names,0x53540000+11,0,0};
static void shim_SteamMatchmaking(void){ TM_INFO("SteamMatchmaking called"); static uint32_t o; if(!o)o=tm_com_new(&c_matchmaking,NULL); RETC(o); }
static void remotestorage_0(void){ TM_INFO("SteamRemoteStorage m0"); RET(1,3); }
static void remotestorage_1(void){ TM_INFO("SteamRemoteStorage m1"); RET(1,3); }
static void remotestorage_2(void){ TM_INFO("SteamRemoteStorage m2"); RET(1,3); }
static void remotestorage_3(void){ TM_INFO("SteamRemoteStorage m3"); RET(1,3); }
static void remotestorage_4(void){ TM_INFO("SteamRemoteStorage m4"); RET(1,4); }
static void remotestorage_5(void){ TM_INFO("SteamRemoteStorage m5"); RET(1,1); }
static void remotestorage_6(void){ TM_INFO("SteamRemoteStorage m6"); RET(1,1); }
static void remotestorage_7(void){ TM_INFO("SteamRemoteStorage m7"); RET(1,1); }
static void remotestorage_8(void){ TM_INFO("SteamRemoteStorage m8"); RET(1,2); }
static void remotestorage_9(void){ TM_INFO("SteamRemoteStorage m9"); RET64(1,1); }
static void remotestorage_10(void){ TM_INFO("SteamRemoteStorage m10"); RET(1,4); }
static void remotestorage_11(void){ TM_INFO("SteamRemoteStorage m11"); RET(1,2); }
static void remotestorage_12(void){ TM_INFO("SteamRemoteStorage m12"); RET(1,2); }
static void remotestorage_13(void){ TM_INFO("SteamRemoteStorage m13"); RET(1,1); }
static void remotestorage_14(void){ TM_INFO("SteamRemoteStorage m14"); RET(1,1); }
static void remotestorage_15(void){ TM_INFO("SteamRemoteStorage m15"); RET(1,1); }
static void remotestorage_16(void){ TM_INFO("SteamRemoteStorage m16"); RET(1,1); }
static void remotestorage_17(void){ TM_INFO("SteamRemoteStorage m17"); RET(1,1); }
static void remotestorage_18(void){ TM_INFO("SteamRemoteStorage m18"); RET(1,0); }
static void remotestorage_19(void){ TM_INFO("SteamRemoteStorage m19"); RET(1,2); }
static void remotestorage_20(void){ TM_INFO("SteamRemoteStorage m20"); RET(1,2); }
static void remotestorage_21(void){ TM_INFO("SteamRemoteStorage m21"); RET(1,0); }
static void remotestorage_22(void){ TM_INFO("SteamRemoteStorage m22"); RET(1,0); }
static void remotestorage_23(void){ TM_INFO("SteamRemoteStorage m23"); RET(1,1); }
static void remotestorage_24(void){ TM_INFO("SteamRemoteStorage m24"); RET(1,3); }
static void remotestorage_25(void){ TM_INFO("SteamRemoteStorage m25"); RET(1,4); }
static void remotestorage_26(void){ TM_INFO("SteamRemoteStorage m26"); RET(1,6); }
static void remotestorage_27(void){ TM_INFO("SteamRemoteStorage m27"); RET(1,6); }
static void remotestorage_28(void){ TM_INFO("SteamRemoteStorage m28"); RET(1,0); }
static void remotestorage_29(void){ TM_INFO("SteamRemoteStorage m29"); RET64(1,1); }
static void remotestorage_30(void){ TM_INFO("SteamRemoteStorage m30"); RET(1,11); }
static void remotestorage_31(void){ TM_INFO("SteamRemoteStorage m31"); RET64(1,2); }
static void remotestorage_32(void){ TM_INFO("SteamRemoteStorage m32"); RET(1,3); }
static void remotestorage_33(void){ TM_INFO("SteamRemoteStorage m33"); RET(1,3); }
static void remotestorage_34(void){ TM_INFO("SteamRemoteStorage m34"); RET(1,3); }
static void remotestorage_35(void){ TM_INFO("SteamRemoteStorage m35"); RET(1,3); }
static void remotestorage_36(void){ TM_INFO("SteamRemoteStorage m36"); RET(1,3); }
static void remotestorage_37(void){ TM_INFO("SteamRemoteStorage m37"); RET(1,3); }
static void remotestorage_38(void){ TM_INFO("SteamRemoteStorage m38"); RET(1,2); }
static void remotestorage_39(void){ TM_INFO("SteamRemoteStorage m39"); RET(1,3); }
static void remotestorage_40(void){ TM_INFO("SteamRemoteStorage m40"); RET(1,2); }
static void remotestorage_41(void){ TM_INFO("SteamRemoteStorage m41"); RET(1,1); }
static void remotestorage_42(void){ TM_INFO("SteamRemoteStorage m42"); RET(1,2); }
static void remotestorage_43(void){ TM_INFO("SteamRemoteStorage m43"); RET(1,1); }
static void remotestorage_44(void){ TM_INFO("SteamRemoteStorage m44"); RET(1,2); }
static void remotestorage_45(void){ TM_INFO("SteamRemoteStorage m45"); RET(1,3); }
static void remotestorage_46(void){ TM_INFO("SteamRemoteStorage m46"); RET(1,2); }
static void remotestorage_47(void){ TM_INFO("SteamRemoteStorage m47"); RET(1,3); }
static void remotestorage_48(void){ TM_INFO("SteamRemoteStorage m48"); RET(1,2); }
static void remotestorage_49(void){ TM_INFO("SteamRemoteStorage m49"); RET(1,5); }
static void remotestorage_50(void){ TM_INFO("SteamRemoteStorage m50"); RET(1,11); }
static void remotestorage_51(void){ TM_INFO("SteamRemoteStorage m51"); RET(1,3); }
static void remotestorage_52(void){ TM_INFO("SteamRemoteStorage m52"); RET(1,2); }
static void remotestorage_53(void){ TM_INFO("SteamRemoteStorage m53"); RET(1,6); }
static tm_shim_fn remotestorage_methods[]={remotestorage_0,remotestorage_1,remotestorage_2,remotestorage_3,remotestorage_4,remotestorage_5,remotestorage_6,remotestorage_7,remotestorage_8,remotestorage_9,remotestorage_10,remotestorage_11,remotestorage_12,remotestorage_13,remotestorage_14,remotestorage_15,remotestorage_16,remotestorage_17,remotestorage_18,remotestorage_19,remotestorage_20,remotestorage_21,remotestorage_22,remotestorage_23,remotestorage_24,remotestorage_25,remotestorage_26,remotestorage_27,remotestorage_28,remotestorage_29,remotestorage_30,remotestorage_31,remotestorage_32,remotestorage_33,remotestorage_34,remotestorage_35,remotestorage_36,remotestorage_37,remotestorage_38,remotestorage_39,remotestorage_40,remotestorage_41,remotestorage_42,remotestorage_43,remotestorage_44,remotestorage_45,remotestorage_46,remotestorage_47,remotestorage_48,remotestorage_49,remotestorage_50,remotestorage_51,remotestorage_52,remotestorage_53};
static const char *remotestorage_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23","m24","m25","m26","m27","m28","m29","m30","m31","m32","m33","m34","m35","m36","m37","m38","m39","m40","m41","m42","m43","m44","m45","m46","m47","m48","m49","m50","m51","m52","m53"};
static tm_com_class c_remotestorage={"ISteamRemoteStorage",54,remotestorage_methods,remotestorage_names,0x53540000+13,0,0};
static void shim_SteamRemoteStorage(void){ TM_INFO("SteamRemoteStorage called"); static uint32_t o; if(!o)o=tm_com_new(&c_remotestorage,NULL); RETC(o); }
static void userstats_0(void){ TM_INFO("SteamUserStats m0"); RET(1,0); }
static void userstats_1(void){ TM_INFO("SteamUserStats m1"); RET(1,2); }
static void userstats_2(void){ TM_INFO("SteamUserStats m2"); RET(1,2); }
static void userstats_3(void){ TM_INFO("SteamUserStats m3"); RET(1,2); }
static void userstats_4(void){ TM_INFO("SteamUserStats m4"); RET(1,2); }
static void userstats_5(void){ TM_INFO("SteamUserStats m5"); RET(1,4); }
static void userstats_6(void){ TM_INFO("SteamUserStats m6"); RET(1,2); }
static void userstats_7(void){ TM_INFO("SteamUserStats m7"); RET(1,1); }
static void userstats_8(void){ TM_INFO("SteamUserStats m8"); RET(1,1); }
static void userstats_9(void){ TM_INFO("SteamUserStats m9"); RET(1,3); }
static void userstats_10(void){ TM_INFO("SteamUserStats m10"); RET(1,0); }
static void userstats_11(void){ TM_INFO("SteamUserStats m11"); RET(1,1); }
static void userstats_12(void){ TM_INFO("SteamUserStats m12"); RET(sm_str(),2); }
static void userstats_13(void){ TM_INFO("SteamUserStats m13"); RET(1,3); }
static void userstats_14(void){ TM_INFO("SteamUserStats m14"); RET(1,2); }
static void userstats_15(void){ TM_INFO("SteamUserStats m15"); RET(1,4); }
static void userstats_16(void){ TM_INFO("SteamUserStats m16"); RET(1,4); }
static void userstats_17(void){ TM_INFO("SteamUserStats m17"); RET(1,4); }
static void userstats_18(void){ TM_INFO("SteamUserStats m18"); RET(1,5); }
static void userstats_19(void){ TM_INFO("SteamUserStats m19"); RET(1,1); }
static void userstats_20(void){ TM_INFO("SteamUserStats m20"); RET(1,3); }
static void userstats_21(void){ TM_INFO("SteamUserStats m21"); RET(1,1); }
static void userstats_22(void){ TM_INFO("SteamUserStats m22"); RET(sm_str(),2); }
static void userstats_23(void){ TM_INFO("SteamUserStats m23"); RET(1,2); }
static void userstats_24(void){ TM_INFO("SteamUserStats m24"); RET(1,2); }
static void userstats_25(void){ TM_INFO("SteamUserStats m25"); RET(1,2); }
static void userstats_26(void){ TM_INFO("SteamUserStats m26"); RET(1,5); }
static void userstats_27(void){ TM_INFO("SteamUserStats m27"); RET(1,6); }
static void userstats_28(void){ TM_INFO("SteamUserStats m28"); RET(1,6); }
static void userstats_29(void){ TM_INFO("SteamUserStats m29"); RET(1,4); }
static void userstats_30(void){ TM_INFO("SteamUserStats m30"); RET(1,0); }
static void userstats_31(void){ TM_INFO("SteamUserStats m31"); RET(1,0); }
static void userstats_32(void){ TM_INFO("SteamUserStats m32"); RET(1,4); }
static void userstats_33(void){ TM_INFO("SteamUserStats m33"); RET(1,5); }
static void userstats_34(void){ TM_INFO("SteamUserStats m34"); RET(1,2); }
static void userstats_35(void){ TM_INFO("SteamUserStats m35"); RET(1,1); }
static void userstats_36(void){ TM_INFO("SteamUserStats m36"); RET(1,2); }
static void userstats_37(void){ TM_INFO("SteamUserStats m37"); RET(1,2); }
static void userstats_38(void){ TM_INFO("SteamUserStats m38"); RET(1,3); }
static void userstats_39(void){ TM_INFO("SteamUserStats m39"); RET(1,3); }
static tm_shim_fn userstats_methods[]={userstats_0,userstats_1,userstats_2,userstats_3,userstats_4,userstats_5,userstats_6,userstats_7,userstats_8,userstats_9,userstats_10,userstats_11,userstats_12,userstats_13,userstats_14,userstats_15,userstats_16,userstats_17,userstats_18,userstats_19,userstats_20,userstats_21,userstats_22,userstats_23,userstats_24,userstats_25,userstats_26,userstats_27,userstats_28,userstats_29,userstats_30,userstats_31,userstats_32,userstats_33,userstats_34,userstats_35,userstats_36,userstats_37,userstats_38,userstats_39};
static const char *userstats_names[]={"m0","m1","m2","m3","m4","m5","m6","m7","m8","m9","m10","m11","m12","m13","m14","m15","m16","m17","m18","m19","m20","m21","m22","m23","m24","m25","m26","m27","m28","m29","m30","m31","m32","m33","m34","m35","m36","m37","m38","m39"};
static tm_com_class c_userstats={"ISteamUserStats",40,userstats_methods,userstats_names,0x53540000+9,0,0};
static void shim_SteamUserStats(void){ TM_INFO("SteamUserStats called"); static uint32_t o; if(!o)o=tm_com_new(&c_userstats,NULL); RETC(o); }
static uint32_t steam_obj(void){ static uint32_t o; if(!o)o=tm_com_new(&c_utils,NULL); return o; }
/* ------------------------------------------------------------ OpenVR (cdecl) */
static void shim_VR_IsHmdPresent(void) { RETC(0); }
static void shim_VR_IsRuntimeInstalled(void) { RETC(0); }
static void shim_VR_InitInternal(void) { if (ARG(0)) wr32(ARG(0), 108); RETC(0); }  /* VRInitError_Init_HmdNotFound */
static void shim_VR_ShutdownInternal(void) { RETC(0); }
static void shim_VR_GetInitToken(void) { RETC(0); }
static void shim_VR_IsInterfaceVersionValid(void) { RETC(0); }
static void shim_VR_GetGenericInterface(void) { if (ARG(1)) wr32(ARG(1), 108); RETC(0); }
static void shim_VR_GetVRInitErrorAsSymbol(void) { static uint32_t s; if (!s) s = tm_gstrdup("VRInitError_Init_HmdNotFound"); RETC(s); }

static void gen__AIL_set_preference_8(void){ RET(0,2); }
static void gen__AIL_open_digital_driver_16(void){ TM_INFO("gen__AIL_open_digital_driver_16 %X %X",ARG(0),ARG(1)); RET(sm_buf(),4); }
static void gen__AIL_speaker_configuration_20(void){ if(ARG(1))wr32(ARG(1),2); if(ARG(2))wr32(ARG(2),3); if(ARG(3))wr32(ARG(3),2); if(ARG(4))wr32(ARG(4),2); RET(0,5); }
static void gen__AIL_stream_status_4(void){ RET(2,1); }
static void gen__AIL_sample_status_4(void){ RET(2,1); }
static void gen__AIL_sample_3D_position_16(void){ RET(1,4); }
static void gen__AIL_sample_volume_pan_12(void){ RET(0,3); }
static void gen__AIL_sample_ms_position_12(void){ RET(0,3); }
static void gen__AIL_set_sample_volume_levels_12(void){ RET(0,3); }
static void gen__AIL_sample_volume_levels_12(void){ RET(0,3); }
static void gen__AIL_set_room_type_8(void){ RET(0,2); }
static void gen__AIL_open_stream_12(void){ static int n; if(n++<20) TM_INFO("AIL stream file=%.80s mem=%d",(char*)G2H(ARG(1)),ARG(2)); RET(sm_buf(),3); }
static void gen__AIL_stream_ms_position_12(void){ RET(0,3); }
static void gen__AIL_sample_playback_rate_4(void){ RET(44100,1); }
static void gen__AIL_set_sample_playback_rate_8(void){ RET(0,2); }
static void gen__AIL_set_stream_loop_count_8(void){ RET(0,2); }
static void gen__AIL_set_sample_reverb_levels_12(void){ RET(0,3); }
static void gen__AIL_set_stream_ms_position_8(void){ RET(0,2); }
static void gen__AIL_stream_info_20(void){ RET(0,5); }
static void gen__AIL_set_sample_3D_distances_16(void){ RET(0,4); }
static void gen__AIL_set_speaker_configuration_16(void){ RET(0,4); }
static void gen__AIL_set_sample_channel_levels_12(void){ RET(0,3); }
static void gen__AIL_pause_stream_8(void){ RET(0,2); }
static void gen__AIL_close_stream_4(void){ RET(0,1); }
static void gen__AIL_resume_sample_4(void){ RET(0,1); }
static void gen__AIL_stop_sample_4(void){ RET(0,1); }
static void gen__AIL_end_sample_4(void){ RET(0,1); }
static void gen__AIL_stream_sample_handle_4(void){ RET(sm_buf(),1); }
static void gen__AIL_set_sample_3D_position_16(void){ RET(0,4); }
static void gen__AIL_digital_CPU_percent_4(void){ RET(1,1); }
static void gen__AIL_shutdown_0(void){ RET(0,0); }
static void gen__AIL_startup_0(void){ TM_INFO("gen__AIL_startup_0 %X %X",ARG(0),ARG(1)); RET(1,0); }
static void gen__AIL_last_error_0(void){ RET(sm_buf(),0); }
static void gen__AIL_set_sample_processor_12(void){ RET(0,3); }
static void gen__AIL_sample_processor_8(void){ RET(sm_buf(),2); }
static void gen__AIL_sample_stage_property_24(void){ RET(1,6); }
static void gen__AIL_find_filter_8(void){ RET(sm_buf(),2); }
static void gen__AIL_open_filter_8(void){ RET(sm_buf(),2); }
static void gen__AIL_set_3D_distance_factor_8(void){ RET(0,2); }
static void gen__AIL_set_redist_directory_4(void){ RET(sm_buf(),1); }
static void gen__AIL_allocate_sample_handle_4(void){ RET(sm_buf(),1); }
static void gen__AIL_init_sample_12(void){ TM_INFO("gen__AIL_init_sample_12 %X %X",ARG(0),ARG(1)); RET(1,3); }
static void gen__AIL_set_DirectSound_HWND_8(void){ TM_INFO("gen__AIL_set_DirectSound_HWND_8 %X %X",ARG(0),ARG(1)); RET(1,2); }
static void gen__AIL_sample_channel_levels_8(void){ if(ARG(1)) wr32(ARG(1),2); RET(0,2); }
static void gen__AIL_set_3D_rolloff_factor_8(void){ RET(0,2); }
static void gen__AIL_size_processed_digital_audio_16(void){ RET(65536,4); }
static void gen__AIL_process_digital_audio_24(void){ TM_INFO("gen__AIL_process_digital_audio_24 %X %X",ARG(0),ARG(1)); RET((int32_t)ARG(1) > 0 ? ARG(1) : 1, 6); }
static void gen__AIL_set_sample_info_8(void){ RET(1,2); }
static void gen__AIL_set_sample_loop_count_8(void){ RET(0,2); }
static void gen__AIL_set_sample_ms_position_8(void){ RET(0,2); }
static void gen__AIL_set_file_callbacks_16(void){ RET(0,4); }
static void gen__BinkGetError_0(void){ RET(sm_buf(),0); }
static void gen__BinkSetIOSize_4(void){ RET(0,1); }
static void gen__BinkSetError_4(void){ RET(0,1); }
static void gen__BinkGoto_12(void){ RET(0,3); }
static void gen__BinkGetRealtime_12(void){ RET(0,3); }
static void gen__BinkControlBackgroundIO_8(void){ RET(0,2); }
static void gen__BinkGetRects_8(void){ RET(0,2); }
static void gen__BinkSetMixBinVolumes_20(void){ RET(0,5); }
static void gen__BinkGetKeyFrame_12(void){ RET(0,3); }
static void gen__BinkRegisterFrameBuffers_8(void){ RET(0,2); }
static void gen__BinkOpenMiles_4(void){ RET(sm_buf(),1); }
static void gen2_ReadConsoleInputA(void){ RET(0,4); }
static void gen2_OpenEventA(void){ RET(sm_buf(),3); }
static void gen2_AddVectoredExceptionHandler(void){ RET(1,2); }
static void gen2_lstrcmpiW(void){ RET(0,2); }
static void gen2_RemoveVectoredExceptionHandler(void){ RET(1,1); }
static void gen2_SetThreadExecutionState(void){ RET(ARG(0),1); }
static void gen2_GetConsoleWindow(void){ RET(0,0); }
static void gen2_GlobalSize(void){ RET(0,1); }
static void gen2_MonitorFromPoint(void){ RET(1,3); }
static void gen2_RegisterWindowMessageA(void){ RET(0xC001,1); }
static void gen2_EnumThreadWindows(void){ RET(1,3); }
static void gen2_CallWindowProcA(void){ RET(0,5); }
static void gen2_GetMonitorInfoA(void){ RET(1,2); }
static void gen2_GetBitmapBits(void){ RET(0,3); }
static void gen2_CreateFontA(void){ RET(sm_buf(),14); }
static void gen2_SetDeviceGammaRamp(void){ RET(1,2); }
static void gen2_RegQueryInfoKeyA(void){ RET(2,12); }
static void gen2_InitializeSecurityDescriptor(void){ RET(1,2); }
static void gen2_SetSecurityDescriptorDacl(void){ RET(1,4); }
static void gen2_StringFromGUID2(void){ RET(0,3); }
static void gen2_SteamAPI_RestartAppIfNecessary(void){ RETC(0); }
static void gen2_GetSystemDirectoryW(void){ const char*t="C:\\Windows\\System32"; if(ARG(0)){int i;for(i=0;t[i];i++)wr16(ARG(0)+i*2,t[i]);wr16(ARG(0)+i*2,0);} RET(19,2); }
static void gen2_GetWindowsDirectoryW(void){ const char*t="C:\\Windows\\System32"; if(ARG(0)){int i;for(i=0;t[i];i++)wr16(ARG(0)+i*2,t[i]);wr16(ARG(0)+i*2,0);} RET(19,2); }
static void miles_alloc(void),miles_resume(void),miles_stop(void),miles_status(void),miles_vol(void),miles_loop(void),miles_seek(void),miles_rate(void),miles_pos(void),miles_info(void);
static void miles_resume(void);static void miles_stop(void);static void miles_open_stream(void),miles_pause_stream(void),miles_stream_handle(void),miles_stream_info(void);
static const tm_shim_def misc_shims[] = {
#define A(n) TM_SHIM("advapi32.dll", n)
    A(RegOpenKeyA), A(RegOpenKeyW), A(RegOpenKeyExA), A(RegOpenKeyExW), A(RegQueryValueExA), A(RegQueryValueExW), A(RegEnumValueW), A(RegCloseKey), A(CryptAcquireContextW),
    A(CryptReleaseContext), A(CryptGenRandom), A(GetUserNameW), A(RegisterEventSourceA), A(DeregisterEventSource),
    A(ReportEventA), A(OpenProcessToken), A(AllocateAndInitializeSid), A(FreeSid), A(SetEntriesInAclW),
    A(GetSecurityInfo), A(SetSecurityInfo),
#undef A
    TM_SHIM("shell32.dll", SHGetFolderPathW), TM_SHIM("shell32.dll", ShellExecuteW), TM_SHIM("shell32.dll", ShellExecuteExW),
    TM_SHIM("shell32.dll", SHFileOperationW), TM_SHIM("shell32.dll", SHParseDisplayName), TM_SHIM("shell32.dll", CommandLineToArgvW),
    TM_SHIM("ole32.dll", CoInitialize), TM_SHIM("ole32.dll", CoInitializeEx), TM_SHIM("ole32.dll", CoUninitialize),
    TM_SHIM("ole32.dll", CoSetProxyBlanket), TM_SHIM("ole32.dll", CoCreateInstance), TM_SHIM("ole32.dll", CoCreateGuid),
    TM_SHIM("ole32.dll", CoTaskMemFree), TM_SHIM("ole32.dll", CLSIDFromString),
    TM_SHIM("oleaut32.dll", SysAllocString), TM_SHIM("oleaut32.dll", SysFreeString),
    TM_SHIM("rpcrt4.dll", UuidCreate), TM_SHIM("rpcrt4.dll", UuidToStringA), TM_SHIM("rpcrt4.dll", RpcStringFreeA),
    TM_SHIM("version.dll", GetFileVersionInfoSizeW), TM_SHIM("version.dll", GetFileVersionInfoW), TM_SHIM("version.dll", VerQueryValueW),
    TM_SHIM("version.dll", GetFileVersionInfoSizeA), TM_SHIM("version.dll", GetFileVersionInfoA), TM_SHIM("version.dll", VerQueryValueA),
    TM_SHIM("userenv.dll", GetUserProfileDirectoryW),
    TM_SHIM("iphlpapi.dll", GetAdaptersInfo), TM_SHIM("iphlpapi.dll", GetAdaptersAddresses), TM_SHIM("iphlpapi.dll", GetBestInterface),
    TM_SHIM("iphlpapi.dll", GetIfEntry),
    TM_SHIM("setupapi.dll", SetupDiGetClassDevsExW), TM_SHIM("setupapi.dll", SetupDiEnumDeviceInterfaces),
    TM_SHIM("setupapi.dll", SetupDiGetDeviceInterfaceDetailW), TM_SHIM("setupapi.dll", SetupDiOpenDevRegKey),
    TM_SHIM("gdi32.dll", CreateDCA), TM_SHIM("gdi32.dll", DeleteDC), TM_SHIM("gdi32.dll", ExtEscape), TM_SHIM("gdi32.dll", GetDIBits),
    TM_SHIM("comdlg32.dll", GetOpenFileNameW), TM_SHIM("comdlg32.dll", GetSaveFileNameW), TM_SHIM("comdlg32.dll", CommDlgExtendedError),
#define ST(n) TM_SHIM("steam_api.dll", n)
    ST(SteamAPI_Init), ST(SteamAPI_IsSteamRunning), ST(SteamAPI_Shutdown), ST(SteamAPI_RunCallbacks),
    ST(SteamAPI_RegisterCallback), ST(SteamAPI_UnregisterCallback), ST(SteamAPI_RegisterCallResult),
    ST(SteamAPI_UnregisterCallResult), ST(SteamAPI_GetHSteamUser), ST(SteamAPI_GetHSteamPipe), ST(SteamInternal_CreateInterface), ST(SteamUtils), ST(SteamUser), ST(SteamFriends), ST(SteamApps), ST(SteamNetworking), ST(SteamMatchmaking), ST(SteamRemoteStorage), ST(SteamUserStats),
#undef ST
#define VR(n) TM_SHIM("openvr_api.dll", n)
    VR(VR_IsHmdPresent), VR(VR_IsRuntimeInstalled), VR(VR_InitInternal), VR(VR_ShutdownInternal), VR(VR_GetInitToken),
    VR(VR_IsInterfaceVersionValid), VR(VR_GetGenericInterface), VR(VR_GetVRInitErrorAsSymbol),
#undef VR
{ "kernel32.dll", "ReadConsoleInputA", gen2_ReadConsoleInputA },
{ "kernel32.dll", "OpenEventA", gen2_OpenEventA },
{ "kernel32.dll", "AddVectoredExceptionHandler", gen2_AddVectoredExceptionHandler },
{ "kernel32.dll", "lstrcmpiW", gen2_lstrcmpiW },
{ "kernel32.dll", "RemoveVectoredExceptionHandler", gen2_RemoveVectoredExceptionHandler },
{ "kernel32.dll", "SetThreadExecutionState", gen2_SetThreadExecutionState },
{ "kernel32.dll", "GetConsoleWindow", gen2_GetConsoleWindow },
{ "kernel32.dll", "GlobalSize", gen2_GlobalSize },
{ "user32.dll", "MonitorFromPoint", gen2_MonitorFromPoint },
{ "user32.dll", "RegisterWindowMessageA", gen2_RegisterWindowMessageA },
{ "user32.dll", "EnumThreadWindows", gen2_EnumThreadWindows },
{ "user32.dll", "CallWindowProcA", gen2_CallWindowProcA },
{ "user32.dll", "GetMonitorInfoA", gen2_GetMonitorInfoA },
{ "gdi32.dll", "GetBitmapBits", gen2_GetBitmapBits },
{ "gdi32.dll", "CreateFontA", gen2_CreateFontA },
{ "gdi32.dll", "SetDeviceGammaRamp", gen2_SetDeviceGammaRamp },
{ "advapi32.dll", "RegQueryInfoKeyA", gen2_RegQueryInfoKeyA },
{ "advapi32.dll", "InitializeSecurityDescriptor", gen2_InitializeSecurityDescriptor },
{ "advapi32.dll", "SetSecurityDescriptorDacl", gen2_SetSecurityDescriptorDacl },
{ "ole32.dll", "StringFromGUID2", gen2_StringFromGUID2 },
{ "steam_api.dll", "SteamAPI_RestartAppIfNecessary", gen2_SteamAPI_RestartAppIfNecessary },
{ "kernel32.dll", "GetSystemDirectoryW", gen2_GetSystemDirectoryW },
{ "kernel32.dll", "GetWindowsDirectoryW", gen2_GetWindowsDirectoryW },
{ "mss32.dll", "_AIL_set_preference@8", gen__AIL_set_preference_8 },
{ "mss32.dll", "_AIL_open_digital_driver@16", gen__AIL_open_digital_driver_16 },
{ "mss32.dll", "_AIL_speaker_configuration@20", gen__AIL_speaker_configuration_20 },
{ "mss32.dll", "_AIL_stream_status@4", miles_status },
{ "mss32.dll", "_AIL_sample_status@4", miles_status },
{ "mss32.dll", "_AIL_sample_3D_position@16", gen__AIL_sample_3D_position_16 },
{ "mss32.dll", "_AIL_sample_volume_pan@12", gen__AIL_sample_volume_pan_12 },
{ "mss32.dll", "_AIL_sample_ms_position@12", miles_pos },
{ "mss32.dll", "_AIL_set_sample_volume_levels@12", miles_vol },
{ "mss32.dll", "_AIL_sample_volume_levels@12", gen__AIL_sample_volume_levels_12 },
{ "mss32.dll", "_AIL_set_room_type@8", gen__AIL_set_room_type_8 },
{ "mss32.dll", "_AIL_open_stream@12", miles_open_stream },
{ "mss32.dll", "_AIL_stream_ms_position@12", miles_pos },
{ "mss32.dll", "_AIL_sample_playback_rate@4", gen__AIL_sample_playback_rate_4 },
{ "mss32.dll", "_AIL_set_sample_playback_rate@8", miles_rate },
{ "mss32.dll", "_AIL_set_stream_loop_count@8", miles_loop },
{ "mss32.dll", "_AIL_set_sample_reverb_levels@12", gen__AIL_set_sample_reverb_levels_12 },
{ "mss32.dll", "_AIL_set_stream_ms_position@8", miles_seek },
{ "mss32.dll", "_AIL_stream_info@20", miles_stream_info },
{ "mss32.dll", "_AIL_set_sample_3D_distances@16", gen__AIL_set_sample_3D_distances_16 },
{ "mss32.dll", "_AIL_set_speaker_configuration@16", gen__AIL_set_speaker_configuration_16 },
{ "mss32.dll", "_AIL_set_sample_channel_levels@12", gen__AIL_set_sample_channel_levels_12 },
{ "mss32.dll", "_AIL_pause_stream@8", miles_pause_stream },
{ "mss32.dll", "_AIL_close_stream@4", miles_stop },
{ "mss32.dll", "_AIL_resume_sample@4", miles_resume },
{ "mss32.dll", "_AIL_start_sample@4", miles_resume },
{ "mss32.dll", "_AIL_start_stream@4", miles_resume },
{ "mss32.dll", "_AIL_pause_sample@4", miles_stop },
{ "mss32.dll", "_AIL_stop_sample@4", miles_stop },
{ "mss32.dll", "_AIL_end_sample@4", miles_stop },
{ "mss32.dll", "_AIL_stream_sample_handle@4", miles_stream_handle },
{ "mss32.dll", "_AIL_set_sample_3D_position@16", gen__AIL_set_sample_3D_position_16 },
{ "mss32.dll", "_AIL_digital_CPU_percent@4", gen__AIL_digital_CPU_percent_4 },
{ "mss32.dll", "_AIL_shutdown@0", gen__AIL_shutdown_0 },
{ "mss32.dll", "_AIL_startup@0", gen__AIL_startup_0 },
{ "mss32.dll", "_AIL_last_error@0", gen__AIL_last_error_0 },
{ "mss32.dll", "_AIL_set_sample_processor@12", gen__AIL_set_sample_processor_12 },
{ "mss32.dll", "_AIL_sample_processor@8", gen__AIL_sample_processor_8 },
{ "mss32.dll", "_AIL_sample_stage_property@24", gen__AIL_sample_stage_property_24 },
{ "mss32.dll", "_AIL_find_filter@8", gen__AIL_find_filter_8 },
{ "mss32.dll", "_AIL_open_filter@8", gen__AIL_open_filter_8 },
{ "mss32.dll", "_AIL_set_3D_distance_factor@8", gen__AIL_set_3D_distance_factor_8 },
{ "mss32.dll", "_AIL_set_redist_directory@4", gen__AIL_set_redist_directory_4 },
{ "mss32.dll", "_AIL_allocate_sample_handle@4", miles_alloc },
{ "mss32.dll", "_AIL_init_sample@12", gen__AIL_init_sample_12 },
{ "mss32.dll", "_AIL_set_DirectSound_HWND@8", gen__AIL_set_DirectSound_HWND_8 },
{ "mss32.dll", "_AIL_sample_channel_levels@8", gen__AIL_sample_channel_levels_8 },
{ "mss32.dll", "_AIL_set_3D_rolloff_factor@8", gen__AIL_set_3D_rolloff_factor_8 },
{ "mss32.dll", "_AIL_size_processed_digital_audio@16", gen__AIL_size_processed_digital_audio_16 },
{ "mss32.dll", "_AIL_process_digital_audio@24", gen__AIL_process_digital_audio_24 },
{ "mss32.dll", "_AIL_set_sample_info@8", miles_info },
{ "mss32.dll", "_AIL_set_sample_loop_count@8", miles_loop },
{ "mss32.dll", "_AIL_set_sample_ms_position@8", miles_seek },
{ "mss32.dll", "_AIL_set_file_callbacks@16", gen__AIL_set_file_callbacks_16 },
{ "binkw32.dll", "_BinkGetError@0", gen__BinkGetError_0 },
{ "binkw32.dll", "_BinkSetIOSize@4", gen__BinkSetIOSize_4 },
{ "binkw32.dll", "_BinkSetError@4", gen__BinkSetError_4 },
{ "binkw32.dll", "_BinkGoto@12", gen__BinkGoto_12 },
{ "binkw32.dll", "_BinkGetRealtime@12", gen__BinkGetRealtime_12 },
{ "binkw32.dll", "_BinkControlBackgroundIO@8", gen__BinkControlBackgroundIO_8 },
{ "binkw32.dll", "_BinkGetRects@8", gen__BinkGetRects_8 },
{ "binkw32.dll", "_BinkSetMixBinVolumes@20", gen__BinkSetMixBinVolumes_20 },
{ "binkw32.dll", "_BinkGetKeyFrame@12", gen__BinkGetKeyFrame_12 },
{ "binkw32.dll", "_BinkRegisterFrameBuffers@8", gen__BinkRegisterFrameBuffers_8 },
{ "binkw32.dll", "_BinkOpenMiles@4", gen__BinkOpenMiles_4 },
};

void tm_user32_register(void);
void tm_misc_register(void) {
    tm_register_shims(misc_shims, sizeof misc_shims / sizeof misc_shims[0]);
    tm_user32_register();
}
extern void*tm_miles_new(void);extern void tm_miles_set(void*,uint32_t,uint32_t,int,int,uint32_t);
extern void tm_miles_play(void*,int,int);extern void tm_miles_vol(void*,float,float);
extern int tm_miles_status(void*);extern uint32_t tm_miles_pos_ms(void*);
extern void tm_miles_seek_ms(void*,uint32_t);extern void tm_miles_rate(void*,uint32_t);
static struct{uint32_t h;void*v;} g_miles[512];static int g_nmiles;
static void* miles_of(uint32_t h){for(int i=0;i<g_nmiles;i++)if(g_miles[i].h==h)return g_miles[i].v;return 0;}
static void miles_alloc(void){ TM_INFO("AIL alloc");uint32_t h=tm_galloc(64);memset(G2H(h),0,64);
 if(g_nmiles<512){g_miles[g_nmiles].h=h;g_miles[g_nmiles].v=tm_miles_new();g_nmiles++;}RET(h,1);}
static void miles_resume(void){ TM_INFO("AIL resume %X",ARG(0));tm_miles_play(miles_of(ARG(0)),1,-1);RET(0,1);}
static void miles_stop(void){tm_miles_play(miles_of(ARG(0)),0,-1);RET(0,1);}
static void miles_status(void){void*v=miles_of(ARG(0));int st=tm_miles_status(v);RET(st,1);}
static void miles_vol(void){tm_miles_vol(miles_of(ARG(0)),ARGF(1),0);RET(0,3);}
static void miles_loop(void){void*v=miles_of(ARG(0));tm_miles_play(v,tm_miles_status(v)==4,ARG(1)!=1);RET(0,2);}
static void miles_seek(void){tm_miles_seek_ms(miles_of(ARG(0)),ARG(1));RET(0,2);}
static void miles_rate(void){TM_INFO("AIL rate %X %u",ARG(0),ARG(1));tm_miles_rate(miles_of(ARG(0)),ARG(1));RET(0,2);}
static void miles_pos(void){uint32_t ms=tm_miles_pos_ms(miles_of(ARG(0)));if(ARG(1))wr32(ARG(1),ms);if(ARG(2))wr32(ARG(2),0);RET(ms,3);}
#include "miles_stream.inc"
static void miles_info(void){uint32_t i=ARG(1);if(i){int fmt=rd32(i);uint32_t ptr=rd32(i+4),len=rd32(i+8),rate=rd32(i+12);int bits=rd32(i+16),ch=rd32(i+20);
 if(bits!=8&&bits!=16)bits=(fmt&2)?16:8;if(ch<1||ch>2)ch=(fmt&1)?2:1;
 {static int n; if(n++<20) TM_INFO("AIL info fmt=%d ptr=%X len=%u rate=%u bits=%d ch=%d",fmt,ptr,len,rate,bits,ch);}
 if(fmt<=3){void*v=miles_of(ARG(0));tm_miles_set(v,ptr,len,ch,bits,rate); if(v&&tm_miles_status(v)!=4)tm_miles_play(v,1,-1);}}RET(1,2);}
