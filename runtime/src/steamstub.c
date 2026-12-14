/*
 * steamstub.c - Clean-room transparent in-RAM SteamStub v2.1 & v3.1 (x86-32) unpacker.
 *
 * Never modifies the user's PE32 executable on disk. When a mapped PE32 image has a
 * self-contained SteamStub .bind wrapper (v2.1 or v3.1), decrypts the .text payload
 * in guest RAM with FIPS-197 AES-256-CBC and updates g_image.entry to the original
 * entry point (OEP). DRM-free / already-unpacked executables are left untouched.
 */
#include "tmrt.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* ---- FIPS-197 AES-256 decryption (ECB & CBC) ---- */
static const uint8_t sbox[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t rsbox[256] = {
    0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
    0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
    0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
    0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
    0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
    0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
    0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
    0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
    0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
    0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
    0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
    0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
    0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
    0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
    0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
    0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
};

static uint8_t xtime(uint8_t x) { return (uint8_t)((x << 1) ^ (((x >> 7) & 1) * 0x1b)); }
static uint8_t gmul(uint8_t x, uint8_t y) {
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) {
        if (y & 1) r ^= x;
        x = xtime(x);
        y >>= 1;
    }
    return r;
}

static void aes256_expand_key(const uint8_t key[32], uint8_t rk[240]) {
    memcpy(rk, key, 32);
    uint8_t rcon = 1;
    for (int i = 8; i < 60; i++) {
        uint8_t t[4];
        memcpy(t, rk + (i - 1) * 4, 4);
        if (i % 8 == 0) {
            uint8_t tmp = t[0];
            t[0] = sbox[t[1]] ^ rcon;
            t[1] = sbox[t[2]];
            t[2] = sbox[t[3]];
            t[3] = sbox[tmp];
            rcon = xtime(rcon);
        } else if (i % 8 == 4) {
            for (int j = 0; j < 4; j++) t[j] = sbox[t[j]];
        }
        for (int j = 0; j < 4; j++) rk[i * 4 + j] = rk[(i - 8) * 4 + j] ^ t[j];
    }
}

static void aes256_dec_block(const uint8_t rk[240], const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ rk[14 * 16 + i];
    for (int r = 13; r >= 0; r--) {
        uint8_t t;
        t = s[13]; s[13] = s[9]; s[9] = s[5]; s[5] = s[1]; s[1] = t;
        t = s[2]; s[2] = s[10]; s[10] = t; t = s[6]; s[6] = s[14]; s[14] = t;
        t = s[3]; s[3] = s[7]; s[7] = s[11]; s[11] = s[15]; s[15] = t;
        for (int i = 0; i < 16; i++) s[i] = rsbox[s[i]] ^ rk[r * 16 + i];
        if (r > 0) {
            for (int c = 0; c < 4; c++) {
                uint8_t *col = s + c * 4;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                col[0] = gmul(a0, 0x0e) ^ gmul(a1, 0x0b) ^ gmul(a2, 0x0d) ^ gmul(a3, 0x09);
                col[1] = gmul(a0, 0x09) ^ gmul(a1, 0x0e) ^ gmul(a2, 0x0b) ^ gmul(a3, 0x0d);
                col[2] = gmul(a0, 0x0d) ^ gmul(a1, 0x09) ^ gmul(a2, 0x0e) ^ gmul(a3, 0x0b);
                col[3] = gmul(a0, 0x0b) ^ gmul(a1, 0x0d) ^ gmul(a2, 0x09) ^ gmul(a3, 0x0e);
            }
        }
    }
    memcpy(out, s, 16);
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void rolling_xor_decode(const uint8_t *src, uint8_t *dst, size_t nbytes, uint32_t init_key) {
    uint32_t k = init_key;
    for (size_t i = 0; i + 4 <= nbytes; i += 4) {
        uint32_t c = le32(src + i);
        put_le32(dst + i, c ^ k);
        k = c;
    }
}

/* Locate MSVC x86 WinMainCRTStartup dynamically in decrypted .text:
 * pattern: E8 <rel32 to __security_init_cookie> E9 <rel32 to __tmainCRTStartup>
 * where __security_init_cookie references DEFAULT_SECURITY_COOKIE (0xBB40E64E). */
static uint32_t find_msvc_oep(uint32_t text_va, uint32_t text_sz) {
    const uint8_t *code = (const uint8_t *)G2H(text_va);
    for (uint32_t off = 0; off + 14 <= text_sz; off++) {
        if (code[off] != 0xE8 || code[off + 5] != 0xE9) continue;
        if (code[off + 10] != 0xCC || code[off + 11] != 0xCC) continue;
        int32_t rel_cookie = (int32_t)le32(code + off + 1);
        int32_t rel_tmain  = (int32_t)le32(code + off + 6);
        uint32_t cookie_off = (uint32_t)((int32_t)(off + 5) + rel_cookie);
        uint32_t tmain_off  = (uint32_t)((int32_t)(off + 10) + rel_tmain);
        if (cookie_off + 48 > text_sz || tmain_off >= text_sz) continue;
        for (uint32_t j = 0; j + 4 <= 48; j++) {
            if (le32(code + cookie_off + j) == 0xBB40E64Eu) {
                return text_va + off;
            }
        }
    }
    return 0;
}

/* Try SteamStub v2.1 (self-contained .bind header + 0x1000-byte payload with AES-256-CBC). */
static int try_steamstub_v21(uint32_t base, uint32_t ep) {
    if (ep < base + 0x1000 || ep + 0x80 >= base + g_image.size_of_image) return 0;
    const uint8_t *stub = (const uint8_t *)G2H(ep);

    /* SteamStub v2.1 entry prologue:
     *   push ebx; push ecx; push edx; push esi; push edi; push ebp; mov ebp, esp; sub esp, 0x1000
     *   mov dword ptr [ebp-0x88], <hdr1_va>   (C7 85 78 FF FF FF <u32>)
     *   ...
     *   mov dword ptr [ebp-0x42c], <xor_key1> (C7 85 D4 FB FF FF <u32>) */
    if (!(stub[0] == 0x53 && stub[1] == 0x51 && stub[2] == 0x52 && stub[3] == 0x56 &&
          stub[4] == 0x57 && stub[5] == 0x55 && stub[6] == 0x8B && stub[7] == 0xEC)) {
        return 0;
    }

    uint32_t hdr1_va = 0, xor_key1 = 0, hdr1_dwords = 0xD9;
    for (int i = 8; i < 0x60; i++) {
        if (stub[i] == 0xC7 && stub[i + 1] == 0x85) {
            int32_t disp = (int32_t)le32(stub + i + 2);
            uint32_t imm = le32(stub + i + 6);
            if (disp == -0x88 && !hdr1_va) hdr1_va = imm;
            else if (disp == -0x42C && !xor_key1) xor_key1 = imm;
        } else if (stub[i] == 0xB9 && hdr1_va && !xor_key1) {
            uint32_t cnt = le32(stub + i + 1);
            if (cnt >= 0x40 && cnt <= 0x400) hdr1_dwords = cnt;
        }
    }
    uint32_t hdr1_sz = hdr1_dwords * 4u;
    if (!hdr1_va || !xor_key1 || hdr1_va < base || hdr1_va + hdr1_sz > base + g_image.size_of_image)
        return 0;

    uint8_t *hdr1 = malloc(hdr1_sz);
    if (!hdr1) return 0;
    rolling_xor_decode((const uint8_t *)G2H(hdr1_va), hdr1, hdr1_sz, xor_key1);

    uint32_t xor_key2 = le32(hdr1 + 0x20);
    uint32_t hdr2_va  = le32(hdr1 + 0x24);
    uint32_t hdr2_sz  = le32(hdr1 + 0x28);
    char appid_str[16] = {0};
    memcpy(appid_str, hdr1 + 0x34, 8);
    free(hdr1);

    if (hdr2_sz < 0x1000 || hdr2_sz > 0x10000 || hdr2_va < base || hdr2_va + hdr2_sz > base + g_image.size_of_image)
        return 0;

    uint8_t *hdr2 = malloc(hdr2_sz);
    if (!hdr2) return 0;
    rolling_xor_decode((const uint8_t *)G2H(hdr2_va), hdr2, hdr2_sz, xor_key2);

    uint32_t text_va = le32(hdr2 + 0x14);
    uint32_t key_len = le32(hdr2 + 0xC4);
    uint32_t enc_sz  = le32(hdr2 + 0xC8);
    uint32_t hdr_oep = le32(hdr2 + 0x12C);
    if (key_len != 32 || !enc_sz || (enc_sz & 15) ||
        text_va < base + 0x1000 || text_va + enc_sz + 16 > base + g_image.size_of_image) {
        free(hdr2);
        return 0;
    }

    const uint8_t *aes_key = hdr2 + 0xF70;
    const uint8_t *aes_iv  = hdr2 + 0x64C;

    uint8_t rk[240];
    aes256_expand_key(aes_key, rk);

    /* Verify final PKCS#7 padding block (16 x 0x10) at enc_sz - 16 before decrypting in place. */
    uint8_t *code = (uint8_t *)G2H(text_va);
    uint8_t tail_pt[16];
    aes256_dec_block(rk, code + enc_sz - 16, tail_pt);
    int pad_ok = 1;
    for (int j = 0; j < 16; j++) {
        if ((tail_pt[j] ^ code[enc_sz - 32 + j]) != 16) { pad_ok = 0; break; }
    }
    if (!pad_ok) {
        TM_WARN("steamstub v2.1: PKCS#7 verification failed for %08X+%08X", text_va, enc_sz);
        free(hdr2);
        return 0;
    }

    /* Decrypt AES-256-CBC payload. In SteamStub v2.1, ciphertext starts at text_va (enc_sz bytes
     * including trailing 16-byte PKCS#7 padding) and the decrypted plaintext maps to text_va + 16
     * (verified against hdr2+0x12C OEP and .rdata CRT init pointers). Decrypt into a temp buffer
     * and place cleanly at code + 16. */
    uint32_t plain_sz = enc_sz - 16;
    uint8_t *plain = malloc(plain_sz);
    if (!plain) { free(hdr2); return 0; }
    uint8_t prev_ct[16], cur_ct[16], pt[16];
    memcpy(prev_ct, aes_iv, 16);
    for (uint32_t off = 0; off < plain_sz; off += 16) {
        memcpy(cur_ct, code + off, 16);
        aes256_dec_block(rk, cur_ct, pt);
        for (int j = 0; j < 16; j++) plain[off + j] = pt[j] ^ prev_ct[j];
        memcpy(prev_ct, cur_ct, 16);
    }
    memset(code, 0xCC, 16);
    memcpy(code + 16, plain, plain_sz);
    free(plain);
    free(hdr2);

    uint32_t oep = find_msvc_oep(text_va + 16, plain_sz);
    if (!oep && hdr_oep >= text_va && hdr_oep < text_va + 16 + plain_sz) oep = hdr_oep;
    if (!oep) {
        TM_ERR("steamstub v2.1: decrypted .text at %08X (%u bytes) but could not locate WinMainCRTStartup",
               text_va + 16, plain_sz);
        return 0;
    }

    g_image.entry = oep;
    TM_INFO("steamstub v2.1: unpacked AppID %s .text %08X (%u bytes), OEP %08X (hdr %08X, PKCS#7 verified)",
            appid_str, text_va + 16, plain_sz, g_image.entry, hdr_oep);
    return 1;
}

/* Try SteamStub v3.1 (magic 0xC0DEC0DF at entry - 0xF0). */
static int try_steamstub_v31(uint32_t base, uint32_t ep) {
    if (ep < base + 0xF0 || ep >= base + g_image.size_of_image) return 0;
    const uint8_t *raw = (const uint8_t *)G2H(ep - 0xF0);
    uint8_t hdr[0xF0];
    rolling_xor_decode(raw, hdr, 0xF0, le32(raw) ^ 0xC0DEC0DFu);
    if (le32(hdr + 0) != 0xC0DEC0DFu || le32(hdr + 4) != 0xC0DEC0DFu) return 0;

    uint32_t oep_rva  = le32(hdr + 0x20);
    uint32_t appid    = le32(hdr + 0x38);
    uint32_t code_rva = le32(hdr + 0x48);
    uint32_t code_sz  = le32(hdr + 0x50);
    if (!code_sz || (code_sz & 15) || code_rva + code_sz > g_image.size_of_image) return 0;

    uint8_t rk[240], iv[16];
    aes256_expand_key(hdr + 0x58, rk);
    aes256_dec_block(rk, hdr + 0x78, iv);

    uint8_t *code = (uint8_t *)G2H(base + code_rva);
    uint8_t prev_ct[16], cur_ct[16], pt[16];
    memcpy(prev_ct, iv, 16);
    memcpy(cur_ct, hdr + 0x88, 16);
    for (uint32_t off = 0; off < code_sz; off += 16) {
        uint8_t next_ct[16];
        memcpy(next_ct, code + off, 16);
        aes256_dec_block(rk, cur_ct, pt);
        for (int j = 0; j < 16; j++) code[off + j] = pt[j] ^ prev_ct[j];
        memcpy(prev_ct, cur_ct, 16);
        memcpy(cur_ct, next_ct, 16);
    }
    g_image.entry = base + oep_rva;
    TM_INFO("steamstub v3.1: unpacked AppID %u .text %08X (%u bytes), OEP %08X",
            appid, base + code_rva, code_sz, g_image.entry);
    return 1;
}

void tm_steamstub_unpack_in_place(void) {
    uint32_t base = g_image.image_base;
    uint32_t ep   = g_image.entry;
    if (try_steamstub_v21(base, ep)) return;
    if (try_steamstub_v31(base, ep)) return;
}
