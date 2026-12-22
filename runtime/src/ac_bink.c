/*
 * ac_bink.c - binkw32.dll. First boot stage: BinkOpen reports that a movie cannot be
 * opened, so the game skips its videos (intro logos, cinematics). A real decoder
 * (the game's own binkw32.dll, lifted) comes later.
 */
#include "tmrt.h"
static void shim__BinkOpen_8(void) {
    uint32_t src = ARG(0), flags = ARG(1);
    if ((flags & 0x04800000u) || src < 0x10000u)
        TM_INFO("BinkOpen(handle/mem=%08X, flags=%08X) -> dummy 1-frame BINK (clean skip)", src, flags);
    else
        TM_INFO("BinkOpen(%s, %08X) -> dummy 1-frame BINK (clean skip)", ARGS(0) ? ARGS(0) : "", flags);
    /* Return a minimal clean-room 1-frame BINK struct (Width=64, Height=64, Frames=1, FrameNum=1,
     * ReadError=0) so Frostbite's movie player cleanly marks isDone=true on frame 1 and advances. */
    uint32_t bink = tm_galloc(128);
    if (bink) {
        wr32(bink + 0x00, 64); /* Width */
        wr32(bink + 0x04, 64); /* Height */
        wr32(bink + 0x08, 1);  /* Frames */
        wr32(bink + 0x0C, 1);  /* FrameNum == Frames -> done immediately */
        wr32(bink + 0x10, 1);  /* LastFrameNum */
        wr32(bink + 0x14, 30); /* FrameRate */
        wr32(bink + 0x18, 1);  /* FrameRateDiv */
        wr32(bink + 0x1C, 0);  /* ReadError = 0 */
    }
    RET(bink, 2);
}
static void shim__BinkClose_4(void) {
    uint32_t bink = ARG(0);
    if (bink) tm_gfree(bink);
    RET(0, 1);
}
static void shim__BinkSetSoundSystem_8(void) { RET(1, 2); }
static void shim__BinkOpenDirectSound_4(void) { RET(0, 1); }
static void shim__BinkSetMemory_8(void) { RET(0, 2); }
static void shim__BinkSetSoundTrack_8(void) { RET(0, 2); }
static void shim__BinkSetVolume_12(void) { RET(0, 3); }
static void shim__BinkPause_8(void) { RET(0, 2); }
static void shim__BinkWait_4(void) { RET(0, 1); }
static uint32_t g_fb_out;
static void shim__BinkDoFrame_4(void) {
    {static int n; if(n++<3) TM_INFO("BinkDoFrame fb=%X",g_fb_out);}
    if (g_fb_out) {
        uint32_t yw=rd32(g_fb_out+0x04), yh=rd32(g_fb_out+0x08);
        uint32_t cw=rd32(g_fb_out+0x0C), ch=rd32(g_fb_out+0x10);
        for (uint32_t f=0;f<2;f++) {
            uint32_t base=g_fb_out+0x18+f*0x30;
            uint32_t yb=rd32(base+0x04), yp=rd32(base+0x08);
            uint32_t rb=rd32(base+0x10), rp=rd32(base+0x14);
            uint32_t bb=rd32(base+0x1C), bp=rd32(base+0x20);
            if (yb) for (uint32_t y=0;y<yh;y++) memset(G2H(yb+y*(yp?yp:yw)),0,yw);
            if (rb) for (uint32_t y=0;y<ch;y++) memset(G2H(rb+y*(rp?rp:cw)),128,cw);
            if (bb) for (uint32_t y=0;y<ch;y++) memset(G2H(bb+y*(bp?bp:cw)),128,cw);
        }
    }
    RET(0, 1);
}
static void shim__BinkRegisterFrameBuffers_8(void) { g_fb_out=ARG(1);
    TM_INFO("BinkRegister fb=%X y0=%X r0=%X b0=%X",g_fb_out,rd32(g_fb_out+0x1C),rd32(g_fb_out+0x28),rd32(g_fb_out+0x34)); RET(0,2); }
static void shim__BinkGetRects_8(void){ RET(0,2); }
static void shim__BinkGoto_12(void){ RET(0,3); }
static void shim__BinkGetKeyFrame_12(void){ RET(1,3); }
static void shim__BinkGetRealtime_12(void){ RET(0,3); }
static void shim__BinkControlBackgroundIO_8(void){ RET(0,2); }
static void shim__BinkOpenMiles_4(void){ RET(0,1); }
static void shim__BinkSetMixBinVolumes_20(void){ RET(0,5); }
static void shim__BinkNextFrame_4(void) { RET(0, 1); }
static void shim__BinkShouldSkip_4(void) { RET(0, 1); }
static void shim__BinkGetFrameBuffersInfo_8(void) {
    uint32_t out = ARG(1);
    g_fb_out = out;
    if (out) {
        memset(G2H(out), 0, 0x78);
        wr32(out + 0x00, 2);  /* TotalFrames (double-buffered 0/1) */
        wr32(out + 0x04, 64); /* YABufferWidth */
        wr32(out + 0x08, 64); /* YABufferHeight */
        wr32(out + 0x0C, 32); /* cRcBBufferWidth */
        wr32(out + 0x10, 32); /* cRcBBufferHeight */
        wr32(out + 0x14, 0);  /* FrameNum */
        for (uint32_t f = 0; f < 2; f++) {
            uint32_t base = out + 0x18 + f * 0x30;
            wr32(base + 0x00, 1); /* YPlane.Allocate */
            wr32(base + 0x0C, 1); /* cRPlane.Allocate */
            wr32(base + 0x18, 1); /* cBPlane.Allocate */
            wr32(base + 0x24, 0); /* APlane.Allocate */
        }
    }
    RET(0, 2);
}
static void shim__BinkCopyToBuffer_28(void) {
    uint32_t dest=ARG(1), pitch=ARG(2), height=ARG(3);
    TM_INFO("BinkCopyToBuffer dest=%X pitch=%u h=%u flags=%X",dest,pitch,height,ARG(6));
    if (dest && pitch && height && pitch<8192 && height<4096)
        for (uint32_t y=0;y<height;y++) memset(G2H(dest+y*pitch),0,pitch);
    RET(0, 7);
}
#define B(n, s) { "binkw32.dll", "_" #n "@" #s, shim__##n##_##s }
static const tm_shim_def bink_shims[] = {
    B(BinkOpen, 8), B(BinkClose, 4), B(BinkSetSoundSystem, 8), B(BinkOpenDirectSound, 4), B(BinkSetMemory, 8),
    B(BinkSetSoundTrack, 8), B(BinkSetVolume, 12), B(BinkPause, 8), B(BinkWait, 4), B(BinkDoFrame, 4),
    B(BinkNextFrame, 4), B(BinkRegisterFrameBuffers, 8), B(BinkGetRects, 8), B(BinkGoto, 12), B(BinkGetKeyFrame, 12), B(BinkGetRealtime, 12), B(BinkControlBackgroundIO, 8), B(BinkOpenMiles, 4), B(BinkSetMixBinVolumes, 20), B(BinkShouldSkip, 4), B(BinkGetFrameBuffersInfo, 8), B(BinkCopyToBuffer, 28),
};
void ac_bink_register(void) { tm_register_shims(bink_shims, sizeof bink_shims / sizeof bink_shims[0]); }
