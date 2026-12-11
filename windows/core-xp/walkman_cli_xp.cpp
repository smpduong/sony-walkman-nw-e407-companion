// Walkman Companion 2.0 — Windows XP SP3 through Windows 11 Core Engine (C++11)
//
// Zero external libraries, zero Vista+ API imports (verified against _WIN32_WINNT=0x0501).
// Uses only standard USB Mass Storage (Windows built-in USBSTOR.SYS) — no Sony drivers.
// Implements the exact same JSON CLI contract as the Rust walkman-cli:
//   devices | inspect | probe | transfer | delete | backup | verify-backup |
//   clean-sidecars | verify-oma | resign-sid | eject | selftest

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#include <shlobj.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// ============================================================================
// Pure C++11 FIPS-46 DES, 3DES-EDE2, DES-CBC, DES-CBC-MAC, SHA-256, OpenMG EKB
// ============================================================================

static const uint8_t IP_TBL[64] = {
    58,50,42,34,26,18,10,2, 60,52,44,36,28,20,12,4,
    62,54,46,38,30,22,14,6, 64,56,48,40,32,24,16,8,
    57,49,41,33,25,17,9,1,  59,51,43,35,27,19,11,3,
    61,53,45,37,29,21,13,5, 63,55,47,39,31,23,15,7,
};
static const uint8_t FP_TBL[64] = {
    40,8,48,16,56,24,64,32, 39,7,47,15,55,23,63,31,
    38,6,46,14,54,22,62,30, 37,5,45,13,53,21,61,29,
    36,4,44,12,52,20,60,28, 35,3,43,11,51,19,59,27,
    34,2,42,10,50,18,58,26, 33,1,41,9,49,17,57,25,
};
static const uint8_t E_TBL[48] = {
    32,1,2,3,4,5,     4,5,6,7,8,9,
    8,9,10,11,12,13,  12,13,14,15,16,17,
    16,17,18,19,20,21, 20,21,22,23,24,25,
    24,25,26,27,28,29, 28,29,30,31,32,1,
};
static const uint8_t P_TBL[32] = {
    16,7,20,21,29,12,28,17, 1,15,23,26,5,18,31,10,
    2,8,24,14,32,27,3,9,    19,13,30,6,22,11,4,25,
};
static const uint8_t PC1_TBL[56] = {
    57,49,41,33,25,17,9,  1,58,50,42,34,26,18,
    10,2,59,51,43,35,27,  19,11,3,60,52,44,36,
    63,55,47,39,31,23,15, 7,62,54,46,38,30,22,
    14,6,61,53,45,37,29,  21,13,5,28,20,12,4,
};
static const uint8_t PC2_TBL[48] = {
    14,17,11,24,1,5,  3,28,15,6,21,10,
    23,19,12,4,26,8,  16,7,27,20,13,2,
    41,52,31,37,47,55, 30,40,51,45,33,48,
    44,49,39,56,34,53, 46,42,50,36,29,32,
};
static const uint32_t DES_SHIFTS[16] = {1,1,2,2,2,2,2,2,1,2,2,2,2,2,2,1};
static const uint8_t DES_SBOX[8][64] = {
    {14,4,13,1,2,15,11,8,3,10,6,12,5,9,0,7, 0,15,7,4,14,2,13,1,10,6,12,11,9,5,3,8,
     4,1,14,8,13,6,2,11,15,12,9,7,3,10,5,0, 15,12,8,2,4,9,1,7,5,11,3,14,10,0,6,13},
    {15,1,8,14,6,11,3,4,9,7,2,13,12,0,5,10, 3,13,4,7,15,2,8,14,12,0,1,10,6,9,11,5,
     0,14,7,11,10,4,13,1,5,8,12,6,9,3,2,15, 13,8,10,1,3,15,4,2,11,6,7,12,0,5,14,9},
    {10,0,9,14,6,3,15,5,1,13,12,7,11,4,2,8, 13,7,0,9,3,4,6,10,2,8,5,14,12,11,15,1,
     13,6,4,9,8,15,3,0,11,1,2,12,5,10,14,7, 1,10,13,0,6,9,8,7,4,15,14,3,11,5,2,12},
    {7,13,14,3,0,6,9,10,1,2,8,5,11,12,4,15, 13,8,11,5,6,15,0,3,4,7,2,12,1,10,14,9,
     10,6,9,0,12,11,7,13,15,1,3,14,5,2,8,4, 3,15,0,6,10,1,13,8,9,4,5,11,12,7,2,14},
    {2,12,4,1,7,10,11,6,8,5,3,15,13,0,14,9, 14,11,2,12,4,7,13,1,5,0,15,10,3,9,8,6,
     4,2,1,11,10,13,7,8,15,9,12,5,6,3,0,14, 11,8,12,7,1,14,2,13,6,15,0,9,10,4,5,3},
    {12,1,10,15,9,2,6,8,0,13,3,4,14,7,5,11, 10,15,4,2,7,12,9,5,6,1,13,14,0,11,3,8,
     9,14,15,5,2,8,12,3,7,0,4,10,1,13,11,6, 4,3,2,12,9,5,15,10,11,14,1,7,6,0,8,13},
    {4,11,2,14,15,0,8,13,3,12,9,7,5,10,6,1, 13,0,11,7,4,9,1,10,14,3,5,12,2,15,8,6,
     1,4,11,13,12,3,7,14,10,15,6,8,0,5,9,2, 6,11,13,8,1,4,10,7,9,5,0,15,14,2,3,12},
    {13,2,8,4,6,15,11,1,10,9,3,14,5,0,12,7, 1,15,13,8,10,3,7,4,12,5,6,11,0,14,9,2,
     7,11,4,1,9,12,14,2,0,6,10,13,15,3,5,8, 2,1,14,7,4,10,8,13,15,12,9,0,3,5,6,11},
};

static inline uint16_t rd_be16(const uint8_t* p) {
    return (uint16_t)((p[0] << 8) | p[1]);
}
static inline uint32_t rd_be32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline uint64_t rd_be64(const uint8_t* p) {
    return ((uint64_t)rd_be32(p) << 32) | rd_be32(p + 4);
}
static inline void wr_be16(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}
static inline void wr_be32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}
static inline void wr_be64(uint8_t* p, uint64_t v) {
    wr_be32(p, (uint32_t)(v >> 32));
    wr_be32(p + 4, (uint32_t)(v & 0xFFFFFFFFu));
}
static inline void wr_le64(uint8_t* p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((v >> (8 * i)) & 0xFF);
}

static uint64_t des_permute(uint64_t val, const uint8_t* tbl, int len, int in_bits) {
    uint64_t out = 0;
    for (int i = 0; i < len; ++i) {
        out = (out << 1) | ((val >> (in_bits - tbl[i])) & 1ULL);
    }
    return out;
}

struct DesKey {
    uint64_t subkeys[16];
    explicit DesKey(const uint8_t key[8]) {
        uint64_t k56 = des_permute(rd_be64(key), PC1_TBL, 56, 64);
        uint32_t c = (uint32_t)((k56 >> 28) & 0x0FFFFFFFu);
        uint32_t d = (uint32_t)(k56 & 0x0FFFFFFFu);
        for (int i = 0; i < 16; ++i) {
            uint32_t s = DES_SHIFTS[i];
            c = ((c << s) | (c >> (28 - s))) & 0x0FFFFFFFu;
            d = ((d << s) | (d >> (28 - s))) & 0x0FFFFFFFu;
            subkeys[i] = des_permute(((uint64_t)c << 28) | d, PC2_TBL, 48, 56);
        }
    }
    void crypt_block(const uint8_t in[8], uint8_t out[8], bool decrypt) const {
        uint64_t x = des_permute(rd_be64(in), IP_TBL, 64, 64);
        uint32_t l = (uint32_t)(x >> 32);
        uint32_t r = (uint32_t)(x & 0xFFFFFFFFu);
        for (int rnd = 0; rnd < 16; ++rnd) {
            uint64_t sk = subkeys[decrypt ? (15 - rnd) : rnd];
            uint64_t er = des_permute(r, E_TBL, 48, 32) ^ sk;
            uint32_t sout = 0;
            for (int b = 0; b < 8; ++b) {
                uint32_t six = (uint32_t)((er >> (42 - b * 6)) & 0x3Fu);
                uint32_t row = ((six & 0x20u) >> 4) | (six & 1u);
                uint32_t col = (six >> 1) & 0x0Fu;
                sout = (sout << 4) | DES_SBOX[b][row * 16 + col];
            }
            uint32_t f = (uint32_t)des_permute(sout, P_TBL, 32, 32);
            uint32_t nl = r;
            uint32_t nr = l ^ f;
            l = nl;
            r = nr;
        }
        wr_be64(out, des_permute(((uint64_t)r << 32) | l, FP_TBL, 64, 64));
    }
};

static std::vector<uint8_t> des3_ede2_ecb(const uint8_t key16[16], const uint8_t* data, size_t len, bool decrypt) {
    DesKey k1(key16), k2(key16 + 8);
    std::vector<uint8_t> out(len);
    for (size_t i = 0; i < len; i += 8) {
        uint8_t t1[8], t2[8];
        if (decrypt) {
            k1.crypt_block(data + i, t1, true);
            k2.crypt_block(t1, t2, false);
            k1.crypt_block(t2, out.data() + i, true);
        } else {
            k1.crypt_block(data + i, t1, false);
            k2.crypt_block(t1, t2, true);
            k1.crypt_block(t2, out.data() + i, false);
        }
    }
    return out;
}

static std::vector<uint8_t> des_cbc_encrypt(const uint8_t key8[8], const uint8_t iv[8], const uint8_t* data, size_t len) {
    DesKey k(key8);
    std::vector<uint8_t> out(len);
    uint8_t prev[8];
    std::memcpy(prev, iv, 8);
    for (size_t i = 0; i < len; i += 8) {
        uint8_t x[8];
        for (int j = 0; j < 8; ++j) x[j] = data[i + j] ^ prev[j];
        k.crypt_block(x, out.data() + i, false);
        std::memcpy(prev, out.data() + i, 8);
    }
    return out;
}

static void des_cbc_mac(const uint8_t key8[8], const uint8_t* data, size_t len, uint8_t mac[8]) {
    DesKey k(key8);
    uint8_t prev[8] = {0};
    for (size_t i = 0; i < len; i += 8) {
        uint8_t x[8];
        for (int j = 0; j < 8; ++j) x[j] = data[i + j] ^ prev[j];
        k.crypt_block(x, prev, false);
    }
    std::memcpy(mac, prev, 8);
}

static const uint32_t SHA256_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
};

static inline uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

static std::string sha256_hex(const uint8_t* data, size_t len) {
    uint32_t h[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
        0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };
    uint64_t bit_len = (uint64_t)len * 8ULL;
    std::vector<uint8_t> msg(data, data + len);
    msg.push_back(0x80);
    while ((msg.size() % 64) != 56) msg.push_back(0);
    uint8_t bl[8];
    wr_be64(bl, bit_len);
    msg.insert(msg.end(), bl, bl + 8);
    for (size_t off = 0; off < msg.size(); off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = rd_be32(msg.data() + off + i * 4);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t t1 = hh + s1 + ch + SHA256_K[i] + w[i];
            uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d;
        h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
    char hex[65];
    for (int i = 0; i < 8; ++i) std::snprintf(hex + i * 8, 9, "%08x", h[i]);
    hex[64] = '\0';
    return std::string(hex);
}

static bool random_bytes(uint8_t* dst, size_t len) {
#ifdef _WIN32
    // advapi32!SystemFunction036 (RtlGenRandom) — works natively on Windows XP SP3 through Windows 11!
    typedef BOOLEAN(WINAPI* RtlGenRandomFn)(PVOID, ULONG);
    HMODULE hAdv = LoadLibraryA("advapi32.dll");
    if (!hAdv) return false;
    FARPROC proc = GetProcAddress(hAdv, "SystemFunction036");
    RtlGenRandomFn fn = NULL;
    std::memcpy(&fn, &proc, sizeof(fn));
    bool ok = fn && fn(dst, (ULONG)len) != 0;
    FreeLibrary(hAdv);
    return ok;
#else
    std::ifstream f("/dev/urandom", std::ios::binary);
    return (bool)f.read(reinterpret_cast<char*>(dst), (std::streamsize)len);
#endif
}

static bool derive_ekb_root_key_0001001d(const std::vector<uint8_t>& ekb, uint8_t r_val[16], std::string& err) {
    if (ekb.size() != 220 || std::memcmp(ekb.data(), "EKB ", 4) != 0) {
        err = "Unexpected EKB 0001001D size/magic";
        return false;
    }
    const size_t pos = 32;
    if (rd_be32(ekb.data() + pos) != 0x0001001Du) {
        err = "Unexpected EKB RID (expected 0x0001001D)";
        return false;
    }
    uint32_t taglen = rd_be32(ekb.data() + pos + 32);
    size_t entry_off = pos + 44 + taglen + 2 * 16;
    if (entry_off + 16 > ekb.size()) {
        err = "EKB entry out of bounds";
        return false;
    }
    // Public LGPL FFmpeg omadec.c LEAF_TABLE pair #1
    uint8_t n_val[16];
    wr_le64(n_val, 0x354d60a60b8c79f1ULL);
    wr_le64(n_val + 8, 0x584e1cde00b07aeeULL);
    std::vector<uint8_t> r = des3_ede2_ecb(n_val, ekb.data() + entry_off, 16, true);
    std::memcpy(r_val, r.data(), 16);
    return true;
}

static void derive_mp3_xor_key(uint16_t slot, const uint8_t unit_key_4b[4], uint8_t out_key[4]) {
    uint32_t base = (uint32_t)slot * 0x5296E435u + 0x00002465u;
    uint32_t dv = rd_be32(unit_key_4b);
    wr_be32(out_key, base ^ dv);
}

// ============================================================================
// UTF-8 / UTF-16BE / JSON & Cross-Platform Filesystem Helpers (XP-safe!)
// ============================================================================

static std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back((char)c);
                }
        }
    }
    out.push_back('"');
    return out;
}

static std::vector<uint16_t> utf8_to_utf16(const std::string& s) {
    std::vector<uint16_t> out;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = 0;
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) { cp = c; i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1F) << 6) | ((unsigned char)s[i + 1] & 0x3F); i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0F) << 12) | (((unsigned char)s[i + 1] & 0x3F) << 6) | ((unsigned char)s[i + 2] & 0x3F); i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            cp = ((c & 0x07) << 18) | (((unsigned char)s[i + 1] & 0x3F) << 12) | (((unsigned char)s[i + 2] & 0x3F) << 6) | ((unsigned char)s[i + 3] & 0x3F); i += 4;
        } else { cp = '?'; i += 1; }
        if (cp <= 0xFFFF) {
            out.push_back((uint16_t)cp);
        } else {
            cp -= 0x10000;
            out.push_back((uint16_t)(0xD800 + (cp >> 10)));
            out.push_back((uint16_t)(0xDC00 + (cp & 0x3FF)));
        }
    }
    return out;
}

static std::string utf16_to_utf8(const std::vector<uint16_t>& u) {
    std::string out;
    for (size_t i = 0; i < u.size(); ++i) {
        uint32_t cp = u[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < u.size() && u[i + 1] >= 0xDC00 && u[i + 1] <= 0xDFFF) {
            cp = 0x10000 + (((cp - 0xD800) << 10) | (u[i + 1] - 0xDC00));
            ++i;
        }
        if (cp < 0x80) out.push_back((char)cp);
        else if (cp < 0x800) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

#ifdef _WIN32
static std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
static std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}
#endif

static std::string path_join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    char last = a[a.size() - 1];
    if (last == '/' || last == '\\') return a + b;
#ifdef _WIN32
    return a + "\\" + b;
#else
    return a + "/" + b;
#endif
}

static std::string path_parent(const std::string& p) {
    size_t pos = p.find_last_of("/\\");
    if (pos == std::string::npos) return ".";
    if (pos == 2 && p[1] == ':') return p.substr(0, 3);
    if (pos == 0) return p.substr(0, 1);
    return p.substr(0, pos);
}

static std::string path_stem(const std::string& p) {
    size_t sl = p.find_last_of("/\\");
    std::string base = (sl == std::string::npos) ? p : p.substr(sl + 1);
    size_t dot = base.find_last_of('.');
    return (dot == std::string::npos) ? base : base.substr(0, dot);
}

static std::string path_ext_lower(const std::string& p) {
    size_t sl = p.find_last_of("/\\");
    std::string base = (sl == std::string::npos) ? p : p.substr(sl + 1);
    size_t dot = base.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string ext = base.substr(dot + 1);
    for (size_t i = 0; i < ext.size(); ++i) ext[i] = (char)std::tolower((unsigned char)ext[i]);
    return ext;
}

static bool fs_is_file(const std::string& p) {
#ifdef _WIN32
    DWORD a = GetFileAttributesW(utf8_to_wide(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

static bool fs_is_dir(const std::string& p) {
#ifdef _WIN32
    DWORD a = GetFileAttributesW(utf8_to_wide(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static uint64_t fs_file_size(const std::string& p) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA fad;
    if (!GetFileAttributesExW(utf8_to_wide(p).c_str(), GetFileExInfoStandard, &fad)) return 0;
    return ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
#else
    struct stat st;
    return (stat(p.c_str(), &st) == 0) ? (uint64_t)st.st_size : 0;
#endif
}

static bool fs_mkdir_p(const std::string& p) {
    if (p.empty() || fs_is_dir(p)) return true;
    std::string parent = path_parent(p);
    if (parent != p && !parent.empty()) fs_mkdir_p(parent);
#ifdef _WIN32
    return CreateDirectoryW(utf8_to_wide(p).c_str(), NULL) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
#else
    return mkdir(p.c_str(), 0755) == 0 || fs_is_dir(p);
#endif
}

static bool fs_remove_file(const std::string& p) {
#ifdef _WIN32
    return DeleteFileW(utf8_to_wide(p).c_str()) != 0;
#else
    return unlink(p.c_str()) == 0;
#endif
}

static bool fs_read_file(const std::string& p, std::vector<uint8_t>& out, std::string& err) {
#ifdef _WIN32
    HANDLE h = CreateFileW(utf8_to_wide(p).c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { err = "open failed: " + p; return false; }
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); err = "stat failed: " + p; return false; }
    out.resize((size_t)sz.QuadPart);
    size_t got = 0;
    while (got < out.size()) {
        DWORD chunk = (DWORD)std::min<size_t>(out.size() - got, 1u << 20);
        DWORD rd = 0;
        if (!ReadFile(h, out.data() + got, chunk, &rd, NULL) || rd == 0) {
            CloseHandle(h); err = "read failed: " + p; return false;
        }
        got += rd;
    }
    CloseHandle(h);
    return true;
#else
    std::ifstream f(p.c_str(), std::ios::binary | std::ios::ate);
    if (!f) { err = "open failed: " + p; return false; }
    std::streamsize sz = f.tellg();
    if (sz < 0) { err = "stat failed: " + p; return false; }
    f.seekg(0, std::ios::beg);
    out.resize((size_t)sz);
    if (sz > 0 && !f.read(reinterpret_cast<char*>(out.data()), sz)) {
        err = "read failed: " + p; return false;
    }
    return true;
#endif
}

static bool fs_write_file(const std::string& p, const uint8_t* data, size_t len, std::string& err) {
#ifdef _WIN32
    HANDLE h = CreateFileW(utf8_to_wide(p).c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) { err = "create failed: " + p; return false; }
    size_t wrote = 0;
    while (wrote < len) {
        DWORD chunk = (DWORD)std::min<size_t>(len - wrote, 1u << 20);
        DWORD wr = 0;
        if (!WriteFile(h, data + wrote, chunk, &wr, NULL) || wr != chunk) {
            CloseHandle(h); err = "write failed: " + p; return false;
        }
        wrote += wr;
    }
    FlushFileBuffers(h);
    CloseHandle(h);
    return true;
#else
    std::ofstream f(p.c_str(), std::ios::binary | std::ios::trunc);
    if (!f) { err = "create failed: " + p; return false; }
    if (len > 0 && !f.write(reinterpret_cast<const char*>(data), (std::streamsize)len)) {
        err = "write failed: " + p; return false;
    }
    f.flush();
    return (bool)f;
#endif
}

struct DirEntry {
    std::string name;
    bool is_dir;
};

static std::vector<DirEntry> fs_list_dir(const std::string& dir) {
    std::vector<DirEntry> res;
#ifdef _WIN32
    std::wstring pat = utf8_to_wide(path_join(dir, "*"));
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return res;
    do {
        std::wstring wn(fd.cFileName);
        if (wn == L"." || wn == L"..") continue;
        res.push_back({wide_to_utf8(wn), (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(dir.c_str());
    if (!d) return res;
    while (struct dirent* e = readdir(d)) {
        std::string n(e->d_name);
        if (n == "." || n == "..") continue;
        res.push_back({n, fs_is_dir(path_join(dir, n))});
    }
    closedir(d);
#endif
    std::sort(res.begin(), res.end(), [](const DirEntry& a, const DirEntry& b) { return a.name < b.name; });
    return res;
}

static size_t count_and_clean_sidecars(const std::string& root, bool remove_them) {
    size_t count = 0;
    std::vector<std::string> stack;
    stack.push_back(root);
    while (!stack.empty()) {
        std::string cur = stack.back();
        stack.pop_back();
        std::vector<DirEntry> ents = fs_list_dir(cur);
        for (size_t i = 0; i < ents.size(); ++i) {
            std::string full = path_join(cur, ents[i].name);
            if (ents[i].name.size() >= 2 && ents[i].name[0] == '.' && ents[i].name[1] == '_') {
                ++count;
                if (remove_them) fs_remove_file(full);
            } else if (ents[i].is_dir) {
                stack.push_back(full);
            }
        }
    }
    return count;
}

static std::string exe_dir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, buf, MAX_PATH);
    return path_parent(wide_to_utf8(std::wstring(buf, n)));
#else
    return ".";
#endif
}

static std::string find_tool(const std::string& base_name, const char* env_var) {
    std::string bin = base_name;
#ifdef _WIN32
    if (bin.size() < 4 || bin.substr(bin.size() - 4) != ".exe") bin += ".exe";
#endif
    if (env_var) {
        const char* ev = std::getenv(env_var);
        if (ev && *ev && fs_is_file(ev)) return ev;
    }
    std::string ed = exe_dir();
    std::vector<std::string> cands = {
        path_join(ed, bin),
        path_join(path_join(ed, "bin"), bin),
        path_join(path_parent(ed), path_join("bin", bin)),
    };
#ifndef _WIN32
    cands.push_back("/opt/homebrew/bin/" + bin);
    cands.push_back("/usr/local/bin/" + bin);
    cands.push_back("/usr/bin/" + bin);
#endif
    for (size_t i = 0; i < cands.size(); ++i) {
        if (fs_is_file(cands[i])) return cands[i];
    }
    const char* path_env = std::getenv("PATH");
    if (path_env) {
#ifdef _WIN32
        const char sep = ';';
#else
        const char sep = ':';
#endif
        std::string pe(path_env);
        size_t pos = 0;
        while (pos <= pe.size()) {
            size_t nxt = pe.find(sep, pos);
            std::string dir = (nxt == std::string::npos) ? pe.substr(pos) : pe.substr(pos, nxt - pos);
            if (!dir.empty()) {
                std::string p = path_join(dir, bin);
                if (fs_is_file(p)) return p;
            }
            if (nxt == std::string::npos) break;
            pos = nxt + 1;
        }
    }
    return "";
}

static bool run_process_capture(const std::vector<std::string>& argv, std::string& out_str, std::string& err_str) {
#ifdef _WIN32
    std::string cmdline;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i > 0) cmdline += " ";
        cmdline += "\"";
        for (size_t j = 0; j < argv[i].size(); ++j) {
            if (argv[i][j] == '"') cmdline += "\\\"";
            else cmdline += argv[i][j];
        }
        cmdline += "\"";
    }
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    HANDLE out_r = NULL, out_w = NULL;
    if (!CreatePipe(&out_r, &out_w, &sa, 0)) { err_str = "CreatePipe failed"; return false; }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    std::memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out_w;
    si.hStdError = out_w;
    PROCESS_INFORMATION pi;
    std::memset(&pi, 0, sizeof(pi));
    std::wstring wcmd = utf8_to_wide(cmdline);
    std::vector<wchar_t> buf(wcmd.begin(), wcmd.end());
    buf.push_back(0);
    BOOL ok = CreateProcessW(NULL, buf.data(), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(out_w);
    if (!ok) {
        CloseHandle(out_r);
        err_str = "CreateProcessW failed for " + argv[0];
        return false;
    }
    char tmp[4096];
    DWORD rd = 0;
    while (ReadFile(out_r, tmp, sizeof(tmp), &rd, NULL) && rd > 0) {
        out_str.append(tmp, rd);
    }
    CloseHandle(out_r);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (code != 0) { err_str = out_str; return false; }
    return true;
#else
    int pfd[2];
    if (pipe(pfd) != 0) { err_str = "pipe failed"; return false; }
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        std::vector<char*> cargs;
        for (size_t i = 0; i < argv.size(); ++i) cargs.push_back(const_cast<char*>(argv[i].c_str()));
        cargs.push_back(NULL);
        execv(argv[0].c_str(), cargs.data());
        _exit(127);
    }
    close(pfd[1]);
    char tmp[4096];
    ssize_t n;
    while ((n = read(pfd[0], tmp, sizeof(tmp))) > 0) out_str.append(tmp, (size_t)n);
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) { err_str = out_str; return false; }
    return true;
#endif
}

// ============================================================================
// OMA / EA3 / OMG_LSI Packaging, Firmware Verification, and Re-Signing
// ============================================================================

struct TrackMeta {
    std::string title, artist, album, genre;
};

static std::pair<std::string, uint32_t> describe_codec(const uint8_t p[4]) {
    if (p[0] == 0x00 && p[1] == 0x02 && p[2] == 0x20 && p[3] == 0x18) return {"ATRAC3 LP4", 66};
    if (p[0] == 0x00 && p[1] == 0x00 && p[2] == 0x20 && p[3] == 0x26) return {"ATRAC3", 105};
    if (p[0] == 0x00 && p[1] == 0x00 && p[2] == 0x20 && p[3] == 0x30) return {"ATRAC3 LP2", 132};
    if (p[0] == 0x01 && p[1] == 0x00 && p[2] == 0x28 && p[3] == 0x22) return {"ATRAC3plus", 48};
    if (p[0] == 0x01 && p[1] == 0x00 && p[2] == 0x28 && p[3] == 0x2e) return {"ATRAC3plus", 64};
    if (p[0] == 0x01 && p[1] == 0x00 && p[2] == 0x28 && p[3] == 0xb9) return {"ATRAC3plus", 256};
    if (p[0] == 0x01 && p[1] == 0x00 && p[2] == 0x28 && p[3] == 0xff) return {"ATRAC3plus", 352};
    if (p[0] == 0x03 && (p[1] == 0x80 || p[1] == 0x90) && p[3] == 0x10) {
        static const uint32_t brs[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
        return {p[1] == 0x90 ? "MP3 VBR" : "MP3", brs[p[2] & 0x0F]};
    }
    if (p[0] == 0x00) return {"ATRAC3", 0};
    if (p[0] == 0x01) return {"ATRAC3plus", 0};
    if (p[0] == 0x03) return {"MP3", 0};
    return {"Unknown", 0};
}

static std::vector<uint8_t> encode_utf16be_frame(const char id[4], const std::string& text) {
    std::vector<uint16_t> u = utf8_to_utf16(text);
    std::vector<uint8_t> payload;
    payload.push_back(0x02);
    for (size_t i = 0; i < u.size(); ++i) {
        payload.push_back((uint8_t)(u[i] >> 8));
        payload.push_back((uint8_t)(u[i] & 0xFF));
    }
    std::vector<uint8_t> f(10 + payload.size(), 0);
    std::memcpy(f.data(), id, 4);
    wr_be32(f.data() + 4, (uint32_t)payload.size());
    std::memcpy(f.data() + 10, payload.data(), payload.size());
    return f;
}

static std::vector<uint8_t> encode_geob_omg_lsi(const uint8_t lsi[428]) {
    std::vector<uint8_t> payload;
    payload.push_back(0x02);
    const char* mime = "binary";
    payload.insert(payload.end(), mime, mime + 7);
    payload.push_back(0); payload.push_back(0);
    const char* desc = "OMG_LSI";
    for (size_t i = 0; i < 7; ++i) { payload.push_back(0); payload.push_back((uint8_t)desc[i]); }
    payload.push_back(0); payload.push_back(0);
    payload.insert(payload.end(), lsi, lsi + 428);
    std::vector<uint8_t> f(10 + payload.size(), 0);
    std::memcpy(f.data(), "GEOB", 4);
    wr_be32(f.data() + 4, (uint32_t)payload.size());
    std::memcpy(f.data() + 10, payload.data(), payload.size());
    return f;
}

static bool locate_omg_lsi_offset(const std::vector<uint8_t>& data, size_t& lsi_off, std::string& err) {
    if (data.size() < 512 || std::memcmp(data.data(), "ea3", 3) != 0) {
        err = "Missing ea3 tag";
        return false;
    }
    size_t tag_sz = (((size_t)(data[6] & 0x7f)) << 21) | (((size_t)(data[7] & 0x7f)) << 14) |
                    (((size_t)(data[8] & 0x7f)) << 7) | ((size_t)(data[9] & 0x7f));
    size_t scan_end = std::min(10 + tag_sz, data.size());
    size_t pos = 10;
    while (pos + 10 <= scan_end) {
        if (rd_be32(data.data() + pos) == 0) break;
        size_t fsz = rd_be32(data.data() + pos + 4);
        if (pos + 10 + fsz > scan_end) break;
        if (std::memcmp(data.data() + pos, "GEOB", 4) == 0) {
            const uint8_t* body = data.data() + pos + 10;
            size_t m = 1;
            while (m < fsz && body[m] != 0) ++m;
            if (m + 3 < fsz) {
                size_t j = m + 1;
                while (j + 1 < fsz && !(body[j] == 0 && body[j + 1] == 0)) j += 2;
                size_t dstart = j + 2;
                size_t k = dstart;
                while (k + 1 < fsz && !(body[k] == 0 && body[k + 1] == 0)) k += 2;
                std::string desc;
                for (size_t q = dstart; q + 1 < k; q += 2) desc.push_back((char)body[q + 1]);
                if (desc == "OMG_LSI") {
                    lsi_off = pos + 10 + k + 2;
                    if (lsi_off + 420 <= scan_end) return true;
                }
            }
        }
        pos += 10 + fsz;
    }
    err = "Missing GEOB OMG_LSI";
    return false;
}

static bool verify_oma_firmware_rules(const std::string& oma_path, const std::string& srcidlst_path, std::string& err) {
    std::vector<uint8_t> data;
    if (!fs_read_file(oma_path, data, err)) return false;
    if (data.size() < 106 || std::memcmp(data.data(), "ea3", 3) != 0) {
        err = "Missing ea3 header"; return false;
    }
    size_t tag_sz = (((size_t)(data[6] & 0x7f)) << 21) | (((size_t)(data[7] & 0x7f)) << 14) |
                    (((size_t)(data[8] & 0x7f)) << 7) | ((size_t)(data[9] & 0x7f));
    size_t ea3_off = 10 + tag_sz;
    if (ea3_off + 96 > data.size()) { err = "EA3 out of bounds"; return false; }
    const uint8_t* ea3 = data.data() + ea3_off;
    if (std::memcmp(ea3, "EA3", 3) != 0 || ea3[3] != 1 || rd_be16(ea3 + 4) != 96) {
        err = "EA3 header malformed"; return false;
    }
    uint16_t enc_id = rd_be16(ea3 + 6);
    if (enc_id == 0xFFFE) {
        if (ea3[0x20] != 0x03) { err = "encID=0xFFFE expects MP3"; return false; }
        return true;
    }
    if (enc_id != 0x0001) { err = "Unsupported encID"; return false; }

    size_t lsi_off = 0;
    if (!locate_omg_lsi_offset(data, lsi_off, err)) return false;
    const uint8_t* lsi = data.data() + lsi_off;
    if (rd_be16(lsi + 2) != 64 || rd_be16(lsi + 4) != 220 || rd_be16(lsi + 6) != 112 || rd_be16(lsi + 8) != 8) {
        err = "Unexpected OMG_LSI block lengths"; return false;
    }
    std::vector<uint8_t> ekb(lsi + 80, lsi + 300);
    uint8_t r_val[16];
    if (!derive_ekb_root_key_0001001d(ekb, r_val, err)) return false;
    std::vector<uint8_t> m_val = des3_ede2_ecb(r_val, lsi + 16 + 32, 8, true);
    uint8_t zeros[8] = {0}, s_val[8], mac[8];
    DesKey(m_val.data()).crypt_block(zeros, s_val, false);
    des_cbc_mac(s_val, lsi + 300, 112, mac);
    if (std::memcmp(mac, lsi + 412, 8) != 0) {
        err = "OMG_LSI Block-4 DES-CBC-MAC mismatch (0x300313 MG ERROR)"; return false;
    }
    const uint8_t* sid = lsi + 300 + 64;
    bool sid_nz = false;
    for (int i = 0; i < 16; ++i) if (sid[i] != 0) sid_nz = true;
    if (sid_nz) {
        std::vector<uint8_t> src;
        if (!fs_read_file(srcidlst_path, src, err)) return false;
        uint16_t cnt = rd_be16(src.data() + 4);
        bool found = false;
        for (uint16_t i = 0; i < cnt && (size_t)(16 + (i + 1) * 32) <= src.size(); ++i) {
            if (std::memcmp(src.data() + 16 + i * 32, sid, 16) == 0) { found = true; break; }
        }
        if (!found) { err = "SHARE_P_SID not in SRCIDLST.DAT (0x300213 CANNOT PLAY)"; return false; }
    }
    if (lsi[300 + 96] != 1 || (lsi[300 + 101] != 1 && lsi[300 + 101] != 2)) {
        err = "Invalid !REFID"; return false;
    }
    if (std::memcmp(ea3 + 0x0c, lsi + 300 + 20, 20) != 0) {
        err = "EA3 CID != OMG_LSI !CID"; return false;
    }
    return true;
}

static bool resign_oma_sid(const std::string& oma_path, const std::string& srcidlst_path, std::string& err) {
    std::vector<uint8_t> src;
    if (!fs_read_file(srcidlst_path, src, err)) return false;
    if (src.size() < 48 || rd_be16(src.data()) != 1 || rd_be16(src.data() + 4) < 1) {
        err = "Invalid SRCIDLST.DAT"; return false;
    }
    std::vector<uint8_t> data;
    if (!fs_read_file(oma_path, data, err)) return false;
    size_t lsi_off = 0;
    if (!locate_omg_lsi_offset(data, lsi_off, err)) return false;
    uint8_t* lsi = data.data() + lsi_off;
    std::vector<uint8_t> ekb(lsi + 80, lsi + 300);
    uint8_t r_val[16];
    if (!derive_ekb_root_key_0001001d(ekb, r_val, err)) return false;
    std::vector<uint8_t> m_val = des3_ede2_ecb(r_val, lsi + 16 + 32, 8, true);
    uint8_t zeros[8] = {0}, s_val[8], old_mac[8], new_mac[8];
    DesKey(m_val.data()).crypt_block(zeros, s_val, false);
    des_cbc_mac(s_val, lsi + 300, 112, old_mac);
    if (std::memcmp(old_mac, lsi + 412, 8) != 0) { err = "Existing MAC invalid"; return false; }
    std::memcpy(lsi + 300 + 64, src.data() + 16, 16);
    des_cbc_mac(s_val, lsi + 300, 112, new_mac);
    std::memcpy(lsi + 412, new_mac, 8);
    if (!fs_write_file(oma_path, data.data(), data.size(), err)) return false;
    return verify_oma_firmware_rules(oma_path, srcidlst_path, err);
}

struct PackedOma {
    std::vector<uint8_t> bytes;
    uint32_t enc_id;
    uint8_t codec_props[4];
    uint8_t cid32[32];
    uint32_t duration_ms;
};

static bool build_openmg_atrac_oma(
    const std::string& plain_oma_path,
    const TrackMeta& meta,
    const std::vector<uint8_t>& ekb_1d,
    const uint8_t share_p_sid[16],
    PackedOma& out,
    std::string& err
) {
    std::vector<uint8_t> data;
    if (!fs_read_file(plain_oma_path, data, err)) return false;
    size_t ea3_off = 0;
    if (data.size() >= 10 && (std::memcmp(data.data(), "ea3", 3) == 0 || std::memcmp(data.data(), "ID3", 3) == 0)) {
        size_t tsz = (((size_t)(data[6] & 0x7f)) << 21) | (((size_t)(data[7] & 0x7f)) << 14) |
                     (((size_t)(data[8] & 0x7f)) << 7) | ((size_t)(data[9] & 0x7f));
        ea3_off = 10 + tsz;
    }
    if (ea3_off + 96 > data.size() || std::memcmp(data.data() + ea3_off, "EA3", 3) != 0) {
        err = "Missing EA3 header in unprotected OMA"; return false;
    }
    const uint8_t* props = data.data() + ea3_off + 0x20;
    size_t fb = 0, spf = 0;
    if (props[0] == 0x00 && props[1] == 0x02 && props[2] == 0x20 && props[3] == 0x18) { fb = 192; spf = 1024; }
    else if (props[0] == 0x00 && props[1] == 0x00 && props[2] == 0x20 && props[3] == 0x26) { fb = 304; spf = 1024; }
    else if (props[0] == 0x00 && props[1] == 0x00 && props[2] == 0x20 && props[3] == 0x30) { fb = 384; spf = 1024; }
    else if (props[0] == 0x01 && props[1] == 0x00 && props[2] == 0x28 && props[3] == 0x22) { fb = 280; spf = 2048; }
    else if (props[0] == 0x01 && props[1] == 0x00 && props[2] == 0x28 && props[3] == 0x2e) { fb = 376; spf = 2048; }
    else if (props[0] == 0x01 && props[1] == 0x00 && props[2] == 0x28 && props[3] == 0xb9) { fb = 1488; spf = 2048; }
    else if (props[0] == 0x01 && props[1] == 0x00 && props[2] == 0x28 && props[3] == 0xff) { fb = 2048; spf = 2048; }
    else { err = "Unsupported ATRAC codec_props"; return false; }

    size_t raw_len = data.size() - (ea3_off + 96);
    if (raw_len == 0 || (raw_len % fb) != 0) { err = "Invalid ATRAC payload length"; return false; }
    uint64_t frame_count = raw_len / fb;
    uint32_t dur_ms = (uint32_t)((frame_count * spf * 1000ULL) / 44100ULL);

    uint8_t r_val[16], m_val[8], k_seed[8], iv_0[8];
    if (!derive_ekb_root_key_0001001d(ekb_1d, r_val, err)) return false;
    if (!random_bytes(m_val, 8) || !random_bytes(k_seed, 8) || !random_bytes(iv_0, 8)) {
        err = "CSPRNG failed"; return false;
    }
    std::memset(out.cid32, 0, 32);
    out.cid32[4] = 0x01; out.cid32[5] = 0x0f; out.cid32[6] = 0x50; out.cid32[7] = 0x00;
    if (!random_bytes(out.cid32 + 8, 16)) { err = "CSPRNG failed"; return false; }

    uint8_t lsi[428];
    std::memset(lsi, 0, sizeof(lsi));
    static const uint8_t lsi_hdr[10] = {0x00, 0x01, 0x00, 0x40, 0x00, 0xdc, 0x00, 0x70, 0x00, 0x08};
    std::memcpy(lsi, lsi_hdr, 10);

    uint8_t* b1 = lsi + 16;
    std::memcpy(b1, "KEYRING     ", 12);
    b1[12] = 0x00; b1[13] = 0x10; b1[14] = 0x00; b1[15] = 0x03;
    static const uint8_t b1_mid[8] = {0x00, 0x28, 0x00, 0x01, 0x00, 0x03, 0x00, 0x00};
    std::memcpy(b1 + 16, b1_mid, 8);
    wr_be32(b1 + 28, 0x0001001Du);
    std::vector<uint8_t> wrapped_m = des3_ede2_ecb(r_val, m_val, 8, false);
    std::memcpy(b1 + 32, wrapped_m.data(), 8);
    std::memcpy(b1 + 40, k_seed, 8);
    std::memcpy(lsi + 80, ekb_1d.data(), 220);

    uint8_t* b3 = lsi + 300;
    std::memcpy(b3, "!CID        ", 12);
    b3[12] = 0x00; b3[13] = 0x10; b3[14] = 0x00; b3[15] = 0x02;
    std::memcpy(b3 + 16, out.cid32, 32);
    std::memcpy(b3 + 48, "SHARE_P_SID ", 12);
    b3[60] = 0x00; b3[61] = 0x10; b3[62] = 0x00; b3[63] = 0x01;
    std::memcpy(b3 + 64, share_p_sid, 16);
    std::memcpy(b3 + 80, "!REFID      ", 12);
    b3[92] = 0x00; b3[93] = 0x10; b3[94] = 0x00; b3[95] = 0x01;
    static const uint8_t refid[16] = {0x01, 0x01, 0x00, 0x00, 0x03, 0x01, 0x02, 0x00, 0,0,0,0,0,0,0,0};
    std::memcpy(b3 + 96, refid, 16);

    uint8_t zeros[8] = {0}, s_val[8], mac[8];
    DesKey(m_val).crypt_block(zeros, s_val, false);
    des_cbc_mac(s_val, b3, 112, mac);
    std::memcpy(lsi + 412, mac, 8);

    std::vector<uint8_t> frames;
    auto push_v = [&](const std::vector<uint8_t>& v) { frames.insert(frames.end(), v.begin(), v.end()); };
    push_v(encode_geob_omg_lsi(lsi));
    push_v(encode_utf16be_frame("TIT2", meta.title));
    push_v(encode_utf16be_frame("TPE1", meta.artist));
    push_v(encode_utf16be_frame("TALB", meta.album));
    push_v(encode_utf16be_frame("TCON", meta.genre));
    if (frames.size() > 3062) { err = "ID3 frames exceed 3062 bytes"; return false; }

    std::vector<uint8_t> ea3_tag(3072, 0);
    static const uint8_t tag_hdr[10] = {0x65, 0x61, 0x33, 0x03, 0x00, 0x00, 0x00, 0x00, 0x17, 0x76};
    std::memcpy(ea3_tag.data(), tag_hdr, 10);
    std::memcpy(ea3_tag.data() + 10, frames.data(), frames.size());

    uint8_t ea3_hdr[96];
    std::memset(ea3_hdr, 0, 96);
    static const uint8_t hdr8[8] = {0x45, 0x41, 0x33, 0x01, 0x00, 0x60, 0x00, 0x01};
    std::memcpy(ea3_hdr, hdr8, 8);
    std::memcpy(ea3_hdr + 0x0c, out.cid32 + 4, 20);
    std::memcpy(ea3_hdr + 0x20, props, 4);
    std::memcpy(ea3_hdr + 0x58, iv_0, 8);

    uint8_t e_key[8];
    DesKey(m_val).crypt_block(k_seed, e_key, false);
    std::vector<uint8_t> enc = des_cbc_encrypt(e_key, iv_0, data.data() + ea3_off + 96, raw_len);

    out.bytes.clear();
    out.bytes.reserve(3072 + 96 + enc.size());
    out.bytes.insert(out.bytes.end(), ea3_tag.begin(), ea3_tag.end());
    out.bytes.insert(out.bytes.end(), ea3_hdr, ea3_hdr + 96);
    out.bytes.insert(out.bytes.end(), enc.begin(), enc.end());
    out.enc_id = 1;
    std::memcpy(out.codec_props, props, 4);
    out.duration_ms = dur_ms;
    return true;
}

static bool build_mp3_oma(
    const std::string& mp3_path,
    const TrackMeta& meta,
    uint16_t slot,
    const uint8_t unit_key_4b[4],
    bool allow_vbr,
    PackedOma& out,
    std::string& err
) {
    std::vector<uint8_t> data;
    if (!fs_read_file(mp3_path, data, err)) return false;
    size_t start = 0;
    if (data.size() >= 10 && std::memcmp(data.data(), "ID3", 3) == 0) {
        size_t tsz = (((size_t)(data[6] & 0x7f)) << 21) | (((size_t)(data[7] & 0x7f)) << 14) |
                     (((size_t)(data[8] & 0x7f)) << 7) | ((size_t)(data[9] & 0x7f));
        start = 10 + tsz;
    }
    size_t end = data.size();
    if (end >= start + 128 && std::memcmp(data.data() + end - 128, "TAG", 3) == 0) end -= 128;

    static const uint32_t BITRATES[16] = {0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0};
    size_t pos = start, frames = 0;
    uint32_t first_br = 0;
    uint8_t first_idx = 0;
    bool is_vbr = false;
    uint64_t sum_br = 0;
    while (pos + 4 <= end) {
        uint32_t hdr = rd_be32(data.data() + pos);
        if (((hdr >> 21) & 0x7FFu) != 0x7FFu) { err = "MP3 sync lost"; return false; }
        if (((hdr >> 19) & 3u) != 3u || ((hdr >> 17) & 3u) != 1u) { err = "MP3 must be MPEG-1 Layer III"; return false; }
        if (((hdr >> 10) & 3u) != 0u) { err = "MP3 must be 44.1 kHz"; return false; }
        uint32_t br_idx = (hdr >> 12) & 0xFu;
        uint32_t br = BITRATES[br_idx];
        if (br == 0) { err = "Invalid MP3 bitrate"; return false; }
        if (first_br == 0) { first_br = br; first_idx = (uint8_t)br_idx; }
        else if (br != first_br) {
            if (!allow_vbr) { err = "VBR MP3 in CBR mode"; return false; }
            is_vbr = true;
        }
        sum_br += br;
        size_t flen = (144u * br * 1000u) / 44100u + ((hdr >> 9) & 1u);
        if (pos + flen > end) { err = "Truncated MP3 frame"; return false; }
        pos += flen;
        ++frames;
    }
    if (frames == 0 || pos != end) { err = "Empty or incomplete MP3 stream"; return false; }

    uint8_t mode_byte = (is_vbr || allow_vbr) ? 0x90 : 0x80;
    uint8_t idx_byte = first_idx;
    if (mode_byte == 0x90) {
        uint32_t avg = (uint32_t)(sum_br / frames);
        uint32_t best_diff = 0xFFFFFFFFu;
        for (int i = 1; i <= 14; ++i) {
            uint32_t d = (BITRATES[i] > avg) ? (BITRATES[i] - avg) : (avg - BITRATES[i]);
            if (d < best_diff) { best_diff = d; idx_byte = (uint8_t)i; }
        }
    }
    uint32_t dur_ms = (uint32_t)(((uint64_t)frames * 1152ULL * 1000ULL) / 44100ULL);
    out.codec_props[0] = 0x03; out.codec_props[1] = mode_byte;
    out.codec_props[2] = (uint8_t)(0xd0 | idx_byte); out.codec_props[3] = 0x10;

    std::memset(out.cid32, 0, 32);
    out.cid32[4] = 0x01; out.cid32[5] = 0x0f; out.cid32[6] = 0x50; out.cid32[7] = 0x00;
    if (!random_bytes(out.cid32 + 8, 16)) { err = "CSPRNG failed"; return false; }

    std::vector<uint8_t> id3;
    auto push_v = [&](const std::vector<uint8_t>& v) { id3.insert(id3.end(), v.begin(), v.end()); };
    push_v(encode_utf16be_frame("TIT2", meta.title));
    push_v(encode_utf16be_frame("TPE1", meta.artist));
    push_v(encode_utf16be_frame("TALB", meta.album));
    push_v(encode_utf16be_frame("TCON", meta.genre));
    push_v(encode_utf16be_frame("TLEN", std::to_string(dur_ms)));
    if (id3.size() > 3062) { err = "ID3 too large"; return false; }

    std::vector<uint8_t> ea3_tag(3072, 0);
    static const uint8_t tag_hdr[10] = {0x65, 0x61, 0x33, 0x03, 0x00, 0x00, 0x00, 0x00, 0x17, 0x76};
    std::memcpy(ea3_tag.data(), tag_hdr, 10);
    std::memcpy(ea3_tag.data() + 10, id3.data(), id3.size());

    uint8_t ea3_hdr[96];
    std::memset(ea3_hdr, 0, 96);
    static const uint8_t hdr8[8] = {0x45, 0x41, 0x33, 0x01, 0x00, 0x60, 0xFF, 0xFE};
    std::memcpy(ea3_hdr, hdr8, 8);
    std::memcpy(ea3_hdr + 0x0c, out.cid32 + 4, 20);
    std::memcpy(ea3_hdr + 0x20, out.codec_props, 4);
    wr_be32(ea3_hdr + 0x24, dur_ms);
    wr_be32(ea3_hdr + 0x28, (uint32_t)frames);

    uint8_t key4[4];
    derive_mp3_xor_key(slot, unit_key_4b, key4);
    size_t plen = end - start;
    out.bytes.resize(3072 + 96 + plen);
    std::memcpy(out.bytes.data(), ea3_tag.data(), 3072);
    std::memcpy(out.bytes.data() + 3072, ea3_hdr, 96);
    for (size_t i = 0; i < plen; ++i) {
        out.bytes[3168 + i] = data[start + i] ^ key4[i & 3];
    }
    out.enc_id = 0x0000FFFEu;
    out.duration_ms = dur_ms;
    return true;
}

// ============================================================================
// OMGAUDIO Catalog Reader, Appender, Deleter, Backup & Verify
// ============================================================================

static std::string read_tag_cell(const uint8_t* cell) {
    if (cell[5] == 0x02) {
        std::vector<uint16_t> u;
        for (int i = 6; i + 1 < 0x80; i += 2) {
            uint16_t ch = rd_be16(cell + i);
            if (ch == 0) break;
            u.push_back(ch);
        }
        return utf16_to_utf8(u);
    }
    size_t len = 0;
    while (6 + len < 0x80 && cell[6 + len] != 0) ++len;
    return std::string(reinterpret_cast<const char*>(cell + 6), len);
}

static void write_tag_cell(uint8_t* dst, const char id[4], const std::string& text) {
    std::memset(dst, 0, 0x80);
    std::memcpy(dst, id, 4);
    dst[4] = 0x00; dst[5] = 0x02;
    std::vector<uint16_t> u = utf8_to_utf16(text);
    size_t pos = 6;
    for (size_t i = 0; i < u.size() && pos + 2 <= 0x80; ++i, pos += 2) {
        wr_be16(dst + pos, u[i]);
    }
}

static void ensure_row_capacity(std::vector<uint8_t>& tbl, size_t needed, size_t width) {
    size_t cur = rd_be16(tbl.data() + 36);
    if (needed <= cur) return;
    tbl.resize(48 + needed * width, 0);
    wr_be32(tbl.data() + 24, (uint32_t)(16 + needed * width));
    wr_be16(tbl.data() + 36, (uint16_t)needed);
}

static bool resolve_mp3_unit_key(const std::string& vol_root, uint8_t key4[4]) {
    std::vector<std::string> cands = {
        path_join(vol_root, path_join("MP3FM", "DvID.dat")),
        path_join(vol_root, "DvID.dat"),
    };
    const char* ev = std::getenv("WALKMAN_UNIT_KEY");
    if (ev && *ev) cands.push_back(ev);
#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata && *appdata) {
        cands.push_back(path_join(appdata, path_join("WalkmanCompanion", "unit-key.bin")));
        cands.push_back(path_join(appdata, path_join("WalkmanWorkbench", path_join("UnitKeyStore", "unit-key.bin"))));
    }
    const char* local = std::getenv("LOCALAPPDATA");
    if (local && *local) cands.push_back(path_join(local, path_join("WalkmanCompanion", "unit-key.bin")));
    const char* prof = std::getenv("USERPROFILE");
    if (prof && *prof) cands.push_back(path_join(prof, path_join(".walkman-companion", "unit-key.bin")));
#else
    const char* home = std::getenv("HOME");
    if (home && *home) {
        cands.push_back(std::string(home) + "/Library/Application Support/WalkmanWorkbench/UnitKeyStore/unit-key.bin");
        cands.push_back(std::string(home) + "/Library/Application Support/WalkmanCompanion/unit-key.bin");
    }
#endif
    std::string dummy;
    for (size_t i = 0; i < cands.size(); ++i) {
        std::vector<uint8_t> d;
        if (fs_read_file(cands[i], d, dummy)) {
            if (d.size() == 4) { std::memcpy(key4, d.data(), 4); return true; }
            if (d.size() >= 14) { std::memcpy(key4, d.data() + 10, 4); return true; }
        }
    }
    return false;
}

static std::string oma_filename(uint16_t slot) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "1%07X.OMA", (unsigned)slot);
    return std::string(buf);
}

// ============================================================================
// Subcommands
// ============================================================================

static int cmd_devices() {
    std::string atrac = find_tool("atracdenc", "WALKMAN_ATRACDENC");
    std::string ff = find_tool("ffmpeg", "WALKMAN_FFMPEG");
    std::cout << "{\n";
    std::cout << "  \"atracdenc\": " << (atrac.empty() ? "null" : json_escape(atrac)) << ",\n";
    std::cout << "  \"ffmpeg\": " << (ff.empty() ? "null" : json_escape(ff)) << ",\n";
    std::cout << "  \"devices\": [\n";
    bool first = true;
#ifdef _WIN32
    DWORD mask = GetLogicalDrives();
    for (int bit = 3; bit < 26; ++bit) {
        if (!(mask & (1u << bit))) continue;
        char letter = (char)('A' + bit);
        std::string mount = std::string(1, letter) + ":\\";
        UINT dtype = GetDriveTypeW(utf8_to_wide(mount).c_str());
        if (dtype != DRIVE_REMOVABLE && dtype != DRIVE_FIXED) continue;
        std::string omg = mount + "OMGAUDIO";
        if (!fs_is_file(path_join(omg, "04CNTINF.DAT")) || !fs_is_file(path_join(omg, "01TREE01.DAT"))) continue;
        ULARGE_INTEGER avail, total, freeb;
        avail.QuadPart = 0; total.QuadPart = 0; freeb.QuadPart = 0;
        GetDiskFreeSpaceExW(utf8_to_wide(mount).c_str(), &avail, &total, &freeb);
        wchar_t volbuf[261] = {0};
        std::string label = "Walkman (" + std::string(1, letter) + ":)";
        if (GetVolumeInformationW(utf8_to_wide(mount).c_str(), volbuf, 260, NULL, NULL, NULL, NULL, 0) && volbuf[0]) {
            label = wide_to_utf8(volbuf) + " (" + std::string(1, letter) + ":)";
        }
        uint8_t k4[4];
        bool has_mp3 = resolve_mp3_unit_key(mount, k4);
        if (!first) std::cout << ",\n";
        first = false;
        std::cout << "    {\"volumeName\": " << json_escape(label)
                  << ", \"mountPath\": " << json_escape(mount)
                  << ", \"omgaudioPath\": " << json_escape(omg)
                  << ", \"freeBytes\": " << avail.QuadPart
                  << ", \"totalBytes\": " << total.QuadPart
                  << ", \"hasEkb1D\": " << (fs_is_file(path_join(omg, "0001001D.DAT")) ? "true" : "false")
                  << ", \"hasSrcidlst\": " << (fs_is_file(path_join(omg, "SRCIDLST.DAT")) ? "true" : "false")
                  << ", \"hasMp3UnitKey\": " << (has_mp3 ? "true" : "false") << "}";
    }
#else
    std::vector<DirEntry> vols = fs_list_dir("/Volumes");
    for (size_t i = 0; i < vols.size(); ++i) {
        if (!vols[i].is_dir) continue;
        std::string mount = "/Volumes/" + vols[i].name;
        std::string omg = mount + "/OMGAUDIO";
        if (!fs_is_file(omg + "/04CNTINF.DAT") || !fs_is_file(omg + "/01TREE01.DAT")) continue;
        uint8_t k4[4];
        bool has_mp3 = resolve_mp3_unit_key(mount, k4);
        if (!first) std::cout << ",\n";
        first = false;
        std::cout << "    {\"volumeName\": " << json_escape(vols[i].name)
                  << ", \"mountPath\": " << json_escape(mount)
                  << ", \"omgaudioPath\": " << json_escape(omg)
                  << ", \"freeBytes\": 0, \"totalBytes\": 0"
                  << ", \"hasEkb1D\": " << (fs_is_file(omg + "/0001001D.DAT") ? "true" : "false")
                  << ", \"hasSrcidlst\": " << (fs_is_file(omg + "/SRCIDLST.DAT") ? "true" : "false")
                  << ", \"hasMp3UnitKey\": " << (has_mp3 ? "true" : "false") << "}";
    }
#endif
    std::cout << "\n  ]\n}\n";
    return 0;
}

static bool cmd_inspect(const std::string& omg, std::string& err) {
    std::vector<uint8_t> t1, cntinf;
    if (!fs_read_file(path_join(omg, "01TREE01.DAT"), t1, err)) return false;
    if (!fs_read_file(path_join(omg, "04CNTINF.DAT"), cntinf, err)) return false;
    size_t g1_off = rd_be32(t1.data() + 20);
    size_t p1_off = rd_be32(t1.data() + 36);
    size_t g1_cnt = rd_be16(t1.data() + g1_off + 4);
    size_t p1_phys = rd_be16(t1.data() + p1_off + 4);
    size_t p1_act = rd_be32(t1.data() + p1_off + 8);
    size_t cntinf_rows = rd_be16(cntinf.data() + 36);

    std::vector<std::pair<size_t, uint16_t>> gstarts;
    for (size_t i = 0; i < g1_cnt; ++i) {
        size_t eo = g1_off + 16 + i * 8;
        if (eo + 8 > t1.size()) break;
        uint16_t gid = rd_be16(t1.data() + eo);
        size_t st = rd_be16(t1.data() + eo + 4);
        if (st > 0) gstarts.push_back({st, gid});
    }
    std::sort(gstarts.begin(), gstarts.end());

    struct Row {
        uint16_t slot, gid;
        std::string fname, cname, title, artist, album, genre;
        bool exists;
        uint64_t fbytes;
        uint32_t enc, br, dur;
    };
    std::vector<Row> rows;
    uint64_t total_dur = 0, total_bytes = 0;
    std::string oma_dir = path_join(omg, "10F00");
    for (size_t i = 0; i < p1_act; ++i) {
        size_t off = p1_off + 16 + i * 2;
        if (off + 2 > t1.size()) break;
        uint16_t slot = rd_be16(t1.data() + off);
        if (slot == 0) continue;
        uint16_t gid = 0;
        for (size_t j = 0; j < gstarts.size(); ++j) {
            if (gstarts[j].first <= i + 1) gid = gstarts[j].second;
            else break;
        }
        Row r;
        r.slot = slot; r.gid = gid;
        r.fname = oma_filename(slot);
        std::string fp = path_join(oma_dir, r.fname);
        r.exists = fs_is_file(fp);
        r.fbytes = r.exists ? fs_file_size(fp) : 0;
        r.enc = 0; r.br = 0; r.dur = 0; r.cname = "Unknown";
        if (slot <= cntinf_rows && 48 + (size_t)slot * 0x290 <= cntinf.size()) {
            const uint8_t* p = cntinf.data() + 48 + (size_t)(slot - 1) * 0x290;
            r.enc = rd_be32(p);
            auto cd = describe_codec(p + 4);
            r.cname = cd.first; r.br = cd.second;
            r.dur = rd_be32(p + 8);
            r.title = read_tag_cell(p + 0x10);
            r.artist = read_tag_cell(p + 0x90);
            r.album = read_tag_cell(p + 0x110);
            r.genre = read_tag_cell(p + 0x190);
        }
        total_dur += r.dur;
        total_bytes += r.fbytes;
        rows.push_back(r);
    }
    size_t sidecars = count_and_clean_sidecars(omg, false);
    std::cout << "{\n"
              << "  \"omgaudioPath\": " << json_escape(omg) << ",\n"
              << "  \"activeTracks\": " << rows.size() << ",\n"
              << "  \"physicalCapacity\": " << p1_phys << ",\n"
              << "  \"totalDurationMs\": " << total_dur << ",\n"
              << "  \"totalAudioBytes\": " << total_bytes << ",\n"
              << "  \"hasEkb1D\": " << (fs_is_file(path_join(omg, "0001001D.DAT")) ? "true" : "false") << ",\n"
              << "  \"hasSrcidlst\": " << (fs_is_file(path_join(omg, "SRCIDLST.DAT")) ? "true" : "false") << ",\n"
              << "  \"sidecarCount\": " << sidecars << ",\n"
              << "  \"tracks\": [\n";
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = rows[i];
        std::cout << "    {\"slot\": " << r.slot
                  << ", \"filename\": " << json_escape(r.fname)
                  << ", \"fileExists\": " << (r.exists ? "true" : "false")
                  << ", \"fileBytes\": " << r.fbytes
                  << ", \"encId\": " << r.enc
                  << ", \"codecName\": " << json_escape(r.cname)
                  << ", \"bitrateKbps\": " << r.br
                  << ", \"durationMs\": " << r.dur
                  << ", \"title\": " << json_escape(r.title)
                  << ", \"artist\": " << json_escape(r.artist)
                  << ", \"album\": " << json_escape(r.album)
                  << ", \"genre\": " << json_escape(r.genre)
                  << ", \"groupId\": " << r.gid << "}"
                  << (i + 1 < rows.size() ? "," : "") << "\n";
    }
    std::cout << "  ]\n}\n";
    return true;
}

static TrackMeta probe_audio_meta(const std::string& input, uint32_t& dur_ms, std::string& codec_out) {
    TrackMeta m;
    m.title = path_stem(input);
    m.artist = "Unknown Artist";
    m.album = "Unknown Album";
    m.genre = "Other";
    dur_ms = 0;
    codec_out = path_ext_lower(input);
    for (size_t i = 0; i < codec_out.size(); ++i) codec_out[i] = (char)std::toupper((unsigned char)codec_out[i]);

    std::string ffp = find_tool("ffprobe", "WALKMAN_FFPROBE");
    if (!ffp.empty()) {
        std::string out, err;
        std::vector<std::string> argv = {
            ffp, "-v", "error",
            "-show_entries", "format=duration:stream=codec_name:format_tags=title,artist,album,genre,TITLE,ARTIST,ALBUM,GENRE",
            "-of", "default=noprint_wrappers=1", input
        };
        if (run_process_capture(argv, out, err)) {
            std::istringstream iss(out);
            std::string line;
            while (std::getline(iss, line)) {
                if (!line.empty() && line[line.size() - 1] == '\r') line.pop_back();
                size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq), v = line.substr(eq + 1);
                if (v.empty()) continue;
                for (size_t i = 0; i < k.size(); ++i) k[i] = (char)std::tolower((unsigned char)k[i]);
                if (k == "duration") { double s = std::atof(v.c_str()); if (s > 0) dur_ms = (uint32_t)(s * 1000.0 + 0.5); }
                else if (k == "codec_name") codec_out = v;
                else if (k == "tag:title") m.title = v;
                else if (k == "tag:artist") m.artist = v;
                else if (k == "tag:album") m.album = v;
                else if (k == "tag:genre") m.genre = v;
            }
        }
    }
    return m;
}

static bool encode_source(
    const std::string& input,
    const std::string& codec,
    double gain_db,
    const std::string& tmp_dir,
    const std::string& tag,
    std::string& out_file,
    std::string& err
) {
    bool is_mp3 = codec.size() >= 4 && codec.substr(0, 4) == "mp3-";
    std::string ff = find_tool("ffmpeg", "WALKMAN_FFMPEG");
    if (is_mp3) {
        if (ff.empty()) { err = "ffmpeg is required for MP3 encoding"; return false; }
        out_file = path_join(tmp_dir, tag + ".mp3");
        std::vector<std::string> argv = {ff, "-v", "error", "-y", "-i", input, "-vn"};
        if (gain_db < -0.01 || gain_db > 0.01) {
            char gb[32]; std::snprintf(gb, sizeof(gb), "volume=%.2fdB", gain_db);
            argv.push_back("-af"); argv.push_back(gb);
        }
        argv.push_back("-ar"); argv.push_back("44100");
        argv.push_back("-ac"); argv.push_back("2");
        argv.push_back("-c:a"); argv.push_back("libmp3lame");
        if (codec == "mp3-vbr" || codec == "mp3-v0") {
            argv.push_back("-q:a"); argv.push_back("0");
        } else {
            std::string br = codec.substr(4);
            int kbps = std::atoi(br.c_str());
            argv.push_back("-b:a"); argv.push_back(br + "k");
            argv.push_back("-minrate"); argv.push_back(br + "k");
            argv.push_back("-maxrate"); argv.push_back(br + "k");
            argv.push_back("-bufsize"); argv.push_back(std::to_string(kbps * 2) + "k");
        }
        argv.push_back("-write_xing"); argv.push_back("0");
        argv.push_back("-id3v2_version"); argv.push_back("0");
        argv.push_back("-write_id3v1"); argv.push_back("0");
        argv.push_back(out_file);
        std::string o, e;
        if (!run_process_capture(argv, o, e)) { err = "ffmpeg MP3 encode failed: " + e; return false; }
        return true;
    }

    if (path_ext_lower(input) == "oma") {
        out_file = input;
        return true;
    }
    std::string atrac = find_tool("atracdenc", "WALKMAN_ATRACDENC");
    if (atrac.empty()) { err = "atracdenc not found next to executable or on PATH"; return false; }
    std::string wav = path_join(tmp_dir, tag + ".wav");
    out_file = path_join(tmp_dir, tag + ".oma");
    if (!ff.empty()) {
        std::vector<std::string> argv = {ff, "-v", "error", "-y", "-i", input, "-vn"};
        if (gain_db < -0.01 || gain_db > 0.01) {
            char gb[32]; std::snprintf(gb, sizeof(gb), "volume=%.2fdB", gain_db);
            argv.push_back("-af"); argv.push_back(gb);
        }
        argv.push_back("-ar"); argv.push_back("44100");
        argv.push_back("-ac"); argv.push_back("2");
        argv.push_back("-c:a"); argv.push_back("pcm_s16le");
        argv.push_back(wav);
        std::string o, e;
        if (!run_process_capture(argv, o, e)) { err = "ffmpeg WAV decode failed: " + e; return false; }
    } else if (path_ext_lower(input) == "wav") {
        std::vector<uint8_t> raw;
        if (!fs_read_file(input, raw, err) || !fs_write_file(wav, raw.data(), raw.size(), err)) return false;
    } else {
        err = "ffmpeg not found to decode non-WAV source"; return false;
    }

    std::vector<std::string> aargs = {atrac, "-e"};
    if (codec == "plus64") { aargs.push_back("atrac3plus"); aargs.push_back("--bitrate=64"); }
    else if (codec == "plus256") { aargs.push_back("atrac3plus"); aargs.push_back("--bitrate=256"); }
    else if (codec == "plus352") { aargs.push_back("atrac3plus"); }
    else if (codec == "lp4") { aargs.push_back("atrac3_lp4"); }
    else if (codec == "lp2") { aargs.push_back("atrac3"); }
    else { fs_remove_file(wav); err = "Unsupported ATRAC codec: " + codec; return false; }
    aargs.push_back("-i"); aargs.push_back(wav);
    aargs.push_back("-o"); aargs.push_back(out_file);
    std::string o, e;
    bool ok = run_process_capture(aargs, o, e);
    fs_remove_file(wav);
    if (!ok) { err = "atracdenc failed: " + e; return false; }
    return true;
}

static bool cmd_transfer(const std::vector<std::string>& args, std::string& err) {
    if (args.size() < 2) { err = "Usage: transfer <omgaudio> --codec <...> <file1> [...]"; return false; }
    std::string omg = args[0];
    std::string codec = "plus64";
    double gain_db = -4.0;
    std::string t_ov, a_ov, al_ov, g_ov;
    bool has_t = false, has_a = false, has_al = false, has_g = false;
    std::vector<std::string> files;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--codec" && i + 1 < args.size()) codec = args[++i];
        else if (args[i] == "--gain-db" && i + 1 < args.size()) gain_db = std::atof(args[++i].c_str());
        else if (args[i] == "--title" && i + 1 < args.size()) { t_ov = args[++i]; has_t = true; }
        else if (args[i] == "--artist" && i + 1 < args.size()) { a_ov = args[++i]; has_a = true; }
        else if (args[i] == "--album" && i + 1 < args.size()) { al_ov = args[++i]; has_al = true; }
        else if (args[i] == "--genre" && i + 1 < args.size()) { g_ov = args[++i]; has_g = true; }
        else files.push_back(args[i]);
    }
    if (files.empty()) { err = "No input files specified"; return false; }

    bool is_mp3 = codec.size() >= 4 && codec.substr(0, 4) == "mp3-";
    bool is_vbr = (codec == "mp3-vbr" || codec == "mp3-v0");
    uint8_t unit_key[4] = {0};
    std::vector<uint8_t> ekb_1d;
    uint8_t share_sid[16] = {0};
    if (is_mp3) {
        if (!resolve_mp3_unit_key(path_parent(omg), unit_key)) {
            err = "MP3 transfer requires DvID.dat on Walkman or saved unit-key.bin"; return false;
        }
    } else {
        if (!fs_read_file(path_join(omg, "0001001D.DAT"), ekb_1d, err)) return false;
        std::vector<uint8_t> src;
        if (!fs_read_file(path_join(omg, "SRCIDLST.DAT"), src, err)) return false;
        if (src.size() < 48 || rd_be16(src.data()) != 1 || rd_be16(src.data() + 4) < 1) {
            err = "Invalid SRCIDLST.DAT"; return false;
        }
        std::memcpy(share_sid, src.data() + 16, 16);
    }

    std::vector<uint8_t> t1, cntinf, cidlst;
    if (!fs_read_file(path_join(omg, "01TREE01.DAT"), t1, err)) return false;
    if (!fs_read_file(path_join(omg, "04CNTINF.DAT"), cntinf, err)) return false;
    if (!fs_read_file(path_join(omg, "05CIDLST.DAT"), cidlst, err)) return false;

    size_t g1_off = rd_be32(t1.data() + 20);
    size_t p1_off = rd_be32(t1.data() + 36);
    size_t p1_len = rd_be32(t1.data() + 40);
    size_t g1_cnt = rd_be16(t1.data() + g1_off + 4);
    size_t p1_phys = rd_be16(t1.data() + p1_off + 4);
    size_t p1_act = rd_be32(t1.data() + p1_off + 8);

    std::set<uint16_t> used;
    uint16_t max_slot = 0;
    for (size_t i = 0; i < p1_act; ++i) {
        uint16_t s = rd_be16(t1.data() + p1_off + 16 + i * 2);
        if (s > 0) { used.insert(s); if (s > max_slot) max_slot = s; }
    }
    std::string oma_dir = path_join(omg, "10F00");
    fs_mkdir_p(oma_dir);
    std::vector<uint16_t> slots;
    uint16_t cand = (uint16_t)(max_slot + 1);
    while (slots.size() < files.size()) {
        if (!used.count(cand) && !fs_is_file(path_join(oma_dir, oma_filename(cand)))) slots.push_back(cand);
        ++cand;
    }
    size_t new_p1_act = p1_act + files.size();
    if (new_p1_act > p1_phys) {
        size_t needed = ((new_p1_act * 2 + 0xFF) / 0x100) * 0x100;
        size_t new_tlen = 0x10 + needed;
        if (new_tlen > p1_len) {
            t1.resize(p1_off + new_tlen, 0);
            wr_be32(t1.data() + 40, (uint32_t)new_tlen);
        }
        wr_be16(t1.data() + p1_off + 4, (uint16_t)(needed / 2));
    }
    ensure_row_capacity(cntinf, slots.back(), 0x290);
    ensure_row_capacity(cidlst, slots.back(), 0x30);
    uint8_t cid_footer[8] = {0};
    if (cidlst.size() >= 96) std::memcpy(cid_footer, cidlst.data() + 88, 8);

#ifdef _WIN32
    wchar_t tbuf[MAX_PATH];
    GetTempPathW(MAX_PATH, tbuf);
    std::string tmp_dir = path_join(wide_to_utf8(tbuf), "walkman-companion-" + std::to_string((unsigned long)GetCurrentProcessId()) + "-" + std::to_string((unsigned long)std::time(NULL)));
#else
    std::string tmp_dir = "/tmp/walkman-companion-xp-" + std::to_string((unsigned long)getpid()) + "-" + std::to_string((unsigned long)std::time(NULL));
#endif
    fs_mkdir_p(tmp_dir);

    struct Appended { uint16_t slot; std::string fname, cname, title; uint32_t br, dur; uint64_t bytes; };
    std::vector<Appended> appended;
    uint32_t total_ms = 0;
    TrackMeta first_meta;

    for (size_t idx = 0; idx < files.size(); ++idx) {
        uint32_t pdur = 0; std::string pcod;
        TrackMeta meta = probe_audio_meta(files[idx], pdur, pcod);
        if (has_t) meta.title = t_ov;
        if (has_a) meta.artist = a_ov;
        if (has_al) meta.album = al_ov;
        if (has_g) meta.genre = g_ov;
        if (idx == 0) first_meta = meta;

        std::string enc_path;
        if (!encode_source(files[idx], codec, gain_db, tmp_dir, "trk" + std::to_string(idx), enc_path, err)) return false;

        PackedOma packed;
        bool ok = is_mp3
            ? build_mp3_oma(enc_path, meta, slots[idx], unit_key, is_vbr, packed, err)
            : build_openmg_atrac_oma(enc_path, meta, ekb_1d, share_sid, packed, err);
        if (enc_path != files[idx]) fs_remove_file(enc_path);
        if (!ok) return false;

        std::string fname = oma_filename(slots[idx]);
        std::string out_p = path_join(oma_dir, fname);
        if (!fs_write_file(out_p, packed.bytes.data(), packed.bytes.size(), err)) return false;
        if (!verify_oma_firmware_rules(out_p, path_join(omg, "SRCIDLST.DAT"), err)) return false;

        uint8_t* row = cntinf.data() + 48 + (size_t)(slots[idx] - 1) * 0x290;
        std::memset(row, 0, 0x290);
        wr_be32(row, packed.enc_id);
        std::memcpy(row + 4, packed.codec_props, 4);
        wr_be32(row + 8, packed.duration_ms);
        row[12] = 0x00; row[13] = 0x05; row[14] = 0x00; row[15] = 0x80;
        write_tag_cell(row + 0x10, "TIT2", meta.title);
        write_tag_cell(row + 0x90, "TPE1", meta.artist);
        write_tag_cell(row + 0x110, "TALB", meta.album);
        write_tag_cell(row + 0x190, "TCON", meta.genre);
        write_tag_cell(row + 0x210, "TSOP", "");

        uint8_t* crow = cidlst.data() + 48 + (size_t)(slots[idx] - 1) * 0x30;
        std::memset(crow, 0, 0x30);
        std::memcpy(crow, packed.cid32, 32);
        crow[32] = 0x01; crow[33] = 0x02;
        std::memcpy(crow + 40, cid_footer, 8);

        wr_be16(t1.data() + p1_off + 16 + (p1_act + idx) * 2, slots[idx]);
        total_ms += packed.duration_ms;
        auto cd = describe_codec(packed.codec_props);
        appended.push_back({slots[idx], fname, cd.first, meta.title, cd.second, packed.duration_ms, (uint64_t)packed.bytes.size()});
    }

    uint16_t max_g1 = 0;
    for (size_t i = 0; i < g1_cnt; ++i) {
        uint16_t gid = rd_be16(t1.data() + g1_off + 16 + i * 8);
        if (gid > max_g1) max_g1 = gid;
    }
    uint16_t new_g1 = (uint16_t)(max_g1 + 1);
    size_t eo = g1_off + 16 + g1_cnt * 8;
    wr_be16(t1.data() + eo, new_g1);
    wr_be16(t1.data() + eo + 2, 0x0100);
    wr_be16(t1.data() + eo + 4, (uint16_t)(p1_act + 1));
    wr_be16(t1.data() + eo + 6, 0);
    wr_be16(t1.data() + g1_off + 4, (uint16_t)(g1_cnt + 1));
    wr_be32(t1.data() + g1_off + 8, (uint32_t)(g1_cnt + 1));
    wr_be32(t1.data() + p1_off + 8, (uint32_t)new_p1_act);

    std::vector<uint8_t> ginf1;
    if (!fs_read_file(path_join(omg, "03GINF01.DAT"), ginf1, err)) return false;
    ensure_row_capacity(ginf1, new_g1, 0x310);
    uint8_t* r1 = ginf1.data() + 48 + (size_t)(new_g1 - 1) * 0x310;
    std::memset(r1, 0, 0x310);
    wr_be32(r1 + 8, total_ms);
    r1[12] = 0x00; r1[13] = 0x06; r1[14] = 0x00; r1[15] = 0x80;
    write_tag_cell(r1 + 0x10, "TIT2", first_meta.album);
    write_tag_cell(r1 + 0x90, "TPE1", first_meta.artist);
    write_tag_cell(r1 + 0x110, "TCON", first_meta.genre);
    write_tag_cell(r1 + 0x190, "TSOP", "");
    write_tag_cell(r1 + 0x210, "PICP", "");
    write_tag_cell(r1 + 0x290, "PIC0", "");

    struct ViewSpec { const char* t; const char* g; std::string label; };
    ViewSpec views[3] = {
        {"01TREE02.DAT", "03GINF02.DAT", first_meta.artist},
        {"01TREE03.DAT", "03GINF03.DAT", first_meta.album},
        {"01TREE04.DAT", "03GINF04.DAT", first_meta.genre},
    };
    for (int v = 0; v < 3; ++v) {
        std::vector<uint8_t> tb, gb;
        if (!fs_read_file(path_join(omg, views[v].t), tb, err)) return false;
        if (!fs_read_file(path_join(omg, views[v].g), gb, err)) return false;
        size_t goff = rd_be32(tb.data() + 20), toff = rd_be32(tb.data() + 36), tlen = rd_be32(tb.data() + 40);
        size_t gcnt = rd_be16(tb.data() + goff + 4), tcnt = rd_be16(tb.data() + toff + 4);
        uint16_t mg = 0;
        for (size_t i = 0; i < gcnt; ++i) { uint16_t gid = rd_be16(tb.data() + goff + 16 + i * 8); if (gid > mg) mg = gid; }
        uint16_t ng = (uint16_t)(mg + 1);
        ensure_row_capacity(gb, ng, 0x90);
        size_t geo = goff + 16 + gcnt * 8;
        wr_be16(tb.data() + geo, ng);
        wr_be16(tb.data() + geo + 2, 0x0100);
        wr_be16(tb.data() + geo + 4, (uint16_t)(tcnt + 1));
        wr_be16(tb.data() + geo + 6, 0);
        wr_be16(tb.data() + goff + 4, (uint16_t)(gcnt + 1));
        wr_be32(tb.data() + goff + 8, (uint32_t)(gcnt + 1));
        size_t ntcnt = tcnt + slots.size();
        size_t ntlen = 0x10 + ((ntcnt * 2 + 0xFF) / 0x100) * 0x100;
        if (ntlen > tlen) { tb.resize(toff + ntlen, 0); wr_be32(tb.data() + 40, (uint32_t)ntlen); }
        for (size_t i = 0; i < slots.size(); ++i) wr_be16(tb.data() + toff + 16 + (tcnt + i) * 2, slots[i]);
        wr_be16(tb.data() + toff + 4, (uint16_t)ntcnt);
        wr_be32(tb.data() + toff + 8, (uint32_t)ntcnt);
        uint8_t* gr = gb.data() + 48 + (size_t)(ng - 1) * 0x90;
        std::memset(gr, 0, 0x90);
        wr_be32(gr + 8, total_ms);
        gr[12] = 0x00; gr[13] = 0x01; gr[14] = 0x00; gr[15] = 0x80;
        write_tag_cell(gr + 0x10, "TIT2", views[v].label);
        if (!fs_write_file(path_join(omg, views[v].t), tb.data(), tb.size(), err)) return false;
        if (!fs_write_file(path_join(omg, views[v].g), gb.data(), gb.size(), err)) return false;
    }

    std::vector<uint8_t> treinf;
    if (!fs_read_file(path_join(omg, "02TREINF.DAT"), treinf, err)) return false;
    for (int r = 0; r < 4; ++r) {
        size_t off = 48 + r * 0x90 + 8;
        if (off + 4 <= treinf.size()) wr_be32(treinf.data() + off, rd_be32(treinf.data() + off) + total_ms);
    }
    if (!fs_write_file(path_join(omg, "04CNTINF.DAT"), cntinf.data(), cntinf.size(), err)) return false;
    if (!fs_write_file(path_join(omg, "05CIDLST.DAT"), cidlst.data(), cidlst.size(), err)) return false;
    if (!fs_write_file(path_join(omg, "01TREE01.DAT"), t1.data(), t1.size(), err)) return false;
    if (!fs_write_file(path_join(omg, "03GINF01.DAT"), ginf1.data(), ginf1.size(), err)) return false;
    if (!fs_write_file(path_join(omg, "02TREINF.DAT"), treinf.data(), treinf.size(), err)) return false;
    count_and_clean_sidecars(omg, true);

    std::cout << "{\n  \"ok\": true,\n  \"appended\": [\n";
    for (size_t i = 0; i < appended.size(); ++i) {
        const Appended& a = appended[i];
        std::cout << "    {\"slot\": " << a.slot << ", \"filename\": " << json_escape(a.fname)
                  << ", \"codecName\": " << json_escape(a.cname) << ", \"bitrateKbps\": " << a.br
                  << ", \"durationMs\": " << a.dur << ", \"fileBytes\": " << a.bytes
                  << ", \"title\": " << json_escape(a.title) << "}" << (i + 1 < appended.size() ? "," : "") << "\n";
    }
    std::cout << "  ]\n}\n";
    return true;
}

static bool filter_tree(std::vector<uint8_t>& tb, const std::set<uint16_t>& rem, bool keep_phys) {
    size_t goff = rd_be32(tb.data() + 20), toff = rd_be32(tb.data() + 36);
    size_t gcnt = rd_be16(tb.data() + goff + 4), tact = rd_be32(tb.data() + toff + 8);
    struct G { uint16_t gid, flg, aux; size_t st; };
    std::vector<G> groups;
    for (size_t i = 0; i < gcnt; ++i) {
        size_t eo = goff + 16 + i * 8;
        groups.push_back({rd_be16(tb.data() + eo), rd_be16(tb.data() + eo + 2), rd_be16(tb.data() + eo + 6), rd_be16(tb.data() + eo + 4)});
    }
    std::vector<uint16_t> nslots;
    std::vector<size_t> old2new(tact + 1, 0);
    for (size_t p = 1; p <= tact; ++p) {
        uint16_t s = rd_be16(tb.data() + toff + 16 + (p - 1) * 2);
        if (!rem.count(s)) { nslots.push_back(s); old2new[p] = nslots.size(); }
    }
    std::vector<G> ngroups;
    for (size_t i = 0; i < groups.size(); ++i) {
        size_t st = groups[i].st;
        size_t en = (i + 1 < groups.size()) ? (groups[i + 1].st > 0 ? groups[i + 1].st - 1 : 0) : tact;
        if (st == 0 || st > tact) continue;
        if (en > tact) en = tact;
        for (size_t p = st; p <= en; ++p) {
            if (old2new[p] > 0) { ngroups.push_back({groups[i].gid, groups[i].flg, groups[i].aux, old2new[p]}); break; }
        }
    }
    for (size_t i = 0; i < gcnt; ++i) std::memset(tb.data() + goff + 16 + i * 8, 0, 8);
    for (size_t i = 0; i < ngroups.size(); ++i) {
        size_t eo = goff + 16 + i * 8;
        wr_be16(tb.data() + eo, ngroups[i].gid);
        wr_be16(tb.data() + eo + 2, ngroups[i].flg);
        wr_be16(tb.data() + eo + 4, (uint16_t)ngroups[i].st);
        wr_be16(tb.data() + eo + 6, ngroups[i].aux);
    }
    wr_be16(tb.data() + goff + 4, (uint16_t)ngroups.size());
    wr_be32(tb.data() + goff + 8, (uint32_t)ngroups.size());
    for (size_t i = 0; i < tact; ++i) wr_be16(tb.data() + toff + 16 + i * 2, i < nslots.size() ? nslots[i] : 0);
    if (!keep_phys) wr_be16(tb.data() + toff + 4, (uint16_t)nslots.size());
    wr_be32(tb.data() + toff + 8, (uint32_t)nslots.size());
    return true;
}

static bool cmd_delete(const std::string& omg, const std::vector<uint16_t>& slots, std::string& err) {
    std::set<uint16_t> rem(slots.begin(), slots.end());
    std::vector<uint8_t> cntinf;
    if (!fs_read_file(path_join(omg, "04CNTINF.DAT"), cntinf, err)) return false;
    size_t rows = rd_be16(cntinf.data() + 36);
    uint32_t rem_ms = 0;
    for (std::set<uint16_t>::iterator it = rem.begin(); it != rem.end(); ++it) {
        if (*it >= 1 && *it <= rows) rem_ms += rd_be32(cntinf.data() + 48 + (size_t)(*it - 1) * 0x290 + 8);
    }
    const char* trees[4] = {"01TREE01.DAT", "01TREE02.DAT", "01TREE03.DAT", "01TREE04.DAT"};
    for (int i = 0; i < 4; ++i) {
        std::vector<uint8_t> tb;
        if (!fs_read_file(path_join(omg, trees[i]), tb, err)) return false;
        filter_tree(tb, rem, i == 0);
        if (!fs_write_file(path_join(omg, trees[i]), tb.data(), tb.size(), err)) return false;
    }
    std::vector<uint8_t> treinf;
    if (!fs_read_file(path_join(omg, "02TREINF.DAT"), treinf, err)) return false;
    for (int r = 0; r < 4; ++r) {
        size_t off = 48 + r * 0x90 + 8;
        if (off + 4 <= treinf.size()) {
            uint32_t cur = rd_be32(treinf.data() + off);
            wr_be32(treinf.data() + off, cur > rem_ms ? cur - rem_ms : 0);
        }
    }
    if (!fs_write_file(path_join(omg, "02TREINF.DAT"), treinf.data(), treinf.size(), err)) return false;
    size_t del = 0;
    for (std::set<uint16_t>::iterator it = rem.begin(); it != rem.end(); ++it) {
        std::string fp = path_join(path_join(omg, "10F00"), oma_filename(*it));
        if (fs_is_file(fp) && fs_remove_file(fp)) ++del;
    }
    count_and_clean_sidecars(omg, true);
    std::cout << "{\"ok\": true, \"deletedFiles\": " << del << "}\n";
    return true;
}

static bool copy_tree_hashed(const std::string& src, const std::string& dst, const std::string& pfx,
                             std::map<std::string, std::pair<uint64_t, std::string>>& man,
                             size_t& files, uint64_t& bytes, std::string& err) {
    fs_mkdir_p(dst);
    std::vector<DirEntry> ents = fs_list_dir(src);
    for (size_t i = 0; i < ents.size(); ++i) {
        const std::string& n = ents[i].name;
        if ((n.size() >= 2 && n[0] == '.' && n[1] == '_') || n == ".DS_Store") continue;
        std::string sp = path_join(src, n), dp = path_join(dst, n);
        std::string rel = pfx.empty() ? n : (pfx + "/" + n);
        if (ents[i].is_dir) {
            if (!copy_tree_hashed(sp, dp, rel, man, files, bytes, err)) return false;
        } else {
            std::vector<uint8_t> d;
            if (!fs_read_file(sp, d, err) || !fs_write_file(dp, d.data(), d.size(), err)) return false;
            man[rel] = {(uint64_t)d.size(), sha256_hex(d.data(), d.size())};
            ++files; bytes += d.size();
        }
    }
    return true;
}

static void collect_rel_files(const std::string& root, const std::string& pfx, std::map<std::string, std::string>& out) {
    std::vector<DirEntry> ents = fs_list_dir(root);
    for (size_t i = 0; i < ents.size(); ++i) {
        const std::string& n = ents[i].name;
        if ((n.size() >= 2 && n[0] == '.' && n[1] == '_') || n == ".DS_Store") continue;
        std::string fp = path_join(root, n);
        std::string rel = pfx.empty() ? n : (pfx + "/" + n);
        if (ents[i].is_dir) collect_rel_files(fp, rel, out);
        else out[rel] = fp;
    }
}

static bool cmd_eject(const std::string& vol_root, std::string& err) {
    std::string omg = path_join(vol_root, "OMGAUDIO");
    if (fs_is_dir(omg)) count_and_clean_sidecars(omg, true);
#ifdef _WIN32
    if (vol_root.empty() || !std::isalpha((unsigned char)vol_root[0])) { err = "Invalid drive path"; return false; }
    char letter = (char)std::toupper((unsigned char)vol_root[0]);
    std::wstring dev = utf8_to_wide(std::string("\\\\.\\") + letter + ":");
    HANDLE h = CreateFileW(dev.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { err = "Cannot open drive for eject"; return false; }
    DWORD ret = 0;
    BOOL locked = DeviceIoControl(h, FSCTL_LOCK_VOLUME, NULL, 0, NULL, 0, &ret, NULL);
    BOOL dism = DeviceIoControl(h, FSCTL_DISMOUNT_VOLUME, NULL, 0, NULL, 0, &ret, NULL);
    BOOL ej = DeviceIoControl(h, IOCTL_STORAGE_EJECT_MEDIA, NULL, 0, NULL, 0, &ret, NULL);
    CloseHandle(h);
    if (!ej && !(locked && dism)) { err = "Drive busy — close Explorer windows and retry"; return false; }
    std::cout << "{\"ok\": true, \"message\": \"Drive " << letter << ": dismounted and safely ejected\"}\n";
    return true;
#else
    std::string out, e;
    if (!run_process_capture({"/usr/sbin/diskutil", "eject", vol_root}, out, e)) { err = e; return false; }
    std::cout << "{\"ok\": true, \"message\": " << json_escape(out) << "}\n";
    return true;
#endif
}

static bool fips_selftest(std::string& err) {
    const uint8_t k[8] = {0x13,0x34,0x57,0x79,0x9B,0xBC,0xDF,0xF1};
    const uint8_t pt[8] = {0x01,0x23,0x45,0x67,0x89,0xAB,0xCD,0xEF};
    const uint8_t exp[8] = {0x85,0xE8,0x13,0x54,0x0F,0x0A,0xB4,0x05};
    uint8_t ct[8], dec[8];
    DesKey dk(k);
    dk.crypt_block(pt, ct, false);
    dk.crypt_block(ct, dec, true);
    if (std::memcmp(ct, exp, 8) != 0 || std::memcmp(dec, pt, 8) != 0) { err = "DES FIPS failed"; return false; }
    if (sha256_hex((const uint8_t*)"abc", 3) != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") {
        err = "SHA-256 NIST vector failed"; return false;
    }
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Walkman Companion 2.0 CLI (Windows XP-11 Portable C++11)\n"
                  << "Subcommands: devices | inspect | probe | transfer | delete | backup | verify-backup | clean-sidecars | verify-oma | resign-sid | eject | selftest\n";
        return 2;
    }
    std::string cmd = argv[1];
    std::string err;
    bool ok = false;
    if (cmd == "devices") {
        return cmd_devices();
    } else if (cmd == "inspect" && argc >= 3) {
        ok = cmd_inspect(argv[2], err);
    } else if (cmd == "probe" && argc >= 3) {
        uint32_t dms = 0; std::string sc;
        TrackMeta m = probe_audio_meta(argv[2], dms, sc);
        std::cout << "{\"path\": " << json_escape(argv[2]) << ", \"durationMs\": " << dms
                  << ", \"sourceCodec\": " << json_escape(sc) << ", \"sampleRate\": 44100, \"channels\": 2"
                  << ", \"title\": " << json_escape(m.title) << ", \"artist\": " << json_escape(m.artist)
                  << ", \"album\": " << json_escape(m.album) << ", \"genre\": " << json_escape(m.genre) << "}\n";
        ok = true;
    } else if (cmd == "transfer" && argc >= 4) {
        std::vector<std::string> rest(argv + 2, argv + argc);
        ok = cmd_transfer(rest, err);
    } else if (cmd == "delete" && argc >= 4) {
        std::vector<uint16_t> slots;
        for (int i = 3; i < argc; ++i) slots.push_back((uint16_t)std::atoi(argv[i]));
        ok = cmd_delete(argv[2], slots, err);
    } else if (cmd == "backup" && argc >= 4) {
        std::string vol = argv[2], dst = argv[3];
        std::string omg = path_join(vol, "OMGAUDIO");
        if (!fs_is_dir(omg)) { err = "No OMGAUDIO under volume"; }
        else {
            std::map<std::string, std::pair<uint64_t, std::string>> man;
            size_t files = 0; uint64_t bytes = 0;
            ok = copy_tree_hashed(omg, path_join(dst, "OMGAUDIO"), "OMGAUDIO", man, files, bytes, err);
            if (ok && fs_is_dir(path_join(vol, "NWWM"))) {
                ok = copy_tree_hashed(path_join(vol, "NWWM"), path_join(dst, "NWWM"), "NWWM", man, files, bytes, err);
            }
            if (ok) {
                std::ostringstream oss;
                oss << "{\n  \"files\": {\n";
                size_t k = 0;
                for (std::map<std::string, std::pair<uint64_t, std::string>>::iterator it = man.begin(); it != man.end(); ++it, ++k) {
                    oss << "    " << json_escape(it->first) << ": {\"bytes\": " << it->second.first
                        << ", \"sha256\": \"" << it->second.second << "\"}" << (k + 1 < man.size() ? "," : "") << "\n";
                }
                oss << "  }\n}\n";
                std::string mp = path_join(dst, "manifest.sha256.json");
                std::string j = oss.str();
                ok = fs_write_file(mp, reinterpret_cast<const uint8_t*>(j.data()), j.size(), err);
                if (ok) {
                    std::cout << "{\"ok\": true, \"filesCopied\": " << files << ", \"totalBytes\": " << bytes
                              << ", \"manifestPath\": " << json_escape(mp) << "}\n";
                }
            }
        }
    } else if (cmd == "verify-backup" && argc >= 4) {
        std::map<std::string, std::string> lm, bm;
        collect_rel_files(argv[2], "", lm);
        collect_rel_files(argv[3], "", bm);
        size_t exact = 0;
        std::vector<std::string> mod, miss, extra;
        ok = true;
        for (std::map<std::string, std::string>::iterator it = bm.begin(); it != bm.end(); ++it) {
            if (!lm.count(it->first)) miss.push_back(it->first);
            else {
                std::vector<uint8_t> b1, b2;
                if (!fs_read_file(it->second, b1, err) || !fs_read_file(lm[it->first], b2, err)) { ok = false; break; }
                if (b1 == b2) ++exact; else mod.push_back(it->first);
            }
        }
        if (ok) {
            for (std::map<std::string, std::string>::iterator it = lm.begin(); it != lm.end(); ++it) {
                if (!bm.count(it->first)) extra.push_back(it->first);
            }
            auto arr = [](const std::vector<std::string>& v) {
                std::string s = "[";
                for (size_t i = 0; i < v.size(); ++i) { if (i) s += ", "; s += json_escape(v[i]); }
                return s + "]";
            };
            std::cout << "{\"ok\": true, \"matchedExact\": " << exact
                      << ", \"modifiedFiles\": " << arr(mod)
                      << ", \"missingFromLive\": " << arr(miss)
                      << ", \"extraOnLive\": " << arr(extra) << "}\n";
        }
    } else if (cmd == "clean-sidecars" && argc >= 3) {
        size_t rem = count_and_clean_sidecars(argv[2], true);
        std::cout << "{\"ok\": true, \"removed\": " << rem << "}\n";
        ok = true;
    } else if (cmd == "verify-oma" && argc >= 4) {
        ok = verify_oma_firmware_rules(argv[2], argv[3], err);
        if (ok) std::cout << "{\"ok\": true}\n";
    } else if (cmd == "resign-sid" && argc >= 3) {
        if (argc == 3 && fs_is_dir(argv[2])) {
            std::string omg = argv[2];
            std::string sid = path_join(omg, "SRCIDLST.DAT");
            std::string fdir = path_join(omg, "10F00");
            std::vector<DirEntry> ents = fs_list_dir(fdir);
            std::vector<std::string> names;
            for (size_t i = 0; i < ents.size(); ++i) {
                if (ents[i].is_dir) continue;
                std::string up = ents[i].name;
                for (size_t k = 0; k < up.size(); ++k) up[k] = (char)std::toupper((unsigned char)up[k]);
                if (up.size() >= 4 && up.substr(up.size() - 4) == ".OMA") names.push_back(ents[i].name);
            }
            std::sort(names.begin(), names.end());
            int cnt = 0, failed = 0;
            ok = true;
            for (size_t i = 0; i < names.size(); ++i) {
                std::string rerr;
                if (resign_oma_sid(path_join(fdir, names[i]), sid, rerr)) ++cnt;
                else ++failed;
            }
            std::cout << "{\"ok\": " << (failed == 0 ? "true" : "false")
                      << ", \"resigned\": " << cnt << ", \"failed\": " << failed << "}\n";
            ok = (failed == 0);
        } else if (argc >= 4) {
            ok = true;
            int cnt = 0;
            for (int i = 3; i < argc; ++i) {
                if (!resign_oma_sid(argv[i], argv[2], err)) { ok = false; break; }
                ++cnt;
            }
            if (ok) std::cout << "{\"ok\": true, \"resigned\": " << cnt << ", \"failed\": 0}\n";
        } else {
            err = "Usage: resign-sid <omgaudio_dir> | resign-sid <srcidlst> <oma> [oma...]";
        }
    } else if (cmd == "eject" && argc >= 3) {
        ok = cmd_eject(argv[2], err);
    } else if (cmd == "selftest") {
        ok = fips_selftest(err);
        size_t backup_tracks = 0;
        if (ok && argc >= 3) {
            std::vector<uint8_t> t1;
            if (!fs_read_file(path_join(argv[2], "01TREE01.DAT"), t1, err) || t1.size() < 48) {
                ok = false;
            } else {
                size_t p1_off = rd_be32(t1.data() + 36);
                if (p1_off + 16 > t1.size()) { ok = false; err = "01TREE01.DAT truncated"; }
                else {
                    backup_tracks = rd_be32(t1.data() + p1_off + 8);
                    ok = verify_oma_firmware_rules(path_join(argv[2], path_join("10F00", "10000005.OMA")),
                                                   path_join(argv[2], "SRCIDLST.DAT"), err);
                }
            }
        }
        if (ok) {
            if (argc >= 3) {
                std::cout << "{\"ok\": true, \"fips\": true, \"backupTracks\": " << backup_tracks << "}\n";
            } else {
                std::cout << "{\"ok\": true, \"fips\": true}\n";
            }
        }
    } else {
        err = "Invalid arguments for subcommand: " + cmd;
    }

    if (!ok) {
        std::cerr << "{\"ok\": false, \"error\": " << json_escape(err) << "}\n";
        return 1;
    }
    return 0;
}
