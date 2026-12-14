/*
 * ac_d3dx9.c - the two d3dx9_36.dll functions AssassinsCreed_Dx9.exe imports.
 *
 * D3DXGetShaderConstantTable parses the CTAB comment block of compiled D3D9 shader
 * bytecode into an ID3DXConstantTable. Its reflection methods are implemented; the
 * Set* methods (which would write shader constants through the device) stop with a
 * diagnostic until the game is seen to use them.
 */
#define _GNU_SOURCE
#include "tmrt.h"
#include "tmcom.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define D3D_OK 0u
#define D3DERR_INVALIDCALL 0x8876086Cu
#define D3DXERR_INVALIDDATA 0x88760B59u

/* Host record of one table; all guest-visible data lives in one guest block:
 *   [CTAB copy][constant records: 48-byte D3DXCONSTANT_DESC each] */
typedef struct {
    uint32_t block, ctab, ctab_size;   /* guest VAs */
    uint32_t creator, version, nconst;
    uint32_t descs;                    /* guest array of D3DXCONSTANT_DESC (48 B), also the handles */
} ctable;

static tm_com_class c_ct;

/* D3DXHANDLE: one of our descriptor addresses, or a constant name (guest string). */
static int handle_index(ctable *t, uint32_t h) {
    if (!h) return -1;
    if (h >= t->descs && h < t->descs + 48u * t->nconst && !((h - t->descs) % 48u)) return (int)((h - t->descs) / 48u);
    const char *name = (const char *)G2H(h);
    for (uint32_t i = 0; i < t->nconst; i++) {
        const char *n = (const char *)G2H(rd32(t->descs + 48u * i));
        if (!strcmp(n, name)) return (int)i;
    }
    return -1;
}

static void ct_destroy(void *h) { ctable *t = h; tm_gfree(t->block); free(t); }
static void m_QueryInterface(void) { if (ARG(2)) wr32(ARG(2), 0); RET(E_NOINTERFACE, 3); }
static void m_AddRef(void) { RET(tm_com_addref(ARG(0)), 1); }
static void m_Release(void) { RET(tm_com_release(ARG(0), ct_destroy), 1); }
static void m_GetBufferPointer(void) { ctable *t = tm_com_host(ARG(0)); RET(t->ctab, 1); }
static void m_GetBufferSize(void) { ctable *t = tm_com_host(ARG(0)); RET(t->ctab_size, 1); }
/* GetDesc(D3DXCONSTANTTABLE_DESC*): Creator, Version, Constants */
static void m_GetDesc(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t d = ARG(1);
    if (!d) RET(D3DERR_INVALIDCALL, 2);
    wr32(d, t->creator); wr32(d + 4, t->version); wr32(d + 8, t->nconst);
    RET(D3D_OK, 2);
}
/* GetConstantDesc(handle, D3DXCONSTANT_DESC*, UINT *count) */
static void m_GetConstantDesc(void) {
    ctable *t = tm_com_host(ARG(0));
    int i = handle_index(t, ARG(1));
    if (i < 0) RET(D3DERR_INVALIDCALL, 4);
    if (ARG(2)) memcpy(G2H(ARG(2)), G2H(t->descs + 48u * (uint32_t)i), 48);
    if (ARG(3)) wr32(ARG(3), 1);
    RET(D3D_OK, 4);
}
/* GetSamplerIndex(handle): register index of a sampler constant, or -1 */
static void m_GetSamplerIndex(void) {
    ctable *t = tm_com_host(ARG(0));
    int i = handle_index(t, ARG(1));
    if (i < 0 || rd32(t->descs + 48u * (uint32_t)i + 4) != 3) RET(0xFFFFFFFFu, 2);   /* D3DXRS_SAMPLER */
    RET(rd32(t->descs + 48u * (uint32_t)i + 8), 2);
}
/* GetConstant(parent, index): top-level constants only (no struct members) */
static void m_GetConstant(void) {
    ctable *t = tm_com_host(ARG(0));
    if (ARG(1)) RET(0, 3);
    if (ARG(2) >= t->nconst) RET(0, 3);
    RET(t->descs + 48u * ARG(2), 3);
}
static void m_GetConstantByName(void) {
    ctable *t = tm_com_host(ARG(0));
    if (ARG(1) || !ARG(2)) RET(0, 3);
    int i = handle_index(t, ARG(2));
    RET(i < 0 ? 0 : t->descs + 48u * (uint32_t)i, 3);
}
static void m_GetConstantElement(void) {
    ctable *t = tm_com_host(ARG(0));
    int i = handle_index(t, ARG(1));
    if (i < 0) RET(0, 3);
    RET(ARG(2) == 0 ? t->descs + 48u * (uint32_t)i : 0, 3);
}
static uint32_t ct_dev_call(uint32_t dev, int slot, uint32_t a1, uint32_t a2, uint32_t a3) {
    if (!dev) return D3DERR_INVALIDCALL;
    uint32_t vt = rd32(dev);
    uint32_t fn = rd32(vt + (uint32_t)slot * 4u);
    uint32_t args[4] = { dev, a1, a2, a3 };
    return tm_call_guest_v(fn, 4, args);
}

static uint32_t ct_set_floats(ctable *t, uint32_t dev, int idx, const float *vals, uint32_t nfloats) {
    if (idx < 0 || !dev || !vals) return D3DERR_INVALIDCALL;
    uint32_t d = t->descs + 48u * (uint32_t)idx;
    uint32_t reg_set = rd32(d + 4), reg_idx = rd32(d + 8), reg_cnt = rd32(d + 12);
    if (reg_set != 2 /* D3DXRS_FLOAT4 */ || reg_cnt == 0) return D3D_OK;
    uint32_t vecs = (nfloats + 3u) / 4u;
    if (vecs == 0) vecs = 1;
    if (vecs > reg_cnt) vecs = reg_cnt;
    uint32_t tmp = tm_galloc(vecs * 16u);
    memset(G2H(tmp), 0, vecs * 16u);
    uint32_t copy_f = nfloats < vecs * 4u ? nfloats : vecs * 4u;
    memcpy(G2H(tmp), vals, copy_f * 4u);
    int is_ps = ((t->version >> 16) == 0xFFFFu);
    uint32_t hr = ct_dev_call(dev, is_ps ? 109 : 94, reg_idx, tmp, vecs);
    tm_gfree(tmp);
    return hr;
}

static void m_SetDefaults(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1);
    if (t && dev) {
        for (uint32_t i = 0; i < t->nconst; i++) {
            uint32_t d = t->descs + 48u * i;
            uint32_t def = rd32(d + 44), bytes = rd32(d + 40);
            if (def && bytes >= 4) ct_set_floats(t, dev, (int)i, (const float *)G2H(def), bytes / 4u);
        }
    }
    RET(D3D_OK, 2);
}
static void m_SetValue(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pdata = ARG(3), bytes = ARG(4);
    int i = handle_index(t, h);
    if (i >= 0 && pdata && bytes >= 4) ct_set_floats(t, dev, i, (const float *)G2H(pdata), bytes / 4u);
    RET(D3D_OK, 5);
}
static void m_SetBool(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), val = ARG(3) ? 1u : 0u;
    int i = handle_index(t, h);
    if (i >= 0 && dev) {
        uint32_t d = t->descs + 48u * (uint32_t)i;
        uint32_t reg_set = rd32(d + 4), reg_idx = rd32(d + 8);
        int is_ps = ((t->version >> 16) == 0xFFFFu);
        if (reg_set == 0) {
            uint32_t tmp = tm_galloc(4); wr32(tmp, val);
            ct_dev_call(dev, is_ps ? 113 : 98, reg_idx, tmp, 1);
            tm_gfree(tmp);
        } else if (reg_set == 2) {
            float fv[4] = { val ? 1.0f : 0.0f, 0, 0, 0 };
            ct_set_floats(t, dev, i, fv, 4);
        }
    }
    RET(D3D_OK, 4);
}
static void m_SetBoolArray(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pb = ARG(3), cnt = ARG(4);
    int i = handle_index(t, h);
    if (i >= 0 && dev && pb && cnt) {
        uint32_t d = t->descs + 48u * (uint32_t)i;
        int is_ps = ((t->version >> 16) == 0xFFFFu);
        if (rd32(d + 4) == 0) ct_dev_call(dev, is_ps ? 113 : 98, rd32(d + 8), pb, cnt);
    }
    RET(D3D_OK, 5);
}
static void m_SetInt(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2); int32_t val = (int32_t)ARG(3);
    int i = handle_index(t, h);
    if (i >= 0 && dev) {
        uint32_t d = t->descs + 48u * (uint32_t)i;
        uint32_t reg_set = rd32(d + 4), reg_idx = rd32(d + 8);
        int is_ps = ((t->version >> 16) == 0xFFFFu);
        if (reg_set == 1) {
            uint32_t tmp = tm_galloc(16); memset(G2H(tmp), 0, 16); wr32(tmp, (uint32_t)val);
            ct_dev_call(dev, is_ps ? 111 : 96, reg_idx, tmp, 1);
            tm_gfree(tmp);
        } else if (reg_set == 2) {
            float fv[4] = { (float)val, 0, 0, 0 };
            ct_set_floats(t, dev, i, fv, 4);
        }
    }
    RET(D3D_OK, 4);
}
static void m_SetIntArray(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pn = ARG(3), cnt = ARG(4);
    int i = handle_index(t, h);
    if (i >= 0 && dev && pn && cnt) {
        uint32_t d = t->descs + 48u * (uint32_t)i;
        int is_ps = ((t->version >> 16) == 0xFFFFu);
        if (rd32(d + 4) == 1) ct_dev_call(dev, is_ps ? 111 : 96, rd32(d + 8), pn, (cnt + 3u) / 4u);
    }
    RET(D3D_OK, 5);
}
static void m_SetFloat(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), bits = ARG(3);
    float fv[4] = { 0, 0, 0, 0 }; memcpy(&fv[0], &bits, 4);
    int i = handle_index(t, h);
    if (i >= 0) ct_set_floats(t, dev, i, fv, 4);
    RET(D3D_OK, 4);
}
static void m_SetFloatArray(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pf = ARG(3), cnt = ARG(4);
    int i = handle_index(t, h);
    if (i >= 0 && pf && cnt) ct_set_floats(t, dev, i, (const float *)G2H(pf), cnt);
    RET(D3D_OK, 5);
}
static void m_SetVector(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pv = ARG(3);
    int i = handle_index(t, h);
    if (i >= 0 && pv) ct_set_floats(t, dev, i, (const float *)G2H(pv), 4);
    RET(D3D_OK, 4);
}
static void m_SetVectorArray(void) {
    ctable *t = tm_com_host(ARG(0)); uint32_t dev = ARG(1), h = ARG(2), pv = ARG(3), cnt = ARG(4);
    int i = handle_index(t, h);
    if (i >= 0 && pv && cnt) ct_set_floats(t, dev, i, (const float *)G2H(pv), cnt * 4u);
    RET(D3D_OK, 5);
}
static void ct_set_matrices(ctable *t, uint32_t dev, int i, uint32_t pm, uint32_t cnt, int transpose, int ptr_array) {
    if (i < 0 || !dev || !pm || !cnt) return;
    if (cnt > 256) cnt = 256;
    float *buf = malloc((size_t)cnt * 16u * sizeof(float));
    if (!buf) return;
    for (uint32_t k = 0; k < cnt; k++) {
        uint32_t src_va = ptr_array ? rd32(pm + k * 4u) : (pm + k * 64u);
        float m[16] = {0};
        if (src_va) memcpy(m, G2H(src_va), 64);
        if (transpose) {
            memcpy(buf + k * 16u, m, 64);
        } else {
            /* D3DXConstantTable::SetMatrix transposes row-major D3DXMATRIX into column-major registers */
            for (int r = 0; r < 4; r++)
                for (int c = 0; c < 4; c++)
                    buf[k * 16u + c * 4 + r] = m[r * 4 + c];
        }
    }
    ct_set_floats(t, dev, i, buf, cnt * 16u);
    free(buf);
}
static void m_SetMatrix(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), 1, 0, 0);
    RET(D3D_OK, 4);
}
static void m_SetMatrixArray(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), ARG(4), 0, 0);
    RET(D3D_OK, 5);
}
static void m_SetMatrixPointerArray(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), ARG(4), 0, 1);
    RET(D3D_OK, 5);
}
static void m_SetMatrixTranspose(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), 1, 1, 0);
    RET(D3D_OK, 4);
}
static void m_SetMatrixTransposeArray(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), ARG(4), 1, 0);
    RET(D3D_OK, 5);
}
static void m_SetMatrixTransposePointerArray(void) {
    ctable *t = tm_com_host(ARG(0));
    ct_set_matrices(t, ARG(1), handle_index(t, ARG(2)), ARG(3), ARG(4), 1, 1);
    RET(D3D_OK, 5);
}

static tm_shim_fn ct_methods[] = {
    m_QueryInterface, m_AddRef, m_Release, m_GetBufferPointer, m_GetBufferSize, m_GetDesc, m_GetConstantDesc,
    m_GetSamplerIndex, m_GetConstant, m_GetConstantByName, m_GetConstantElement,
    m_SetDefaults, m_SetValue, m_SetBool, m_SetBoolArray, m_SetInt, m_SetIntArray,
    m_SetFloat, m_SetFloatArray, m_SetVector, m_SetVectorArray,
    m_SetMatrix, m_SetMatrixArray, m_SetMatrixPointerArray,
    m_SetMatrixTranspose, m_SetMatrixTransposeArray, m_SetMatrixTransposePointerArray,
};
static const char *ct_names[] = {
    "QueryInterface", "AddRef", "Release", "GetBufferPointer", "GetBufferSize", "GetDesc", "GetConstantDesc",
    "GetSamplerIndex", "GetConstant", "GetConstantByName", "GetConstantElement", "SetDefaults", "SetValue",
    "SetBool", "SetBoolArray", "SetInt", "SetIntArray", "SetFloat", "SetFloatArray", "SetVector", "SetVectorArray",
    "SetMatrix", "SetMatrixArray", "SetMatrixPointerArray", "SetMatrixTranspose", "SetMatrixTransposeArray",
    "SetMatrixTransposePointerArray",
};

/* D3DXGetShaderConstantTable(const DWORD *function, ID3DXConstantTable **out) */
static void shim_D3DXGetShaderConstantTable(void) {
    uint32_t fn = ARG(0), out = ARG(1);
    if (!fn || !out) RET(D3DERR_INVALIDCALL, 2);
    wr32(out, 0);
    /* walk tokens: version, then comment blocks (0xFFFE | len<<16) until the end token */
    uint32_t p = fn + 4, ctab = 0, csize = 0;
    for (int guard = 0; guard < 100000; guard++) {
        uint32_t tok = rd32(p);
        if (tok == 0x0000FFFFu) break;
        if ((tok & 0xFFFF) == 0xFFFE) {
            uint32_t len = (tok >> 16) & 0x7FFF;
            if (len >= 1 && rd32(p + 4) == 0x42415443u) { ctab = p + 8; csize = (len - 1) * 4; break; }   /* 'CTAB' */
            p += 4 + 4 * len;
            continue;
        }
        p += 4;   /* instruction tokens: the comment, when present, precedes them */
        if ((tok & 0xFFFF0000u) != 0xFFFE0000u && guard > 4) break;
    }
    if (!ctab || csize < 28) RET(D3DXERR_INVALIDDATA, 2);
    /* D3DXSHADER_CONSTANTTABLE: Size, Creator, Version, Constants, ConstantInfo, Flags, Target */
    uint32_t creator = rd32(ctab + 4), version = rd32(ctab + 8), n = rd32(ctab + 12), info = rd32(ctab + 16);
    if (n > 4096 || info + 20u * n > csize) RET(D3DXERR_INVALIDDATA, 2);
    uint32_t block = tm_galloc(csize + 48u * n + 16);
    memcpy(G2H(block), G2H(ctab), csize);
    ctable *t = calloc(1, sizeof *t);
    t->block = block; t->ctab = block; t->ctab_size = csize; t->nconst = n;
    t->creator = creator ? block + creator : 0; t->version = version;
    t->descs = block + ((csize + 15u) & ~15u);
    for (uint32_t i = 0; i < n; i++) {
        /* D3DXSHADER_CONSTANTINFO: Name, RegisterSet(16), RegisterIndex(16), RegisterCount(16), Reserved(16), TypeInfo, DefaultValue */
        uint32_t ci = block + info + 20u * i;
        uint32_t name = rd32(ci), set = rd16(ci + 4), idx = rd16(ci + 6), cnt = rd16(ci + 8), ti = rd32(ci + 12), def = rd32(ci + 16);
        /* D3DXSHADER_TYPEINFO: Class(16) Type(16) Rows(16) Columns(16) Elements(16) StructMembers(16) StructMemberInfo */
        uint32_t tb = block + ti;
        uint32_t cls = ti ? rd16(tb) : 0, type = ti ? rd16(tb + 2) : 0, rows = ti ? rd16(tb + 4) : 0, cols = ti ? rd16(tb + 6) : 0;
        uint32_t elems = ti ? rd16(tb + 8) : 1, members = ti ? rd16(tb + 10) : 0;
        uint32_t d = t->descs + 48u * i;
        wr32(d, block + name); wr32(d + 4, set); wr32(d + 8, idx); wr32(d + 12, cnt);
        wr32(d + 16, cls); wr32(d + 20, type); wr32(d + 24, rows); wr32(d + 28, cols);
        wr32(d + 32, elems ? elems : 1); wr32(d + 36, members);
        wr32(d + 40, 4u * rows * cols * (elems ? elems : 1));
        wr32(d + 44, def ? block + def : 0);
    }
    wr32(out, tm_com_new(&c_ct, t));
    RET(D3D_OK, 2);
}

/* D3DXCheckTextureRequirements(device, UINT *w, UINT *h, UINT *levels, usage, D3DFORMAT *fmt, pool):
 * every size and the common formats are supported by the Vulkan backend; clamp the mip count. */
static void shim_D3DXCheckTextureRequirements(void) {
    uint32_t pw = ARG(1), ph = ARG(2), pl = ARG(3);
    uint32_t w = pw ? rd32(pw) : 256, h = ph ? rd32(ph) : 256;
    if (!w) w = 256;
    if (!h) h = 256;
    if (pw) wr32(pw, w);
    if (ph) wr32(ph, h);
    if (pl) {
        uint32_t m = 1, s = w > h ? w : h; while (s > 1) { s >>= 1; m++; }
        uint32_t want = rd32(pl);
        wr32(pl, (!want || want > m) ? m : want);
    }
    RET(D3D_OK, 7);
}

static void shim_D3DXGetShaderConstantTableEx(void) {
    /* D3DXGetShaderConstantTableEx(const DWORD *pFunction, DWORD Flags, ID3DXConstantTable **ppConstantTable) */
    uint32_t fn = ARG(0), out = ARG(2);
    if (!fn || !out) RET(D3DERR_INVALIDCALL, 3);
    wr32(out, 0);
    uint32_t p = fn + 4, ctab = 0, csize = 0;
    for (int guard = 0; guard < 100000; guard++) {
        uint32_t tok = rd32(p);
        if (tok == 0x0000FFFFu) break;
        if ((tok & 0xFFFF) == 0xFFFE) {
            uint32_t len = (tok >> 16) & 0x7FFF;
            if (len >= 1 && rd32(p + 4) == 0x42415443u) { ctab = p + 8; csize = (len - 1) * 4; break; }
            p += 4 + 4 * len;
            continue;
        }
        p += 4;
        if ((tok & 0xFFFF0000u) != 0xFFFE0000u && guard > 4) break;
    }
    if (!ctab || csize < 28) RET(D3DXERR_INVALIDDATA, 3);
    uint32_t creator = rd32(ctab + 4), version = rd32(ctab + 8), n = rd32(ctab + 12), info = rd32(ctab + 16);
    if (n > 4096 || info + 20u * n > csize) RET(D3DXERR_INVALIDDATA, 3);
    uint32_t block = tm_galloc(csize + 48u * n + 16);
    memcpy(G2H(block), G2H(ctab), csize);
    ctable *t = calloc(1, sizeof *t);
    t->block = block; t->ctab = block; t->ctab_size = csize; t->nconst = n;
    t->creator = creator ? block + creator : 0; t->version = version;
    t->descs = block + ((csize + 15u) & ~15u);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t ci = block + info + 20u * i;
        uint32_t name = rd32(ci), set = rd16(ci + 4), idx = rd16(ci + 6), cnt = rd16(ci + 8), ti = rd32(ci + 12), def = rd32(ci + 16);
        uint32_t tb = block + ti;
        uint32_t cls = ti ? rd16(tb) : 0, type = ti ? rd16(tb + 2) : 0, rows = ti ? rd16(tb + 4) : 0, cols = ti ? rd16(tb + 6) : 0;
        uint32_t elems = ti ? rd16(tb + 8) : 1, members = ti ? rd16(tb + 10) : 0;
        uint32_t d = t->descs + 48u * i;
        wr32(d, block + name); wr32(d + 4, set); wr32(d + 8, idx); wr32(d + 12, cnt);
        wr32(d + 16, cls); wr32(d + 20, type); wr32(d + 24, rows); wr32(d + 28, cols);
        wr32(d + 32, elems ? elems : 1); wr32(d + 36, members);
        wr32(d + 40, 4u * rows * cols * (elems ? elems : 1));
        wr32(d + 44, def ? block + def : 0);
    }
    wr32(out, tm_com_new(&c_ct, t));
    RET(D3D_OK, 3);
}

static const tm_shim_def d3dx_shims[] = {
    TM_SHIM("d3dx9_36.dll", D3DXGetShaderConstantTable), TM_SHIM("d3dx9_36.dll", D3DXCheckTextureRequirements),
    TM_SHIM("d3dx9_37.dll", D3DXGetShaderConstantTable), TM_SHIM("d3dx9_37.dll", D3DXGetShaderConstantTableEx),
    TM_SHIM("d3dx9_37.dll", D3DXCheckTextureRequirements),
    TM_SHIM("d3dx9_42.dll", D3DXGetShaderConstantTable), TM_SHIM("d3dx9_42.dll", D3DXGetShaderConstantTableEx),
    TM_SHIM("d3dx9_42.dll", D3DXCheckTextureRequirements),
};
void ac_d3dx9_register(void) {
    c_ct = (tm_com_class){ "ID3DXConstantTable", (int)(sizeof ct_methods / sizeof ct_methods[0]), ct_methods, ct_names, 0x43544142, 0, 0 };
    tm_register_shims(d3dx_shims, sizeof d3dx_shims / sizeof d3dx_shims[0]);
}
