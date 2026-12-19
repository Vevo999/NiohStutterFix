// Rotacao dos ossos entre dois quadros da animacao.
// O jogo guarda cada rotacao como vetor (eixo x angulo) em curvas cubicas ajustadas aos quadros inteiros (60/s).
// Quando o angulo da a volta, o vetor troca de sinal de um quadro para o outro. A 60 fps a leitura cai sempre no
// quadro inteiro; acima disso ela cai no meio da troca e o osso aponta para um lado qualquer por um frame.
// A leitura e a mesma do jogo (nioh+0x350520); so quando o meio do caminho foge dos dois quadros vizinhos ele e trocado:
//  - em geral: pelo giro mais curto entre os dois quadros;
//  - arma de corrente (animacao propria, 33 ossos em fila): no intervalo em que os elos trocam de sinal ou giram rapido
//    demais, a arma inteira fica no quadro inteiro mais proximo, a pose que o jogo mostra a 60 fps. Poucos graus de erro
//    em cada elo somam e jogam a ponta longe; corrigir elo por elo nao basta (medido nas animacoes gravadas).
// Em quadro inteiro o resultado e identico ao original.
#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace posefix {
typedef void (*CurveEval_t)(float* out, const void* key, float t, float len);   // nioh+0x34E7C0
constexpr float kWrong = 0.01f, kWildSum = 0.15f, kWildTurn = 0.8f;   // rad: desvio que conta como erro; soma dos elos e giro por quadro que seguram a arma
struct Quat { float x, y, z, w; };
static Quat FromVec(const float* v) {
    const float a = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    const float s = a > 1e-5f ? std::sin(a * 0.5f) / a : 0.5f;
    return { v[0] * s, v[1] * s, v[2] * s, std::cos(a * 0.5f) };
}
static float Dot(const Quat& a, const Quat& b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static float Angle(const Quat& a, const Quat& b) { const float c = std::fabs(Dot(a, b)); return 2.0f * std::acos(c < 1.0f ? c : 1.0f); }
struct Segment { const uint8_t* key; uint32_t delta; int len; };
static Segment Find(const uint8_t* clip, const uint16_t* track, uint32_t time) {
    const uint32_t count = track[1], frame = time >> 16; const uint16_t* keys = track + 4;
    uint32_t lo = 0; int n = (int)count;
    while (n > 1) { const int half = n >> 1; if (frame >= keys[lo + half]) { lo += half; n = (n + 1) >> 1; } else n = half; }
    uint32_t t0 = 0, t1 = *(const uint16_t*)(clip + 0x1C);
    if (n == 1) { t0 = keys[lo]; if (lo + 1 != count) t1 = keys[lo + 1]; }
    return { *(uint8_t* const*)(clip + 0x40) + (uint64_t)(uint32_t)(*(const uint32_t*)(track + 2) + lo) * 32, time - (t0 << 16), (int)t1 - (int)t0 };
}
static bool Between(const Segment& s) { return (s.delta & 0xFFFF) && s.len >= 1 && s.delta < ((uint32_t)s.len << 16); }
// a, b = quadros vizinhos, mid = leitura do jogo, q = giro mais curto. Devolve quanto a leitura esta fora (0 = boa)
static float Check(CurveEval_t eval, const Segment& s, const float* mid, float* a, float* b, Quat* q) {
    const float flen = (float)(s.len << 16), f = (float)(s.delta & 0xFFFF) / 65536.0f; const uint32_t k = s.delta >> 16;
    eval(a, s.key, (float)(k << 16), flen); eval(b, s.key, (float)((k + 1) << 16), flen);
    float dev = 0, gap = 0;
    for (int i = 0; i < 3; i++) { const float l = a[i] + (b[i] - a[i]) * f; dev += (mid[i] - l) * (mid[i] - l); gap += (b[i] - a[i]) * (b[i] - a[i]); }
    if (dev < 1e-4f && gap < 0.08f) return 0;   // curto e reto: a conta abaixo daria o mesmo
    const Quat qa = FromVec(a); Quat qb = FromVec(b);
    float d = Dot(qa, qb); if (d < 0) { qb = { -qb.x, -qb.y, -qb.z, -qb.w }; d = -d; }
    float wa = 1.0f - f, wb = f;
    if (d < 0.9995f) { const float th = std::acos(d), r = 1.0f / std::sin(th); wa = std::sin(wa * th) * r; wb = std::sin(wb * th) * r; }
    *q = { qa.x * wa + qb.x * wb, qa.y * wa + qb.y * wb, qa.z * wa + qb.z * wb, qa.w * wa + qb.w * wb };
    const float norm = std::sqrt(Dot(*q, *q)); if (!(norm > 1e-4f)) return 0;
    *q = { q->x / norm, q->y / norm, q->z / norm, q->w / norm };
    const float off = Angle(*q, FromVec(mid));
    return off > kWrong ? off : 0;
}
// A arma inteira deve ficar no quadro inteiro neste intervalo? Clipe: +20 ossos, +30 indice (4 bits = curvas, 16 altos = posicao em +38)
static bool CheckWild(CurveEval_t eval, const uint8_t* clip, uint32_t frame) {
    const uint32_t bones = *(const uint16_t*)(clip + 0x20); const uint32_t* index = *(const uint32_t* const*)(clip + 0x30);
    const uint8_t* data = *(const uint8_t* const*)(clip + 0x38); float total = 0;
    for (uint32_t i = 0; i < bones; i++) {
        const auto* track = (const uint16_t*)(data + (uint64_t)(index[i] >> 16) * 4);
        if (!(index[i] & 0xF) || track[0] != 0) continue;
        const Segment s = Find(clip, track, (frame << 16) | 0x8000); if (!Between(s)) continue;
        float mid[4], a[4], b[4]; Quat q; eval(mid, s.key, (float)s.delta, (float)(s.len << 16));
        const float off = Check(eval, s, mid, a, b, &q);
        if (Angle(FromVec(a), FromVec(b)) > kWildTurn) return true;
        // so conta vetor perto da volta completa (> 2,5 rad): e onde o sinal troca; movimento comum fica de fora
        if (off > 0 && std::max(a[0] * a[0] + a[1] * a[1] + a[2] * a[2], b[0] * b[0] + b[1] * b[1] + b[2] * b[2]) > 6.25f && (total += off) > kWildSum) return true;
    }
    return false;
}
// Resultado por clipe e quadro, para calcular uma vez so: 1 bit + identificacao na mesma palavra atomica.
static std::atomic<uint64_t> g_seen[8192];
static bool Wild(CurveEval_t eval, const uint8_t* clip, uint32_t frame) {
    const uint32_t bones = *(const uint16_t*)(clip + 0x20);
    if (bones < 8 || bones > 40) return false;   // corpo: nunca segura a pose
    const uint8_t* keys = *(const uint8_t* const*)(clip + 0x40);
    uint64_t h = (uint64_t)(uintptr_t)clip ^ ((uint64_t)(uintptr_t)keys << 17) ^ *(const uint64_t*)keys ^ ((uint64_t)frame << 48) ^ *(const uint16_t*)(clip + 0x1C);
    h ^= h >> 31; h *= 0x9E3779B97F4A7C15ull; h ^= h >> 29; h *= 0xBF58476D1CE4E5B9ull; h ^= h >> 32;
    auto& slot = g_seen[h & 8191]; const uint64_t tag = (h & ~3ull) | 2, old = slot.load(std::memory_order_relaxed);
    if ((old & ~1ull) == tag) return (old & 1) != 0;
    const bool wild = CheckWild(eval, clip, frame);
    slot.store(tag | (wild ? 1 : 0), std::memory_order_relaxed);
    return wild;
}
enum Result { kOriginal, kShortest, kWhole };
// *angle = quanto a leitura do jogo estava fora (radianos)
static Result Sample(CurveEval_t eval, const uint8_t* clip, float* out, const uint16_t* track, uint32_t time, float* angle) {
    const Segment s = Find(clip, track, time); const float flen = (float)(s.len << 16);
    if (!Between(s)) { eval(out, s.key, (float)s.delta, flen); return kOriginal; }
    if (Wild(eval, clip, time >> 16)) { eval(out, s.key, (float)((s.delta + 0x8000) & 0xFFFF0000u), flen); *angle = 0; return kWhole; }
    eval(out, s.key, (float)s.delta, flen);
    float a[4], b[4]; Quat q; const float off = Check(eval, s, out, a, b, &q); *angle = off;
    if (!(off > 0)) return kOriginal;
    // Corpo: o movimento rapido comum (corrida) tambem se afasta um pouco da reta e la a leitura do jogo e a boa. So troca quando o
    // vetor da a volta ou quando esta muito fora, e entra aos poucos para o osso nao pular de um quadro para o outro.
    const uint32_t bones = *(const uint16_t*)(clip + 0x20); const bool chain = bones >= 8 && bones <= 40;
    const float lo = chain ? kWrong : 0.05f, hi = chain ? 0.03f : 0.15f, gap2 = (b[0] - a[0]) * (b[0] - a[0]) + (b[1] - a[1]) * (b[1] - a[1]) + (b[2] - a[2]) * (b[2] - a[2]);
    const float w = gap2 > 4.0f ? 1.0f : std::clamp((off - lo) / (hi - lo), 0.0f, 1.0f);
    if (w <= 0) return kOriginal;
    if (w < 1) {
        const Quat m = FromVec(out); const float sg = Dot(m, q) < 0 ? -1.0f : 1.0f, u = 1 - w;
        q = { m.x * u * sg + q.x * w, m.y * u * sg + q.y * w, m.z * u * sg + q.z * w, m.w * u * sg + q.w * w };
        const float l = std::sqrt(Dot(q, q)); q = { q.x / l, q.y / l, q.z / l, q.w / l };
    }
    if (q.w < 0) q = { -q.x, -q.y, -q.z, -q.w };
    const float n = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z), m = n > 1e-6f ? 2.0f * std::atan2(n, q.w) / n : 2.0f;
    out[0] = q.x * m; out[1] = q.y * m; out[2] = q.z * m;
    return kShortest;
}
}