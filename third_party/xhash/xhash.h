// xhash.h - header-only 单文件哈希与编码库（用于 x-lang hashlib/base64 模块）
// 纯 C++11 实现，无外部依赖，跨平台（含 32 位目标）。
// 算法：MD5 / SHA-1 / SHA-256 / SHA-512 / CRC32 / Base64 / Hex / URL-encode
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <array>
#include <algorithm>

namespace xhash {
namespace detail {

inline uint32_t rotl32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
inline uint32_t rotr32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
inline uint64_t rotr64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

inline uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
inline uint64_t be64(const uint8_t* p) {
    uint64_t r = 0;
    for (int i = 0; i < 8; i++) r = (r << 8) | p[i];
    return r;
}
inline void put_be32(uint8_t* p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}
inline void put_le32(uint8_t* p, uint32_t v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
inline void put_be64(uint8_t* p, uint64_t v) {
    for (int i = 7; i >= 0; i--) { p[i] = uint8_t(v); v >>= 8; }
}

inline std::string hexEncode(const uint8_t* p, size_t n) {
    static const char* H = "0123456789abcdef";
    std::string s;
    s.resize(n * 2);
    for (size_t i = 0; i < n; i++) {
        s[2 * i] = H[p[i] >> 4];
        s[2 * i + 1] = H[p[i] & 15];
    }
    return s;
}

inline int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// ---------------- SHA-256 ----------------
class SHA256 {
public:
    SHA256() : h{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19} {}
    void update(const std::string& data) { buf += data; }
    std::string hexdigest() {
        std::string msg = buf;
        uint64_t bitlen = uint64_t(msg.size()) * 8;
        msg.push_back(char(0x80));
        while (msg.size() % 64 != 56) msg.push_back(char(0));
        for (int i = 7; i >= 0; i--) msg.push_back(char((bitlen >> (i * 8)) & 0xff));
        const uint8_t* p = reinterpret_cast<const uint8_t*>(msg.data());
        for (size_t off = 0; off < msg.size(); off += 64) {
            uint32_t w[64];
            for (int i = 0; i < 16; i++) w[i] = be32(p + off + i * 4);
            for (int i = 16; i < 64; i++) {
                uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
                uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
                w[i] = w[i-16] + s0 + w[i-7] + s1;
            }
            uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], hh=h[7];
            for (int i = 0; i < 64; i++) {
                uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
                uint32_t ch = (e & f) ^ (~e & g);
                uint32_t t1 = hh + S1 + ch + K256[i] + w[i];
                uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
                uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
                uint32_t t2 = S0 + maj;
                hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
            }
            h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
        }
        uint8_t out[32];
        for (int i = 0; i < 8; i++) put_be32(out + i * 4, h[i]);
        return hexEncode(out, 32);
    }
private:
    uint32_t h[8];
    std::string buf;
    static const uint32_t K256[64];
};

// ---------------- SHA-1 ----------------
class SHA1 {
public:
    SHA1() : h{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0} {}
    void update(const std::string& data) { buf += data; }
    std::string hexdigest() {
        std::string msg = buf;
        uint64_t bitlen = uint64_t(msg.size()) * 8;
        msg.push_back(char(0x80));
        while (msg.size() % 64 != 56) msg.push_back(char(0));
        for (int i = 7; i >= 0; i--) msg.push_back(char((bitlen >> (i * 8)) & 0xff));
        const uint8_t* p = reinterpret_cast<const uint8_t*>(msg.data());
        for (size_t off = 0; off < msg.size(); off += 64) {
            uint32_t w[80];
            for (int i = 0; i < 16; i++) w[i] = be32(p + off + i * 4);
            for (int i = 16; i < 80; i++) w[i] = rotl32(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
            uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4];
            for (int i = 0; i < 80; i++) {
                uint32_t f, k;
                if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
                else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
                else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
                else { f = b ^ c ^ d; k = 0xca62c1d6; }
                uint32_t temp = rotl32(a, 5) + f + e + k + w[i];
                e=d; d=c; c=rotl32(b, 30); b=a; a=temp;
            }
            h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e;
        }
        uint8_t out[20];
        for (int i = 0; i < 5; i++) put_be32(out + i * 4, h[i]);
        return hexEncode(out, 20);
    }
private:
    uint32_t h[5];
    std::string buf;
};

// ---------------- MD5 ----------------
class MD5 {
public:
    MD5() : h{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476} {}
    void update(const std::string& data) { buf += data; }
    std::string hexdigest() {
        std::string msg = buf;
        uint64_t bitlen = uint64_t(msg.size()) * 8;
        msg.push_back(char(0x80));
        while (msg.size() % 64 != 56) msg.push_back(char(0));
        for (int i = 0; i < 8; i++) msg.push_back(char((bitlen >> (i * 8)) & 0xff));
        static const int S[64] = {
            7,12,17,22, 7,12,17,22, 7,12,17,22, 7,12,17,22,
            5, 9,14,20, 5, 9,14,20, 5, 9,14,20, 5, 9,14,20,
            4,11,16,23, 4,11,16,23, 4,11,16,23, 4,11,16,23,
            6,10,15,21, 6,10,15,21, 6,10,15,21, 6,10,15,21};
        const uint8_t* p = reinterpret_cast<const uint8_t*>(msg.data());
        for (size_t off = 0; off < msg.size(); off += 64) {
            uint32_t m[16];
            for (int i = 0; i < 16; i++) {
                const uint8_t* q = p + off + i * 4;
                m[i] = uint32_t(q[0]) | (uint32_t(q[1]) << 8) | (uint32_t(q[2]) << 16) | (uint32_t(q[3]) << 24);
            }
            uint32_t a=h[0], b=h[1], c=h[2], d=h[3];
            for (int i = 0; i < 64; i++) {
                uint32_t f; int g;
                if (i < 16) { f = (b & c) | (~b & d); g = i; }
                else if (i < 32) { f = (d & b) | (~d & c); g = (5*i+1) % 16; }
                else if (i < 48) { f = b ^ c ^ d; g = (3*i+5) % 16; }
                else { f = c ^ (b | ~d); g = (7*i) % 16; }
                f = f + a + KMD5[i] + m[g];
                a=d; d=c; c=b; b=b+rotl32(f, S[i]);
            }
            h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d;
        }
        uint8_t out[16];
        for (int i = 0; i < 4; i++) put_le32(out + i * 4, h[i]);
        return hexEncode(out, 16);
    }
private:
    uint32_t h[4];
    std::string buf;
    static const uint32_t KMD5[64];
};

// ---------------- SHA-512 ----------------
class SHA512 {
public:
    SHA512() : h{0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
                 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL} {}
    void update(const std::string& data) { buf += data; }
    std::string hexdigest() {
        std::string msg = buf;
        // 长度字段 128 位：高 64 位为 0，低 64 位为 bitlen
        uint64_t bitlen = uint64_t(msg.size()) * 8;
        msg.push_back(char(0x80));
        while (msg.size() % 128 != 112) msg.push_back(char(0));
        for (int i = 7; i >= 0; i--) msg.push_back(char(0));
        for (int i = 7; i >= 0; i--) msg.push_back(char((bitlen >> (i * 8)) & 0xff));
        const uint8_t* p = reinterpret_cast<const uint8_t*>(msg.data());
        for (size_t off = 0; off < msg.size(); off += 128) {
            uint64_t w[80];
            for (int i = 0; i < 16; i++) w[i] = be64(p + off + i * 8);
            for (int i = 16; i < 80; i++) {
                uint64_t s0 = rotr64(w[i-15], 1) ^ rotr64(w[i-15], 8) ^ (w[i-15] >> 7);
                uint64_t s1 = rotr64(w[i-2], 19) ^ rotr64(w[i-2], 61) ^ (w[i-2] >> 6);
                w[i] = w[i-16] + s0 + w[i-7] + s1;
            }
            uint64_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4], f=h[5], g=h[6], hh=h[7];
            for (int i = 0; i < 80; i++) {
                uint64_t S1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
                uint64_t ch = (e & f) ^ (~e & g);
                uint64_t t1 = hh + S1 + ch + K512[i] + w[i];
                uint64_t S0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
                uint64_t maj = (a & b) ^ (a & c) ^ (b & c);
                uint64_t t2 = S0 + maj;
                hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
            }
            h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
        }
        uint8_t out[64];
        for (int i = 0; i < 8; i++) put_be64(out + i * 8, h[i]);
        return hexEncode(out, 64);
    }
private:
    uint64_t h[8];
    std::string buf;
    static const uint64_t K512[80];
};

// ---------------- CRC32 ----------------
inline uint32_t crc32(const std::string& data) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xffffffffu;
    for (unsigned char c : data) crc = table[(crc ^ c) & 0xff] ^ (crc >> 8);
    return crc ^ 0xffffffffu;
}

// ---------------- Base64 ----------------
inline std::string b64encode(const std::string& in) {
    static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0, n = in.size();
    while (i + 3 <= n) {
        uint32_t v = (uint32_t(uint8_t(in[i])) << 16) | (uint32_t(uint8_t(in[i+1])) << 8) | uint8_t(in[i+2]);
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63];
        out += T[(v >> 6) & 63];  out += T[v & 63];
        i += 3;
    }
    size_t rem = n - i;
    if (rem == 1) {
        uint32_t v = uint32_t(uint8_t(in[i])) << 16;
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63]; out += "==";
    } else if (rem == 2) {
        uint32_t v = (uint32_t(uint8_t(in[i])) << 16) | (uint32_t(uint8_t(in[i+1])) << 8);
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63]; out += T[(v >> 6) & 63]; out += '=';
    }
    return out;
}

inline std::string b64decode(const std::string& in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    uint32_t acc = 0; int bits = 0;
    for (char c : in) {
        if (c == '=') break;
        int v = val(c);
        if (v < 0) continue;
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(char((acc >> bits) & 0xff));
        }
    }
    return out;
}

// URL-safe base64（- _ 替换 + /，去掉 =）
inline std::string b64urlencode(const std::string& in) {
    std::string s = b64encode(in);
    for (char& c : s) {
        if (c == '+') c = '-';
        else if (c == '/') c = '_';
        else if (c == '=') break;
    }
    s.erase(std::find(s.begin(), s.end(), '='), s.end());
    return s;
}
inline std::string b64urldecode(const std::string& in) {
    std::string s = in;
    for (char& c : s) { if (c == '-') c = '+'; else if (c == '_') c = '/'; }
    while (s.size() % 4) s += '=';
    return b64decode(s);
}

// ---------------- Hex ----------------
inline std::string hexEncode(const std::string& in) {
    return hexEncode(reinterpret_cast<const uint8_t*>(in.data()), in.size());
}
inline std::string hexDecode(const std::string& in) {
    std::string out;
    for (size_t i = 0; i + 1 < in.size(); i += 2) {
        int hi = hexVal(in[i]), lo = hexVal(in[i+1]);
        if (hi < 0 || lo < 0) break;
        out.push_back(char((hi << 4) | lo));
    }
    return out;
}

// ---------------- URL encode ----------------
inline std::string urlEncode(const std::string& in) {
    static const char* HEX = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : in) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += char(c);
        } else if (c == ' ') {
            out += '+';
        } else {
            out += '%'; out += HEX[c >> 4]; out += HEX[c & 15];
        }
    }
    return out;
}
inline std::string urlDecode(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == '+') { out += ' '; continue; }
        if (in[i] == '%' && i + 2 < in.size()) {
            int hi = hexVal(in[i+1]), lo = hexVal(in[i+2]);
            if (hi >= 0 && lo >= 0) { out += char((hi << 4) | lo); i += 2; continue; }
        }
        out += in[i];
    }
    return out;
}

} // namespace detail

// 静态常量定义（C++11 单文件，inline 变量外置定义）
inline const uint32_t detail::SHA256::K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};
inline const uint32_t detail::MD5::KMD5[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
inline const uint64_t detail::SHA512::K512[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL, 0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL, 0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL, 0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL, 0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL, 0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL, 0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL, 0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
    0xca273eceea26619cULL, 0xd186b8c721c0c207ULL, 0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL, 0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL,
};

} // namespace xhash
