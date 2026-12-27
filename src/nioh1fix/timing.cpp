#include "runtime.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <sstream>

namespace nioh1fix::runtime {
State g{};
// NiohStutterFix: ajustes para Windows (configuraveis no NiohStutterFix.ini)
double gSpeedCorrection = 1.0;   // multiplica o intervalo medido; <1 deixa animacoes mais lentas
UINT gPresentFlags = 0;
bool gStableInterval = true;
int gStableTargetFps = kInternalTargetFps;
LONG64 gExternalTargetTicks = 0;   // v1.6b: intervalo fixo medido da trava de fora (0 = nenhum)
int gTickSmooth = 1;   // compensa a alternancia de 2/3 passos de logica por frame
int gHitchHide = 0; double gHitchHideRatio = 1.5, gHitchHideMaxMs = 60.0; bool gHitchHideLog = false;
volatile LONG gHitchHidden = 0; double gHitchLostMs = 0;
int gSpeedMode = 0;
double gRefMul = 2.0;   // fps de referencia = fps medido x gRefMul (original 2)   // onde aplicar o SpeedCorrection: 0 = animacao e jogabilidade, 1 = so jogabilidade (fps de referencia), 2 = so animacao   // taxa de leitura do controle (original do Nioh1Fix: 60)
std::uint8_t* volatile gProfileTable = nullptr;   // intervalo fixo quando o frame esta no alvo           // original: 0x8 (DXGI_PRESENT_DO_NOT_WAIT)
float gCameraMul = 1.0f, gCameraSpeed = 1.0f;
volatile bool gWorldLive = false;
volatile LONG gTicks60 = 1;
static LONG FloatBits(float value) { return std::bit_cast<LONG>(value); }

float ReadTimingScale() {
    return std::bit_cast<float>(InterlockedCompareExchange(&g.timingScaleBits, 0, 0));
}
LONG Counter(std::size_t index) {
    return g.timingData ? InterlockedCompareExchange(g.timingData + index, 0, 0) : 0;
}
bool IsThirtyFpsProfile() {
    if (!g.activeProfile) return false;
    const LONG profile = *g.activeProfile;
    return profile == 1 || profile == 2;
}
static void PublishTimingScale(double scale) {
    const LONG bits = FloatBits(IsThirtyFpsProfile() ? 1.0F : float(scale));
    InterlockedExchange(&g.timingScaleBits, bits);
    PublishTimingData(bits);
    // NiohStutterFix: a camera soma um giro fixo por passo do jogo. [9] = giro por passo, [10] = tempo por passo,
    // os dois em relacao a 60 fps (a escala acima vale 1.0 a 120 fps e deixava a camera 2x mais rapida).
    if (g.timingData) {
        const float step = IsThirtyFpsProfile() ? 1.0F : float(scale) * gCameraMul;
        InterlockedExchange(g.timingData + 9, FloatBits(step * gCameraSpeed));
        InterlockedExchange(g.timingData + 10, FloatBits(step));
        // [11] = quem ja recebe o tempo do mundo (1 quando ele segue o quadro real); [12] = quem soma um valor fixo por quadro
        InterlockedExchange(g.timingData + 11, gWorldLive ? FloatBits(1.0F) : bits);
        InterlockedExchange(g.timingData + 12, gWorldLive ? FloatBits(step) : bits);
    }
}
float GetNormalizedMotionDelta() {
    InterlockedIncrement(&g.motionCalls);
    return IsThirtyFpsProfile() ? 1.0F / 30.0F : ReadTimingScale() / 120.0F;
}
// NiohStutterFix: a rotina do controle (nioh+0xFAC1D0) conta, a cada chamada, ha quanto tempo cada botao esta apertado,
// a repeticao dos menus (16 chamadas e depois 1 a cada 4) e a duracao da vibracao, sempre supondo 60 chamadas por segundo.
// Ela continua rodando em todo passo, para nenhum botao se perder, mas os contadores so avancam 60 vezes por segundo.
static bool InputTick60() {
    LARGE_INTEGER now{};
    if (IsThirtyFpsProfile() || g.frequency.QuadPart <= 0 || !QueryPerformanceCounter(&now)) { g.previousInputTick = 0; g.inputAccumulator = 0.0; return true; }
    const LONG64 elapsed = now.QuadPart - g.previousInputTick, previous = g.previousInputTick;
    g.previousInputTick = now.QuadPart;
    const double cadence = double(g.frequency.QuadPart) / 60.0;
    if (previous <= 0 || elapsed <= 0 || double(elapsed) > double(g.frequency.QuadPart) * 0.1) { g.inputAccumulator = 0.0; return true; }
    g.inputAccumulator += double(elapsed);
    if (g.inputAccumulator < cadence * 0.5) return false;   // meio intervalo de folga; o saldo negativo mantem a media em 60
    g.inputAccumulator = (std::min)(g.inputAccumulator - cadence, cadence * 0.5);
    return true;
}
struct InputCounters {
    static constexpr std::size_t kPlayers = 4, kButtons = 22, kStride = 0x1C0;
    std::uint32_t delay[kPlayers][kButtons], repeat[kPlayers][kButtons], state[kPlayers][kButtons], rumble[kPlayers][2], idle[kPlayers];
    static std::uint32_t* At(void* manager, std::size_t player, std::size_t offset) {
        return reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(manager) + player * kStride + offset);
    }
    void Save(void* m) {
        for (std::size_t p = 0; p < kPlayers; ++p) {
            std::memcpy(delay[p], At(m, p, 0x3C), sizeof(delay[p])); std::memcpy(repeat[p], At(m, p, 0x94), sizeof(repeat[p]));
            std::memcpy(state[p], At(m, p, 0xEC), sizeof(state[p])); std::memcpy(rumble[p], At(m, p, 0x154), sizeof(rumble[p]));
        }
        std::memcpy(idle, At(m, 0, 0x7B0), sizeof(idle));
    }
    void Hold(void* m) const {   // desfaz so o avanco de tempo; aperto, soltura e zeragem ficam como o jogo deixou
        for (std::size_t p = 0; p < kPlayers; ++p) {
            auto* d = At(m, p, 0x3C); auto* r = At(m, p, 0x94); auto* s = At(m, p, 0xEC); auto* v = At(m, p, 0x154);
            bool held = false;
            for (std::size_t b = 0; b < kButtons; ++b) {
                if (d[b] && delay[p][b]) { d[b] = delay[p][b]; r[b] = repeat[p][b]; held = true; }
                if (s[b] == state[p][b] + 1) s[b] = state[p][b];
            }
            if (held) *At(m, p, 0x38) = *At(m, p, 0x30);   // sem repeticao neste passo, so o que acabou de ser apertado
            for (int k = 0; k < 2; ++k) if (rumble[p][k] && v[k] == rumble[p][k] - 1) v[k] = rumble[p][k];
            auto* i = At(m, 0, 0x7B0) + p;
            if (*i == idle[p] + 1) *i = idle[p];
        }
    }
};
void NormalizedInputUpdate(void* manager) {
    InterlockedIncrement(&g.inputUpdates);
    {
        static volatile LONG shots = 0;
        if (shots < 6 && (g.inputUpdates % 997) == 0) {
            InterlockedIncrement(&shots);
            void* fr[16]{}; USHORT n = RtlCaptureStackBackTrace(0, 16, fr, nullptr);
            auto base = (std::uintptr_t)GetModuleHandleW(nullptr);
            std::ostringstream o; o << "InputUpdate stack:";
            for (USHORT i = 0; i < n; i++) { auto a = (std::uintptr_t)fr[i]; if (a >= base && a < base + 0x2000000) o << " nioh+0x" << std::hex << (a - base); else o << " ?"; }
            Log(o.str());
        }
    }
    if (!g.originalInputUpdate) return;
    if (InputTick60()) { InterlockedIncrement(&g.inputAccepted); g.originalInputUpdate(manager); return; }
    static InputCounters before;   // so a thread do jogo passa aqui
    before.Save(manager); g.originalInputUpdate(manager); before.Hold(manager);
    InterlockedIncrement(&g.inputSkipped);
}
bool NormalizedTextScrollUpdate(void* controller) {
    if (g.timingData) InterlockedIncrement(g.timingData + 8);
    if (!g.originalTextScrollUpdate) return false;
    auto* speed = reinterpret_cast<float*>(
        static_cast<std::uint8_t*>(controller) + 0x10);
    if (gWorldLive && !IsThirtyFpsProfile()) {
        // a pausa antes de rolar (+34h) e contada em quadros de 1/60 s
        const auto* c = static_cast<const std::uint8_t*>(controller);
        if (gTicks60 == 0 && c[0x2F] && c[0x2C] && *reinterpret_cast<const std::uint16_t*>(c + 0x34)) return false;
    }
    const float original = *speed;
    *speed = original * ReadTimingScale() * (gWorldLive && !IsThirtyFpsProfile() ? gCameraMul : 1.0f);
    const bool result = g.originalTextScrollUpdate(controller);
    *speed = original;
    return result;
}

// NiohStutterFix: o jogo alterna 2 e 3 passos de logica por frame (media 2,5). Com o mesmo delta por
// passo, o personagem anda 2 e depois 3 unidades por frame -> tremor. Prevemos o proximo frame
// (alternancia: proximo = 2*media - atual) e escalamos o delta por media/previsto.
static double TickSmoothFactor() {
    static LONG lastIn = 0; static double avg = 0;
    const LONG in = g.inputUpdates; const int steps = int(in - lastIn); lastIn = in;
    if (!gTickSmooth || IsThirtyFpsProfile() || steps <= 0 || steps > 8) return 1.0;
    avg = avg > 0 ? avg * 0.95 + steps * 0.05 : double(steps);
    if (std::fabs(avg - std::round(avg)) < 0.15) return 1.0;
    const double next = (std::max)(1.0, std::round(2.0 * avg - steps));
    return std::clamp(avg / next, 0.5, 2.0);
}
HRESULT AggressivePresent(void* renderer, const std::uint8_t* config) {
    auto* chain = *reinterpret_cast<void**>(static_cast<std::uint8_t*>(renderer) + 0x2FB0);
    UINT flags = gPresentFlags;
    if (*config) {
        if (auto* alternate = *reinterpret_cast<void* const*>(config + sizeof(void*)))
            chain = alternate;
        else flags = 0x1;
    }
    using Present = HRESULT(STDMETHODCALLTYPE*)(void*, UINT, UINT);
    const auto present = reinterpret_cast<Present>((*reinterpret_cast<void***>(chain))[8]);
    LARGE_INTEGER start{}, end{}; QueryPerformanceCounter(&start);
    const LONG64 previous = InterlockedExchange64(&g.previousPresentTick, start.QuadPart);
    if (previous > 0 && start.QuadPart > previous) {
        LONG64 ticks = start.QuadPart - previous;
        // NiohStutterFix: o limitador da DLL trava em 120; frames dentro de +-20% do alvo usam o
        // intervalo exato do alvo, para a velocidade nao oscilar frame a frame com o jitter.
        // gStableTargetFps: fps do limitador (120 padrao, FpsCap>0) ou 0 = fps solto (sem arredondar o intervalo)
        if (gStableInterval && gStableTargetFps > 0 && g.frequency.QuadPart > 0 && !IsThirtyFpsProfile()) {
            const LONG64 target = g.frequency.QuadPart / gStableTargetFps;
            if (ticks > target * 8 / 10 && ticks < target * 12 / 10) ticks = target;
        }
        // FpsCap=0 (fps livre ou travado por fora, ex.: RTSS): segue a media dos ultimos frames enquanto o ritmo e estavel,
        // para o passo do jogo nao tremer com a variacao de cada frame; mudanca maior que 20% vale na hora.
        // v1.6b: com a trava de fora (RTSS) o passo tem que ser CONSTANTE, como com a nossa trava: a roupa e as armas
        // nas costas usam Verlet, e um passo que varia um pouco a cada quadro faz elas tremerem. Mede o ritmo, arredonda
        // para um fps inteiro e usa esse intervalo fixo enquanto o quadro estiver a +-20% dele; so troca o alvo se o ritmo mudar mais de 3%.
        static double livre = 0; static LONG64 alvo = 0;
        if (gStableInterval && gStableTargetFps == 0 && g.frequency.QuadPart > 0 && !IsThirtyFpsProfile()) {
            if (livre > 0 && ticks > livre * 0.8 && ticks < livre * 1.2) livre += (double(ticks) - livre) * 0.02; else livre = double(ticks);
            const double f = double(g.frequency.QuadPart);
            if (!alvo || livre > alvo * 1.03 || livre < alvo * 0.97) { alvo = LONG64(f / std::round(f / livre) + 0.5); static int n = 0; if (++n <= 400 && f / livre > 100) { std::ostringstream o; o.setf(std::ios::fixed); o.precision(0); o << "Trava de fora: passo fixo de " << f / double(alvo) << " fps"; Log(o.str()); } }
            if (ticks > alvo * 8 / 10 && ticks < alvo * 12 / 10) ticks = alvo;
            gExternalTargetTicks = alvo;
        } else { livre = 0; alvo = 0; gExternalTargetTicks = 0; }
        // NiohStutterFix (HitchHide): um quadro isolado muito mais longo que os vizinhos (o jogo parou copiando
        // dados) nao vira um passo grande do jogo. Antes, o tempo parado era somado nos quadros seguintes e a camera
        // e o personagem davam um tranco depois da parada. Agora o jogo so perde esses ms e o movimento segue no mesmo
        // ritmo. Queda de fps de verdade (3 ou mais quadros lentos seguidos) continua usando o tempo medido.
        if (gHitchHide && g.frequency.QuadPart > 0 && !IsThirtyFpsProfile()) {
            static double normal = 0; static int seguidos = 0; static int curtos = 0;
            const double freq = double(g.frequency.QuadPart), maxT = freq * gHitchHideMaxMs / 1000.0;
            // referencia = media dos quadros normais, nunca menor que o intervalo da trava de fps
            const double ref = (std::max)(normal, gStableTargetFps > 0 ? freq / gStableTargetFps : double(gExternalTargetTicks));
            if (ref > 0 && double(ticks) > ref * gHitchHideRatio && double(ticks) < maxT && seguidos < 2) {
                ++seguidos;
                InterlockedIncrement(&gHitchHidden);
                gHitchLostMs += (double(ticks) - ref) * 1000.0 / freq;
                if (gHitchHideLog) {
                    std::ostringstream o; o.setf(std::ios::fixed); o.precision(2);
                    o << "HitchHide: quadro de " << double(ticks) * 1000.0 / freq << " ms virou passo de "
                      << ref * 1000.0 / freq << " ms (total " << gHitchHidden << ", " << gHitchLostMs << " ms)";
                    Log(o.str());
                }
                ticks = LONG64(ref + 0.5);
            } else {
                // quadros curtos (o limitador recuperando) nao entram na media; o 3o lento seguido vira o novo normal
                if (double(ticks) < maxT && (normal <= 0 || double(ticks) > ref * 0.5))
                    normal = (normal <= 0 || seguidos >= 2) ? double(ticks) : normal + (double(ticks) - normal) * 0.1;
                // 3 quadros curtos seguidos = o fps subiu de verdade (ex.: saiu do video de 30 fps)
                if (normal > 0 && double(ticks) <= ref * 0.5) { if (++curtos >= 3) normal = double(ticks); } else curtos = 0;
                seguidos = 0;
            }
        }
        // v1.6c (diagnostico): a cada 10 s grava quantos passos foram iguais ao passo fixo e a faixa dos outros
        { static LONG64 t0 = 0, mn = 0, mx = 0; static long igual = 0, total = 0; const LONG64 a = gExternalTargetTicks;
          if (a) { total++; if (ticks == a) igual++; else { if (!mn || ticks < mn) mn = ticks; if (ticks > mx) mx = ticks; } }
          if (!t0) t0 = start.QuadPart; else if (g.frequency.QuadPart > 0 && start.QuadPart - t0 > g.frequency.QuadPart * 10) {
            if (total) { std::ostringstream o; o.setf(std::ios::fixed); o.precision(3); const double ms = 1000.0 / double(g.frequency.QuadPart);
              o << "Passo do jogo (trava de fora): fixo " << double(a) * ms << " ms em " << igual << " de " << total << " quadros; outros de " << double(mn) * ms << " a " << double(mx) * ms << " ms"; Log(o.str()); }
            t0 = start.QuadPart; mn = mx = 0; igual = total = 0; } }
        InterlockedExchange64(&g.lastPresentInterval, ticks);
        if (g.frequency.QuadPart > 0)
            PublishTimingScale(UpdateTimingScale(g.timing,
                double(ticks) * (gSpeedMode == 1 ? 1.0 : gSpeedCorrection) / double(g.frequency.QuadPart), kInternalTargetFps) * TickSmoothFactor());
    }
    const HRESULT result = present(chain, 0, flags); QueryPerformanceCounter(&end);
    InterlockedIncrement(&g.presentCalls);
    InterlockedAdd64(&g.presentTicks, end.QuadPart - start.QuadPart);
    if (result == static_cast<HRESULT>(0x887A000AUL))
        InterlockedIncrement(&g.presentWouldBlock);
    else if (FAILED(result)) InterlockedIncrement(&g.presentFailures);
    return result;
}

float GetGameplayReferenceFps() {
    if (IsThirtyFpsProfile()) return 30.0F;
    const LONG64 ticks = InterlockedCompareExchange64(&g.lastPresentInterval, 0, 0);
    if (ticks <= 0 || g.frequency.QuadPart <= 0) return kInternalTargetFps * 2.0F;
    return float(std::clamp(double(g.frequency.QuadPart) / (double(ticks) * (gSpeedMode == 2 ? 1.0 : gSpeedCorrection)) * gRefMul,
                            30.0, 2000.0));
}

void LogDiagnostics(std::uint8_t* table, DWORD elapsed) {
    const LONG profile = g.activeProfile ? *g.activeProfile : -1;
    std::ostringstream out; out << "Frame diagnostics at " << elapsed
        << " ms: active_profile=" << profile << ", active_target=";
    if (profile >= 0 && profile < 4)
        out << *reinterpret_cast<volatile float*>(table + std::size_t(profile) * 12);
    else out << "unavailable";
    out << ", present_calls=" << g.presentCalls << ", present_would_block="
        << g.presentWouldBlock << ", present_failures=" << g.presentFailures
        << ", gameplay_reference_fps=" << GetGameplayReferenceFps()
        << ", timing_scale=" << ReadTimingScale() << ", animation_delta="
        << (IsThirtyFpsProfile() ? 1.0F / 30.0F : ReadTimingScale() / 120.0F)
        << ", animation_delta_calls=" << g.motionCalls << ", aim_camera_updates="
        << Counter(2) << ", grass_wind_updates=" << Counter(1)
        << ", scl_animation_steps=" << Counter(3) << ", statistical_ocean_updates="
        << Counter(4) << ", cloud_plane_updates=" << Counter(5)
        << ", cloud_circle_updates=" << Counter(6) << ", cloud_particle_updates="
        << Counter(7) << PostureTimingDiagnostics()
        << ", text_scroll_updates=" << Counter(8)
        << ", input_updates=" << g.inputUpdates
        << ", input_accepted=" << g.inputAccepted << ", input_skipped=" << g.inputSkipped;
    const LONG64 ticks = InterlockedCompareExchange64(&g.lastPresentInterval, 0, 0);
    if (ticks > 0 && g.frequency.QuadPart > 0)
        out << ", measured_present_fps=" << double(g.frequency.QuadPart) / double(ticks);
    if (g.presentCalls > 0 && g.frequency.QuadPart > 0)
        out << ", average_present_us=" << static_cast<long long>(
            double(g.presentTicks) * 1'000'000.0 / double(g.frequency.QuadPart) /
            double(g.presentCalls));
    out << '.'; Log(out.str());
}
} // namespace nioh1fix::runtime
