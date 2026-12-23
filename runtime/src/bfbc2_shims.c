/*
 * bfbc2_shims.c - Clean-room Win32/D3DX/GDI+/WinHTTP/Bink/DirectSound shims
 * and default mobile DX9 settings seeding for Battlefield: Bad Company 2.
 */
#include "tmrt.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ---- D3DX9 float16 <-> float32 conversion (IEEE 754 binary16) ---- */
static float half_to_float(uint16_t h) {
    uint32_t s = ((uint32_t)(h & 0x8000u)) << 16;
    uint32_t e = (h >> 10) & 0x1Fu;
    uint32_t m = h & 0x03FFu;
    uint32_t f;
    if (e == 0) {
        if (m == 0) {
            f = s;
        } else {
            e = 127 - 14;
            while ((m & 0x0400u) == 0) { m <<= 1; e--; }
            m &= 0x03FFu;
            f = s | (e << 23) | (m << 13);
        }
    } else if (e == 31) {
        f = s | 0x7F800000u | (m << 13);
    } else {
        f = s | ((e + (127 - 15)) << 23) | (m << 13);
    }
    float out;
    memcpy(&out, &f, 4);
    return out;
}

static uint16_t float_to_half(float v) {
    uint32_t f;
    memcpy(&f, &v, 4);
    uint16_t s = (uint16_t)((f >> 16) & 0x8000u);
    int32_t  e = (int32_t)((f >> 23) & 0xFFu) - 127 + 15;
    uint32_t m = f & 0x007FFFFFu;
    if (e <= 0) {
        if (e < -10) return s;
        m = (m | 0x00800000u) >> (1 - e);
        return (uint16_t)(s | ((m + 0x00001000u) >> 13));
    }
    if (e >= 31) return (uint16_t)(s | 0x7C00u);
    return (uint16_t)(s | ((uint32_t)e << 10) | ((m + 0x00001000u) >> 13));
}

/* FLOAT* D3DXFloat16To32Array(FLOAT *pOut, const D3DXFLOAT16 *pIn, UINT n) */
static void shim_D3DXFloat16To32Array(void) {
    uint32_t out = ARG(0), in = ARG(1), n = ARG(2);
    if (out && in) {
        for (uint32_t i = 0; i < n; i++) {
            float f = half_to_float(rd16(in + i * 2u));
            uint32_t bits; memcpy(&bits, &f, 4);
            wr32(out + i * 4u, bits);
        }
    }
    RET(out, 3);
}

/* D3DXFLOAT16* D3DXFloat32To16Array(D3DXFLOAT16 *pOut, const FLOAT *pIn, UINT n) */
static void shim_D3DXFloat32To16Array(void) {
    uint32_t out = ARG(0), in = ARG(1), n = ARG(2);
    if (out && in) {
        for (uint32_t i = 0; i < n; i++) {
            uint32_t bits = rd32(in + i * 4u);
            float f; memcpy(&f, &bits, 4);
            wr16(out + i * 2u, float_to_half(f));
        }
    }
    RET(out, 3);
}

/* D3DXCreateTextureFromFileInMemory is implemented in fc2_d3dx9.c */

/* ---- D3DX10 / D3DX11 / D3DCompiler (unused in DX9 mode) ---- */
static void shim_e_fail_3(void) { RET(0x80004005u, 3); }
static void shim_e_fail_4(void) { RET(0x80004005u, 4); }
static void shim_e_fail_6(void) { RET(0x80004005u, 6); }
static void shim_e_fail_11(void) { RET(0x80004005u, 11); }

/* ---- GDI+ minimal stubs (offline/crash-dialog/splash helpers) ---- */
static void shim_GdiplusStartup(void) { if (ARG(0)) wr32(ARG(0), 1); RET(0, 3); }
static void shim_GdiplusShutdown(void) { RET(0, 1); }
static void shim_GdipAlloc(void) { uint32_t n = ARG(0); RET(tm_galloc(n ? n : 16), 1); }
static void shim_GdipFree(void) { RET(0, 1); }
static void shim_GdipDisposeImage(void) { RET(0, 1); }
static void shim_GdipErr2(void) { if (ARG(1)) wr32(ARG(1), 0); RET(1 /* GenericError */, 2); }
static void shim_GdipErr3(void) { if (ARG(1)) wr32(ARG(1), 0); RET(1 /* GenericError */, 3); }

/* ---- WinHTTP offline stubs (EA online login / telemetry cleanly offline) ---- */
static void shim_winhttp_null_2(void) { tm_set_last_error(12007 /* ERROR_WINHTTP_NAME_NOT_RESOLVED */); RET(0, 2); }
static void shim_winhttp_null_4(void) { tm_set_last_error(12007); RET(0, 4); }
static void shim_winhttp_null_5(void) { tm_set_last_error(12007); RET(0, 5); }
static void shim_winhttp_null_6(void) { tm_set_last_error(12007); RET(0, 6); }
static void shim_winhttp_null_7(void) { tm_set_last_error(12007); RET(0, 7); }
static void shim_WinHttpCloseHandle(void) { RET(1, 1); }

/* ---- KERNEL32 / PSAPI / ADVAPI32 / USER32 / WINMM / IPHLPAPI / GDI32 / OLE32 extras ---- */
static void shim_GetComputerNameA(void) {
    uint32_t buf = ARG(0), plen = ARG(1);
    const char *name = "ANDROID-PC";
    uint32_t len = (uint32_t)strlen(name);
    if (buf && plen && rd32(plen) > len) {
        memcpy(G2H(buf), name, len + 1);
        wr32(plen, len);
        RET(1, 2);
    }
    if (plen) wr32(plen, len + 1);
    RET(0, 2);
}
static void shim_lstrcmpiA(void) {
    const char *a = ARGS(0), *b = ARGS(1);
    RET((uint32_t)strcasecmp(a ? a : "", b ? b : ""), 2);
}
static void shim_GetDiskFreeSpaceA(void) {
    if (ARG(1)) wr32(ARG(1), 8);
    if (ARG(2)) wr32(ARG(2), 512);
    if (ARG(3)) wr32(ARG(3), 4 * 1024 * 1024);
    if (ARG(4)) wr32(ARG(4), 8 * 1024 * 1024);
    RET(1, 5);
}
static void shim_GetVolumeInformationA(void) {
    if (ARG(1) && ARG(2) > 4) memcpy(G2H(ARG(1)), "DISK", 5);
    if (ARG(3)) wr32(ARG(3), 0x12345678u);
    if (ARG(4)) wr32(ARG(4), 255);
    if (ARG(5)) wr32(ARG(5), 0);
    if (ARG(6) && ARG(7) > 4) memcpy(G2H(ARG(6)), "NTFS", 5);
    RET(1, 8);
}
static void shim_GetLogicalDrives(void) { RET(4u /* C: */, 0); }
static void shim_MulDiv(void) {
    int64_t num = (int64_t)(int32_t)ARG(0) * (int64_t)(int32_t)ARG(1);
    int32_t den = (int32_t)ARG(2);
    if (den == 0) RET(0xFFFFFFFFu, 3);
    int64_t res = (num >= 0) ? (num + den / 2) / den : (num - den / 2) / den;
    RET((uint32_t)(int32_t)res, 3);
}
static void shim_FlushInstructionCache(void) { RET(1, 3); }
static void shim_GlobalFree(void) { RET(0, 1); }
static void shim_SetHandleInformation(void) { RET(1, 3); }
uint32_t tm_thread_handle_tid(uint32_t h);
int tm_thread_is_active_tid(uint32_t tid);
int tm_apc_queue_user(uint32_t tid, uint32_t cb, uint32_t param);
static void shim_QueueUserAPC(void) {
    uint32_t tid = tm_thread_handle_tid(ARG(1));
    RET(tid && tm_thread_is_active_tid(tid) && tm_apc_queue_user(tid, ARG(0), ARG(2)), 3);
}
static void shim_SearchPathA(void) { RET(0, 6); }
static void shim_OpenSemaphoreA(void) { RET(0, 3); }
static void shim_FileTimeToDosDateTime(void) {
    if (ARG(1)) wr16(ARG(1), 0x5421);
    if (ARG(2)) wr16(ARG(2), 0x0000);
    RET(1, 3);
}
static void shim_DosDateTimeToFileTime(void) {
    if (ARG(2)) { wr32(ARG(2), 0); wr32(ARG(2) + 4, 0x01DB0000u); }
    RET(1, 3);
}
static void shim_CreateToolhelp32Snapshot(void) { RET(0xFFFFFFFFu, 2); }
static void shim_Module32First(void) { RET(0, 2); }
static void shim_Module32Next(void) { RET(0, 2); }
static void shim_EnumProcessModules(void) {
    if (ARG(1) && ARG(2) >= 4) wr32(ARG(1), g_image.image_base);
    if (ARG(3)) wr32(ARG(3), 4);
    RET(1, 4);
}
static void shim_GetModuleFileNameExA(void) {
    uint32_t buf = ARG(2), cap = ARG(3);
    const char *s = "C:\\MW3\\iw5sp.exe";
    uint32_t n = (uint32_t)strlen(s);
    if (buf && cap) {
        if (n >= cap) n = cap - 1;
        memcpy(G2H(buf), s, n); wr8(buf + n, 0);
        RET(n, 4);
    }
    RET(0, 4);
}
static void shim_EnumProcesses(void) {
    if (ARG(0) && ARG(1) >= 4) wr32(ARG(0), 1000);
    if (ARG(2)) wr32(ARG(2), 4);
    RET(1, 3);
}
static void shim_GetProcessMemoryInfo(void) {
    uint32_t p = ARG(1), cb = ARG(2);
    if (p && cb >= 40) {
        memset(G2H(p), 0, cb);
        wr32(p, cb);
        wr32(p + 12, 256u << 20); /* WorkingSetSize */
        wr32(p + 32, 256u << 20); /* PagefileUsage */
    }
    RET(1, 3);
}
static void shim_ConvertStrSecDesc(void) {
    if (ARG(2)) wr32(ARG(2), tm_galloc(64));
    if (ARG(3)) wr32(ARG(3), 64);
    RET(1, 4);
}
static void shim_GetCurrentHwProfileA(void) {
    uint32_t p = ARG(0);
    if (p) {
        memset(G2H(p), 0, 124);
        wr32(p, 1);
        memcpy(G2H(p + 4), "{11111111-2222-3333-4444-555555555555}", 39);
        memcpy(G2H(p + 43), "Android", 8);
    }
    RET(1, 1);
}
static void shim_RegDeleteValueA(void) { RET(0, 2); }
static void shim_RegEnumValueA(void) { RET(259 /* ERROR_NO_MORE_ITEMS */, 8); }
static void shim_RegEnumKeyExA(void) { RET(259 /* ERROR_NO_MORE_ITEMS */, 8); }
static void shim_RegSetValueExW(void) { RET(0, 6); }
static void shim_GetWindowInfo(void) {
    uint32_t p = ARG(1);
    if (p) {
        uint32_t cb = rd32(p);
        if (cb >= 60) {
            memset(G2H(p), 0, cb);
            wr32(p, cb);
            wr32(p + 12, 1280); wr32(p + 16, 720);
            wr32(p + 28, 1280); wr32(p + 32, 720);
            wr32(p + 36, 0x10000000u); /* WS_VISIBLE */
            wr32(p + 44, 1); /* WS_ACTIVECAPTION */
        }
    }
    RET(1, 2);
}
static void shim_GetWindowPlacement(void) {
    uint32_t p = ARG(1);
    if (p) {
        memset(G2H(p), 0, 44);
        wr32(p, 44); wr32(p + 8, 1); /* SW_SHOWNORMAL */
        wr32(p + 36, 1280); wr32(p + 40, 720);
    }
    RET(1, 2);
}
extern int tm_user32_get_message(uint32_t out);
static void shim_GetMessageA(void) { RET(tm_user32_get_message(ARG(0)), 4); }
static void shim_SetActiveWindow(void) { RET(ARG(0), 1); }
static void shim_GetWindowTextA(void) {
    uint32_t buf = ARG(1), cap = ARG(2);
    const char *t = "Battlefield: Bad Company 2";
    uint32_t n = (uint32_t)strlen(t);
    if (buf && cap) { if (n >= cap) n = cap - 1; memcpy(G2H(buf), t, n); wr8(buf + n, 0); RET(n, 3); }
    RET(0, 3);
}
static void shim_u32_ok_0(void) { RET(1, 0); }
static void shim_u32_ok_1(void) { RET(1, 1); }
static void shim_u32_ok_2(void) { RET(1, 2); }
static void shim_u32_ok_3(void) { RET(1, 3); }
static void shim_u32_ok_4(void) { RET(1, 4); }
static void shim_u32_ok_5(void) { RET(1, 5); }
static void shim_u32_ok_6(void) { RET(1, 6); }
static void shim_u32_ok_9(void) { RET(1, 9); }
static void shim_u32_zero_0(void) { RET(0, 0); }
static void shim_u32_zero_1(void) { RET(0, 1); }
static void shim_u32_zero_2(void) { RET(0, 2); }
static void shim_u32_zero_3(void) { RET(0, 3); }
static void shim_u32_zero_4(void) { RET(0, 4); }
static void shim_u32_zero_5(void) { RET(0, 5); }
static void shim_u32_zero_6(void) { RET(0, 6); }
static void shim_u32_zero_7(void) { RET(0, 7); }
static void shim_u32_zero_9(void) { RET(0, 9); }
static void shim_u32_zero_11(void) { RET(0, 11); }
static void shim_mm_nodriver_1(void) { RET(6 /* MMSYSERR_NODRIVER */, 1); }
static void shim_mm_nodriver_3(void) { RET(6, 3); }
static void shim_mm_nodriver_4(void) { RET(6, 4); }
static void shim_mm_nodriver_6(void) { RET(6, 6); }
static void shim_GetAdaptersInfo(void) { RET(232 /* ERROR_NO_DATA */, 2); }
static void shim_GetAdaptersAddresses(void) { RET(232 /* ERROR_NO_DATA */, 5); }
static void shim_CreateStreamOnHGlobal(void) { if (ARG(2)) wr32(ARG(2), 0); RET(0x80004005u, 3); }
static void shim_CoSetProxyBlanket(void) { RET(0, 8); }
static void shim_GetSysColorBrush(void) { RET(0x55000001u, 1); }
static void shim_CreateRectRgn(void) { RET(0x55000002u, 4); }
static void shim_CreateDIBSection(void) {
    uint32_t ppBits = ARG(3);
    if (ppBits) wr32(ppBits, tm_galloc(64 * 64 * 4));
    RET(0x55000003u, 6);
}
static void shim_ws2_err_7(void) { RET(0xFFFFFFFFu, 7); }
static void shim_ws2_err_9(void) { RET(0xFFFFFFFFu, 9); }
static void shim_WSACreateEvent(void) { static uint32_t h = 0x55000100u; RET(h++, 0); }
static void shim_WSACloseEvent(void) { RET(1, 1); }
static void shim_WSASetEvent(void) { RET(1, 1); }
static void shim_WSAResetEvent(void) { RET(1, 1); }
extern int tm_machine_held(void);
extern void tm_machine_lock(void);
extern void tm_machine_unlock(void);
static void shim_WSAWaitForMultipleEvents(void) {
    uint32_t ms = ARG(3);
    if (ms > 0) {
        if (ms > 10) ms = 10;
        int held = tm_machine_held();
        if (held) tm_machine_unlock();
        usleep(ms * 1000u);
        if (held) tm_machine_lock();
    }
    RET(258 /* WSA_WAIT_TIMEOUT */, 5);
}

/* ---- Misc Win32 (Netbios, AlphaBlend, GetOpenFileNameA, DirectSoundCaptureCreate) ---- */
static void shim_Netbios(void) { RET(0x23 /* NRC_BRIDGE */, 1); }
static void shim_AlphaBlend(void) { RET(1, 11); }
static void shim_GetOpenFileNameA(void) { RET(0, 1); }
/* DSOUND.dll!#9 is GetDeviceID(LPCGUID pGuidSrc, LPGUID pGuidDest) : 2 stdcall args */
static void shim_DSound_GetDeviceID(void) {
    uint32_t src = ARG(0), dst = ARG(1);
    if (dst) {
        if (src) memcpy(G2H(dst), G2H(src), 16);
        else memset(G2H(dst), 0, 16);
    }
    RET(0 /* DS_OK */, 2);
}
static void shim_FindWindowA(void) { RET(0, 2); }
static void shim_ToAscii(void) { RET(0, 5); }
int tm_vk_to_scan(int vk);
static void shim_MapVirtualKeyA(void) {
    uint32_t vk = ARG(0) & 0xFF, type = ARG(1);
    if (type == 0) { int sc = tm_vk_to_scan((int)vk); RET(sc ? (uint32_t)(sc & 0x7F) : ARG(0), 2); }
    RET(ARG(0), 2);
}
static void shim_GetSysColor(void) { RET(0x00FFFFFFu, 1); }
static void shim_BitBlt(void) { RET(1, 9); }
static void shim_WS2_getservbyname(void) { RET(0, 2); }
static void shim_InitCommonControls(void) { RET(0, 0); }

/* ---- Extra Bink exports imported by iw5sp.exe ---- */
static void shim__BinkGoto_12(void) { RET(0, 3); }
static void shim__BinkOpenWaveOut_4(void) { RET(0, 1); }
static void shim__BinkRegisterFrameBuffers_8(void) { RET(0, 2); }

/* ---- Seed default Documents/BFBC2/settings.ini forcing DxVersion=9 ---- */
static void seed_default_settings_ini(void) {
    char host[2048];
    if (tm_path_to_host("C:\\Users\\Player\\Documents\\BFBC2\\settings.ini", host, sizeof host) != 0)
        return;
    char dir[2048];
    snprintf(dir, sizeof dir, "%s", host);
    char *sl = strrchr(dir, '/');
    if (sl) {
        *sl = 0;
        for (char *p = dir + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(dir, 0755); *p = '/'; }
        mkdir(dir, 0755);
    }

    int sw = 1280, sh = 720;
    const char *rs = getenv("TM_RENDER_SIZE");
    if (rs && sscanf(rs, "%dx%d", &sw, &sh) == 2 && sw >= 320 && sh >= 200) {
        /* use launcher-selected render dimensions */
    }
    const char *preset = getenv("BFBC2_PRESET");
    int is_low = preset && strcasecmp(preset, "low") == 0;
    int is_high = preset && strcasecmp(preset, "high") == 0;
    const char *q_main = is_high ? "high" : (is_low ? "low" : "medium");
    const char *q_fx   = is_high ? "medium" : "low";
    const char *q_shd  = is_high ? "medium" : "low";
    const char *bloom  = is_high ? "true" : "false";

    FILE *f = fopen(host, "wb");
    if (!f) return;
    fprintf(f,
        "[WindowSettings]\r\n"
        "Width=%d\r\n"
        "Height=%d\r\n"
        "Fullscreen=false\r\n"
        "RefreshRate=60\r\n"
        "VSync=false\r\n"
        "[Sound]\r\n"
        "Quality=medium\r\n"
        "VoipEnable=false\r\n"
        "SpeakerCount=2\r\n"
        "[Graphics]\r\n"
        "Effects=%s\r\n"
        "Soldiers=%s\r\n"
        "Vehicles=%s\r\n"
        "Overgrowth=%s\r\n"
        "Undergrowth=%s\r\n"
        "StaticObjects=%s\r\n"
        "Terrain=%s\r\n"
        "Shadows=%s\r\n"
        "Bloom=%s\r\n"
        "HSAO=false\r\n"
        "MSAA=0\r\n"
        "Water=%s\r\n"
        "MainQuality=custom\r\n"
        "Texture=%s\r\n"
        "DxVersion=9\r\n"
        "Aniso=%d\r\n"
        "Detail=%s\r\n"
        "RenderAheadLimit=2\r\n"
        "Fov=70\r\n",
        sw, sh, q_fx, q_main, q_main, q_fx, q_fx, q_main, q_main, q_shd, bloom, q_fx, q_main, is_high ? 4 : 0, q_main);
    fclose(f);
    TM_INFO("bfbc2: synced DX9 settings.ini (%dx%d, preset=%s) at %s", sw, sh, preset ? preset : "medium", host);
}

static void shim_CallNtPowerInformation(void){
  uint32_t lvl=ARG(0),out=ARG(3),len=ARG(4); static int logged=0;
  if(logged<3){ TM_INFO("CallNtPowerInformation lvl=%u out=%08X len=%u",lvl,out,len); logged++; }
  if(out&&len){
    if(lvl==11){ uint32_t n=len/24; if(n>8)n=8;
      for(uint32_t i=0;i<n;i++){ uint32_t p=out+i*24;
        wr32(p,i); wr32(p+4,2000); wr32(p+8,2000); wr32(p+12,2000); wr32(p+16,3); wr32(p+20,0); }
    } else memset(G2H(out),0,len);
  }
  RET(0,5);
}

static const tm_shim_def bfbc2_shims[] = {
    /* D3DX9_42 extras (D3DXGetShaderConstantTableEx & D3DXSaveTextureToFileInMemory are registered in ac_d3dx9/fc2_d3dx9) */
    { "d3dx9_42.dll", "D3DXFloat16To32Array", shim_D3DXFloat16To32Array },
    { "d3dx9_42.dll", "D3DXFloat32To16Array", shim_D3DXFloat32To16Array },
    /* D3DX10_42 / D3DX11_42 / D3DCompiler_42 (unused in DxVersion=9) */
    { "d3dx10_42.dll", "D3DX10SaveTextureToFileA", shim_e_fail_3 },
    { "d3dx10_42.dll", "D3DX10SaveTextureToMemory", shim_e_fail_4 },
    { "d3dx10_42.dll", "D3DX10CreateTextureFromMemory", shim_e_fail_6 },
    { "d3dx11_42.dll", "D3DX11CreateTextureFromMemory", shim_e_fail_6 },
    { "d3dx11_42.dll", "D3DX11SaveTextureToMemory", shim_e_fail_4 },
    { "d3dx11_42.dll", "D3DX11CompileFromFileA", shim_e_fail_11 },
    { "d3dcompiler_42.dll", "D3DReflect", shim_e_fail_4 },
    /* GDI+ */
    { "gdiplus.dll", "GdiplusStartup", shim_GdiplusStartup },
    { "gdiplus.dll", "GdiplusShutdown", shim_GdiplusShutdown },
    { "gdiplus.dll", "GdipAlloc", shim_GdipAlloc },
    { "gdiplus.dll", "GdipFree", shim_GdipFree },
    { "gdiplus.dll", "GdipDisposeImage", shim_GdipDisposeImage },
    { "gdiplus.dll", "GdipCreateBitmapFromStream", shim_GdipErr2 },
    { "gdiplus.dll", "GdipCreateBitmapFromStreamICM", shim_GdipErr2 },
    { "gdiplus.dll", "GdipCloneImage", shim_GdipErr2 },
    { "gdiplus.dll", "GdipCreateHBITMAPFromBitmap", shim_GdipErr3 },
    /* WinHTTP (offline) */
    { "winhttp.dll", "WinHttpOpen", shim_winhttp_null_5 },
    { "winhttp.dll", "WinHttpConnect", shim_winhttp_null_4 },
    { "winhttp.dll", "WinHttpOpenRequest", shim_winhttp_null_7 },
    { "winhttp.dll", "WinHttpSendRequest", shim_winhttp_null_7 },
    { "winhttp.dll", "WinHttpReceiveResponse", shim_winhttp_null_2 },
    { "winhttp.dll", "WinHttpQueryHeaders", shim_winhttp_null_6 },
    { "winhttp.dll", "WinHttpQueryDataAvailable", shim_winhttp_null_2 },
    { "winhttp.dll", "WinHttpReadData", shim_winhttp_null_4 },
    { "winhttp.dll", "WinHttpSetStatusCallback", shim_winhttp_null_4 },
    { "winhttp.dll", "WinHttpCloseHandle", shim_WinHttpCloseHandle },
    /* Misc Win32 & DirectSound Capture */
    { "netapi32.dll", "Netbios", shim_Netbios },
    { "msimg32.dll", "AlphaBlend", shim_AlphaBlend },
    { "comdlg32.dll", "GetOpenFileNameA", shim_GetOpenFileNameA },
    { "dsound.dll", "#9", shim_DSound_GetDeviceID },
    { "dsound.dll", "GetDeviceID", shim_DSound_GetDeviceID },
    { "user32.dll", "FindWindowA", shim_FindWindowA },
    { "user32.dll", "ToAscii", shim_ToAscii },
    { "user32.dll", "MapVirtualKeyA", shim_MapVirtualKeyA },
    { "user32.dll", "GetSysColor", shim_GetSysColor },
    { "gdi32.dll", "BitBlt", shim_BitBlt },
    { "ws2_32.dll", "#53", shim_WS2_getservbyname },
    { "comctl32.dll", "#17", shim_InitCommonControls },
    /* Bink extras */
    { "binkw32.dll", "_BinkGoto@12", shim__BinkGoto_12 },
    { "binkw32.dll", "_BinkOpenWaveOut@4", shim__BinkOpenWaveOut_4 },
    { "binkw32.dll", "_BinkRegisterFrameBuffers@8", shim__BinkRegisterFrameBuffers_8 },
    /* KERNEL32 extras */
    { "kernel32.dll", "GetComputerNameA", shim_GetComputerNameA },
    { "kernel32.dll", "lstrcmpiA", shim_lstrcmpiA },
    { "kernel32.dll", "GetDiskFreeSpaceA", shim_GetDiskFreeSpaceA },
    { "kernel32.dll", "GetVolumeInformationA", shim_GetVolumeInformationA },
    { "kernel32.dll", "GetLogicalDrives", shim_GetLogicalDrives },
    { "kernel32.dll", "MulDiv", shim_MulDiv },
    { "kernel32.dll", "FlushInstructionCache", shim_FlushInstructionCache },
    { "kernel32.dll", "GlobalFree", shim_GlobalFree },
    { "kernel32.dll", "SetHandleInformation", shim_SetHandleInformation },
    { "kernel32.dll", "QueueUserAPC", shim_QueueUserAPC },
    { "kernel32.dll", "SearchPathA", shim_SearchPathA },
    { "kernel32.dll", "OpenSemaphoreA", shim_OpenSemaphoreA },
    { "kernel32.dll", "FileTimeToDosDateTime", shim_FileTimeToDosDateTime },
    { "kernel32.dll", "DosDateTimeToFileTime", shim_DosDateTimeToFileTime },
    { "kernel32.dll", "CreateToolhelp32Snapshot", shim_CreateToolhelp32Snapshot },
    { "kernel32.dll", "Module32First", shim_Module32First },
    { "kernel32.dll", "Module32Next", shim_Module32Next },
    /* PSAPI */
    { "psapi.dll", "EnumProcessModules", shim_EnumProcessModules },
    { "psapi.dll", "GetModuleFileNameExA", shim_GetModuleFileNameExA },
    { "psapi.dll", "EnumProcesses", shim_EnumProcesses },
    { "psapi.dll", "GetProcessMemoryInfo", shim_GetProcessMemoryInfo },
    /* ADVAPI32 */
    { "advapi32.dll", "ConvertStringSecurityDescriptorToSecurityDescriptorA", shim_ConvertStrSecDesc },
    { "advapi32.dll", "GetCurrentHwProfileA", shim_GetCurrentHwProfileA },
    { "advapi32.dll", "RegDeleteValueA", shim_RegDeleteValueA },
    { "advapi32.dll", "RegEnumValueA", shim_RegEnumValueA },
    { "advapi32.dll", "RegEnumKeyExA", shim_RegEnumKeyExA },
    { "advapi32.dll", "RegSetValueExW", shim_RegSetValueExW },
    /* USER32 extras */
    { "user32.dll", "GetWindowInfo", shim_GetWindowInfo },
    { "user32.dll", "GetWindowPlacement", shim_GetWindowPlacement },
    { "user32.dll", "GetMessageA", shim_GetMessageA },
    { "user32.dll", "SetActiveWindow", shim_SetActiveWindow },
    { "user32.dll", "GetWindowTextA", shim_GetWindowTextA },
    { "user32.dll", "DrawIconEx", shim_u32_ok_9 },
    { "user32.dll", "FrameRect", shim_u32_ok_3 },
    { "user32.dll", "FillRect", shim_u32_ok_3 },
    { "user32.dll", "InvertRect", shim_u32_ok_2 },
    { "user32.dll", "DrawTextExA", shim_u32_ok_6 },
    { "user32.dll", "DialogBoxIndirectParamA", shim_u32_zero_5 },
    { "user32.dll", "CreateDialogIndirectParamA", shim_u32_zero_5 },
    { "user32.dll", "CreateDialogParamA", shim_u32_zero_5 },
    { "user32.dll", "EndDialog", shim_u32_ok_2 },
    { "user32.dll", "GetDlgItemTextA", shim_u32_zero_4 },
    { "user32.dll", "GetDlgItemTextW", shim_u32_zero_4 },
    { "user32.dll", "SetDlgItemTextA", shim_u32_ok_3 },
    { "user32.dll", "GetDlgItem", shim_u32_zero_2 },
    { "user32.dll", "IsDialogMessageA", shim_u32_zero_2 },
    { "user32.dll", "MessageBeep", shim_u32_ok_1 },
    { "user32.dll", "CloseWindow", shim_u32_ok_1 },
    { "user32.dll", "LoadBitmapA", shim_u32_zero_2 },
    { "user32.dll", "LoadImageA", shim_u32_zero_6 },
    { "user32.dll", "GetSysColorBrush", shim_GetSysColorBrush },
    { "user32.dll", "EnableWindow", shim_u32_ok_2 },
    { "user32.dll", "GetParent", shim_u32_zero_1 },
    { "user32.dll", "GetWindow", shim_u32_zero_2 },
    { "user32.dll", "MapWindowPoints", shim_u32_zero_4 },
    { "user32.dll", "InvalidateRect", shim_u32_ok_3 },
    { "user32.dll", "RedrawWindow", shim_u32_ok_4 },
    { "user32.dll", "OpenClipboard", shim_u32_zero_1 },
    { "user32.dll", "EmptyClipboard", shim_u32_ok_0 },
    { "user32.dll", "SetClipboardData", shim_u32_zero_2 },
    { "user32.dll", "CloseClipboard", shim_u32_ok_0 },
    { "user32.dll", "DestroyIcon", shim_u32_ok_1 },
    /* GDI32 extras */
    { "gdi32.dll", "LineTo", shim_u32_ok_3 },
    { "gdi32.dll", "MoveToEx", shim_u32_ok_4 },
    { "gdi32.dll", "GdiFlush", shim_u32_ok_0 },
    { "gdi32.dll", "ExtEscape", shim_u32_zero_6 },
    { "gdi32.dll", "CreateDCA", shim_u32_ok_4 },
    { "gdi32.dll", "CreatePen", shim_u32_ok_3 },
    { "gdi32.dll", "SetBkColor", shim_u32_zero_2 },
    { "gdi32.dll", "SetTextColor", shim_u32_zero_2 },
    { "gdi32.dll", "SetMapMode", shim_u32_ok_2 },
    { "gdi32.dll", "SetBkMode", shim_u32_ok_2 },
    { "gdi32.dll", "CreateSolidBrush", shim_u32_ok_1 },
    { "gdi32.dll", "Rectangle", shim_u32_ok_5 },
    { "gdi32.dll", "CreateRectRgn", shim_CreateRectRgn },
    { "gdi32.dll", "SelectClipRgn", shim_u32_ok_2 },
    { "gdi32.dll", "SetViewportOrgEx", shim_u32_ok_4 },
    { "gdi32.dll", "OffsetViewportOrgEx", shim_u32_ok_4 },
    { "gdi32.dll", "CreateDIBSection", shim_CreateDIBSection },
    { "gdi32.dll", "GetObjectA", shim_u32_zero_3 },
    { "gdi32.dll", "CreateFontIndirectA", shim_u32_ok_1 },
    /* WINMM waveIn/waveOut (VOIP disabled) */
    { "winmm.dll", "waveInGetNumDevs", shim_u32_zero_0 },
    { "winmm.dll", "waveOutGetNumDevs", shim_u32_zero_0 },
    { "winmm.dll", "waveInGetDevCapsA", shim_mm_nodriver_3 },
    { "winmm.dll", "waveOutGetDevCapsA", shim_mm_nodriver_3 },
    { "winmm.dll", "waveInOpen", shim_mm_nodriver_6 },
    { "winmm.dll", "waveOutOpen", shim_mm_nodriver_6 },
    { "winmm.dll", "waveInClose", shim_mm_nodriver_1 },
    { "winmm.dll", "waveOutClose", shim_mm_nodriver_1 },
    { "winmm.dll", "waveInReset", shim_mm_nodriver_1 },
    { "winmm.dll", "waveOutReset", shim_mm_nodriver_1 },
    { "winmm.dll", "waveInPrepareHeader", shim_mm_nodriver_3 },
    { "winmm.dll", "waveOutPrepareHeader", shim_mm_nodriver_3 },
    { "winmm.dll", "waveInUnprepareHeader", shim_mm_nodriver_3 },
    { "winmm.dll", "waveOutUnprepareHeader", shim_mm_nodriver_3 },
    { "winmm.dll", "waveInAddBuffer", shim_mm_nodriver_3 },
    { "winmm.dll", "waveInStart", shim_mm_nodriver_1 },
    { "winmm.dll", "waveInStop", shim_mm_nodriver_1 },
    { "winmm.dll", "waveInGetPosition", shim_mm_nodriver_3 },
    { "winmm.dll", "waveInMessage", shim_mm_nodriver_4 },
    { "winmm.dll", "waveOutMessage", shim_mm_nodriver_4 },
    { "winmm.dll", "waveOutWrite", shim_mm_nodriver_3 },
    { "winmm.dll", "waveOutSetVolume", shim_u32_zero_2 },
    /* IPHLPAPI / DBGHELP / OLE32 / WS2_32 extras */
    { "iphlpapi.dll", "GetAdaptersInfo", shim_GetAdaptersInfo },
    { "iphlpapi.dll", "GetAdaptersAddresses", shim_GetAdaptersAddresses },
    { "iphlpapi.dll", "IcmpCreateFile", shim_u32_zero_0 },
    { "iphlpapi.dll", "IcmpCloseHandle", shim_u32_ok_1 },
    { "iphlpapi.dll", "IcmpSendEcho2", shim_u32_zero_11 },
    { "dbghelp.dll", "SymFunctionTableAccess64", shim_u32_zero_3 },
    { "dbghelp.dll", "StackWalk64", shim_u32_zero_9 },
    { "dbghelp.dll", "SymGetModuleBase64", shim_u32_zero_3 },
    { "dbghelp.dll", "EnumerateLoadedModules", shim_u32_zero_3 },
    { "dbghelp.dll", "MiniDumpWriteDump", shim_u32_zero_7 },
    { "ole32.dll", "CreateStreamOnHGlobal", shim_CreateStreamOnHGlobal },
    { "ole32.dll", "CoSetProxyBlanket", shim_CoSetProxyBlanket },
    { "ws2_32.dll", "WSACreateEvent", shim_WSACreateEvent },
    { "ws2_32.dll", "WSACloseEvent", shim_WSACloseEvent },
    { "ws2_32.dll", "WSASetEvent", shim_WSASetEvent },
    { "ws2_32.dll", "WSAResetEvent", shim_WSAResetEvent },
    { "ws2_32.dll", "WSAWaitForMultipleEvents", shim_WSAWaitForMultipleEvents },
    { "ws2_32.dll", "WSAIoctl", shim_ws2_err_9 },
    { "ws2_32.dll", "WSAGetOverlappedResult", shim_u32_zero_5 },
    { "ws2_32.dll", "WSARecvFrom", shim_ws2_err_9 },
    { "ws2_32.dll", "WSARecv", shim_ws2_err_7 },
    { "powrprof.dll", "CallNtPowerInformation", shim_CallNtPowerInformation },
};

void bfbc2_shims_register(void) {
    tm_register_shims(bfbc2_shims, sizeof bfbc2_shims / sizeof bfbc2_shims[0]);
    seed_default_settings_ini();
}
