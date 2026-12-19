// Reaproveitamento de textura pelo conteudo: ao voltar a uma area o jogo recria as mesmas texturas. Se uma textura parada no
// pool ja tem exatamente os mesmos bytes (hash de 128 bits de TODO o conteudo), ela e devolvida sem novo envio.
#pragma once
#include <wmmintrin.h>
#include <emmintrin.h>
#include <intrin.h>
#include <cstdint>
#include <cstring>
struct TexSig { uint64_t a = 0, b = 0, samp = 0; explicit operator bool() const { return (a | b) != 0; } bool same(const TexSig& o) const { return a == o.a && b == o.b; } };
static bool HasAes() { static const bool v = [] { int r[4]; __cpuid(r, 1); return (r[2] & (1 << 25)) != 0; }(); return v; }
struct ContentHash {
    __m128i s[8]; uint64_t len = 0;
    ContentHash() { for (int i = 0; i < 8; i++) s[i] = _mm_set_epi64x(0x9E3779B97F4A7C15ull * (i + 1), 0xC2B2AE3D27D4EB4Full ^ (uint64_t(i) << 56)); }
    void block(const uint8_t* p) { for (int i = 0; i < 8; i++) s[i] = _mm_aesenc_si128(s[i], _mm_loadu_si128((const __m128i*)(p + i * 16))); }
    void add(const uint8_t* p, size_t n) {   // cada chamada e fechada com o proprio tamanho (uma por mip)
        size_t i = 0;
        for (; i + 128 <= n; i += 128) { _mm_prefetch((const char*)p + i + 1024, _MM_HINT_T0); _mm_prefetch((const char*)p + i + 1088, _MM_HINT_T0); block(p + i); }
        alignas(16) uint8_t t[128] = {}; memcpy(t, p + i, n - i); block(t);
        uint64_t l[16] = {}; for (int k = 0; k < 16; k++) l[k] = n * (2 * k + 1); block((const uint8_t*)l); len += n;
    }
    TexSig done() const {
        __m128i h = _mm_set_epi64x(len, 0x165667B19E3779F9ull); const __m128i k = _mm_set_epi64x(0x27D4EB2F165667C5ull, 0x85EBCA77C2B2AE63ull);
        for (int i = 0; i < 8; i++) { h = _mm_xor_si128(h, s[i]); h = _mm_aesenc_si128(h, k); h = _mm_aesenc_si128(h, k); }
        h = _mm_aesenc_si128(h, k); h = _mm_aesenc_si128(h, k);
        TexSig r; alignas(16) uint64_t q[2]; _mm_store_si128((__m128i*)q, h); r.a = q[0] | 1; r.b = q[1]; return r;
    }
};
