// NiohStutterFix - proxy dinput8.dll para Nioh: Complete Edition (Steam)
//
// O que faz:
//  * Resolucao de timer de 0.5 ms + Sleep preciso (Sleep(1) no Win11 pode virar ~15.6 ms
//    porque o jogo nunca chama timeBeginPeriod).
//  * Desliga o "power throttling"/EcoQoS do processo e opcionalmente sobe a prioridade.
//  * Remove FILE_FLAG_NO_BUFFERING dos arquivos de archive (deixa o cache do Windows ajudar
//    no streaming de area) e faz prefetch em segundo plano dos archives menores.
//  * Grava os shaders que o jogo cria e, na proxima execucao, pre-cria todos em uma thread
//    de fundo (aquece o compilador do driver antes de voce chegar na area).
//  * Opcional: ignora SetThreadAffinityMask do jogo.
//  * Diagnostico: loga cada "hitch" (frame lento) com o que aconteceu naquele frame
//    (leituras de disco, criacao de shader/textura, Sleep na thread de render).
//
// Configuracao: NiohStutterFix.ini (ao lado do nioh.exe). Log: NiohStutterFix.log

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d11_4.h>
#include <dxgi1_2.h>
#include <psapi.h>
#include <cstdio>
#include <cstdint>
#include <cstdarg>
#include <atomic>
#include <vector>
#include <share.h>
#include <set>
#include <map>
#include <unordered_map>
#include <tlhelp32.h>
#include "nioh1fix/runtime.hpp"
#include "pose_fix.hpp"
#include "content_hash.hpp"
#include <string>
#include <unordered_set>
#include <algorithm>

// ---------------------------------------------------------------------------------------
// Config / log
// ---------------------------------------------------------------------------------------
struct Config {
    int log = 1;
    int logFileOpens = 1;
    int logThreadCalls = 1;
    int hitchMs = 0;               // 0 = automatico (2x a media)
    int timerResolution = 1;
    int preciseSleep = 1;
    int disablePowerThrottling = 1;
    int aboveNormalPriority = 1;
    int ignoreThreadAffinity = 0;
    int minThreadPriority = -99;     // eleva threads LOWEST/BELOW_NORMAL do jogo para este valor (-99 = desligado)
    int spinFix = 0;
    int spinThreshold = 4;
    int spinLongUs = 2000;
    int spinWaitUs = 100;
    int stripNoBuffering = 1;
    int prefetch = 1;
    int prefetchMaxFileMB = 3500;
    int prefetchMaxTotalMB = 16384;
    int prefetchMinFreeRamMB = 16384;
    int hookD3D = 1;
    int profiler = 1;
    int profilerIntervalUs = 1000;
    int replaceLimiter = 1;     // substitui o limitador QPC pos-Present do motor (arredonda frames lentos p/ grade de 16.67ms)
    int limiterSpinUs = 1500;   // ultimos us do limitador em spin (precisao)
    int fps120 = 1;              // 120 fps com a logica de tempo do Nioh1Fix (MIT) compilada aqui
    int fps120PresentFlags = 0;  // flags do Present no modo 120 (Nioh1Fix original usa 8 = DO_NOT_WAIT)
    double fps120Speed = 0.75;    // correcao de velocidade (<1 = animacoes mais lentas)
    int bufferPool = 0;         // reaproveita buffers DYNAMIC (evita alocacao no driver dentro do Map)
    int bufferPoolMaxKB = 65536; // tamanho maximo de um buffer no pool
    int bufferPoolMaxMB = 1024;  // memoria maxima parada no pool
    int poolNoOverwrite = 0;
    int s2dNoOverwrite = 0;   // buffers STAGING->DYNAMIC reaproveitados e ja livres na GPU: 1o Map sem renomear (QUEBROU o grafico: manter 0)
    int stagingReuseKB = 0;   // [D3D] StagingReuseKB: geometria a partir deste tamanho usa STAGING ja preparado e reaproveitado (0 = desligado)
    int geoMaxMB = 640;       // [D3D] GeometryMaxMB: limite da memoria de envio de geometria deixada pronta
    int gameCopy = 0;         // [D3D] GameCopy: copias grandes do jogo. 0 = original, 1 = so mede, 2 = divide entre threads (mesmos bytes)
    int geoVerify = 0;        // [D3D] GeometryVerify: confere na placa amostras da geometria enviada
    int geoBreak = 0;         // [Debug] GeoBreak: repete de proposito o erro antigo, para provar que a conferencia funciona
    int reuseTest = 0;        // [Debug] ReuseTest: autoteste do reaproveitamento de texturas na abertura
    int texReuse = 0;         // [D3D] TextureReuse: devolve a textura parada que ja tem exatamente o mesmo conteudo, sem enviar de novo
    int texReuseVerify = 0;   // [D3D] TextureReuseVerify: confere na placa, aos poucos, se o conteudo reaproveitado e mesmo igual
    int warmMemory = 0;       // [D3D] WarmMemory: reaproveita primeiro a memoria usada ha menos tempo e prepara a memoria de envio antes
    int s2dPreRename = 0;     // buffers STAGING->DYNAMIC parados no pool: renomeia (Map DISCARD vazio) em frames calmos, N por frame
    int parallelCopy = 1;
    int skipUserFlush = 0;    // [General] SkipSaveFlush: FlushFileBuffers do save/config nao espera o disco (o Windows grava em seguida)
    int preRenameDyn = 0;    // [D3D] PreRenameDynamic: o S2DPreRename tambem prepara os buffers DYNAMIC do proprio jogo parados no pool
    int copyAllMips = 0;     // [D3D] CopyAllMips: envio de textura copia todas as mips juntas em varias threads
    int copyMinKB = 256;      // [D3D] CopyMinKB: a partir de quantos KB a textura e copiada em paralelo
    int copyThreads = 8;      // [D3D] CopyThreads: threads da copia paralela
    float warmScale = 2.5f;      // [D3D] WarmScale: folga sobre o historico (areas novas usam os mesmos tamanhos)
    int shaderScan = 0;          // [Diagnostico] ShaderScan
    int profilerGame = 0;        // [Diagnostico] ProfilerGame: amostra a thread do jogo em vez da de render
    int blockD3DMods = 1;      // [General] BlockD3DMods: ignora e desativa d3d11/dxgi/d3d12/d3d9 de outros programas na pasta do jogo
    int loadPlugins = 1;         // [General] LoadPlugins: carrega *.asi e DLLMods\\*.dll de outros mods
    int poolAuto = 1;            // [D3D] PoolAutoSize: tamanho dos pools pela VRAM
    int residentTouch = 1;
    int poolWarm = 1;            // [D3D] PoolWarm: pre-cria os recursos que o jogo usou nas sessoes anteriores        // [D3D] ParallelCopy: copia de texturas grandes em varias threads     // [D3D] PoolNoOverwrite: 1o Map de buffer reaproveitado sem renomear memoria
    int bufferPoolQuarantine = 6;// frames antes de reutilizar um buffer solto
    int bufferPoolDefault = 1; // tambem reaproveita buffers DEFAULT criados sem dados (VB/IB que recebem copia do staging)
    int bufferPoolStaging = 0;   // reaproveitar STAGING causou Map de 60ms-2s (driver); desligado
    int stagingToDynamic = 1;    // STAGING de upload vira DYNAMIC (sem alocacao de GPU por buffer)
    int stagingToDynamicMaxKB = 1024;
    int dumpExe = 0;
    int clothFix = 1;
    int speedMode = 0;
    bool testKeys = false, iniSpeed = false;   // teclas de teste ligadas; o .ini tinha valores de velocidade alterados
    int hotkeys = 1;
    int fpsCap = -1;
    bool capAuto = false;     // FpsCap=auto: Hz do monitor do jogo menos capBelow %
    int capBelow = 5;
    int travCap = 0, travHoldMs = 2000;   // traversal cap: fps menor durante o carregamento de area (0 = desligado)
    int clothMask = 7;
    int tickSmooth = 1; int hitchHide = 1; double hitchRatio = 1.5, hitchMaxMs = 60;
    int tickLock = 1;
    int tickLead = 1;
    float lodBias = 0.0f; int aniso = 0; float cullScale = 1.0f;   // [Quality] CullDistanceScale   // [Quality] TextureLodBias / Anisotropic   // [Fps120] TickLead: frames que a logica pode adiantar
    int flipModel = 1, noVsync = 1;   // [Display] FlipModel / NoVSync   // [Fps120] TickLock: passos do laco do jogo por frame (0 = livre)
    float mbScale = 0.0f;   // [Fps120] MotionBlurScale: 1 = original, 0 = sem motion blur   // -1 = segue o perfil do jogo (120), 0 = solto, N = trava em N
    double clothScale = -1.0;
    int clothMaxHz = 0;
    int pace = 0;
    int worldTime = 0;
    int scripts60 = 2;         // [Fps120] Scripts60: 0 = original, 1 = como na v1.5.2, 2 = fase em todo passo com relogio a 60/s
    bool holdInteract = true;  // [Fps120] HoldInteract: guarda o aviso de interacao (santuario) ate o proximo 1/60 s do roteiro do objeto
    int camFix = 0;
    int clothStep = 1;
    int maxFrameLatency = 1; int travQueue = 3, travQueueFrames = 120;   // frames que a CPU pode ficar a frente da GPU (padrao do Windows: 3)
    int lowLatency = 1;        // [Latency] LowLatency: limitador estilo Reflex (espera antes da logica/leitura do controle, nao depois do Present)
    int clothProbe = 0;
    int stagingPool = 1;
    int texturePool = 1;
    int texturePoolMaxMB = 1024;
    int stagingTexMaxMB = 768;   // texturas STAGING persistentes para enviar dados sem alocar   // reaproveita os buffers convertidos (DYNAMIC + DISCARD, sem espera)
    int mapStats = 1;            // estatistica dos Map lentos
    int hookRelease = 1;
    int deferRelease = 1;
    int deferReleasePerMs = 32;
    int shaderCache = 0;
    int shaderWarmup = 0;
} g_cfg;

static HMODULE g_self = nullptr;
static char g_exeA[64] = "nioh.exe";
static wchar_t g_gameDir[MAX_PATH];
static FILE* g_log = nullptr;
static CRITICAL_SECTION g_logCs;
static LARGE_INTEGER g_qpf, g_qpcStart;

static double NowMs() {
    LARGE_INTEGER t; QueryPerformanceCounter(&t);
    return double(t.QuadPart - g_qpcStart.QuadPart) * 1000.0 / double(g_qpf.QuadPart);
}
static inline int64_t Qpc() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static inline uint64_t QpcToUs(int64_t d) { return uint64_t(d * 1000000 / g_qpf.QuadPart); }
// medida de latencia (so log): inicio da logica que o frame usou -> Present desse frame
static std::atomic<int64_t> g_lastTickStart{0}, g_renderTickStart{0};
static std::atomic<bool> g_renderStartPending{false};
static std::atomic<uint64_t> s_latSumUs{0}, s_latN{0}, s_latMaxUs{0};

static void Log(const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_logCs);
    fprintf(g_log, "[%9.3fs] ", NowMs() / 1000.0);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log);
    LeaveCriticalSection(&g_logCs);
}
static void LogFlush() { if (g_log) { EnterCriticalSection(&g_logCs); fflush(g_log); LeaveCriticalSection(&g_logCs); } }

static bool g_migoto = false;   // 3DMigoto (d3d11.dll de mod na pasta do jogo) detectado
static void LoadPlugins();
static std::wstring GamePath(const wchar_t* name) { return std::wstring(g_gameDir) + L"\\" + name; }

static void LoadConfig() {
    std::wstring ini = GamePath(L"NiohStutterFix.ini");
    auto I = [&](const wchar_t* sec, const wchar_t* key, int def) {
        return (int)GetPrivateProfileIntW(sec, key, def, ini.c_str());
    };
    g_cfg.fps120                 = I(L"Fps120", L"Enable", g_cfg.fps120);
    g_cfg.fps120PresentFlags     = I(L"Fps120", L"PresentFlags", g_cfg.fps120PresentFlags);
    { wchar_t b[32]; GetPrivateProfileStringW(L"Fps120", L"SpeedCorrection", L"0.75", b, 32, ini.c_str());
      double v = _wtof(b); g_cfg.fps120Speed = (_wcsicmp(b, L"auto") == 0) ? 0.0 : (v > 0.2 && v < 5.0) ? v : 0.75; }
    g_cfg.log                    = I(L"General", L"Log", g_cfg.log);
    g_cfg.logFileOpens           = I(L"General", L"LogFileOpens", g_cfg.logFileOpens);
    g_cfg.logThreadCalls         = I(L"General", L"LogThreadCalls", g_cfg.logThreadCalls);
    g_cfg.hitchMs                = I(L"General", L"HitchMs", g_cfg.hitchMs);
    g_cfg.timerResolution        = I(L"Timer", L"TimerResolution", g_cfg.timerResolution);
    g_cfg.preciseSleep           = I(L"Timer", L"PreciseSleep", g_cfg.preciseSleep);
    g_cfg.disablePowerThrottling = I(L"Process", L"DisablePowerThrottling", g_cfg.disablePowerThrottling);
    g_cfg.aboveNormalPriority    = I(L"Process", L"AboveNormalPriority", g_cfg.aboveNormalPriority);
    g_cfg.ignoreThreadAffinity   = I(L"Threads", L"IgnoreThreadAffinity", g_cfg.ignoreThreadAffinity);
    g_cfg.minThreadPriority      = I(L"Threads", L"MinThreadPriority", g_cfg.minThreadPriority);
    g_cfg.spinFix                = I(L"Threads", L"SpinFix", g_cfg.spinFix);
    g_cfg.spinThreshold          = I(L"Threads", L"SpinThreshold", g_cfg.spinThreshold);
    g_cfg.spinLongUs             = I(L"Threads", L"SpinLongUs", g_cfg.spinLongUs);
    g_cfg.spinWaitUs             = I(L"Threads", L"SpinWaitUs", g_cfg.spinWaitUs);
    g_cfg.stripNoBuffering       = I(L"IO", L"StripNoBuffering", g_cfg.stripNoBuffering);
    g_cfg.prefetch               = I(L"IO", L"Prefetch", g_cfg.prefetch);
    g_cfg.prefetchMaxFileMB      = I(L"IO", L"PrefetchMaxFileMB", g_cfg.prefetchMaxFileMB);
    g_cfg.prefetchMaxTotalMB     = I(L"IO", L"PrefetchMaxTotalMB", g_cfg.prefetchMaxTotalMB);
    g_cfg.prefetchMinFreeRamMB   = I(L"IO", L"PrefetchMinFreeRamMB", g_cfg.prefetchMinFreeRamMB);
    g_cfg.profiler               = I(L"Diagnostico", L"Profiler", g_cfg.profiler);
    g_cfg.profilerIntervalUs     = std::max(250, I(L"Diagnostico", L"ProfilerIntervalUs", g_cfg.profilerIntervalUs));
    g_cfg.replaceLimiter         = I(L"Limiter", L"ReplaceLimiter", g_cfg.replaceLimiter);
    g_cfg.limiterSpinUs          = std::max(0, I(L"Limiter", L"SpinUs", g_cfg.limiterSpinUs));
    g_cfg.bufferPool             = I(L"D3D", L"BufferPool", g_cfg.bufferPool);
    g_cfg.bufferPoolMaxKB        = I(L"D3D", L"BufferPoolMaxKB", g_cfg.bufferPoolMaxKB);
    g_cfg.bufferPoolMaxMB        = I(L"D3D", L"BufferPoolMaxMB", g_cfg.bufferPoolMaxMB);
    g_cfg.poolNoOverwrite        = I(L"D3D", L"PoolNoOverwrite", 0);
    g_cfg.s2dNoOverwrite         = I(L"D3D", L"S2DNoOverwrite", 0);
    g_cfg.stagingReuseKB         = std::clamp(I(L"D3D", L"StagingReuseKB", 0), 0, 65536);
    g_cfg.geoMaxMB               = std::clamp(I(L"D3D", L"GeometryMaxMB", g_cfg.geoMaxMB), 64, 4096);
    g_cfg.gameCopy               = I(L"D3D", L"GameCopy", 0);
    g_cfg.geoVerify              = I(L"D3D", L"GeometryVerify", 0);
    g_cfg.geoBreak               = I(L"Debug", L"GeoBreak", 0);
    g_cfg.reuseTest              = I(L"Debug", L"ReuseTest", 0);
    g_cfg.texReuse               = I(L"D3D", L"TextureReuse", 0);
    g_cfg.texReuseVerify         = I(L"D3D", L"TextureReuseVerify", 0);
    g_cfg.warmMemory             = I(L"D3D", L"WarmMemory", 0);
    g_cfg.s2dPreRename           = std::clamp(I(L"D3D", L"S2DPreRename", 0), 0, 256);
    g_cfg.parallelCopy           = I(L"D3D", L"ParallelCopy", 1);
    g_cfg.copyAllMips            = I(L"D3D", L"CopyAllMips", 0);
    g_cfg.preRenameDyn           = I(L"D3D", L"PreRenameDynamic", 0);
    g_cfg.skipUserFlush          = I(L"General", L"SkipSaveFlush", 0);
    g_cfg.copyMinKB              = std::clamp(I(L"D3D", L"CopyMinKB", 256), 16, 65536);
    g_cfg.copyThreads            = std::clamp(I(L"D3D", L"CopyThreads", 8), 2, 32);
    g_cfg.poolWarm               = I(L"D3D", L"PoolWarm", 1);
    g_cfg.residentTouch = I(L"D3D", L"ResidentTouch", 1);
    g_cfg.poolAuto               = I(L"D3D", L"PoolAutoSize", 1);
    g_cfg.loadPlugins            = I(L"General", L"LoadPlugins", 1);
    g_cfg.blockD3DMods           = I(L"General", L"BlockD3DMods", 1);
    g_cfg.profilerGame           = I(L"Diagnostico", L"ProfilerGame", 0);
    g_cfg.shaderScan             = I(L"Diagnostico", L"ShaderScan", 0);
    { wchar_t b[32]; GetPrivateProfileStringW(L"D3D", L"WarmScale", L"2.5", b, 32, ini.c_str()); g_cfg.warmScale = (float)std::clamp(_wtof(b), 1.0, 4.0); }
    g_cfg.bufferPoolQuarantine   = std::max(2, I(L"D3D", L"BufferPoolQuarantine", g_cfg.bufferPoolQuarantine));
    g_cfg.mapStats               = I(L"D3D", L"MapStats", g_cfg.mapStats);
    g_cfg.stagingToDynamic       = I(L"D3D", L"StagingToDynamic", g_cfg.stagingToDynamic);
    g_cfg.stagingToDynamicMaxKB  = I(L"D3D", L"StagingToDynamicMaxKB", g_cfg.stagingToDynamicMaxKB);
    g_cfg.bufferPoolStaging      = I(L"D3D", L"BufferPoolStaging", g_cfg.bufferPoolStaging);
    g_cfg.dumpExe = I(L"Debug", L"DumpExe", 0);
    g_cfg.clothFix = I(L"Fps120", L"ClothFix", g_cfg.clothFix);
    g_cfg.speedMode = I(L"Fps120", L"SpeedMode", 0);
    g_cfg.hotkeys = I(L"Fps120", L"Hotkeys", 1);
    g_cfg.fpsCap = I(L"Fps120", L"FpsCap", -1);
    g_cfg.capBelow = std::clamp(I(L"Fps120", L"FpsCapBelowHz", 5), 0, 50);
    { wchar_t b[16]{}; GetPrivateProfileStringW(L"Fps120", L"FpsCap", L"", b, 16, GamePath(L"NiohStutterFix.ini").c_str()); if (!_wcsicmp(b, L"auto")) { g_cfg.capAuto = true; g_cfg.fpsCap = 120; } }
    // v1.6: o mod nao trava mais o fps no modo de fps alto; quem limita e o RivaTuner (ou outro limitador do jogador).
    // FpsCap do .ini e ignorado nesse modo (o modo de 60 fps, Enable=0, continua como antes).
    if (g_cfg.fps120) { g_cfg.capAuto = false; g_cfg.fpsCap = 0; }
    g_cfg.pace = I(L"Limiter", L"Pace", 0);
    g_cfg.worldTime = I(L"Fps120", L"WorldTime", 1);   // 1 tambem quando o .ini e de uma versao antiga, sem esta linha
    g_cfg.camFix = I(L"Fps120", L"CamFix", g_cfg.worldTime);
    g_cfg.scripts60 = std::clamp(I(L"Fps120", L"Scripts60", 2), 0, 2);
    g_cfg.holdInteract = I(L"Fps120", L"HoldInteract", 1) != 0;
    g_cfg.clothStep = I(L"Fps120", L"ClothStep", 1);
    g_cfg.travCap = std::clamp(I(L"Fps120", L"TraversalCap", 0), 0, 1000);
    g_cfg.travHoldMs = std::clamp(I(L"Fps120", L"TraversalHoldMs", 2000), 100, 10000);
    g_cfg.clothMask = I(L"Fps120", L"ClothMask", 7);
    g_cfg.clothMaxHz = I(L"Fps120", L"ClothMaxHz", 0); if (g_cfg.clothMaxHz) g_cfg.clothMaxHz = std::clamp(g_cfg.clothMaxHz, 60, 1000);
    g_cfg.tickSmooth = I(L"Fps120", L"TickSmooth", 1);
    g_cfg.hitchHide = I(L"Fps120", L"HitchHide", 1);
    { wchar_t b[16]; GetPrivateProfileStringW(L"Fps120", L"HitchHideRatio", L"1.5", b, 16, ini.c_str()); const double v = _wtof(b); g_cfg.hitchRatio = (v >= 1.2 && v <= 5) ? v : 1.5; }
    g_cfg.hitchMaxMs = std::clamp(I(L"Fps120", L"HitchHideMaxMs", 60), 10, 500);
    g_cfg.flipModel = I(L"Display", L"FlipModel", 1);
    { wchar_t b[16]; GetPrivateProfileStringW(L"Display", L"NoVSync", L"auto", b, 16, ini.c_str()); g_cfg.noVsync = _wcsicmp(b, L"auto") == 0 ? 2 : _wtoi(b); }
    g_cfg.tickLock = std::clamp(I(L"Fps120", L"TickLock", 1), 0, 4);
    // Estes valores mudam a velocidade do jogo e as teclas de teste antigas (F5, F8, F9 e F11) os gravavam no .ini.
    // Fora do modo de teste ([Debug] TestKeys=1) valem sempre os corretos, mesmo que o .ini tenha ficado alterado.
    g_cfg.testKeys = I(L"Debug", L"TestKeys", 0) != 0;
    if (g_cfg.fps120 && !g_cfg.testKeys) { g_cfg.iniSpeed = g_cfg.tickLock != 1 || g_cfg.fps120Speed != 0.0 || g_cfg.speedMode != 0 || g_cfg.clothMask != 7; g_cfg.tickLock = 1; g_cfg.fps120Speed = 0.0; g_cfg.speedMode = 0; g_cfg.clothMask = 7; }
    g_cfg.tickLead = std::clamp(I(L"Fps120", L"TickLead", 1), 1, 3);
    { wchar_t b[32]; GetPrivateProfileStringW(L"Quality", L"TextureLodBias", L"0", b, 32, ini.c_str()); g_cfg.lodBias = (float)std::clamp(_wtof(b), -3.0, 3.0); }
    g_cfg.aniso = std::clamp(I(L"Quality", L"Anisotropic", 0), 0, 16);
    { wchar_t b[32]; GetPrivateProfileStringW(L"Quality", L"CullDistanceScale", L"1", b, 32, ini.c_str()); g_cfg.cullScale = (float)std::clamp(_wtof(b), 0.5, 4.0); }
    { wchar_t b[32]; GetPrivateProfileStringW(L"Fps120", L"MotionBlurScale", L"0", b, 32, ini.c_str()); double v = _wtof(b); g_cfg.mbScale = (float)std::clamp(v, 0.0, 2.0); }
    { wchar_t cb[32]; GetPrivateProfileStringW(L"Fps120", L"ClothScale", L"1", cb, 32, ini.c_str()); double v = _wtof(cb); g_cfg.clothScale = (v == 0.0 || v == -1.0 || (v >= 0.25 && v <= 4.0)) ? v : 1.0; }
    g_cfg.maxFrameLatency = I(L"Latency", L"MaxFrameLatency", g_cfg.maxFrameLatency);
    g_cfg.travQueue = std::clamp(I(L"Latency", L"TraversalQueue", 3), 0, 8); g_cfg.travQueueFrames = std::clamp(I(L"Latency", L"TraversalQueueFrames", 120), 10, 2000);
    g_cfg.lowLatency = I(L"Latency", L"LowLatency", g_cfg.lowLatency);
    g_cfg.clothProbe = I(L"Debug", L"ClothProbe", 0);
    g_cfg.texturePool = I(L"D3D", L"TexturePool", g_cfg.texturePool);
    g_cfg.texturePoolMaxMB = I(L"D3D", L"TexturePoolMaxMB", g_cfg.texturePoolMaxMB);
    g_cfg.stagingTexMaxMB = I(L"D3D", L"StagingTexMaxMB", g_cfg.stagingTexMaxMB);
    g_cfg.stagingPool            = I(L"D3D", L"StagingPool", g_cfg.stagingPool);
    g_cfg.bufferPoolDefault      = I(L"D3D", L"BufferPoolDefault", g_cfg.bufferPoolDefault);
    g_cfg.hookRelease            = I(L"D3D", L"HookRelease", g_cfg.hookRelease);
    g_cfg.deferRelease           = I(L"D3D", L"DeferRelease", g_cfg.deferRelease);
    g_cfg.deferReleasePerMs      = I(L"D3D", L"DeferReleasePerMs", g_cfg.deferReleasePerMs);
    g_cfg.hookD3D                = I(L"D3D", L"HookD3D", g_cfg.hookD3D);
    g_cfg.shaderCache            = I(L"D3D", L"ShaderCache", g_cfg.shaderCache);
    g_cfg.shaderWarmup           = I(L"D3D", L"ShaderWarmup", g_cfg.shaderWarmup);
    if (!g_cfg.hookD3D) { g_cfg.stagingToDynamic = 0; g_cfg.stagingPool = 0; g_cfg.texturePool = 0; g_cfg.bufferPool = 0; g_cfg.mapStats = 0; g_cfg.shaderCache = 0; g_cfg.shaderWarmup = 0; g_cfg.hookRelease = 0; }
    if (!g_cfg.hookRelease) g_cfg.deferRelease = 0;
}

// ---------------------------------------------------------------------------------------
// Real dinput8
// ---------------------------------------------------------------------------------------
static HMODULE g_real = nullptr;
static HMODULE RealDinput() {
    if (!g_real) {
        wchar_t p[MAX_PATH]; GetSystemDirectoryW(p, MAX_PATH);
        wcscat_s(p, L"\\dinput8.dll");
        g_real = LoadLibraryW(p);
    }
    return g_real;
}
template<class F> static F RealProc(const char* n) { HMODULE h = RealDinput(); return h ? (F)GetProcAddress(h, n) : nullptr; }

// ---------------------------------------------------------------------------------------
// Frame statistics (filled by hooks, consumed in Present)
// ---------------------------------------------------------------------------------------
static std::atomic<DWORD>    g_renderTid{0};
static std::atomic<DWORD> g_gameTid{0};   // thread do laco do jogo (h_GameTick)
static std::atomic<uint64_t> s_rdCnt{0}, s_rdBytes{0}, s_rdUs{0}, s_rdMaxUs{0};
static std::atomic<uint64_t> s_rtRdCnt{0}, s_rtRdUs{0};
static std::atomic<uint64_t> s_opens{0};
static std::atomic<uint64_t> s_rtSleepUs{0}, s_rtSleepCalls{0}, s_rtSleep0{0}, s_rtSpinWaits{0}, s_rtSleep0Us{0};
static std::atomic<uint64_t> s_createUs{0}, s_rtCreateUs{0}, s_shaders{0}, s_newShaders{0}, s_textures{0}, s_buffers{0}, s_srvs{0};

static void AtomicMax(std::atomic<uint64_t>& a, uint64_t v) {
    uint64_t c = a.load(std::memory_order_relaxed);
    while (v > c && !a.compare_exchange_weak(c, v, std::memory_order_relaxed)) {}
}
static inline bool OnRenderThread() { return GetCurrentThreadId() == g_renderTid.load(std::memory_order_relaxed); }

// ---------------------------------------------------------------------------------------
// IAT patching (only nioh.exe's own imports)
// ---------------------------------------------------------------------------------------
static bool PatchIAT(HMODULE mod, const char* dll, const char* func, void* hook, void** orig) {
    auto base = (BYTE*)mod;
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp((char*)(base + imp->Name), dll) != 0) continue;
        if (!imp->OriginalFirstThunk) continue;
        auto names = (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk);
        auto addrs = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++addrs) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            auto ibn = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
            if (strcmp((char*)ibn->Name, func) != 0) continue;
            void** slot = (void**)&addrs->u1.Function;
            if (*slot == hook) return true;
            if (orig && !*orig) *orig = *slot;
            DWORD old;
            if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
            *slot = hook;
            VirtualProtect(slot, sizeof(void*), old, &old);
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------------------
// Timer / Sleep
// ---------------------------------------------------------------------------------------
typedef LONG(NTAPI* NtSetTimerResolution_t)(ULONG, BOOLEAN, PULONG);
typedef LONG(NTAPI* NtQueryTimerResolution_t)(PULONG, PULONG, PULONG);

static void ApplyTimerResolution() {
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    auto set = (NtSetTimerResolution_t)GetProcAddress(nt, "NtSetTimerResolution");
    auto qry = (NtQueryTimerResolution_t)GetProcAddress(nt, "NtQueryTimerResolution");
    ULONG mn = 0, mx = 0, cur = 0;
    if (qry) qry(&mn, &mx, &cur);
    if (set && g_cfg.timerResolution) {
        ULONG actual = 0;
        set(mx ? std::max<ULONG>(mx, 5000) : 5000, TRUE, &actual);
        Log("Timer: resolucao antes %.3f ms, agora %.3f ms", cur / 10000.0, actual / 10000.0);
    } else {
        Log("Timer: resolucao atual %.3f ms (sem alteracao)", cur / 10000.0);
    }
}

static void (WINAPI* o_Sleep)(DWORD) = nullptr;
static thread_local HANDLE t_timer = nullptr;
static thread_local int64_t t_lastSleep0 = 0;
static thread_local int t_streak = 0;
static thread_local int64_t t_streakStart = 0;
static void WINAPI h_Sleep(DWORD ms) {
    bool rt = OnRenderThread();
    int64_t t0 = rt ? Qpc() : 0;
    if (ms == 0) {
        // O jogo espera outras threads girando em Sleep(0). Sleep(0) so cede a CPU para threads de
        // prioridade igual ou maior; a thread de render roda em HIGHEST e as de streaming em
        // NORMAL/LOWEST, entao o giro pode atrasar justamente quem ela esta esperando.
        // Depois de alguns Sleep(0) seguidos, troca por uma espera real de SpinWaitUs.
        bool spun = false;
        if (g_cfg.spinFix) {
            int64_t now = t0 ? t0 : Qpc();
            if (now - t_lastSleep0 < g_qpf.QuadPart / 5000) t_streak++; else { t_streak = 0; t_streakStart = now; }   // < 200us desde o ultimo
            t_lastSleep0 = now;
            bool longSpin = QpcToUs(now - t_streakStart) >= (uint64_t)g_cfg.spinLongUs;
            if (t_streak >= g_cfg.spinThreshold && !longSpin) {
                // cede para qualquer thread pronta neste nucleo, de qualquer prioridade
                if (SwitchToThread()) { spun = true; t_lastSleep0 = Qpc(); }
            } else if (longSpin) {
                // giro ja dura mais que SpinLongUs: espera curta de verdade para liberar a CPU
                if (!t_timer) t_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
                LARGE_INTEGER due; due.QuadPart = -int64_t(g_cfg.spinWaitUs) * 10;
                if (t_timer && SetWaitableTimer(t_timer, &due, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(t_timer, INFINITE);
                    spun = true;
                    t_lastSleep0 = Qpc();
                }
            }
        }
        if (!spun) o_Sleep(0);
        if (rt) { s_rtSleep0++; if (spun) s_rtSpinWaits++; s_rtSleep0Us += QpcToUs(Qpc() - t0); }
        return;
    }
    if (g_cfg.preciseSleep && ms != INFINITE && ms < 1000) {
        if (!t_timer) t_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        LARGE_INTEGER due; due.QuadPart = -int64_t(ms) * 10000;
        if (t_timer && SetWaitableTimer(t_timer, &due, 0, nullptr, nullptr, FALSE))
            WaitForSingleObject(t_timer, INFINITE);
        else o_Sleep(ms);
    } else {
        o_Sleep(ms);
    }
    if (rt) { s_rtSleepUs += QpcToUs(Qpc() - t0); s_rtSleepCalls++; }
}

// ---------------------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------------------
static DWORD_PTR (WINAPI* o_SetThreadAffinityMask)(HANDLE, DWORD_PTR) = nullptr;
static BOOL (WINAPI* o_SetThreadPriority)(HANDLE, int) = nullptr;
static std::atomic<int> g_affLogged{0}, g_prioLogged{0};

static DWORD_PTR WINAPI h_SetThreadAffinityMask(HANDLE th, DWORD_PTR mask) {
    if (g_cfg.logThreadCalls && g_affLogged++ < 128)
        Log("SetThreadAffinityMask(tid=%lu, mask=0x%llX)%s", GetThreadId(th), (unsigned long long)mask,
            g_cfg.ignoreThreadAffinity ? " -> ignorado" : "");
    if (g_cfg.ignoreThreadAffinity) {
        DWORD_PTR pm = 0, sm = 0;
        GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
        return pm ? pm : 1;
    }
    return o_SetThreadAffinityMask(th, mask);
}
static BOOL WINAPI h_SetThreadPriority(HANDLE th, int prio) {
    if (g_cfg.logThreadCalls && g_prioLogged++ < 128)
        Log("SetThreadPriority(tid=%lu, prio=%d)%s", GetThreadId(th), prio,
            (g_cfg.minThreadPriority > -99 && prio < g_cfg.minThreadPriority && prio > THREAD_PRIORITY_IDLE) ? " -> elevado" : "");
    if (g_cfg.minThreadPriority > -99 && prio < g_cfg.minThreadPriority && prio > THREAD_PRIORITY_IDLE)
        prio = g_cfg.minThreadPriority;
    return o_SetThreadPriority(th, prio);
}

// ---------------------------------------------------------------------------------------
// File I/O
// ---------------------------------------------------------------------------------------
static HANDLE (WINAPI* o_CreateFileW)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) = nullptr;
static BOOL (WINAPI* o_ReadFile)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED) = nullptr;

static bool IsArchivePath(LPCWSTR p) {
    if (!p) return false;
    const wchar_t* s = wcsrchr(p, L'\\'); const wchar_t* s2 = wcsrchr(p, L'/');
    if (s2 > s) s = s2;
    s = s ? s + 1 : p;
    return _wcsnicmp(s, L"archive_", 8) == 0;
}

// arquivos do usuario (save/config em Documents\KoeiTecmo): mede escrita, flush e fechamento para achar travadas
static SRWLOCK g_ufLock = SRWLOCK_INIT;
static std::unordered_map<HANDLE, std::wstring> g_userFiles;
static BOOL (WINAPI* o_WriteFile)(HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED) = nullptr;
static BOOL (WINAPI* o_FlushFileBuffers)(HANDLE) = nullptr;
static BOOL (WINAPI* o_CloseHandle)(HANDLE) = nullptr;
static std::wstring UserFileName(HANDLE h, bool erase = false) {
    std::wstring r;
    if (g_userFiles.empty()) return r;
    if (erase) AcquireSRWLockExclusive(&g_ufLock); else AcquireSRWLockShared(&g_ufLock);
    auto it = g_userFiles.find(h);
    if (it != g_userFiles.end()) { r = it->second; if (erase) g_userFiles.erase(it); }
    if (erase) ReleaseSRWLockExclusive(&g_ufLock); else ReleaseSRWLockShared(&g_ufLock);
    return r;
}
static void LogUserIo(const char* op, const std::wstring& n, uint64_t us, DWORD bytes) {
    if (us >= 500) Log("ARQUIVO lento: %s %.2fms %lu bytes tid=%lu \"%ls\"", op, us / 1000.0, bytes, GetCurrentThreadId(), n.c_str());
}
static BOOL WINAPI h_WriteFile(HANDLE h, LPCVOID b, DWORD n, LPDWORD w, LPOVERLAPPED ov) {
    if (g_userFiles.empty()) return o_WriteFile(h, b, n, w, ov);
    int64_t t0 = Qpc(); BOOL r = o_WriteFile(h, b, n, w, ov); uint64_t us = QpcToUs(Qpc() - t0);
    if (us >= 500) { auto nm = UserFileName(h); if (!nm.empty()) LogUserIo("WriteFile", nm, us, n); }
    return r;
}
static BOOL WINAPI h_FlushFileBuffers(HANDLE h) {
    auto nm = UserFileName(h);
    if (!nm.empty() && g_cfg.skipUserFlush) { Log("FlushFileBuffers ignorado (sem esperar o disco) \"%ls\"", nm.c_str()); return TRUE; }
    int64_t t0 = Qpc(); BOOL r = o_FlushFileBuffers(h); uint64_t us = QpcToUs(Qpc() - t0);
    if (!nm.empty()) LogUserIo("FlushFileBuffers", nm, us, 0);
    return r;
}
static BOOL WINAPI h_CloseHandle(HANDLE h) {
    if (g_userFiles.empty()) return o_CloseHandle(h);
    auto nm = UserFileName(h, true);
    int64_t t0 = Qpc(); BOOL r = o_CloseHandle(h); uint64_t us = QpcToUs(Qpc() - t0);
    if (!nm.empty()) LogUserIo("CloseHandle", nm, us, 0);
    return r;
}
static HANDLE WINAPI h_CreateFileW(LPCWSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl) {
    DWORD orig = flags;
    bool arch = IsArchivePath(name);
    if (arch && g_cfg.stripNoBuffering) flags &= ~(DWORD)(FILE_FLAG_NO_BUFFERING | FILE_FLAG_WRITE_THROUGH);
    int64_t t0 = Qpc();
    HANDLE h = o_CreateFileW(name, acc, share, sa, disp, flags, tmpl);
    uint64_t us = QpcToUs(Qpc() - t0);
    s_opens++;
    if ((g_cfg.log || g_cfg.skipUserFlush) && h != INVALID_HANDLE_VALUE && name && wcsstr(name, L"KoeiTecmo")) {
        AcquireSRWLockExclusive(&g_ufLock); if (g_userFiles.size() < 256) g_userFiles[h] = name; ReleaseSRWLockExclusive(&g_ufLock);
        if (us >= 500) LogUserIo("CreateFileW", name, us, 0);
    }
    if (g_cfg.logFileOpens)
        Log("CreateFileW tid=%lu %.2fms flags=0x%08lX%s%s \"%ls\"", GetCurrentThreadId(), us / 1000.0, orig,
            (orig != flags) ? " (NO_BUFFERING removido)" : "", OnRenderThread() ? " [RENDER]" : "", name ? name : L"(null)");
    return h;
}

static BOOL WINAPI h_ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD rd, LPOVERLAPPED ov) {
    int64_t t0 = Qpc();
    BOOL r = o_ReadFile(h, buf, n, rd, ov);
    uint64_t us = QpcToUs(Qpc() - t0);
    s_rdCnt++; s_rdBytes += n; s_rdUs += us; AtomicMax(s_rdMaxUs, us);
    if (OnRenderThread()) { s_rtRdCnt++; s_rtRdUs += us; }
    return r;
}

// ---------------------------------------------------------------------------------------
// Prefetch (aquece o cache de arquivos do Windows com os archives menores)
// ---------------------------------------------------------------------------------------
static DWORD WINAPI PrefetchThread(LPVOID) {
    o_Sleep ? o_Sleep(8000) : Sleep(8000);
    MEMORYSTATUSEX ms{ sizeof(ms) }; GlobalMemoryStatusEx(&ms);
    uint64_t freeMB = ms.ullAvailPhys >> 20;
    if (freeMB < (uint64_t)g_cfg.prefetchMinFreeRamMB) {
        Log("Prefetch: pulado (RAM livre %llu MB < %d MB)", freeMB, g_cfg.prefetchMinFreeRamMB);
        return 0;
    }
    struct F { std::wstring path; uint64_t size; };
    std::vector<F> files;
    WIN32_FIND_DATAW fd;
    std::wstring pat = GamePath(L"archive\\archive_*.lnk");
    HANDLE fh = FindFirstFileW(pat.c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) { Log("Prefetch: nenhum archive encontrado"); return 0; }
    do {
        uint64_t sz = (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        if ((sz >> 20) <= (uint64_t)g_cfg.prefetchMaxFileMB)
            files.push_back({ GamePath(L"archive\\") + fd.cFileName, sz });
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
    std::sort(files.begin(), files.end(), [](const F& a, const F& b) { return a.size < b.size; });

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    const DWORD CH = 4 << 20;
    void* buf = VirtualAlloc(nullptr, CH, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!buf) return 0;
    uint64_t total = 0, cap = uint64_t(g_cfg.prefetchMaxTotalMB) << 20;
    double t0 = NowMs();
    int nfiles = 0;
    for (auto& f : files) {
        if (total + f.size > cap) continue;
        HANDLE h = (o_CreateFileW ? o_CreateFileW : CreateFileW)(f.path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        DWORD got = 0;
        while ((o_ReadFile ? o_ReadFile : ReadFile)(h, buf, CH, &got, nullptr) && got) {
            total += got;
            (o_Sleep ? o_Sleep : Sleep)(6);   // limita a ~600 MB/s para nao competir com o jogo
        }
        CloseHandle(h);
        nfiles++;
    }
    VirtualFree(buf, 0, MEM_RELEASE);
    Log("Prefetch: %d arquivos, %.1f MB em %.1fs", nfiles, total / 1048576.0, (NowMs() - t0) / 1000.0);
    LogFlush();
    return 0;
}

// ---------------------------------------------------------------------------------------
// Shader cache (registro + warmup)
// ---------------------------------------------------------------------------------------
enum ShType : uint8_t { SH_VS = 0, SH_PS, SH_GS, SH_HS, SH_DS, SH_CS };
static CRITICAL_SECTION g_shCs;
static std::unordered_set<uint64_t> g_shSeen;
static FILE* g_shFile = nullptr;

static uint64_t Fnv1a(const void* p, size_t n) {
    uint64_t h = 1469598103934665603ull; auto b = (const uint8_t*)p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h ^ (n * 0x9E3779B97F4A7C15ull);
}

struct ShRec { uint8_t type; std::vector<uint8_t> code; };
static std::vector<ShRec> LoadShaderCache() {
    std::vector<ShRec> out;
    FILE* f = _wfopen(GamePath(L"NiohStutterFix_shaders.bin").c_str(), L"rb");
    if (!f) return out;
    for (;;) {
        uint8_t t; uint32_t sz;
        if (fread(&t, 1, 1, f) != 1 || fread(&sz, 4, 1, f) != 1) break;
        if (t > SH_CS || sz == 0 || sz > (64u << 20)) break;
        ShRec r; r.type = t; r.code.resize(sz);
        if (fread(r.code.data(), 1, sz, f) != sz) break;
        out.push_back(std::move(r));
    }
    fclose(f);
    return out;
}

static void RecordShader(uint8_t type, const void* code, SIZE_T len) {
    if (!g_cfg.shaderCache || !code || !len) return;
    uint64_t h = Fnv1a(code, len) ^ type;
    EnterCriticalSection(&g_shCs);
    if (g_shSeen.insert(h).second) {
        s_newShaders++;
        if (!g_shFile) g_shFile = _wfopen(GamePath(L"NiohStutterFix_shaders.bin").c_str(), L"ab");
        if (g_shFile) { uint32_t sz = (uint32_t)len; fwrite(&type, 1, 1, g_shFile); fwrite(&sz, 4, 1, g_shFile); fwrite(code, 1, len, g_shFile); }
    }
    LeaveCriticalSection(&g_shCs);
}

static ID3D11Device* g_warmDev = nullptr;
static DWORD g_warmTid = 0;
static DWORD WINAPI WarmupThread(LPVOID) {
    g_warmTid = GetCurrentThreadId();
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    auto recs = LoadShaderCache();
    double t0 = NowMs();
    int ok = 0, fail = 0;
    ID3D11Device* d = g_warmDev;
    for (auto& r : recs) {
        HRESULT hr = E_FAIL; IUnknown* o = nullptr;
        const void* c = r.code.data(); SIZE_T n = r.code.size();
        switch (r.type) {
        case SH_VS: hr = d->CreateVertexShader(c, n, nullptr, (ID3D11VertexShader**)&o); break;
        case SH_PS: hr = d->CreatePixelShader(c, n, nullptr, (ID3D11PixelShader**)&o); break;
        case SH_GS: hr = d->CreateGeometryShader(c, n, nullptr, (ID3D11GeometryShader**)&o); break;
        case SH_HS: hr = d->CreateHullShader(c, n, nullptr, (ID3D11HullShader**)&o); break;
        case SH_DS: hr = d->CreateDomainShader(c, n, nullptr, (ID3D11DomainShader**)&o); break;
        case SH_CS: hr = d->CreateComputeShader(c, n, nullptr, (ID3D11ComputeShader**)&o); break;
        }
        if (SUCCEEDED(hr) && o) { o->Release(); ok++; } else fail++;
    }
    d->Release();
    Log("ShaderWarmup: %d shaders pre-criados (%d falhas) em %.1fs", ok, fail, (NowMs() - t0) / 1000.0);
    LogFlush();
    return 0;
}

// ---------------------------------------------------------------------------------------
// VTable hooks (per-vtable original storage)
// ---------------------------------------------------------------------------------------
struct VtSlot { void** vt; void* orig; };
struct VtHook {
    VtSlot slots[8]{}; int n = 0; SRWLOCK lock = SRWLOCK_INIT;
    void* Orig(void* self) {
        void** vt = *(void***)self;
        for (int i = 0; i < n; i++) if (slots[i].vt == vt) return slots[i].orig;
        return n ? slots[0].orig : nullptr;
    }
    // o d3d11 reescreve algumas entradas (ex.: Map) depois de criado o contexto: reaplica o hook
    bool Reassert(void* self, int idx, void* hook) {
        void** vt = *(void***)self;
        if (vt[idx] == hook) return false;
        AcquireSRWLockExclusive(&lock);
        bool changed = false;
        if (vt[idx] != hook) {
            int slot = -1;
            for (int i = 0; i < n; i++) if (slots[i].vt == vt) slot = i;
            if (slot < 0 && n < 8) { slot = n++; slots[slot].vt = vt; }
            DWORD old;
            if (slot >= 0 && VirtualProtect(&vt[idx], sizeof(void*), PAGE_READWRITE, &old)) {
                slots[slot].orig = vt[idx];
                vt[idx] = hook;
                VirtualProtect(&vt[idx], sizeof(void*), old, &old);
                changed = true;
            }
        }
        ReleaseSRWLockExclusive(&lock);
        return changed;
    }
    void Patch(void* self, int idx, void* hook) {
        void** vt = *(void***)self;
        AcquireSRWLockExclusive(&lock);
        bool done = false;
        for (int i = 0; i < n; i++) if (slots[i].vt == vt) done = true;
        if (!done && vt[idx] != hook && n < 8) {
            DWORD old;
            if (VirtualProtect(&vt[idx], sizeof(void*), PAGE_READWRITE, &old)) {
                slots[n].vt = vt; slots[n].orig = vt[idx]; n++;
                vt[idx] = hook;
                VirtualProtect(&vt[idx], sizeof(void*), old, &old);
            }
        }
        ReleaseSRWLockExclusive(&lock);
    }
};

// --- ID3D11Device create methods ---
static VtHook vh_CreateBuffer, vh_CreateTex2D, vh_CreateSRV, vh_Sh[6];
static const int kShIdx[6] = { 12, 15, 13, 16, 17, 18 };

struct CreateTimer {
    int64_t t0 = Qpc(); bool rt = OnRenderThread();
    ~CreateTimer() { uint64_t us = QpcToUs(Qpc() - t0); s_createUs += us; if (rt) s_rtCreateUs += us; }
};

// --- Nomes dos metodos D3D11 (para o profiler dizer QUAL chamada D3D esta lenta) ---
struct NamedFn { uintptr_t a; char n[96]; };
static std::vector<NamedFn> g_fnNames;
static SRWLOCK g_fnLock = SRWLOCK_INIT;
static const char* kDevNames[] = { "QueryInterface","AddRef","Release","CreateBuffer","CreateTexture1D","CreateTexture2D","CreateTexture3D",
    "CreateShaderResourceView","CreateUnorderedAccessView","CreateRenderTargetView","CreateDepthStencilView","CreateInputLayout",
    "CreateVertexShader","CreateGeometryShader","CreateGeometryShaderWithStreamOutput","CreatePixelShader","CreateHullShader",
    "CreateDomainShader","CreateComputeShader","CreateClassLinkage","CreateBlendState","CreateDepthStencilState","CreateRasterizerState",
    "CreateSamplerState","CreateQuery","CreatePredicate","CreateCounter","CreateDeferredContext","OpenSharedResource","CheckFormatSupport",
    "CheckMultisampleQualityLevels","CheckCounterInfo","CheckCounter","CheckFeatureSupport","GetPrivateData","SetPrivateData",
    "SetPrivateDataInterface","GetFeatureLevel","GetCreationFlags","GetDeviceRemovedReason","GetImmediateContext","SetExceptionMode","GetExceptionMode" };
static const char* kCtxNames[] = { "QueryInterface","AddRef","Release","GetDevice","GetPrivateData","SetPrivateData","SetPrivateDataInterface",
    "VSSetConstantBuffers","PSSetShaderResources","PSSetShader","PSSetSamplers","VSSetShader","DrawIndexed","Draw","Map","Unmap",
    "PSSetConstantBuffers","IASetInputLayout","IASetVertexBuffers","IASetIndexBuffer","DrawIndexedInstanced","DrawInstanced",
    "GSSetConstantBuffers","GSSetShader","IASetPrimitiveTopology","VSSetShaderResources","VSSetSamplers","Begin","End","GetData",
    "SetPredication","GSSetShaderResources","GSSetSamplers","OMSetRenderTargets","OMSetRenderTargetsAndUnorderedAccessViews",
    "OMSetBlendState","OMSetDepthStencilState","SOSetTargets","DrawAuto","DrawIndexedInstancedIndirect","DrawInstancedIndirect",
    "Dispatch","DispatchIndirect","RSSetState","RSSetViewports","RSSetScissorRects","CopySubresourceRegion","CopyResource",
    "UpdateSubresource","CopyStructureCount","ClearRenderTargetView","ClearUnorderedAccessViewUint","ClearUnorderedAccessViewFloat",
    "ClearDepthStencilView","GenerateMips" };
static const char* kResNames[] = { "QueryInterface","AddRef","Release","GetDevice","GetPrivateData","SetPrivateData","SetPrivateDataInterface",
    "GetType","SetEvictionPriority","GetEvictionPriority","GetDesc" };
static void AddVtNames(void* obj, const char* prefix, const char* const* names, int nnames, int count) {
    void** vt = *(void***)obj;
    AcquireSRWLockExclusive(&g_fnLock);
    for (int i = 0; i < count; i++) {
        NamedFn f; f.a = (uintptr_t)vt[i];
        bool dup = false; for (auto& x : g_fnNames) if (x.a == f.a) { dup = true; break; }
        if (dup) continue;
        if (i < nnames) sprintf_s(f.n, "%s::%s", prefix, names[i]); else sprintf_s(f.n, "%s[%d]", prefix, i);
        g_fnNames.push_back(f);
    }
    std::sort(g_fnNames.begin(), g_fnNames.end(), [](const NamedFn& a, const NamedFn& b) { return a.a < b.a; });
    ReleaseSRWLockExclusive(&g_fnLock);
}
static const char* FnName(uintptr_t a) {
    const char* r = nullptr;
    AcquireSRWLockShared(&g_fnLock);
    auto it = std::lower_bound(g_fnNames.begin(), g_fnNames.end(), a, [](const NamedFn& f, uintptr_t v) { return f.a < v; });
    if (it != g_fnNames.end() && it->a == a) r = it->n;
    ReleaseSRWLockShared(&g_fnLock);
    return r;
}

// --- Release adiado de buffers/texturas ---
// Quando o jogo solta o ultimo ref de um buffer/textura, a destruicao (liberar a alocacao de GPU no
// driver) acontece ali mesmo, muitas vezes na thread de render. Com DeferRelease, seguramos um ref e
// uma thread de fundo destroi o objeto aos poucos.
typedef ULONG(STDMETHODCALLTYPE* Release_t)(IUnknown*);
static VtHook vh_RelBuf, vh_RelTex;
static SRWLOCK g_defLock = SRWLOCK_INIT;
static std::vector<std::pair<IUnknown*, Release_t>> g_deferred;
static std::atomic<uint64_t> s_destroys{0}, s_rtDestroys{0}, s_rtDestroyUs{0}, s_deferred{0};
static std::atomic<uint64_t> g_defBacklog{0};

template<int K>
static ULONG STDMETHODCALLTYPE h_Release(IUnknown* o) {
    Release_t orig = (Release_t)(K == 0 ? vh_RelBuf : vh_RelTex).Orig(o);
    Release_t addref = (Release_t)(*(void***)o)[1];
    ULONG c = addref(o);                       // c = refs depois do nosso +1
    if (c != 2) { orig(o); return orig(o); }   // nao e o ultimo ref: comportamento normal
    s_destroys++;
    if (g_cfg.deferRelease) {
        orig(o);                               // fica so o nosso ref
        AcquireSRWLockExclusive(&g_defLock);
        g_deferred.push_back({ o, orig });
        ReleaseSRWLockExclusive(&g_defLock);
        s_deferred++; g_defBacklog++;
        return 0;
    }
    bool rt = OnRenderThread(); int64_t t0 = Qpc();
    orig(o);
    ULONG r = orig(o);
    if (rt) { s_rtDestroys++; s_rtDestroyUs += QpcToUs(Qpc() - t0); }
    return r;
}
static DWORD WINAPI DeferredReleaseThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    std::vector<std::pair<IUnknown*, Release_t>> batch;
    uint64_t total = 0; double busyMs = 0; int64_t lastLog = Qpc();
    for (;;) {
        LARGE_INTEGER due; due.QuadPart = -10000; // 1 ms
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject(timer, INFINITE);
        AcquireSRWLockExclusive(&g_defLock);
        size_t n = std::min<size_t>(g_deferred.size(), (size_t)std::max(1, g_cfg.deferReleasePerMs));
        batch.assign(g_deferred.begin(), g_deferred.begin() + n);
        g_deferred.erase(g_deferred.begin(), g_deferred.begin() + n);
        ReleaseSRWLockExclusive(&g_defLock);
        if (batch.empty()) continue;
        int64_t t0 = Qpc();
        for (auto& p : batch) p.second(p.first);
        busyMs += QpcToUs(Qpc() - t0) / 1000.0; total += batch.size(); g_defBacklog -= batch.size();
        if (Qpc() - lastLog > g_qpf.QuadPart * 30) {
            Log("DeferRelease: %llu objetos destruidos em segundo plano nos ultimos 30s (%.1f ms de driver fora da thread de render), fila %llu",
                total, busyMs, (unsigned long long)g_defBacklog.load());
            total = 0; busyMs = 0; lastLog = Qpc();
        }
    }
}

static void HookResource(IUnknown* r, int kind) {
    static std::atomic<bool> named[2]{};
    if (!named[kind].exchange(true)) AddVtNames(r, kind == 0 ? "Buffer" : "Texture2D", kResNames, 11, 11);
    if (kind == 0) vh_RelBuf.Patch(r, 2, (void*)&h_Release<0>);
    else vh_RelTex.Patch(r, 2, (void*)&h_Release<1>);
}

// ---------------------------------------------------------------------------------------
// Pool de buffers dinamicos. O hotspot dos hitches e o Map(): no primeiro Map de um buffer
// DYNAMIC novo o driver NVIDIA cria a alocacao de GPU (NtGdiDdDDICreateAllocation), na
// thread de render. O jogo cria/destroi centenas desses buffers ao cruzar areas. Guardamos
// os buffers que o jogo solta e devolvemos o mesmo objeto (ja alocado) no proximo
// CreateBuffer identico. Seguranca: o pool segura 1 referencia; um buffer so e considerado
// livre quando essa e a unica referencia (nem o jogo nem o pipeline o usam) e so e
// reutilizado depois de alguns frames de quarentena (a GPU pode ainda estar lendo).
// ---------------------------------------------------------------------------------------
static std::atomic<uint64_t> g_frameNo{0};
static std::atomic<uint64_t> s_poolHits{0}, s_poolMiss{0}, s_poolFreed{0}, s_dynInit{0}, s_dynMapNew{0};
struct PoolKey { UINT bytes, bind, misc, stride, usage, cpu; bool operator==(const PoolKey& o) const { return bytes == o.bytes && bind == o.bind && misc == o.misc && stride == o.stride && usage == o.usage && cpu == o.cpu; } };
struct PoolKeyHash { size_t operator()(const PoolKey& k) const { return (size_t(k.bytes) * 1000003u) ^ (size_t(k.bind) << 20) ^ (size_t(k.misc) << 8) ^ k.stride ^ (size_t(k.usage) << 40) ^ (size_t(k.cpu) << 44); } };
struct PoolFree { ID3D11Buffer* b; uint64_t frame; bool pre = false; TexSig sig{}; };
// buffers de envio ja mapeados antes da hora: o Map do jogo recebe o ponteiro pronto, sem sincronizar com o driver
static SRWLOCK g_premapLock = SRWLOCK_INIT;
struct Premapped { D3D11_MAPPED_SUBRESOURCE m; bool ok; };   // ok = a copia previa do jogo para este buffer foi vista e era dispensavel
static std::unordered_map<ID3D11Resource*, Premapped> g_premap; static std::atomic<bool> g_premapOff{false};
static std::atomic<int> g_premapN{0}; static std::atomic<uint64_t> s_premapUsed{0}, s_premapMade{0}, s_premapUs{0};
static void PremapAdd(ID3D11Resource* r, const D3D11_MAPPED_SUBRESOURCE& m) { AcquireSRWLockExclusive(&g_premapLock); g_premap[r] = { m, false }; g_premapN = (int)g_premap.size(); ReleaseSRWLockExclusive(&g_premapLock); }
static void PremapMark(ID3D11Resource* r, bool ok) { if (!g_premapN.load()) return; AcquireSRWLockExclusive(&g_premapLock); auto it = g_premap.find(r); if (it != g_premap.end()) it->second.ok = ok; ReleaseSRWLockExclusive(&g_premapLock); }
static bool PremapTake(ID3D11Resource* r, D3D11_MAPPED_SUBRESOURCE* m, bool* isOk = nullptr) {
    if (!g_premapN.load(std::memory_order_relaxed)) return false;
    AcquireSRWLockExclusive(&g_premapLock);
    auto it = g_premap.find(r); const bool ok = it != g_premap.end();
    if (ok) { if (m) *m = it->second.m; if (isOk) *isOk = it->second.ok; g_premap.erase(it); g_premapN = (int)g_premap.size(); }
    ReleaseSRWLockExclusive(&g_premapLock);
    return ok;
}
static bool PremapHas(ID3D11Resource* r) { if (!g_premapN.load()) return false; AcquireSRWLockShared(&g_premapLock); const bool ok = g_premap.count(r) != 0; ReleaseSRWLockShared(&g_premapLock); return ok; }
static SRWLOCK g_poolLock = SRWLOCK_INIT;
static std::vector<std::pair<ID3D11Buffer*, PoolKey>> g_poolUsed;      // em uso pelo jogo
static std::unordered_map<PoolKey, std::vector<PoolFree>, PoolKeyHash> g_poolFree;
static uint64_t g_poolFreeBytes = 0;
static size_t g_poolCursor = 0;
static std::unordered_map<ID3D11Resource*, uint64_t> g_bufBorn;      // buffer -> frame de criacao (p/ estatistica do Map)

struct BufHist { UINT usage, bind, cpu, misc; bool data; uint64_t n, bytes; };
static BufHist g_bufHist[12]; static int g_bufHistN = 0; static uint64_t g_bufHistOther = 0;
static void BufHistAdd(const D3D11_BUFFER_DESC* a, bool data) {
    AcquireSRWLockExclusive(&g_poolLock);
    int i = 0;
    for (; i < g_bufHistN; i++) { auto& h = g_bufHist[i]; if (h.usage == (UINT)a->Usage && h.bind == a->BindFlags && h.cpu == a->CPUAccessFlags && h.misc == a->MiscFlags && h.data == data) break; }
    if (i == g_bufHistN && g_bufHistN < 12) g_bufHist[g_bufHistN++] = { (UINT)a->Usage, a->BindFlags, a->CPUAccessFlags, a->MiscFlags, data, 0, 0 };
    if (i < g_bufHistN) { g_bufHist[i].n++; g_bufHist[i].bytes += a->ByteWidth; } else g_bufHistOther++;
    ReleaseSRWLockExclusive(&g_poolLock);
}
// descreve e zera o histograma (chamado 1x por frame)
static std::string BufHistTake(bool describe) {
    std::string out; char b[160];
    static const char* kU[] = { "DEFAULT", "IMMUTABLE", "DYNAMIC", "STAGING" };
    AcquireSRWLockExclusive(&g_poolLock);
    if (describe) for (int i = 0; i < g_bufHistN; i++) { auto& h = g_bufHist[i];
        sprintf_s(b, "%s%s bind=0x%X cpu=0x%X misc=0x%X %s: %llux media %llu KB", out.empty() ? "" : "; ", h.usage < 4 ? kU[h.usage] : "?", h.bind, h.cpu, h.misc, h.data ? "com dados" : "sem dados", h.n, h.n ? h.bytes / h.n / 1024 : 0); out += b; }
    g_bufHistN = 0; g_bufHistOther = 0;
    ReleaseSRWLockExclusive(&g_poolLock);
    return out;
}
static bool PoolEligible(const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b) {
    return g_cfg.bufferPool && a && !b && (((a->Usage == D3D11_USAGE_DYNAMIC || (a->Usage == D3D11_USAGE_STAGING && g_cfg.bufferPoolStaging)) && a->CPUAccessFlags) || (a->Usage == D3D11_USAGE_DEFAULT && g_cfg.bufferPoolDefault && !(a->BindFlags & (D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET)))) &&
           !(a->MiscFlags & (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE)) &&
           a->ByteWidth <= (UINT)g_cfg.bufferPoolMaxKB * 1024u;
}
static void WarmRecordBuf(const PoolKey& k);   // pre-aquecimento (definido mais abaixo)
// ultimo frame cujo trabalho a GPU ja terminou (consulta de evento por frame; ver GpuFenceTick)
static std::atomic<uint64_t> g_gpuDone{0};
static ID3D11Buffer* PoolTake(const PoolKey& k, bool gpuIdle = false) {
    uint64_t f = g_frameNo.load(), done = g_gpuDone.load();
    AcquireSRWLockExclusive(&g_poolLock);
    ID3D11Buffer* r = nullptr;
    auto it = g_poolFree.find(k);
    if (it != g_poolFree.end()) {
        auto& v = it->second;
        const uint64_t quar = k.usage == 3u ? std::max<uint64_t>(8, g_cfg.bufferPoolQuarantine) : (uint64_t)g_cfg.bufferPoolQuarantine;
        if (k.usage == 3u) for (size_t i = v.size(); i-- > 0;) if (v[i].pre) { r = v[i].b; v.erase(v.begin() + i); break; }   // ja mapeado
        if (!r) for (size_t q = 0; q < v.size(); q++) {
            const size_t i = g_cfg.warmMemory ? v.size() - 1 - q : q;   // do mais recente para o mais antigo: memoria ja usada nao precisa ser preparada de novo
            // gpuIdle: so devolve buffer que a GPU comprovadamente ja terminou de usar (consulta de evento do frame em que foi solto)
            if (f - v[i].frame >= quar && (!gpuIdle || v[i].frame + 1 <= done)) { r = v[i].b; v.erase(v.begin() + i); break; }
        }
        if (r) { g_poolFreeBytes -= k.bytes; g_poolUsed.push_back({ r, k }); }
    }
    ReleaseSRWLockExclusive(&g_poolLock);
    return r;
}
static void PoolTrack(ID3D11Buffer* b, const PoolKey& k) {
    b->AddRef();   // referencia do pool
    AcquireSRWLockExclusive(&g_poolLock);
    g_poolUsed.push_back({ b, k });
    ReleaseSRWLockExclusive(&g_poolLock);
}
// chamada 1x por frame na thread de render: move para o pool os buffers que o jogo soltou
static void PoolSweep() {
    if (!g_cfg.bufferPool && !g_cfg.stagingPool) return;
    uint64_t f = g_frameNo.load();
    std::vector<ID3D11Buffer*> evict;
    AcquireSRWLockExclusive(&g_poolLock);
    size_t n = g_poolUsed.size(), budget = std::min<size_t>(n, 4096);
    for (size_t k = 0; k < budget && !g_poolUsed.empty(); k++) {
        if (g_poolCursor >= g_poolUsed.size()) g_poolCursor = 0;
        auto e = g_poolUsed[g_poolCursor];
        ULONG rc = e.first->AddRef(); e.first->Release();
        if (rc == 2) {   // so o pool (+ a sondagem)
            g_poolUsed[g_poolCursor] = g_poolUsed.back(); g_poolUsed.pop_back();
            g_poolFree[e.second].push_back({ e.first, f, e.second.usage == 3u && PremapHas(e.first) });
            g_poolFreeBytes += e.second.bytes; s_poolFreed++;
        } else g_poolCursor++;
    }
    // limite de memoria parada no pool: libera os mais antigos
    uint64_t cap = uint64_t(g_cfg.bufferPoolMaxMB) << 20;
    if (g_poolFreeBytes > cap) {
        for (auto& kv : g_poolFree) {
            auto& v = kv.second;
            while (!v.empty() && g_poolFreeBytes > cap * 3 / 4) { evict.push_back(v.front().b); v.erase(v.begin()); g_poolFreeBytes -= kv.first.bytes; }
            if (g_poolFreeBytes <= cap * 3 / 4) break;
        }
    }
    ReleaseSRWLockExclusive(&g_poolLock);
    for (auto* b : evict) { PremapTake(b, nullptr); b->Release(); }
}

// {6E5F1A2B-3C4D-4E5F-8A9B-0C1D2E3F4A5B}: marca buffers STAGING convertidos em DYNAMIC
static const GUID kConvTag = { 0x6e5f1a2b, 0x3c4d, 0x4e5f, { 0x8a, 0x9b, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x5b } };
static std::atomic<uint64_t> s_stagingConv{0}, s_convMaps{0}, s_convReused{0}, s_freshNoOv{0}, s_s2dIdle{0};
// {6E5F1A2C-...}: buffer DYNAMIC (VB/IB) recem-saido do pool: ja passou da quarentena, a GPU nao o le mais.
// O 1o Map(DISCARD) pode virar NO_OVERWRITE e evita que o driver aloque memoria nova (renomeacao).
static const GUID kFreshTag = { 0x6e5f1a2c, 0x3c4d, 0x4e5f, { 0x8a, 0x9b, 0x0c, 0x1d, 0x2e, 0x3f, 0x4a, 0x5c } };
// o jogo pode ler GetDesc() e decidir o caminho pelo Usage: para buffers convertidos devolvemos a desc original (STAGING)
static std::atomic<bool> g_mapDetoursReady{false};
static VtHook vh_BufGetDesc;
static std::atomic<uint64_t> s_convGetDesc{0};
typedef void(STDMETHODCALLTYPE* BufGetDesc_t)(ID3D11Buffer*, D3D11_BUFFER_DESC*);
static void STDMETHODCALLTYPE h_BufGetDesc(ID3D11Buffer* b, D3D11_BUFFER_DESC* d) {
    ((BufGetDesc_t)vh_BufGetDesc.Orig(b))(b, d);
    if (!d) return;
    UINT cnt = 0, sz = sizeof(cnt);
    if (d->Usage == D3D11_USAGE_DYNAMIC && SUCCEEDED(b->GetPrivateData(kConvTag, &sz, &cnt)) && sz == sizeof(cnt)) {
        d->Usage = D3D11_USAGE_STAGING; d->BindFlags = 0; d->CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        s_convGetDesc++;
    }
}
static std::atomic<uint64_t> s_geoHits{0}, s_geoNew{0}, s_geoWait{0}, s_prepB{0};
typedef HRESULT(STDMETHODCALLTYPE* CreateBuffer_t)(ID3D11Device*, const D3D11_BUFFER_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Buffer**);
// buffers DEFAULT criados sem dados e ainda nunca escritos: copiar DE um deles nao leva informacao nenhuma
static SRWLOCK g_freshLock = SRWLOCK_INIT; static std::unordered_set<ID3D11Resource*> g_fresh;
static void BufFreshSet(ID3D11Resource* r, bool fresh) { if (!r) return; AcquireSRWLockExclusive(&g_freshLock); if (fresh) g_fresh.insert(r); else g_fresh.erase(r); ReleaseSRWLockExclusive(&g_freshLock); }
static bool BufFresh(ID3D11Resource* r) { AcquireSRWLockShared(&g_freshLock); const bool f = g_fresh.count(r) != 0; ReleaseSRWLockShared(&g_freshLock); return f; }
static HRESULT CreateBufferImpl(ID3D11Device* d, const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Buffer** c);
static HRESULT STDMETHODCALLTYPE h_CreateBuffer(ID3D11Device* d, const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Buffer** c) {
    const HRESULT hr = CreateBufferImpl(d, a, b, c);
    if (g_cfg.stagingReuseKB && SUCCEEDED(hr) && a && c && *c) BufFreshSet(*c, !b && a->Usage == D3D11_USAGE_DEFAULT && !(a->BindFlags & (D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_RENDER_TARGET)));
    return hr;
}
static HRESULT CreateBufferImpl(ID3D11Device* d, const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Buffer** c) {    HRESULT hr;
    if (a && a->Usage == D3D11_USAGE_DYNAMIC && b) s_dynInit++;
    if (a) BufHistAdd(a, b != nullptr);
    // Geometria maior: STAGING de verdade, reaproveitado depois de 8 quadros e com a memoria ja preparada (PrepStep).
    // Para o jogo e o mesmo tipo de buffer que ele pediu. Convertido em DYNAMIC, cada Map(DISCARD) pegava memoria nova no driver.
    if (g_cfg.stagingReuseKB && c && a && !b && a->Usage == D3D11_USAGE_STAGING && a->CPUAccessFlags == D3D11_CPU_ACCESS_WRITE && a->BindFlags == 0 && a->MiscFlags == 0 &&
        a->ByteWidth >= (UINT)g_cfg.stagingReuseKB * 1024u && a->ByteWidth <= (64u << 20)) {
        const PoolKey rk{ a->ByteWidth, 0, 0, 0, 3u, a->CPUAccessFlags };
        if (ID3D11Buffer* r = PoolTake(rk, true)) { PremapMark(r, false); r->AddRef(); *c = r; s_poolHits++; s_geoHits++; s_buffers++; return S_OK; }
        if (!(g_cfg.stagingToDynamic && g_mapDetoursReady && a->ByteWidth <= (UINT)g_cfg.stagingToDynamicMaxKB * 1024u)) {   // os menores, sem um pronto, seguem o caminho antigo (DYNAMIC)
        { CreateTimer t; s_buffers++; hr = ((CreateBuffer_t)vh_CreateBuffer.Orig(d))(d, a, nullptr, c); }
        if (SUCCEEDED(hr) && *c) { PoolTrack(*c, rk); s_geoNew++; WarmRecordBuf(PoolKey{ a->ByteWidth, D3D11_BIND_VERTEX_BUFFER, 0, 0, 100u, D3D11_CPU_ACCESS_WRITE }); }   // historico na mesma chave de antes
        return hr;
        }
        s_geoNew++;
    }
    // STAGING so-escrita (upload) -> DYNAMIC: o driver serve DYNAMIC de um heap ja alocado,
    // sem criar uma alocacao de GPU por buffer no primeiro Map. O Map(WRITE) vira DISCARD/NO_OVERWRITE.
    if (g_cfg.stagingToDynamic && g_mapDetoursReady && c && a && !b && a->Usage == D3D11_USAGE_STAGING && a->CPUAccessFlags == D3D11_CPU_ACCESS_WRITE &&
        a->BindFlags == 0 && a->MiscFlags == 0 && a->ByteWidth <= (UINT)g_cfg.stagingToDynamicMaxKB * 1024u) {
        D3D11_BUFFER_DESC nd = *a;
        nd.Usage = D3D11_USAGE_DYNAMIC; nd.BindFlags = D3D11_BIND_VERTEX_BUFFER; nd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        // reaproveita um buffer convertido que o jogo ja soltou: o 1o Map vira DISCARD, o driver
        // renomeia a memoria e nao ha espera pela GPU (diferente de reaproveitar STAGING)
        PoolKey ck{ a->ByteWidth, nd.BindFlags, 0, 0, 100u, nd.CPUAccessFlags };
        if (g_cfg.stagingPool) {
            // S2DNoOverwrite: buffer que a GPU ja terminou de ler -> o 1o Map vira NO_OVERWRITE (sem renomear = sem
            // alocacao nova no driver). O conteudo antigo nao esta mais em uso, entao o resultado e identico ao DISCARD.
            ID3D11Buffer* r = g_cfg.s2dNoOverwrite ? PoolTake(ck, true) : nullptr;
            const bool idle = r != nullptr;
            if (!r) r = PoolTake(ck);
            if (r) {
                UINT zero = (g_cfg.poolNoOverwrite || idle) ? 1u : 0u; r->SetPrivateData(kConvTag, sizeof(zero), &zero);
                if (idle) s_s2dIdle++;
                r->AddRef(); *c = r; s_poolHits++; s_convReused++; s_buffers++; s_stagingConv++;
                return S_OK;
            }
            s_poolMiss++;
        }
        { CreateTimer t; s_buffers++; hr = ((CreateBuffer_t)vh_CreateBuffer.Orig(d))(d, &nd, nullptr, c); }
        if (SUCCEEDED(hr) && *c) {
            if (g_cfg.stagingPool) { PoolTrack(*c, ck); WarmRecordBuf(ck); }
            UINT zero = 0; (*c)->SetPrivateData(kConvTag, sizeof(zero), &zero);
            vh_BufGetDesc.Patch(*c, 10, (void*)&h_BufGetDesc);
            s_stagingConv++; static std::atomic<bool> s2dFirst{false}; if (!s2dFirst.exchange(true)) { Log("S2D: primeiro buffer STAGING convertido (%u bytes)", a->ByteWidth); LogFlush(); }
            if (g_cfg.mapStats) { AcquireSRWLockExclusive(&g_poolLock); if (g_bufBorn.size() > 200000) g_bufBorn.clear(); g_bufBorn[*c] = g_frameNo.load(); ReleaseSRWLockExclusive(&g_poolLock); }
            return hr;
        }
        // falhou: cai no caminho original
    }
    bool pool = c && PoolEligible(a, b);
    PoolKey k{};
    if (pool) {
        k = { a->ByteWidth, a->BindFlags, a->MiscFlags, a->StructureByteStride, (UINT)a->Usage, a->CPUAccessFlags };
        if (ID3D11Buffer* r = PoolTake(k)) {
            if (g_cfg.poolNoOverwrite && a->Usage == D3D11_USAGE_DYNAMIC && !(a->BindFlags & ~(D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_INDEX_BUFFER))) { UINT one = 1; r->SetPrivateData(kFreshTag, sizeof(one), &one); }
            r->AddRef(); *c = r; s_poolHits++; s_buffers++; return S_OK; }
        s_poolMiss++;
    }
    { CreateTimer t; s_buffers++; hr = ((CreateBuffer_t)vh_CreateBuffer.Orig(d))(d, a, b, c); }
    if (SUCCEEDED(hr) && c && *c) {
        if (pool) { PoolTrack(*c, k); WarmRecordBuf(k); }
        if (g_cfg.mapStats) { AcquireSRWLockExclusive(&g_poolLock); if (g_bufBorn.size() > 200000) g_bufBorn.clear(); g_bufBorn[*c] = g_frameNo.load(); ReleaseSRWLockExclusive(&g_poolLock); }
        if (g_cfg.hookRelease) HookResource(*c, 0);
    }
    return hr;
}
typedef HRESULT(STDMETHODCALLTYPE* CreateTex2D_t)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
// ---------------------------------------------------------------------------------------
// Pool de texturas: nos picos que sobraram o jogo cria ~180 texturas de uma vez na thread de
// render e o driver faz uma alocacao de GPU para cada (NtGdiDdDDICreateAllocation). Guardamos as
// texturas que o jogo solta e devolvemos uma identica; os dados iniciais vao por UpdateSubresource.
// ---------------------------------------------------------------------------------------
// contexto imediato do jogo (definido em h_D3D11CreateDevice)
static ID3D11DeviceContext* g_gameCtx = nullptr;
// motion blur: compute shader que monta o mapa de velocidade (plMotionBlurScale.x = escala da velocidade)
static void* volatile g_mbVelCS = nullptr;
static const uint8_t kMbVelHash[16] = { 0x82,0x11,0x2D,0x3B,0xD0,0x81,0x08,0x14,0xD7,0x31,0xE2,0xD9,0x15,0xDF,0x72,0xAF };
struct TexKey {
    UINT w, h, mips, arr, fmt, sc, sq, usage, bind, cpu, misc;
    bool operator==(const TexKey& o) const { return memcmp(this, &o, sizeof(*this)) == 0; }
};
struct TexKeyHash { size_t operator()(const TexKey& k) const { size_t h = 1469598103934665603ull; auto* p = (const uint8_t*)&k; for (size_t i = 0; i < sizeof(k); i++) { h ^= p[i]; h *= 1099511628211ull; } return h; } };
static SRWLOCK g_texLock = SRWLOCK_INIT;
static std::vector<std::pair<ID3D11Texture2D*, TexKey>> g_texUsed;
static std::unordered_map<TexKey, std::vector<PoolFree>, TexKeyHash> g_texFree;   // PoolFree.b guarda o ponteiro como ID3D11Buffer* (so ponteiro)
static uint64_t g_texFreeBytes = 0; static size_t g_texCursor = 0;
static std::unordered_map<ID3D11Resource*, TexSig> g_texSig;   // conteudo das texturas em uso (g_texLock)
static std::atomic<bool> g_texReuseOff{false};
static std::atomic<uint64_t> s_reuN{0}, s_reuB{0}, s_reuUs{0}, s_reuDirty{0}, s_reuOk{0}, s_reuBad{0};
// qualquer escrita do jogo numa textura apaga a identificacao do conteudo dela
static void TexDirty(ID3D11Resource* r) {
    if (!g_cfg.texReuse || !r) return;
    AcquireSRWLockExclusive(&g_texLock); if (g_texSig.erase(r)) s_reuDirty++; ReleaseSRWLockExclusive(&g_texLock);
}
static UINT BlockBytes(UINT f) {   // 0 = formato nao comprimido (fica fora do reaproveitamento)
    if ((f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC1_UNORM_SRGB) || (f >= DXGI_FORMAT_BC4_TYPELESS && f <= DXGI_FORMAT_BC4_SNORM)) return 8;
    if ((f >= DXGI_FORMAT_BC2_TYPELESS && f <= DXGI_FORMAT_BC3_UNORM_SRGB) || (f >= DXGI_FORMAT_BC5_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB)) return 16;
    return 0;
}
static void SubSize(const TexKey& k, UINT s, size_t& row, UINT& rows) { const UINT m = s % k.mips; row = size_t((std::max(1u, k.w >> m) + 3) / 4) * BlockBytes(k.fmt); rows = (std::max(1u, k.h >> m) + 3) / 4; }
static bool SigOk(const TexKey& k, const D3D11_SUBRESOURCE_DATA* b) {
    if (!g_cfg.texReuse || g_texReuseOff || !b || !BlockBytes(k.fmt) || !HasAes()) return false;
    for (UINT s = 0; s < k.mips * k.arr; s++) { size_t row; UINT rows; SubSize(k, s, row, rows); if (!b[s].pSysMem || b[s].SysMemPitch != row) return false; }
    return true;
}
static uint64_t SigSample(const TexKey& k, const D3D11_SUBRESOURCE_DATA* b) {   // amostra barata: so evita calcular o hash completo a toa
    uint64_t h = 1469598103934665603ull; size_t row; UINT rows; SubSize(k, 0, row, rows); const size_t n = row * rows; auto* p = (const uint8_t*)b[0].pSysMem;
    for (int i = 0; i < 32; i++) { uint64_t v; memcpy(&v, p + (n - 8) / 31 * i, 8); h = (h ^ v) * 1099511628211ull; h ^= h >> 29; }
    return h | 1;
}
static TexSig SigFull(const TexKey& k, const D3D11_SUBRESOURCE_DATA* b, uint64_t samp) {
    ContentHash h; for (UINT s = 0; s < k.mips * k.arr; s++) { size_t row; UINT rows; SubSize(k, s, row, rows); h.add((const uint8_t*)b[s].pSysMem, row * rows); }
    TexSig r = h.done(); r.samp = samp; return r;
}
struct VerItem { ID3D11Texture2D* t; TexKey k; TexSig s; };
static std::vector<VerItem> g_ver;   // so na thread de render
// confere uma textura reaproveitada por vez: le de volta da placa e refaz o hash
static void VerifyStep(ID3D11DeviceContext* ctx) {
    static ID3D11Texture2D* rb = nullptr; static VerItem cur{}; static uint64_t at = 0; const uint64_t f = g_frameNo.load();
    if (rb) {
        if (f - at < 8) return;
        ContentHash h; std::vector<uint8_t> tmp;
        for (UINT s = 0; s < cur.k.mips * cur.k.arr; s++) {
            D3D11_MAPPED_SUBRESOURCE m{}; HRESULT hr = ctx->Map(rb, s, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
            if (FAILED(hr)) { if (s == 0 && f - at < 120) return; rb->Release(); rb = nullptr; return; }
            size_t row; UINT rows; SubSize(cur.k, s, row, rows); tmp.resize(row * rows);
            for (UINT r = 0; r < rows; r++) memcpy(tmp.data() + r * row, (uint8_t*)m.pData + size_t(r) * m.RowPitch, row);
            ctx->Unmap(rb, s); h.add(tmp.data(), tmp.size());
        }
        rb->Release(); rb = nullptr;
        if (h.done().same(cur.s)) s_reuOk++;
        else { s_reuBad++; g_texReuseOff = true; Log("ERRO: textura reaproveitada com conteudo diferente (%ux%u fmt %u) -> reaproveitamento desligado", cur.k.w, cur.k.h, cur.k.fmt); LogFlush(); }
        return;
    }
    if (g_ver.empty()) return;
    cur = g_ver.back(); g_ver.pop_back();
    AcquireSRWLockShared(&g_texLock); auto it = g_texSig.find(cur.t); const bool still = it != g_texSig.end() && it->second.same(cur.s); if (still) cur.t->AddRef(); ReleaseSRWLockShared(&g_texLock);
    ID3D11Device* dv = nullptr; ctx->GetDevice(&dv);
    if (still && dv) {
        D3D11_TEXTURE2D_DESC td{}; td.Width = cur.k.w; td.Height = cur.k.h; td.MipLevels = cur.k.mips; td.ArraySize = cur.k.arr; td.Format = (DXGI_FORMAT)cur.k.fmt; td.SampleDesc = { 1, 0 }; td.Usage = D3D11_USAGE_STAGING; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (SUCCEEDED(dv->CreateTexture2D(&td, nullptr, &rb)) && rb) { ctx->CopyResource(rb, cur.t); at = f; } else rb = nullptr;
    }
    if (dv) dv->Release(); if (still) cur.t->Release();
}
static std::atomic<uint64_t> s_texHits{0}, s_texMiss{0}, s_texData{0}, s_texNoData{0};
struct TexHist { TexKey k; bool data; uint64_t n; };
static TexHist g_texHist[10]; static int g_texHistN = 0;
static uint64_t TexBytes(const TexKey& k) {
    UINT bpp = 32; DXGI_FORMAT f = (DXGI_FORMAT)k.fmt;
    if ((f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC1_UNORM_SRGB) || (f >= DXGI_FORMAT_BC4_TYPELESS && f <= DXGI_FORMAT_BC4_SNORM)) bpp = 4;
    else if ((f >= DXGI_FORMAT_BC2_TYPELESS && f <= DXGI_FORMAT_BC3_UNORM_SRGB) || (f >= DXGI_FORMAT_BC5_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB)) bpp = 8;
    else if (f >= DXGI_FORMAT_R32G32B32A32_TYPELESS && f <= DXGI_FORMAT_R32G32B32A32_SINT) bpp = 128;
    else if (f >= DXGI_FORMAT_R16G16B16A16_TYPELESS && f <= DXGI_FORMAT_R32G32_SINT) bpp = 64;
    else if (f >= DXGI_FORMAT_R8G8_TYPELESS && f <= DXGI_FORMAT_R16_SINT) bpp = 16;
    else if (f >= DXGI_FORMAT_R8_TYPELESS && f <= DXGI_FORMAT_A8_UNORM) bpp = 8;
    return uint64_t(k.w) * k.h * k.arr * bpp / 8 * 4 / 3 + 4096;
}
static void TexSweep() {
    if (!g_cfg.texturePool) return;
    uint64_t f = g_frameNo.load();
    std::vector<ID3D11Texture2D*> evict;
    AcquireSRWLockExclusive(&g_texLock);
    size_t budget = std::min<size_t>(g_texUsed.size(), 4096);
    for (size_t k = 0; k < budget && !g_texUsed.empty(); k++) {
        if (g_texCursor >= g_texUsed.size()) g_texCursor = 0;
        auto e = g_texUsed[g_texCursor];
        ULONG rc = e.first->AddRef(); e.first->Release();
        if (rc == 2) {
            g_texUsed[g_texCursor] = g_texUsed.back(); g_texUsed.pop_back();
            PoolFree pf{ (ID3D11Buffer*)e.first, f }; if (auto si = g_texSig.find(e.first); si != g_texSig.end()) { pf.sig = si->second; g_texSig.erase(si); }
            g_texFree[e.second].push_back(pf);
            g_texFreeBytes += TexBytes(e.second);
        } else g_texCursor++;
    }
    uint64_t cap = uint64_t(g_cfg.texturePoolMaxMB) << 20;
    if (g_texFreeBytes > cap) {
        for (auto& kv : g_texFree) {
            auto& v = kv.second;
            while (!v.empty() && g_texFreeBytes > cap * 3 / 4) { evict.push_back((ID3D11Texture2D*)v.front().b); v.erase(v.begin()); g_texFreeBytes -= TexBytes(kv.first); }
            if (g_texFreeBytes <= cap * 3 / 4) break;
        }
    }
    ReleaseSRWLockExclusive(&g_texLock);
    for (auto* t : evict) t->Release();
}
static std::string TexHistTake(bool describe) {
    std::string out; char b[200];
    AcquireSRWLockExclusive(&g_texLock);
    if (describe) for (int i = 0; i < g_texHistN; i++) { auto& h = g_texHist[i];
        sprintf_s(b, "%s%ux%u fmt=%u mips=%u arr=%u usage=%u bind=0x%X misc=0x%X %s: %llux", out.empty() ? "" : "; ", h.k.w, h.k.h, h.k.fmt, h.k.mips, h.k.arr, h.k.usage, h.k.bind, h.k.misc, h.data ? "com dados" : "sem dados", h.n); out += b; }
    g_texHistN = 0;
    ReleaseSRWLockExclusive(&g_texLock);
    return out;
}
// Envio dos dados de uma textura reaproveitada. UpdateSubresource faz o driver criar memoria temporaria
// (CreateAllocation) a cada chamada; usamos texturas STAGING persistentes (uma por formato/tamanho,
// reaproveitadas depois de alguns frames) + CopyResource, que nao aloca nada depois do aquecimento.
struct StgEntry { ID3D11Texture2D* t; uint64_t frame; };
static std::unordered_map<TexKey, std::vector<StgEntry>, TexKeyHash> g_stgTex;   // so na thread de render
static uint64_t g_stgBytes = 0;
static std::atomic<uint64_t> s_stgUploads{0}, s_stgNew{0}, s_stgFallback{0};
static bool IsBlockFmt(DXGI_FORMAT f) {
    return (f >= DXGI_FORMAT_BC1_TYPELESS && f <= DXGI_FORMAT_BC5_SNORM) || (f >= DXGI_FORMAT_BC6H_TYPELESS && f <= DXGI_FORMAT_BC7_UNORM_SRGB);
}
// copia de memoria em paralelo para blocos grandes (so velocidade: os bytes copiados sao os mesmos)
template <class F> static void ParallelFor(UINT n, F&& fn) {
    struct Job { F* fn; UINT i; };
    std::vector<Job> jobs; jobs.reserve(n);
    std::vector<PTP_WORK> works; works.reserve(n);
    for (UINT i = 1; i < n; i++) jobs.push_back({ &fn, i });
    for (auto& j : jobs) {
        PTP_WORK w = CreateThreadpoolWork([](PTP_CALLBACK_INSTANCE, PVOID ctx, PTP_WORK) { auto* jb = (Job*)ctx; (*jb->fn)(jb->i); }, &j, nullptr);
        if (w) { SubmitThreadpoolWork(w); works.push_back(w); } else fn(j.i);
    }
    fn(0);
    for (auto w : works) { WaitForThreadpoolWorkCallbacks(w, FALSE); CloseThreadpoolWork(w); }
}
static UINT CopyParts() { static UINT n = [] { SYSTEM_INFO si; GetSystemInfo(&si); return std::clamp<UINT>(si.dwNumberOfProcessors - 2, 2, (UINT)g_cfg.copyThreads); }(); return n; }
static void FastCopy(uint8_t* d, const uint8_t* s, size_t n) {
    if (n >= (512u << 10) && g_cfg.parallelCopy) {
        const UINT parts = CopyParts(); size_t per = ((n / parts) + 63) & ~size_t(63);
        ParallelFor(parts, [&](UINT p) { size_t o = size_t(p) * per; if (o < n) memcpy(d + o, s + o, std::min(per, n - o)); });
    } else memcpy(d, s, n);
}
static std::atomic<uint64_t> s_stgFrUs{0}, s_stgFrCpUs{0}, s_stgFrBytes{0}, s_stgFrN{0};   // por frame (log)
// limite das texturas de envio (memoria do sistema). Padrao 768 MB; com 32 GB de RAM ou mais, 2048 MB
static int StagingCapMB() {
    static int v = [] {
        int mb = g_cfg.stagingTexMaxMB;
        MEMORYSTATUSEX ms{ sizeof(ms) };
        if (mb == 768 && GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys >= (31ull << 30)) mb = 2048;
        return mb;
    }();
    return v;
}
static void WarmBump(const std::string& key);
static std::string TexKeyStr(const TexKey& k);
static bool StagingUploadImpl(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const TexKey& k, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b);
static bool StagingUpload(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const TexKey& k, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b) {
    int64_t t0 = Qpc();
    bool ok = StagingUploadImpl(dev, ctx, dst, k, a, b);
    s_stgFrUs += QpcToUs(Qpc() - t0); s_stgFrN++;
    return ok;
}
static bool StagingUploadImpl(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const TexKey& k, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b) {
    uint64_t f = g_frameNo.load();
    TexKey sk = k; sk.usage = D3D11_USAGE_STAGING; sk.bind = 0; sk.cpu = D3D11_CPU_ACCESS_WRITE; sk.misc = 0;
    ID3D11Texture2D* st = nullptr; StgEntry* slot = nullptr;
    auto& v = g_stgTex[sk];
    for (auto& e : v) if (f - e.frame >= 4) { st = e.t; slot = &e; break; }
    if (!st) {
        uint64_t bytes = TexBytes(sk);
        if (g_stgBytes + bytes > (uint64_t(StagingCapMB()) << 20)) return false;
        D3D11_TEXTURE2D_DESC sd = *a; sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0; sd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; sd.MiscFlags = 0;
        if (FAILED(((CreateTex2D_t)vh_CreateTex2D.Orig(dev))(dev, &sd, nullptr, &st)) || !st) return false;
        v.push_back({ st, f }); slot = &v.back(); g_stgBytes += bytes; s_stgNew++;
        std::string sks = TexKeyStr(sk); sks[0] = 'S'; WarmBump(sks);   // historico: quantas texturas de envio deste tipo foram precisas
    }
    bool block = IsBlockFmt((DXGI_FORMAT)a->Format);
    UINT nsub = a->MipLevels * a->ArraySize;
    if (g_cfg.copyAllMips) {
        // mapeia todas as mips/fatias, copia tudo de uma vez dividido entre varias threads, depois desmapeia.
        // Os bytes copiados sao exatamente os mesmos; muda so a velocidade.
        struct Seg { uint8_t* d; const uint8_t* s; size_t dp, sp, cp; UINT rows; };
        Seg segs[64]; UINT nm = 0; size_t total = 0; UINT failAt = nsub;
        for (UINT s = 0; s < nsub && s < 64; s++) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (FAILED(ctx->Map(st, s, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) { failAt = s; break; }
            UINT mip = s % a->MipLevels, h = std::max(1u, a->Height >> mip), rows = block ? (h + 3) / 4 : h;
            segs[nm++] = { (uint8_t*)m.pData, (const uint8_t*)b[s].pSysMem, m.RowPitch, b[s].SysMemPitch, std::min<size_t>(b[s].SysMemPitch, m.RowPitch), rows };
            if (b[s].pSysMem) total += size_t(rows) * segs[nm - 1].cp;
        }
        if (nm == 0) return false;
        {
            struct CpT { int64_t t = Qpc(); ~CpT() { s_stgFrCpUs += QpcToUs(Qpc() - t); } } cpT;
            s_stgFrBytes += total;
            auto copyRows = [&](const Seg& g, UINT r0, UINT r1) {
                if (!g.s || r0 >= r1) return;
                if (g.sp == g.dp) memcpy(g.d + size_t(r0) * g.dp, g.s + size_t(r0) * g.sp, size_t(r1 - r0 - 1) * g.dp + g.cp);
                else for (UINT r = r0; r < r1; r++) memcpy(g.d + size_t(r) * g.dp, g.s + size_t(r) * g.sp, g.cp);
            };
            const UINT parts = g_cfg.parallelCopy && total >= size_t(g_cfg.copyMinKB) * 1024 ? CopyParts() : 1;
            if (parts <= 1) { for (UINT i = 0; i < nm; i++) copyRows(segs[i], 0, segs[i].rows); }
            else {
                // cada thread copia uma faixa continua de bytes do total (cortada em linhas inteiras)
                const size_t per = (total + parts - 1) / parts;
                ParallelFor(parts, [&](UINT p) {
                    const size_t lo = size_t(p) * per, hi = std::min(total, lo + per); size_t pos = 0;
                    for (UINT i = 0; i < nm && pos < hi; i++) {
                        const Seg& g = segs[i]; if (!g.s || !g.cp) continue;
                        const size_t sz = size_t(g.rows) * g.cp;
                        if (pos + sz > lo) {
                            UINT r0 = lo > pos ? UINT((lo - pos + g.cp - 1) / g.cp) : 0;
                            UINT r1 = UINT(std::min<size_t>(g.rows, (hi - pos + g.cp - 1) / g.cp));
                            copyRows(g, r0, r1);
                        }
                        pos += sz;
                    }
                });
            }
        }
        for (UINT i = 0; i < nm; i++) ctx->Unmap(st, i);
        for (UINT r = nm; r < nsub; r++) if (b[r].pSysMem) ctx->UpdateSubresource(dst, r, nullptr, b[r].pSysMem, b[r].SysMemPitch, b[r].SysMemSlicePitch);
        (void)failAt;
        if (nm < nsub) {   // parte foi por UpdateSubresource direto no destino: copia so as que mapeamos
            for (UINT i = 0; i < nm; i++) ctx->CopySubresourceRegion(dst, i, 0, 0, 0, st, i, nullptr);
        } else ctx->CopyResource(dst, st);
        slot->frame = f; s_stgUploads++;
        return true;
    }
    for (UINT s = 0; s < nsub; s++) {
        D3D11_MAPPED_SUBRESOURCE m{};
        HRESULT hr = ctx->Map(st, s, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (FAILED(hr)) { if (s == 0) return false; for (UINT r = s; r < nsub; r++) if (b[r].pSysMem) ctx->UpdateSubresource(dst, r, nullptr, b[r].pSysMem, b[r].SysMemPitch, b[r].SysMemSlicePitch); break; }
        UINT mip = s % a->MipLevels;
        UINT h = std::max(1u, a->Height >> mip);
        UINT rows = block ? (h + 3) / 4 : h;
        UINT cp = std::min(b[s].SysMemPitch, m.RowPitch);
        auto* src = (const uint8_t*)b[s].pSysMem; auto* out = (uint8_t*)m.pData;
        struct CpT { int64_t t = Qpc(); ~CpT() { s_stgFrCpUs += QpcToUs(Qpc() - t); } } cpT;
        if (src) s_stgFrBytes += size_t(rows) * cp;
        if (src) {
            const size_t sp = b[s].SysMemPitch, dp = m.RowPitch;
            if (sp == dp) { if (rows) FastCopy(out, src, size_t(rows - 1) * dp + cp); }   // um bloco contiguo
            else if (size_t(rows) * cp >= (512u << 10) && g_cfg.parallelCopy) {
                // textura grande: divide as linhas entre varias threads (mesmos bytes, so mais rapido)
                const UINT parts = CopyParts(), per = (rows + parts - 1) / parts;
                ParallelFor(parts, [&](UINT p) { UINT r0 = p * per, r1 = std::min(rows, r0 + per);
                    for (UINT r = r0; r < r1; r++) memcpy(out + size_t(r) * dp, src + size_t(r) * sp, cp); });
            } else for (UINT r = 0; r < rows; r++) memcpy(out + size_t(r) * dp, src + size_t(r) * sp, cp);
        }
        ctx->Unmap(st, s);
    }
    ctx->CopyResource(dst, st);
    slot->frame = f; s_stgUploads++;
    return true;
}
// ---------------------------------------------------------------------------------------
// Pre-aquecimento dos pools: a 1a passagem por uma area trava mais porque o pool ainda esta vazio
// (o driver aloca memoria de video para cada textura/buffer novo). Gravamos em disco quantos recursos
// de cada tipo/tamanho o jogo precisou e, na proxima vez, criamos recursos vazios iguais numa thread
// de fundo logo ao abrir o jogo. A imagem nao muda: sao so recursos vazios esperando no pool.
// ---------------------------------------------------------------------------------------
static SRWLOCK g_warmLock = SRWLOCK_INIT;
static std::map<std::string, uint32_t> g_warmSeen;    // chave -> recursos criados nesta sessao (pool)
static std::map<std::string, uint32_t> g_warmFile;    // chave -> contagem gravada no disco
static bool g_warmDirty = false;
struct WarmItem { bool tex; PoolKey bk; TexKey tk; ID3D11Resource* r; bool stg = false; };
static std::vector<WarmItem> g_warmPending;            // criados na thread de fundo, entram no pool na thread de render
static std::atomic<uint64_t> s_warmMade{0}, s_warmBytes{0};
static std::wstring WarmPath() { wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); std::wstring s(p); s = s.substr(0, s.find_last_of(L"\\/") + 1); return s + L"NiohStutterFix_pool.txt"; }
static std::string BufKeyStr(const PoolKey& k) { char b[128]; sprintf_s(b, "B %u %u %u %u %u %u", k.bytes, k.bind, k.misc, k.stride, k.usage, k.cpu); return b; }
static std::string TexKeyStr(const TexKey& k) { char b[160]; sprintf_s(b, "T %u %u %u %u %u %u %u %u %u %u %u", k.w, k.h, k.mips, k.arr, k.fmt, k.sc, k.sq, k.usage, k.bind, k.cpu, k.misc); return b; }
static void WarmLoad();
static INIT_ONCE g_warmLoadOnce = INIT_ONCE_STATIC_INIT;
static void WarmEnsureLoaded() { InitOnceExecuteOnce(&g_warmLoadOnce, [](PINIT_ONCE, PVOID, PVOID*) -> BOOL { WarmLoad(); return TRUE; }, nullptr, nullptr); }
static std::map<std::string, uint32_t> g_warmMadeK;
static std::map<std::string, uint32_t> g_texMissK;   // faltas do pool de texturas por tipo (so com log)  // chave -> recursos pre-criados nesta sessao
static void WarmBump(const std::string& key) {
    if (!g_cfg.poolWarm) return;
    WarmEnsureLoaded();
    AcquireSRWLockExclusive(&g_warmLock);
    // o jogo precisou de mais um recurso que o pool nao tinha: a demanda real e o pre-criado + as faltas
    uint32_t miss = ++g_warmSeen[key];
    auto mk = g_warmMadeK.find(key); uint32_t made = mk == g_warmMadeK.end() ? 0 : mk->second;
    uint32_t n = miss + made;
    auto it = g_warmFile.find(key);
    if (it == g_warmFile.end() || n > it->second) { g_warmFile[key] = n; g_warmDirty = true; }
    ReleaseSRWLockExclusive(&g_warmLock);
}static void WarmRecordBuf(const PoolKey& k) { WarmBump(BufKeyStr(k)); }
static void WarmRecordTex(const TexKey& k) { WarmBump(TexKeyStr(k)); }
static void WarmLoad() {
    AcquireSRWLockExclusive(&g_warmLock);
    struct U { ~U() { ReleaseSRWLockExclusive(&g_warmLock); } } u;
    FILE* fp = nullptr; if (_wfopen_s(&fp, WarmPath().c_str(), L"r") || !fp) return;
    char line[256];
    while (fgets(line, sizeof(line), fp)) {
        char* tab = strrchr(line, '|'); if (!tab) continue;
        *tab = 0; uint32_t n = (uint32_t)strtoul(tab + 1, nullptr, 10);
        if (n) { uint32_t& v = g_warmFile[line]; v = std::max(v, std::min<uint32_t>(n, 4096)); }
    }
    fclose(fp);
}
static DWORD WINAPI WarmSaveThread(LPVOID p) {
    auto* data = (std::vector<std::pair<std::string, uint32_t>>*)p;
    std::wstring path = WarmPath(), tmp = path + L".tmp";
    FILE* fp = nullptr;
    if (!_wfopen_s(&fp, tmp.c_str(), L"w") && fp) {
        for (auto& e : *data) fprintf(fp, "%s|%u\n", e.first.c_str(), e.second);
        fclose(fp); MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    delete data; return 0;
}
static void WarmSaveAsync() {
    auto* data = new std::vector<std::pair<std::string, uint32_t>>();
    AcquireSRWLockExclusive(&g_warmLock);
    if (!g_warmDirty) { ReleaseSRWLockExclusive(&g_warmLock); delete data; return; }
    g_warmDirty = false; data->assign(g_warmFile.begin(), g_warmFile.end());
    ReleaseSRWLockExclusive(&g_warmLock);
    HANDLE h = CreateThread(nullptr, 0, WarmSaveThread, data, 0, nullptr); if (h) CloseHandle(h); else delete data;
}
static DWORD WINAPI WarmThread(LPVOID dv) {
    auto* d = (ID3D11Device*)dv;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    std::vector<std::pair<std::string, uint32_t>> todo;
    AcquireSRWLockShared(&g_warmLock);
    for (auto& e : g_warmFile) { auto it = g_warmSeen.find(e.first); uint32_t have = it == g_warmSeen.end() ? 0 : it->second; uint32_t want = (uint32_t)(e.second * g_cfg.warmScale + 0.5); if (want > have) todo.push_back({ e.first, want - have }); }
    ReleaseSRWLockShared(&g_warmLock);
    uint64_t bufCap = (uint64_t(g_cfg.bufferPoolMaxMB) << 20) * 7 / 10, texCap = (uint64_t(g_cfg.texturePoolMaxMB) << 20) * 7 / 10;
    uint64_t limTotal = bufCap + texCap;
    {   // limite pela memoria de video da placa: no maximo 1/10 dela no pre-aquecimento (placas de 8 GB: ~800 MB)
        IDXGIDevice* xd = nullptr; IDXGIAdapter* ad = nullptr; DXGI_ADAPTER_DESC ds{};
        if (SUCCEEDED(d->QueryInterface(__uuidof(IDXGIDevice), (void**)&xd)) && xd) {
            if (SUCCEEDED(xd->GetAdapter(&ad)) && ad) { if (SUCCEEDED(ad->GetDesc(&ds)) && ds.DedicatedVideoMemory) {
                // pools maiores em placas com muita memoria (1/8 da VRAM para cada pool; 32 GB -> 4 GB)
                const bool bigVram = ds.DedicatedVideoMemory >= (24ull << 30);   // 24 GB ou mais: pools e pre-aquecimento maiores
                int autoMB = int(uint64_t(ds.DedicatedVideoMemory) / (bigVram ? 5 : 8) >> 20);
                if (g_cfg.poolAuto && autoMB > g_cfg.bufferPoolMaxMB) g_cfg.bufferPoolMaxMB = autoMB;
                const int autoTexMB = bigVram ? int(uint64_t(ds.DedicatedVideoMemory) / 4 >> 20) : autoMB;   // texturas sao a maior parte do historico
                if (g_cfg.poolAuto && autoTexMB > g_cfg.texturePoolMaxMB) g_cfg.texturePoolMaxMB = autoTexMB;
                bufCap = (uint64_t(g_cfg.bufferPoolMaxMB) << 20) * 7 / 10; texCap = (uint64_t(g_cfg.texturePoolMaxMB) << 20) * (bigVram ? 10 : 7) / 10;   // 24 GB+: o pool de texturas inteiro pode ser pre-aquecido
                limTotal = uint64_t(ds.DedicatedVideoMemory) / (bigVram ? 3 : 6);   // pre-aquecimento: no maximo 1/6 da VRAM (1/3 com 24 GB ou mais)
                // o limite total e dividido pela demanda real: o que os buffers nao usam fica para as texturas
                Log("Pre-aquecimento: placa com %.1f GB de memoria de video, pools de %d/%d MB, limite %.0f MB", ds.DedicatedVideoMemory / 1073741824.0, g_cfg.bufferPoolMaxMB, g_cfg.texturePoolMaxMB, limTotal / 1048576.0);
            } ad->Release(); }
            xd->Release();
        }
    }
    uint64_t bufB = 0, texB = 0; int64_t t0 = Qpc();
    // em rodadas proporcionais: a cada rodada todo tipo sobe a mesma fracao do que precisa (1/25 do alvo),
    // assim o historico inteiro (1x) e coberto antes de qualquer tipo ganhar a sobra do WarmScale.
    // (rodadas fixas de 8 por tipo gastavam o limite com tipos raros e os comuns ficavam com ~90)
    // texturas STAGING de envio (memoria do sistema, nao da placa): criadas antes, na quantidade do historico (1x),
    // para o envio de texturas novas nao precisar alocar no meio do jogo
    uint64_t stgB = 0; uint32_t stgN = 0;
    {
        const uint64_t stgCap = uint64_t(StagingCapMB()) << 20;
        for (auto& e : todo) {
            if (e.first[0] != 'S') continue;
            TexKey k{}; if (sscanf_s(e.first.c_str() + 2, "%u %u %u %u %u %u %u %u %u %u %u", &k.w, &k.h, &k.mips, &k.arr, &k.fmt, &k.sc, &k.sq, &k.usage, &k.bind, &k.cpu, &k.misc) != 11) { e.second = 0; continue; }
            const uint64_t tb = TexBytes(k);
            uint32_t n = std::max<uint32_t>(1, (uint32_t)(e.second / std::max(1.0, (double)g_cfg.warmScale) + 0.5));
            for (uint32_t i = 0; i < n && stgB + tb <= stgCap * 9 / 10; i++) {
                D3D11_TEXTURE2D_DESC td{}; td.Width = k.w; td.Height = k.h; td.MipLevels = k.mips; td.ArraySize = k.arr; td.Format = (DXGI_FORMAT)k.fmt;
                td.SampleDesc = { 1, 0 }; td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; td.MiscFlags = 0;
                ID3D11Texture2D* t = nullptr;
                if (FAILED(((CreateTex2D_t)vh_CreateTex2D.Orig(d))(d, &td, nullptr, &t)) || !t) break;
                stgB += tb; stgN++;
                AcquireSRWLockExclusive(&g_warmLock); WarmItem w{ true, {}, k, t }; w.stg = true; g_warmPending.push_back(w); g_warmMadeK[e.first]++; ReleaseSRWLockExclusive(&g_warmLock);
            }
            e.second = 0;
        }
    }
    uint64_t geoB = 0; uint32_t geoN = 0;
    if (g_cfg.stagingReuseKB) {   // geometria (memoria do sistema): na quantidade do historico (1x)
        const uint64_t geoCap = std::min((uint64_t(StagingCapMB()) << 20) / 2, uint64_t(g_cfg.geoMaxMB) << 20); std::set<UINT> geoSeen;
        for (int pass = 0; pass < 4; pass++) for (auto& e : todo) {   // primeiro os blocos grandes, que sao os que mais travam
            PoolKey k{}; if (e.first[0] != 'B' || sscanf_s(e.first.c_str() + 2, "%u %u %u %u %u %u", &k.bytes, &k.bind, &k.misc, &k.stride, &k.usage, &k.cpu) != 6) continue;
            if (k.bytes < (UINT)g_cfg.stagingReuseKB * 1024u) continue;
            // o buffer final (DEFAULT) tem exatamente o tamanho do de envio: serve de historico para os blocos grandes
            const bool dst = k.usage == (UINT)D3D11_USAGE_DEFAULT && k.misc == 0 && (k.bind == D3D11_BIND_VERTEX_BUFFER || k.bind == D3D11_BIND_INDEX_BUFFER) && k.bytes > (8u << 20);
            if (k.usage != 100u && !dst) continue;
            if ((k.bytes > (8u << 20) ? 0 : k.bytes <= (256u << 10) ? 1 : k.bytes <= (1u << 20) ? 2 : 3) != pass) continue;   // depois dos grandes, os menores: cobre mais buffers com menos memoria
            if (!geoSeen.insert(k.bytes).second) { if (!dst) e.second = 0; continue; }
            const uint32_t n = dst ? 1u : std::max<uint32_t>(1, (uint32_t)(e.second / std::max(1.0, (double)g_cfg.warmScale) + 0.5)); if (!dst) e.second = 0;
            for (uint32_t i = 0; i < n && geoB + k.bytes <= geoCap; i++) {
                D3D11_BUFFER_DESC bd{}; bd.ByteWidth = k.bytes; bd.Usage = D3D11_USAGE_STAGING; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE; ID3D11Buffer* b = nullptr;
                if (FAILED(((CreateBuffer_t)vh_CreateBuffer.Orig(d))(d, &bd, nullptr, &b)) || !b) break;
                geoB += k.bytes; geoN++;
                AcquireSRWLockExclusive(&g_warmLock); g_warmPending.push_back({ false, PoolKey{ k.bytes, 0, 0, 0, 3u, (UINT)D3D11_CPU_ACCESS_WRITE }, {}, b }); if (!dst) g_warmMadeK[e.first]++; ReleaseSRWLockExclusive(&g_warmLock);
            }
        }
        Log("Geometria: %u buffers de envio criados (%.0f MB)", geoN, geoB / 1048576.0);
    }
    std::vector<uint32_t> want0(todo.size()); for (size_t i = 0; i < todo.size(); i++) want0[i] = todo[i].second;
    const uint32_t kRounds = 25;
    for (uint32_t round = 1; round <= kRounds; round++) { bool any = false;
    for (size_t ei = 0; ei < todo.size(); ei++) { auto& e = todo[ei];
        if (!e.second) continue;
        const uint32_t target = (uint32_t)((uint64_t(want0[ei]) * round + kRounds - 1) / kRounds);
        const uint32_t done = want0[ei] - e.second;
        if (target <= done) continue;
        const uint32_t take = std::min<uint32_t>(e.second, target - done); e.second -= take; any = true;
        const char* s = e.first.c_str();
        if (s[0] == 'B') {
            PoolKey k{}; if (sscanf_s(s + 2, "%u %u %u %u %u %u", &k.bytes, &k.bind, &k.misc, &k.stride, &k.usage, &k.cpu) != 6) continue;
            for (uint32_t i = 0; i < take; i++) {
                if (bufB + k.bytes > bufCap || bufB + texB + k.bytes > limTotal) break;
                D3D11_BUFFER_DESC bd{}; bd.ByteWidth = k.bytes; bd.BindFlags = k.bind; bd.MiscFlags = k.misc; bd.StructureByteStride = k.stride; bd.CPUAccessFlags = k.cpu;
                bd.Usage = k.usage == 100u ? D3D11_USAGE_DYNAMIC : (D3D11_USAGE)k.usage;
                ID3D11Buffer* b = nullptr;
                if (FAILED(((CreateBuffer_t)vh_CreateBuffer.Orig(d))(d, &bd, nullptr, &b)) || !b) break;
                if (k.usage == 100u) { UINT zero = 0; b->SetPrivateData(kConvTag, sizeof(zero), &zero); vh_BufGetDesc.Patch(b, 10, (void*)&h_BufGetDesc); }
                bufB += k.bytes; s_warmMade++; s_warmBytes += k.bytes;
                AcquireSRWLockExclusive(&g_warmLock); g_warmPending.push_back({ false, k, {}, b }); g_warmMadeK[e.first]++; ReleaseSRWLockExclusive(&g_warmLock);
            }
        } else if (s[0] == 'T') {
            TexKey k{}; if (sscanf_s(s + 2, "%u %u %u %u %u %u %u %u %u %u %u", &k.w, &k.h, &k.mips, &k.arr, &k.fmt, &k.sc, &k.sq, &k.usage, &k.bind, &k.cpu, &k.misc) != 11) continue;
            uint64_t tb = TexBytes(k);
            for (uint32_t i = 0; i < take; i++) {
                if (texB + tb > texCap || bufB + texB + tb > limTotal) break;
                D3D11_TEXTURE2D_DESC td{}; td.Width = k.w; td.Height = k.h; td.MipLevels = k.mips; td.ArraySize = k.arr; td.Format = (DXGI_FORMAT)k.fmt;
                td.SampleDesc = { k.sc, k.sq }; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = k.bind; td.CPUAccessFlags = k.cpu; td.MiscFlags = k.misc;
                ID3D11Texture2D* t = nullptr;
                if (FAILED(((CreateTex2D_t)vh_CreateTex2D.Orig(d))(d, &td, nullptr, &t)) || !t) break;
                texB += tb; s_warmMade++; s_warmBytes += tb;
                AcquireSRWLockExclusive(&g_warmLock); g_warmPending.push_back({ true, {}, k, t }); g_warmMadeK[e.first]++; ReleaseSRWLockExclusive(&g_warmLock);
            }
        }
    }
    if ((bufB + 65536 > bufCap && texB + 65536 > texCap) || bufB + texB + 65536 > limTotal) break;
    }
    Log("Pre-aquecimento: %llu recursos vazios criados (%.0f MB buffers, %.0f MB texturas) + %u texturas de envio (%.0f MB, limite %d MB) em %.1fs", (unsigned long long)s_warmMade.load(), bufB / 1048576.0, texB / 1048576.0, stgN, stgB / 1048576.0, StagingCapMB(), QpcToUs(Qpc() - t0) / 1e6);
    LogFlush();
    return 0;
}
// thread de render, 1x por frame: os recursos pre-criados entram no pool (os DYNAMIC recebem um Map
// de aquecimento antes, enquanto ninguem os usa, para o driver ja alocar a memoria agora)
// Escreve zeros na memoria de envio ainda vazia, aos poucos, antes de o jogo precisar dela: o primeiro uso e 2 a 3 vezes mais lento.
// So entra no pool depois de preparada; o jogo sempre grava os dados dele por cima.
static std::vector<WarmItem> g_prep;   // so na thread de render
static void PrepStep(ID3D11DeviceContext* ctx) {
    if (g_prep.empty() || !ctx) return;
    const bool calm = g_frameNo < 900 || nioh1fix::runtime::IsThirtyFpsProfile(); uint64_t left = calm ? (8ull << 20) : (1ull << 20);
    while (!g_prep.empty() && left) {
        WarmItem w = g_prep.back(); g_prep.pop_back(); uint64_t sz = 0;
        const UINT subs = w.stg ? w.tk.mips * w.tk.arr : 1; const bool block = w.stg && IsBlockFmt((DXGI_FORMAT)w.tk.fmt);
        for (UINT s = 0; s < subs; s++) {
            D3D11_MAPPED_SUBRESOURCE m{}; if (FAILED(ctx->Map(w.r, s, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) continue;
            size_t n = w.bk.bytes; if (w.stg) { const UINT h = std::max(1u, w.tk.h >> (s % w.tk.mips)); n = size_t(m.RowPitch) * (block ? (h + 3) / 4 : h); }
            memset(m.pData, 0, n); sz += n;
            if (w.stg) ctx->Unmap(w.r, s); else { PremapAdd(w.r, m); s_premapMade++; }   // geometria fica mapeada, pronta para o jogo
        }
        s_prepB += sz; left -= std::min(left, std::max<uint64_t>(sz, 4096));
        if (w.stg) { g_stgTex[w.tk].push_back({ (ID3D11Texture2D*)w.r, 0 }); g_stgBytes += TexBytes(w.tk); }
        else { AcquireSRWLockExclusive(&g_poolLock); g_poolFree[w.bk].push_back({ (ID3D11Buffer*)w.r, 0, PremapHas(w.r) }); g_poolFreeBytes += w.bk.bytes; ReleaseSRWLockExclusive(&g_poolLock); }
    }
    static bool said = false; if (g_prep.empty() && !said) { said = true; Log("Memoria de envio preparada: %.0f MB", s_prepB.load() / 1048576.0); }
}
// ResidentTouch: o pool pre-cria texturas e buffers que a placa nunca usou. O driver so prepara a memoria deles na 1a vez
// que um comando os usa, e isso acontecia no meio do jogo (Present preso ~16 ms na 1a passagem da escada). Aqui cada recurso
// e LIDO uma vez pela placa (copia de um pedacinho dele para um rascunho nosso), ainda na abertura. Nada e escrito nele.
static std::atomic<uint64_t> s_touchN{0}, s_touchUs{0};
static bool IsBcFmt(UINT f) { return (f >= 70 && f <= 84) || (f >= 94 && f <= 99); }
static void ResidentTouch(ID3D11DeviceContext* ctx, const WarmItem& w) {
    if (!g_cfg.residentTouch || !ctx || !w.r) return;
    static std::map<uint64_t, ID3D11Resource*> scratch; static ID3D11Buffer* sb = nullptr;
    const int64_t t0 = Qpc(); ID3D11Device* d = nullptr; ctx->GetDevice(&d); if (!d) return;
    if (w.tex) {
        const TexKey& k = w.tk;
        if ((k.usage != (UINT)D3D11_USAGE_DEFAULT && k.usage != (UINT)D3D11_USAGE_STAGING) || k.sc > 1 || (k.bind & D3D11_BIND_DEPTH_STENCIL) || k.arr == 0) { d->Release(); return; }
        const UINT bw = IsBcFmt(k.fmt) ? 4u : 1u; if (k.w < bw || k.h < bw) { d->Release(); return; }
        const uint64_t key = (uint64_t)k.fmt | ((uint64_t)(k.misc & D3D11_RESOURCE_MISC_TEXTURECUBE) << 32);
        auto& sc = scratch[key];
        if (!sc) { D3D11_TEXTURE2D_DESC td{}; td.Width = bw; td.Height = bw; td.MipLevels = 1; td.ArraySize = 1; td.Format = (DXGI_FORMAT)k.fmt; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
                   ID3D11Texture2D* t = nullptr; if (SUCCEEDED(d->CreateTexture2D(&td, nullptr, &t))) sc = t; }
        if (sc) { D3D11_BOX b{ 0, 0, 0, bw, bw, 1 }; ctx->CopySubresourceRegion(sc, 0, 0, 0, 0, w.r, 0, &b); s_touchN++; }
    } else if ((w.bk.usage == (UINT)D3D11_USAGE_DEFAULT || w.bk.usage == (UINT)D3D11_USAGE_STAGING) && w.bk.misc == 0 && w.bk.bytes >= 16) {
        if (!sb) { D3D11_BUFFER_DESC bd{}; bd.ByteWidth = 256; bd.Usage = D3D11_USAGE_DEFAULT; bd.BindFlags = D3D11_BIND_VERTEX_BUFFER; d->CreateBuffer(&bd, nullptr, &sb); }
        if (sb) { D3D11_BOX b{ 0, 0, 0, 16, 1, 1 }; ctx->CopySubresourceRegion(sb, 0, 0, 0, 0, w.r, 0, &b); s_touchN++; }
    }
    d->Release(); s_touchUs += QpcToUs(Qpc() - t0);
    static uint64_t logged = 0; if (s_touchN - logged >= 2000) { logged = s_touchN; Log("ResidentTouch: %llu recursos lidos pela placa (%.1f ms de CPU)", (unsigned long long)logged, s_touchUs / 1000.0); }
}
static void WarmDrain(ID3D11DeviceContext* ctx) {
    if (!g_cfg.poolWarm) return;
    PrepStep(ctx);    std::vector<WarmItem> take;
    AcquireSRWLockExclusive(&g_warmLock);
    size_t n = std::min<size_t>(g_warmPending.size(), g_frameNo < 900 ? 4096 : 48);   // na abertura/menu entra tudo de uma vez
    take.assign(g_warmPending.end() - n, g_warmPending.end()); g_warmPending.resize(g_warmPending.size() - n);
    ReleaseSRWLockExclusive(&g_warmLock);
    for (auto& w : take) {
        ResidentTouch(ctx, w);
        if (ctx && ((w.stg && g_cfg.warmMemory) || (!w.stg && !w.tex && w.bk.usage == 3u))) { g_prep.push_back(w); continue; }
        if (w.stg) {
            TexKey sk = w.tk; g_stgTex[sk].push_back({ (ID3D11Texture2D*)w.r, 0 }); g_stgBytes += TexBytes(sk);
        } else if (w.tex) {
            AcquireSRWLockExclusive(&g_texLock); g_texFree[w.tk].push_back({ (ID3D11Buffer*)w.r, 0 }); g_texFreeBytes += TexBytes(w.tk); ReleaseSRWLockExclusive(&g_texLock);
        } else {
            if (ctx && (w.bk.usage == 100u || w.bk.usage == (UINT)D3D11_USAGE_DYNAMIC)) {
                D3D11_MAPPED_SUBRESOURCE m{};
                if (SUCCEEDED(ctx->Map(w.r, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) ctx->Unmap(w.r, 0);
            }
            AcquireSRWLockExclusive(&g_poolLock); g_poolFree[w.bk].push_back({ (ID3D11Buffer*)w.r, 0 }); g_poolFreeBytes += w.bk.bytes; ReleaseSRWLockExclusive(&g_poolLock);
        }
    }
    static int64_t lastSave = 0; int64_t now = Qpc();
    if (g_frameNo >= 120 && now - lastSave > g_qpf.QuadPart * 20) { lastSave = now; WarmSaveAsync(); }
}
static void WarmStart(ID3D11Device* d) {
    static bool started = false; if (started || !g_cfg.poolWarm) return; started = true;
    WarmEnsureLoaded();
    Log("Pre-aquecimento: %zu tipos de recurso no historico (%ls)", g_warmFile.size(), WarmPath().c_str());
    if (g_warmFile.empty()) return;
    d->AddRef();
    HANDLE h = CreateThread(nullptr, 0, WarmThread, d, 0, nullptr); if (h) CloseHandle(h);
}
static HRESULT STDMETHODCALLTYPE h_CreateTex2D(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Texture2D** c) {
    HRESULT hr;
    TexKey k{};
    bool pool = false;
    if (a && c) {
        k = { a->Width, a->Height, a->MipLevels, a->ArraySize, (UINT)a->Format, a->SampleDesc.Count, a->SampleDesc.Quality, (UINT)a->Usage, a->BindFlags, a->CPUAccessFlags, a->MiscFlags };
        AcquireSRWLockExclusive(&g_texLock);
        int i = 0; for (; i < g_texHistN; i++) if (g_texHist[i].k == k && g_texHist[i].data == (b != nullptr)) break;
        if (i == g_texHistN && g_texHistN < 10) g_texHist[g_texHistN++] = { k, b != nullptr, 0 };
        if (i < g_texHistN) g_texHist[i].n++;
        ReleaseSRWLockExclusive(&g_texLock);
        if (b) s_texData++; else s_texNoData++;
        // elegivel: DEFAULT/IMMUTABLE, sem acesso de CPU, nao compartilhada, nao RT/DS/UAV, mips explicitos.
        // Com dados iniciais so na thread de render (precisa do contexto imediato para o UpdateSubresource).
        bool kindOk = (a->Usage == D3D11_USAGE_DEFAULT || a->Usage == D3D11_USAGE_IMMUTABLE) && a->CPUAccessFlags == 0 &&
            !(a->BindFlags & (D3D11_BIND_RENDER_TARGET | D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_UNORDERED_ACCESS)) &&
            !(a->MiscFlags & (D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_GENERATE_MIPS)) &&
            a->MipLevels > 0 && a->SampleDesc.Count == 1;
        pool = g_cfg.texturePool && kindOk && (!b || (g_gameCtx && OnRenderThread())) && (b || a->Usage == D3D11_USAGE_DEFAULT);
    }
    if (pool) {
        k.usage = D3D11_USAGE_DEFAULT;   // IMMUTABLE vira DEFAULT para poder receber UpdateSubresource
        uint64_t f = g_frameNo.load(); ID3D11Texture2D* r = nullptr;
        const bool sigOk = SigOk(k, b); TexSig sig{};
        if (sigOk) {
            const int64_t th = Qpc(); sig.samp = SigSample(k, b); bool cand = false;
            AcquireSRWLockShared(&g_texLock);
            if (auto fi = g_texFree.find(k); fi != g_texFree.end()) for (auto& e : fi->second) if (e.sig && e.sig.samp == sig.samp) { cand = true; break; }
            ReleaseSRWLockShared(&g_texLock);
            if (cand) {
                sig = SigFull(k, b, sig.samp);
                AcquireSRWLockExclusive(&g_texLock);
                if (auto fi = g_texFree.find(k); fi != g_texFree.end()) for (size_t i = 0; i < fi->second.size(); i++) if (auto& e = fi->second[i]; e.sig && e.sig.same(sig)) {
                    r = (ID3D11Texture2D*)e.b; fi->second.erase(fi->second.begin() + i); g_texFreeBytes -= TexBytes(k); g_texUsed.push_back({ r, k }); g_texSig[r] = sig; break; }
                ReleaseSRWLockExclusive(&g_texLock);
            }
            s_reuUs += QpcToUs(Qpc() - th);
            if (r) {
                s_reuN++; s_reuB += TexBytes(k) * 3 / 4;
                if (g_cfg.texReuseVerify && g_ver.size() < 600) g_ver.push_back({ r, k, sig });
                r->AddRef(); *c = r; s_texHits++; s_textures++;
                return S_OK;
            }
        }
        AcquireSRWLockExclusive(&g_texLock);
        auto it = g_texFree.find(k);
        if (g_cfg.texReuse && it != g_texFree.end()) {   // sem conteudo igual: primeiro as que nao guardam nada, por ultimo a mais antiga
            auto& v = it->second; size_t best = v.size();
            for (size_t i = v.size(); i-- > 0;) { if (f - v[i].frame < 2) continue; if (!v[i].sig) { best = i; break; } if (best == v.size() || v[i].frame < v[best].frame) best = i; }
            if (best < v.size()) { r = (ID3D11Texture2D*)v[best].b; v.erase(v.begin() + best); g_texFreeBytes -= TexBytes(k); g_texUsed.push_back({ r, k }); }
        } else
        if (it != g_texFree.end()) for (size_t q = 0; q < it->second.size(); q++) {
            const size_t i = g_cfg.warmMemory ? it->second.size() - 1 - q : q;
            if (f - it->second[i].frame >= 2) { r = (ID3D11Texture2D*)it->second[i].b; it->second.erase(it->second.begin() + i); g_texFreeBytes -= TexBytes(k); g_texUsed.push_back({ r, k }); break; }
        }
        ReleaseSRWLockExclusive(&g_texLock);
        if (r) {
            if (b) {
                auto* ctx = (ID3D11DeviceContext*)g_gameCtx;
                if (!(g_cfg.stagingTexMaxMB > 0 && StagingUpload(d, ctx, r, k, a, b))) {
                    s_stgFallback++;
                    for (UINT s = 0; s < a->MipLevels * a->ArraySize; s++)
                        if (b[s].pSysMem) ctx->UpdateSubresource(r, s, nullptr, b[s].pSysMem, b[s].SysMemPitch, b[s].SysMemSlicePitch);
                }
            }
            if (sigOk) { if (!sig) sig = SigFull(k, b, sig.samp); AcquireSRWLockExclusive(&g_texLock); g_texSig[r] = sig; ReleaseSRWLockExclusive(&g_texLock); }
            r->AddRef(); *c = r; s_texHits++; s_textures++;
            return S_OK;
        }
        s_texMiss++;
        if (g_cfg.log) { AcquireSRWLockExclusive(&g_warmLock); g_texMissK[TexKeyStr(k)]++; ReleaseSRWLockExclusive(&g_warmLock); }
        D3D11_TEXTURE2D_DESC nd = *a; nd.Usage = D3D11_USAGE_DEFAULT;
        { CreateTimer t; s_textures++; hr = ((CreateTex2D_t)vh_CreateTex2D.Orig(d))(d, &nd, b, c); }
        if (SUCCEEDED(hr) && *c) {
            (*c)->AddRef();
            AcquireSRWLockExclusive(&g_texLock); g_texUsed.push_back({ *c, k }); if (sigOk) g_texSig[*c] = sig ? sig : SigFull(k, b, sig.samp); ReleaseSRWLockExclusive(&g_texLock);
            WarmRecordTex(k);
            if (g_cfg.hookRelease) HookResource(*c, 1);
        }
        return hr;
    }
    { CreateTimer t; s_textures++; hr = ((CreateTex2D_t)vh_CreateTex2D.Orig(d))(d, a, b, c); }
    if (SUCCEEDED(hr) && c && *c && g_cfg.hookRelease) HookResource(*c, 1);
    return hr;
}
// autoteste: cria texturas com dados aleatorios, solta, recria iguais (tem de reaproveitar e conferir na placa),
// recria com 1 bit diferente (nao pode reaproveitar) e altera uma antes de soltar (tambem nao pode)
static void ReuseTest(ID3D11DeviceContext* ctx) {
    static int step = 0, wait = 0; static std::vector<std::vector<uint8_t>> data; static const UINT fm[4] = { DXGI_FORMAT_BC7_UNORM, DXGI_FORMAT_BC1_UNORM, DXGI_FORMAT_BC3_UNORM, DXGI_FORMAT_BC5_UNORM }; static const UINT sz[4][4] = { {256,256,9,1}, {1024,512,11,1}, {100,60,7,1}, {128,128,8,6} };
    static ID3D11Texture2D* t[4] = {}; static int errs = 0;
    if (step > 7 || wait-- > 0) return;
    ID3D11Device* d = nullptr; ctx->GetDevice(&d); if (!d) return;
    auto make = [&](int i) {
        TexKey k{ sz[i][0], sz[i][1], sz[i][2], sz[i][3], fm[i] }; std::vector<D3D11_SUBRESOURCE_DATA> sd(k.mips * k.arr); size_t off = 0;
        for (UINT s = 0; s < sd.size(); s++) { size_t row; UINT rows; SubSize(k, s, row, rows); if (data[i].size() < off + row * rows) { size_t o = data[i].size(); data[i].resize(off + row * rows); for (; o < data[i].size(); o++) data[i][o] = (uint8_t)(rand() >> 4); } off += row * rows; }
        off = 0; for (UINT s = 0; s < sd.size(); s++) { size_t row; UINT rows; SubSize(k, s, row, rows); sd[s] = { data[i].data() + off, (UINT)row, (UINT)(row * rows) }; off += row * rows; }
        D3D11_TEXTURE2D_DESC td{}; td.Width = k.w; td.Height = k.h; td.MipLevels = k.mips; td.ArraySize = k.arr; td.Format = (DXGI_FORMAT)k.fmt; td.SampleDesc = { 1, 0 }; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const uint64_t before = s_reuN.load(); if (FAILED(h_CreateTex2D(d, &td, sd.data(), &t[i]))) Log("ReuseTest: criar falhou %d", i); return s_reuN.load() > before;
    };
    auto expect = [&](const char* what, bool want) { for (int i = 0; i < 4; i++) { const bool hit = make(i); if (hit != want) errs++; Log("ReuseTest: %s, textura %d: %s%s", what, i, hit ? "reaproveitada" : "enviada", hit == want ? "" : "  <-- ERRADO"); } };
    auto drop = [&] { for (auto*& x : t) if (x) { x->Release(); x = nullptr; } };
    if (step == 0) { data.assign(4, {}); expect("nova", false); }
    else if (step == 1) drop();
    else if (step == 2) expect("igual", true);
    else if (step == 3) { if (!g_ver.empty() && s_reuOk + s_reuBad < 4 && errs < 100) { static int n = 0; if (n++ < 400) { d->Release(); return; } } Log("ReuseTest: conferidas na placa: iguais %llu, diferentes %llu", s_reuOk.load(), s_reuBad.load()); drop(); for (auto& v : data) v[v.size() / 2] ^= 1; }
    else if (step == 4) { expect("1 bit diferente", false);
        for (int i = 0; i < 4; i++) if (t[i]) { std::vector<uint8_t> z(1 << 20, 0x55); size_t row; UINT rows; TexKey k{ sz[i][0], sz[i][1], sz[i][2], sz[i][3], fm[i] }; SubSize(k, 0, row, rows); ctx->UpdateSubresource(t[i], 0, nullptr, z.data(), (UINT)row, (UINT)(row * rows)); } }
    else if (step == 5) drop();
    else if (step == 6) expect("alterada pelo jogo antes", false);
    else { drop(); Log("ReuseTest: FIM, %d erros, conteudo diferente %llu", errs, s_reuBad.load()); LogFlush(); }
    step++; wait = 30; d->Release();
}
typedef HRESULT(STDMETHODCALLTYPE* CreateSRV_t)(ID3D11Device*, ID3D11Resource*, const D3D11_SHADER_RESOURCE_VIEW_DESC*, ID3D11ShaderResourceView**);
static HRESULT STDMETHODCALLTYPE h_CreateSRV(ID3D11Device* d, ID3D11Resource* a, const D3D11_SHADER_RESOURCE_VIEW_DESC* b, ID3D11ShaderResourceView** c) {
    CreateTimer t; s_srvs++;
    return ((CreateSRV_t)vh_CreateSRV.Orig(d))(d, a, b, c);
}
// Qualidade de textura: LOD bias negativo (texturas mais nitidas de longe) e filtro anisotropico 16x
static VtHook vh_CreateSampler;
typedef HRESULT(STDMETHODCALLTYPE* CreateSampler_t)(ID3D11Device*, const D3D11_SAMPLER_DESC*, ID3D11SamplerState**);
static HRESULT STDMETHODCALLTYPE h_CreateSampler(ID3D11Device* d, const D3D11_SAMPLER_DESC* a, ID3D11SamplerState** o) {
    if (a && (g_cfg.lodBias != 0.0f || g_cfg.aniso > 0)) {
        D3D11_SAMPLER_DESC n = *a;
        bool cmp = (n.Filter & 0x80) != 0;   // samplers de comparacao (sombras): nao mexe no filtro
        bool linear = n.Filter == D3D11_FILTER_MIN_MAG_MIP_LINEAR || n.Filter == D3D11_FILTER_ANISOTROPIC;
        if (!cmp && n.MaxLOD > 0.0f) n.MipLODBias = std::clamp(n.MipLODBias + g_cfg.lodBias, -16.0f, 15.99f);
        if (!cmp && linear && g_cfg.aniso > 0) { n.Filter = D3D11_FILTER_ANISOTROPIC; n.MaxAnisotropy = (UINT)g_cfg.aniso; }
        return ((CreateSampler_t)vh_CreateSampler.Orig(d))(d, &n, o);
    }
    return ((CreateSampler_t)vh_CreateSampler.Orig(d))(d, a, o);
}
// diagnostico: procura nomes de variaveis de pos-processamento nos shaders (aberracao cromatica, granulacao...)
static void ShaderScan(int T, const void* code, SIZE_T n) {
    static std::set<std::string> seen; static SRWLOCK lk = SRWLOCK_INIT;
    static const char* kw[] = { "chrom", "aberr", "grain", "fringe", "lens", "noise", "vignet", "distort", "film" };
    auto* p = (const char*)code; SIZE_T i = 0;
    while (i < n) {
        SIZE_T j = i; while (j < n && ((p[j] >= 'a' && p[j] <= 'z') || (p[j] >= 'A' && p[j] <= 'Z') || (p[j] >= '0' && p[j] <= '9') || p[j] == '_')) j++;
        if (j - i >= 4 && j - i < 64) {
            std::string tok(p + i, j - i), low = tok; for (auto& c : low) c = (char)tolower((unsigned char)c);
            for (auto* k : kw) if (low.find(k) != std::string::npos) {
                AcquireSRWLockExclusive(&lk); bool nw = seen.insert(tok).second; size_t cnt = seen.size(); ReleaseSRWLockExclusive(&lk);
                if (nw && cnt <= 200) { const uint8_t* h = (const uint8_t*)code + 4; Log("ShaderScan: '%s' em shader tipo %d hash %02X%02X%02X%02X", tok.c_str(), T, h[0], h[1], h[2], h[3]); }
                break;
            }
        }
        i = j + 1;
    }
}
typedef HRESULT(STDMETHODCALLTYPE* CreateShader_t)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, void**);
template<int T>
static HRESULT STDMETHODCALLTYPE h_CreateShader(ID3D11Device* d, const void* code, SIZE_T n, ID3D11ClassLinkage* cl, void** out) {
    HRESULT hr;
    { CreateTimer t; s_shaders++; hr = ((CreateShader_t)vh_Sh[T].Orig(d))(d, code, n, cl, out); }
    if (SUCCEEDED(hr)) RecordShader((uint8_t)T, code, n);
    if (SUCCEEDED(hr) && g_cfg.shaderScan && n > 20) ShaderScan(T, code, n);
    if (T == 5 && GetCurrentThreadId() != g_warmTid && SUCCEEDED(hr) && out && *out && n > 20 && memcmp((const uint8_t*)code + 4, kMbVelHash, 16) == 0) { g_mbVelCS = *out; Log("MotionBlur: shader de velocidade encontrado"); }
    return hr;
}

static void HookDevice(ID3D11Device* d) {
    AddVtNames(d, "Device", kDevNames, 43, 43);
    vh_CreateBuffer.Patch(d, 3, (void*)&h_CreateBuffer);
    vh_CreateTex2D.Patch(d, 5, (void*)&h_CreateTex2D);
    vh_CreateSRV.Patch(d, 7, (void*)&h_CreateSRV);
    vh_CreateSampler.Patch(d, 23, (void*)&h_CreateSampler);
    vh_Sh[0].Patch(d, kShIdx[0], (void*)&h_CreateShader<0>);
    vh_Sh[1].Patch(d, kShIdx[1], (void*)&h_CreateShader<1>);
    vh_Sh[2].Patch(d, kShIdx[2], (void*)&h_CreateShader<2>);
    vh_Sh[3].Patch(d, kShIdx[3], (void*)&h_CreateShader<3>);
    vh_Sh[4].Patch(d, kShIdx[4], (void*)&h_CreateShader<4>);
    vh_Sh[5].Patch(d, kShIdx[5], (void*)&h_CreateShader<5>);
}

// --- ID3D11DeviceContext (tempo gasto na thread de render) ---
enum CtxOp { OP_MAP, OP_UPDATE, OP_COPYREGION, OP_COPY, OP_GETDATA, OP_MIPS, OP_FLUSH, OP_COUNT };
static const char* kOpName[OP_COUNT] = { "Map", "UpdateSubresource", "CopySubresourceRegion", "CopyResource", "GetData", "GenerateMips", "Flush" };
static std::atomic<uint64_t> s_opUs[OP_COUNT], s_opCnt[OP_COUNT];
static VtHook vh_Op[OP_COUNT];
struct OpTimer {
    int op; int64_t t0; bool rt;
    OpTimer(int o) : op(o), t0(0), rt(OnRenderThread()) { if (rt) t0 = Qpc(); }
    ~OpTimer() { if (rt) { s_opUs[op] += QpcToUs(Qpc() - t0); s_opCnt[op]++; } }
};
typedef HRESULT(STDMETHODCALLTYPE* Map_t)(ID3D11DeviceContext*, ID3D11Resource*, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE*);
// estatistica dos Map lentos (>0.5ms): em buffer novo (<120 frames), buffer antigo, textura
static std::atomic<uint64_t> s_mapSlow[3], s_mapSlowUs[3], s_mapDiscard{0};
// os Map mais demorados do frame (so com Log=1): tamanho, tipo e se o buffer e convertido
struct TopMap { uint32_t us, bytes, type, orig; bool tex; };
static TopMap g_top[6], g_topPrev[6]; static int g_topN = 0, g_topPrevN = 0;   // so na thread de render
static void TopAdd(ID3D11Resource* r, uint64_t us, UINT type, UINT orig) {
    TopMap e{ (uint32_t)us, 0, type, orig, true };
    D3D11_RESOURCE_DIMENSION dim; r->GetType(&dim);
    if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) { D3D11_BUFFER_DESC bd{}; ((ID3D11Buffer*)r)->GetDesc(&bd); e.bytes = bd.ByteWidth; e.tex = false; }
    int i = g_topN < 6 ? g_topN++ : 5; if (i == 5 && g_top[5].us > e.us && g_topN == 6) return;
    for (; i > 0 && g_top[i - 1].us < e.us; i--) g_top[i] = g_top[i - 1];
    g_top[i] = e;
}
static bool PremapUse(ID3D11Resource* r, D3D11_MAPPED_SUBRESOURCE* m);
static Map_t g_mapTramp = nullptr;   // detour inline no proprio Map do d3d11 (a entrada da vtable e reescrita pelo d3d11 a cada frame)
// buffer STAGING convertido em DYNAMIC: Map(WRITE) vira DISCARD no 1o uso e NO_OVERWRITE depois
static void ConvMapAdjust(ID3D11Resource* r, D3D11_MAP& t, UINT& f) {
    if (!(t == D3D11_MAP_WRITE || t == D3D11_MAP_READ_WRITE) || !r || !g_cfg.stagingToDynamic) return;
    UINT cnt = 0, sz = sizeof(cnt);
    if (FAILED(r->GetPrivateData(kConvTag, &sz, &cnt)) || sz != sizeof(cnt)) return;
    D3D11_MAP orig = t;
    t = cnt == 0 ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE;
    f = 0;
    cnt++; r->SetPrivateData(kConvTag, sizeof(cnt), &cnt);
    s_convMaps++;
    static std::atomic<int> nlog{0};
    if (nlog++ < 6) { Log("S2D Map: tipo %d -> %d (chamada %u)", (int)orig, (int)t, cnt); LogFlush(); }
}
static void FreshMapAdjust(ID3D11Resource* r, D3D11_MAP& t) {
    if (t != D3D11_MAP_WRITE_DISCARD || !r || !g_cfg.poolNoOverwrite) return;
    UINT v = 0, sz = sizeof(v);
    if (FAILED(r->GetPrivateData(kFreshTag, &sz, &v)) || sz != sizeof(v) || !v) return;
    r->SetPrivateData(kFreshTag, 0, nullptr);
    t = D3D11_MAP_WRITE_NO_OVERWRITE; s_freshNoOv++;
}
static Map_t g_mapTramp2 = nullptr;   // 2a variante do Map no d3d11 (a vtable alterna entre as duas)
static HRESULT STDMETHODCALLTYPE h_Map2(ID3D11DeviceContext* c, ID3D11Resource* r, UINT s, D3D11_MAP t, UINT f, D3D11_MAPPED_SUBRESOURCE* m) {
    if (g_renderStartPending.load(std::memory_order_relaxed) && OnRenderThread()) { g_renderTickStart = g_lastTickStart.load(); g_renderStartPending = false; }
    if (t == D3D11_MAP_WRITE && s == 0 && m && PremapUse(r, m)) { s_premapUsed++; return S_OK; }
    ConvMapAdjust(r, t, f); FreshMapAdjust(r, t);   // 'c' aqui e outra interface do mesmo objeto: nao chamar metodos nele
    return g_mapTramp2(c, r, s, t, f, m);
}static HRESULT STDMETHODCALLTYPE h_Map(ID3D11DeviceContext* c, ID3D11Resource* r, UINT s, D3D11_MAP t, UINT f, D3D11_MAPPED_SUBRESOURCE* m) {
    const UINT askT = (UINT)t; int64_t t0 = Qpc();
    HRESULT hr;
    if (g_renderStartPending.load(std::memory_order_relaxed) && OnRenderThread()) { g_renderTickStart = g_lastTickStart.load(); g_renderStartPending = false; }
    if (t == D3D11_MAP_WRITE && s == 0 && m && PremapUse(r, m)) { s_premapUsed++; if (OnRenderThread()) s_opCnt[OP_MAP]++; return S_OK; }
    ConvMapAdjust(r, t, f); FreshMapAdjust(r, t);
    { OpTimer x(OP_MAP); hr = (g_mapTramp ? g_mapTramp : (Map_t)vh_Op[OP_MAP].Orig(c))(c, r, s, t, f, m); }
    if (t == D3D11_MAP_WRITE_DISCARD) s_mapDiscard++;
    uint64_t us = QpcToUs(Qpc() - t0);
    if (t == D3D11_MAP_WRITE && us > 1000) s_geoWait++;   // STAGING que a GPU ainda usava: nao deve acontecer
    if (us >= 100 && g_cfg.log && r && OnRenderThread()) TopAdd(r, us, (UINT)t, askT);
    if (us >= 20 && g_cfg.mapStats && r && OnRenderThread()) {
        D3D11_RESOURCE_DIMENSION dim; r->GetType(&dim);
        int cls = 2;
        if (dim == D3D11_RESOURCE_DIMENSION_BUFFER) {
            cls = 1;
            AcquireSRWLockShared(&g_poolLock);
            auto it = g_bufBorn.find(r);
            if (it != g_bufBorn.end() && g_frameNo.load() - it->second < 120) cls = 0;
            ReleaseSRWLockShared(&g_poolLock);
        }
        s_mapSlow[cls]++; s_mapSlowUs[cls] += us;
    }
    return hr;
}
// --- geometria ja mapeada: o jogo faz CopyResource(envio <- final) e so depois Map(envio). Se o envio ja esta mapeado, a placa
// executaria essa copia DEPOIS da escrita do jogo e apagaria os dados (mapa sumindo). Por isso:
//  - final recem-criado e nunca escrito: a copia nao leva nada, e dispensada, e o Map recebe o ponteiro pronto;
//  - final com conteudo: desfaz o mapeamento e segue o caminho original do jogo, com a espera.
static std::atomic<uint64_t> s_geoSkip{0}, s_geoKeep{0}, s_gvOk{0}, s_gvBad{0};
struct GeoVer { ID3D11Buffer* dst; UINT off[4]; uint8_t exp[4][16]; };
static std::vector<GeoVer> g_gv; static std::unordered_map<ID3D11Resource*, const uint8_t*> g_gvPtr;   // so na thread de render
static bool PremapUse(ID3D11Resource* r, D3D11_MAPPED_SUBRESOURCE* m) {
    bool ok = false; if (!PremapTake(r, m, &ok)) return false;
    if (!ok || g_premapOff) { if (g_gameCtx) g_gameCtx->Unmap(r, 0); return false; }   // copia previa nao vista: caminho original
    if (g_cfg.geoVerify && OnRenderThread()) g_gvPtr[r] = (const uint8_t*)m->pData;
    return true;
}
static bool PremapCopyInto(ID3D11Resource* d, ID3D11Resource* s) {   // true = dispensa a copia
    if (!g_cfg.stagingReuseKB || !PremapHas(d)) return false;
    if (g_cfg.geoBreak) { PremapMark(d, true); return false; }
    if (s && !g_premapOff && BufFresh(s)) { PremapMark(d, true); s_geoSkip++; return true; }
    if (PremapTake(d, nullptr) && g_gameCtx) g_gameCtx->Unmap(d, 0);
    s_geoKeep++; return false;
}
static bool SafeRead(uint8_t* o, const uint8_t* p) { __try { memcpy(o, p, 16); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
static void BufWritten(ID3D11Resource* d) { if (g_cfg.stagingReuseKB) { BufFreshSet(d, false); if (!g_gv.empty() && OnRenderThread()) for (size_t i = g_gv.size(); i-- > 0;) if (g_gv[i].dst == d) { g_gv[i].dst->Release(); g_gv[i] = g_gv.back(); g_gv.pop_back(); } } }
static void GeoVerifyAdd(ID3D11Resource* d, UINT x, ID3D11Resource* s, const D3D11_BOX* b) {   // chamado na copia envio -> final, antes de a placa executar
    if (!g_cfg.geoVerify || g_gvPtr.empty() || !OnRenderThread()) return;
    auto it = g_gvPtr.find(s); if (it == g_gvPtr.end()) return;
    const uint8_t* p = it->second; g_gvPtr.erase(it); if (g_gv.size() > 4000) return;
    D3D11_BUFFER_DESC bd{}; ((ID3D11Buffer*)s)->GetDesc(&bd); const UINT l = b ? b->left : 0, r = b ? b->right : bd.ByteWidth; if (r > bd.ByteWidth || r < l + 64) return;
    GeoVer v{ (ID3D11Buffer*)d }; for (int i = 0; i < 4; i++) { const UINT o = (UINT)(uint64_t(r - l - 16) * i / 3) & ~15u; v.off[i] = x + o; if (!SafeRead(v.exp[i], p + l + o)) return; }
    d->AddRef(); g_gv.push_back(v);
}
typedef void(STDMETHODCALLTYPE* Update_t)(ID3D11DeviceContext*, ID3D11Resource*, UINT, const D3D11_BOX*, const void*, UINT, UINT);
static void STDMETHODCALLTYPE h_Update(ID3D11DeviceContext* c, ID3D11Resource* r, UINT s, const D3D11_BOX* b, const void* d, UINT rp, UINT dp) {
    TexDirty(r); BufWritten(r); OpTimer x(OP_UPDATE); ((Update_t)vh_Op[OP_UPDATE].Orig(c))(c, r, s, b, d, rp, dp);
}
typedef void(STDMETHODCALLTYPE* CopyRegion_t)(ID3D11DeviceContext*, ID3D11Resource*, UINT, UINT, UINT, UINT, ID3D11Resource*, UINT, const D3D11_BOX*);
static void STDMETHODCALLTYPE h_CopyRegion(ID3D11DeviceContext* c, ID3D11Resource* d, UINT ds, UINT x_, UINT y, UINT z, ID3D11Resource* s, UINT ss, const D3D11_BOX* b) {
    TexDirty(d); PremapCopyInto(d, nullptr); BufWritten(d); GeoVerifyAdd(d, x_, s, b); OpTimer x(OP_COPYREGION); ((CopyRegion_t)vh_Op[OP_COPYREGION].Orig(c))(c, d, ds, x_, y, z, s, ss, b);
}
typedef void(STDMETHODCALLTYPE* Copy_t)(ID3D11DeviceContext*, ID3D11Resource*, ID3D11Resource*);
static void STDMETHODCALLTYPE h_Copy(ID3D11DeviceContext* c, ID3D11Resource* d, ID3D11Resource* s) {
    if (PremapCopyInto(d, s)) return;
    TexDirty(d); BufWritten(d); GeoVerifyAdd(d, 0, s, nullptr); OpTimer x(OP_COPY); ((Copy_t)vh_Op[OP_COPY].Orig(c))(c, d, s);
}
typedef HRESULT(STDMETHODCALLTYPE* GetData_t)(ID3D11DeviceContext*, ID3D11Asynchronous*, void*, UINT, UINT);
static HRESULT STDMETHODCALLTYPE h_GetData(ID3D11DeviceContext* c, ID3D11Asynchronous* a, void* d, UINT n, UINT f) {
    OpTimer x(OP_GETDATA); return ((GetData_t)vh_Op[OP_GETDATA].Orig(c))(c, a, d, n, f);
}
typedef void(STDMETHODCALLTYPE* Mips_t)(ID3D11DeviceContext*, ID3D11ShaderResourceView*);
static void STDMETHODCALLTYPE h_Mips(ID3D11DeviceContext* c, ID3D11ShaderResourceView* v) {
    OpTimer x(OP_MIPS); ((Mips_t)vh_Op[OP_MIPS].Orig(c))(c, v);
}
typedef void(STDMETHODCALLTYPE* Flush_t)(ID3D11DeviceContext*);
static void STDMETHODCALLTYPE h_Flush(ID3D11DeviceContext* c) {
    OpTimer x(OP_FLUSH); ((Flush_t)vh_Op[OP_FLUSH].Orig(c))(c);
}
// detour inline: so aceita o prologo conhecido (3x mov [rsp+x],reg de 5 bytes = 15 bytes, sem RIP-relativo)
static bool DetourMap(void* target) {
    static const uint8_t kPro[15] = { 0x48,0x89,0x5C,0x24,0x10, 0x48,0x89,0x6C,0x24,0x18, 0x48,0x89,0x74,0x24,0x20 };
    auto* p = (uint8_t*)target;
    if (memcmp(p, kPro, 15) != 0) {
        Log("Map: prologo desconhecido em %p (%02X %02X %02X %02X %02X) -> sem detour", p, p[0], p[1], p[2], p[3], p[4]);
        return false;
    }
    auto* tr = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return false;
    memcpy(tr, p, 15);
    tr[15] = 0xFF; tr[16] = 0x25; *(int32_t*)(tr + 17) = 0; *(uint64_t*)(tr + 21) = (uint64_t)(p + 15);
    FlushInstructionCache(GetCurrentProcess(), tr, 64);
    g_mapTramp = (Map_t)tr;
    uint8_t jmp[15]; jmp[0] = 0xFF; jmp[1] = 0x25; *(int32_t*)(jmp + 2) = 0; *(uint64_t*)(jmp + 6) = (uint64_t)&h_Map; jmp[14] = 0x90;
    DWORD old;
    if (!VirtualProtect(p, 15, PAGE_EXECUTE_READWRITE, &old)) { g_mapTramp = nullptr; return false; }
    memcpy(p, jmp, 15);
    VirtualProtect(p, 15, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 15);
    Log("Map: detour instalado em d3d11+0x%llX", (unsigned long long)(p - (uint8_t*)GetModuleHandleW(L"d3d11.dll")));
    return true;
}

// detour generico: so com prologo conhecido e sem enderecamento relativo nos bytes copiados
static void* DetourExact(uint8_t* p, const uint8_t* pro, size_t len, void* hook, const char* name) {
    if (len < 14 || memcmp(p, pro, len) != 0) { Log("%s: prologo diferente do esperado -> sem detour", name); return nullptr; }
    auto* tr = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tr) return nullptr;
    memcpy(tr, p, len);
    tr[len] = 0xFF; tr[len + 1] = 0x25; *(int32_t*)(tr + len + 2) = 0; *(uint64_t*)(tr + len + 6) = (uint64_t)(p + len);
    FlushInstructionCache(GetCurrentProcess(), tr, 64);
    uint8_t jmp[32]; memset(jmp, 0x90, sizeof(jmp));
    jmp[0] = 0xFF; jmp[1] = 0x25; *(int32_t*)(jmp + 2) = 0; *(uint64_t*)(jmp + 6) = (uint64_t)hook;
    DWORD old;
    if (!VirtualProtect(p, len, PAGE_EXECUTE_READWRITE, &old)) return nullptr;
    memcpy(p, jmp, len);
    VirtualProtect(p, len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, len);
    Log("%s: detour instalado em d3d11+0x%llX", name, (unsigned long long)(p - (uint8_t*)GetModuleHandleW(L"d3d11.dll")));
    return tr;
}
static void DetourMap2() {
    // d3d11+0x171FE0: sub rsp,48h ; lea r10,[rcx-0D8h] ; movsx rax,byte ptr [rdx+0C9h]  (19 bytes)
    static const uint8_t kPro2[19] = { 0x48,0x83,0xEC,0x48, 0x4C,0x8D,0x91,0x28,0xFF,0xFF,0xFF, 0x48,0x0F,0xBE,0x82,0xC9,0x00,0x00,0x00 };
    auto* d = (uint8_t*)GetModuleHandleW(L"d3d11.dll");
    if (!d) return;
    // localiza pelo prologo perto do RVA conhecido (tolerante a outra build do d3d11)
    uint8_t* hit = nullptr;
    if (memcmp(d + 0x171FE0, kPro2, sizeof(kPro2)) == 0) hit = d + 0x171FE0;
    if (!hit) { Log("Map2: variante nao encontrada nesta versao do d3d11"); return; }
    g_mapTramp2 = (Map_t)DetourExact(hit, kPro2, sizeof(kPro2), (void*)&h_Map2, "Map2");
}

// ---------------------------------------------------------------------------------------
// Motion blur: o jogo escala as velocidades por plMotionBlurScale.x (cb3 do CS de velocidade).
// Com MotionBlurScale != 1, trocamos o cb3 por uma copia com x multiplicado.
// Os valores originais sao lidos da GPU sem esperar (copia para STAGING, lida frames depois).
// ---------------------------------------------------------------------------------------
static VtHook vh_Dispatch;
typedef void(STDMETHODCALLTYPE* Dispatch_t)(ID3D11DeviceContext*, UINT, UINT, UINT);
static ID3D11Buffer* g_mbStg = nullptr; static ID3D11Buffer* g_mbCb = nullptr;
static float g_mbOrig[4]; static bool g_mbHave = false; static int g_mbCopyAge = -1;
static void STDMETHODCALLTYPE h_Dispatch(ID3D11DeviceContext* c, UINT x, UINT y, UINT z) {
    auto orig = (Dispatch_t)vh_Dispatch.Orig(c);
    if (!g_mbVelCS || c != g_gameCtx) { orig(c, x, y, z); return; }
    ID3D11ComputeShader* cs = nullptr; c->CSGetShader(&cs, nullptr, nullptr);
    if (cs) cs->Release();
    if ((void*)cs != g_mbVelCS) { orig(c, x, y, z); return; }
    ID3D11Buffer* ob = nullptr; c->CSGetConstantBuffers(3, 1, &ob);
    if (!ob) { orig(c, x, y, z); return; }
    ID3D11Device* dev = nullptr; c->GetDevice(&dev);
    if (dev && !g_mbStg) {
        D3D11_BUFFER_DESC sd{}; sd.ByteWidth = 16; sd.Usage = D3D11_USAGE_STAGING; sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ((CreateBuffer_t)vh_CreateBuffer.Orig(dev))(dev, &sd, nullptr, &g_mbStg);
        D3D11_BUFFER_DESC cd{}; cd.ByteWidth = 16; cd.Usage = D3D11_USAGE_DEFAULT; cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ((CreateBuffer_t)vh_CreateBuffer.Orig(dev))(dev, &cd, nullptr, &g_mbCb);
        D3D11_BUFFER_DESC od{}; ob->GetDesc(&od);
        Log("MotionBlur: cb3 do jogo tem %u bytes, uso %d", od.ByteWidth, (int)od.Usage);
    }
    if (dev) dev->Release();
    // le a copia anterior (sem esperar) e agenda outra a cada ~60 dispatches
    if (g_mbStg) {
        if (g_mbCopyAge >= 0) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(c->Map(g_mbStg, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m)) && m.pData) {
                float v[4]; memcpy(v, m.pData, 16); c->Unmap(g_mbStg, 0);
                if (!g_mbHave || memcmp(v, g_mbOrig, 16)) Log("MotionBlur: parametros do jogo = %.4f %.4f %.4f %.4f", v[0], v[1], v[2], v[3]);
                memcpy(g_mbOrig, v, 16); g_mbHave = true; g_mbCopyAge = -1;
            } else if (++g_mbCopyAge > 240) g_mbCopyAge = -1;
        }
        static int n = 0;
        if (g_mbCopyAge < 0 && (n++ % 60) == 0) { D3D11_BOX b{ 0, 0, 0, 16, 1, 1 }; c->CopySubresourceRegion(g_mbStg, 0, 0, 0, 0, ob, 0, &b); g_mbCopyAge = 0; }
    }
    float sc = g_cfg.mbScale;
    if (g_mbHave && g_mbCb && sc != 1.0f) {
        float v[4]; memcpy(v, g_mbOrig, 16); v[0] *= sc;
        c->UpdateSubresource(g_mbCb, 0, nullptr, v, 0, 0);
        c->CSSetConstantBuffers(3, 1, &g_mbCb);
        orig(c, x, y, z);
        c->CSSetConstantBuffers(3, 1, &ob);
    } else orig(c, x, y, z);
    ob->Release();
}

static void HookContext(ID3D11DeviceContext* c) {    AddVtNames(c, "Context", kCtxNames, 55, 115);
    Log("Context criado: Map na vtable = d3d11+0x%llX", (unsigned long long)((uint8_t*)(*(void***)c)[14] - (uint8_t*)GetModuleHandleW(L"d3d11.dll")));
    // Map: detour instalado no 1o Present (FrameTick), quando a entrada ja esta estavel
    vh_Op[OP_UPDATE].Patch(c, 48, (void*)&h_Update);
    vh_Op[OP_COPYREGION].Patch(c, 46, (void*)&h_CopyRegion);
    vh_Op[OP_COPY].Patch(c, 47, (void*)&h_Copy);
    vh_Op[OP_GETDATA].Patch(c, 29, (void*)&h_GetData);
    vh_Op[OP_MIPS].Patch(c, 54, (void*)&h_Mips);
    vh_Op[OP_FLUSH].Patch(c, 111, (void*)&h_Flush);
    vh_Dispatch.Patch(c, 41, (void*)&h_Dispatch);
}

// ---------------------------------------------------------------------------------------
// Profiler de amostragem da thread de render: a cada ~1 ms congela a thread, le a pilha
// (RtlVirtualUnwind) e, quando um frame vira hitch, mostra onde o tempo foi gasto.
// Nada de lock/alocacao enquanto a thread esta suspensa.
// ---------------------------------------------------------------------------------------
struct ModInfo { uintptr_t base, end; RUNTIME_FUNCTION* pdata; DWORD npdata; char name[48]; };
static ModInfo g_mods[512]; static int g_nmods = 0;

static void RefreshModules() {
    static HMODULE hs[512]; DWORD need = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), hs, sizeof(hs), &need)) return;
    int n = std::min<int>(int(need / sizeof(HMODULE)), 512);
    static ModInfo tmp[512]; int k = 0;
    for (int i = 0; i < n; i++) {
        MODULEINFO mi{};
        if (!K32GetModuleInformation(GetCurrentProcess(), hs[i], &mi, sizeof(mi))) continue;
        ModInfo& m = tmp[k];
        m.base = (uintptr_t)mi.lpBaseOfDll; m.end = m.base + mi.SizeOfImage;
        auto dos = (IMAGE_DOS_HEADER*)m.base; auto nt = (IMAGE_NT_HEADERS*)(m.base + dos->e_lfanew);
        auto& ed = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        m.pdata = ed.VirtualAddress ? (RUNTIME_FUNCTION*)(m.base + ed.VirtualAddress) : nullptr;
        m.npdata = ed.Size / sizeof(RUNTIME_FUNCTION);
        if (!K32GetModuleBaseNameA(GetCurrentProcess(), hs[i], m.name, sizeof(m.name))) strcpy_s(m.name, "?");
        k++;
    }
    std::sort(tmp, tmp + k, [](const ModInfo& a, const ModInfo& b) { return a.base < b.base; });
    memcpy(g_mods, tmp, sizeof(ModInfo) * k); g_nmods = k;
}
static const ModInfo* FindMod(uintptr_t a) {
    int lo = 0, hi = g_nmods - 1;
    while (lo <= hi) { int mid = (lo + hi) / 2; if (a < g_mods[mid].base) hi = mid - 1; else if (a >= g_mods[mid].end) lo = mid + 1; else return &g_mods[mid]; }
    return nullptr;
}
static RUNTIME_FUNCTION* FindFn(const ModInfo* m, uintptr_t a) {
    if (!m->pdata) return nullptr;
    DWORD rva = DWORD(a - m->base); int lo = 0, hi = int(m->npdata) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2; auto& f = m->pdata[mid];
        if (rva < f.BeginAddress) hi = mid - 1; else if (rva >= f.EndAddress) lo = mid + 1; else return &f;
    }
    return nullptr;
}

constexpr int kDepth = 16;
struct Sample { int64_t t; uint8_t n; uint64_t f[kDepth]; };
constexpr int kRing = 8192;
static Sample g_ring[kRing];
static uint64_t g_ringPos = 0;

static void CaptureStack(CONTEXT c, uintptr_t stLo, uintptr_t stHi, Sample& s) {
    s.n = 0;
    __try {
        for (int i = 0; i < kDepth; i++) {
            if (!c.Rip) break;
            s.f[s.n++] = c.Rip;
            const ModInfo* m = FindMod(c.Rip);
            if (!m) break;
            uintptr_t oldRsp = c.Rsp;
            RUNTIME_FUNCTION* rf = FindFn(m, c.Rip);
            if (!rf) {
                if (c.Rsp < stLo || c.Rsp + 8 > stHi) break;
                c.Rip = *(uint64_t*)c.Rsp; c.Rsp += 8;
            } else {
                PVOID hd = nullptr; DWORD64 est = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, m->base, c.Rip, rf, &c, &hd, &est, nullptr);
            }
            if (c.Rsp <= oldRsp || c.Rsp < stLo || c.Rsp >= stHi) break;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void ProfilerSummary();
struct HitchWin { int64_t t0, t1; double ms; };
static SRWLOCK g_hwLock = SRWLOCK_INIT;
static HitchWin g_hwQ[32]; static int g_hwN = 0;

static std::string AddrName(uintptr_t a, bool fnStart) {
    const ModInfo* m = FindMod(a);
    char buf[160];
    if (!m) { sprintf_s(buf, "0x%llX", (unsigned long long)a); return buf; }
    uintptr_t rva = a - m->base;
    if (fnStart) if (auto rf = FindFn(m, a)) rva = rf->BeginAddress;
    // nome exportado mais proximo (dlls do sistema/driver)
    auto dos = (IMAGE_DOS_HEADER*)m->base; auto nt = (IMAGE_NT_HEADERS*)(m->base + dos->e_lfanew);
    auto& ed = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    const char* best = nullptr; DWORD bestRva = 0;
    if (ed.VirtualAddress && _stricmp(m->name, g_exeA) != 0) {
        auto ex = (IMAGE_EXPORT_DIRECTORY*)(m->base + ed.VirtualAddress);
        auto names = (DWORD*)(m->base + ex->AddressOfNames); auto ords = (WORD*)(m->base + ex->AddressOfNameOrdinals);
        auto funcs = (DWORD*)(m->base + ex->AddressOfFunctions);
        for (DWORD i = 0; i < ex->NumberOfNames; i++) {
            DWORD fr = funcs[ords[i]];
            if (fr <= rva && fr > bestRva && rva - fr < 0x4000) { bestRva = fr; best = (const char*)(m->base + names[i]); }
        }
    }
    if (best) sprintf_s(buf, "%s!%s+0x%llX", m->name, best, (unsigned long long)(rva - bestRva));
    else sprintf_s(buf, "%s+0x%llX", m->name, (unsigned long long)rva);
    return buf;
}

struct Counter { std::vector<std::pair<std::string, int>> v; void Add(const std::string& k) { for (auto& p : v) if (p.first == k) { p.second++; return; } v.push_back({ k, 1 }); } };
static std::string TopList(Counter& c, int total, int n) {
    std::sort(c.v.begin(), c.v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::string s;
    for (int i = 0; i < (int)c.v.size() && i < n; i++) {
        char b[256]; sprintf_s(b, "%s%s %d%%", i ? ", " : "", c.v[i].first.c_str(), c.v[i].second * 100 / std::max(total, 1)); s += b;
    }
    return s;
}
static Counter g_sessLeaf, g_sessGame, g_sessChain, g_sessApi; static int g_sessTotal = 0;

// Qual API (D3D11/Windows) o codigo do jogo chamou: o frame logo abaixo do primeiro nioh.exe (pulando a nossa dll)
static std::string ApiCalled(const Sample& s) {
    int j = -1;
    for (int i = 0; i < s.n; i++) { const ModInfo* m = FindMod(s.f[i]); if (m && _stricmp(m->name, g_exeA) == 0) { j = i; break; } }
    if (j <= 0) return j == 0 ? "(codigo do proprio jogo)" : "(sem nioh.exe na pilha)";
    int k = j - 1;
    while (k > 0) { const ModInfo* m = FindMod(s.f[k]); if (m && _stricmp(m->name, "dinput8.dll") == 0) k--; else break; }
    const ModInfo* m = FindMod(s.f[k]);
    uintptr_t start = s.f[k];
    if (m) if (auto rf = FindFn(m, s.f[k])) start = m->base + rf->BeginAddress;
    if (const char* n = FnName(start)) return n;
    return AddrName(s.f[k], true);
}

static void AnalyzeHitch(const HitchWin& w) {
    Counter mods, leaf, game, chain, api; int total = 0;
    for (int i = 0; i < kRing; i++) {
        const Sample& s = g_ring[i];
        if (!s.n || s.t < w.t0 || s.t > w.t1) continue;
        total++;
        const ModInfo* lm = FindMod(s.f[0]);
        mods.Add(lm ? lm->name : "?");
        std::string lk = AddrName(s.f[0], true);
        leaf.Add(lk); g_sessLeaf.Add(lk);
        std::string ch; const char* last = nullptr; std::string gk = "(sem nioh.exe na pilha)";
        for (int j = 0; j < s.n; j++) {
            const ModInfo* m = FindMod(s.f[j]); const char* nm = m ? m->name : "?";
            if (!last || strcmp(last, nm) != 0) { if (!ch.empty()) ch += "<"; ch += nm; last = nm; }
            if (m && _stricmp(nm, g_exeA) == 0) { gk = AddrName(s.f[j], true); break; }
        }
        game.Add(gk); g_sessGame.Add(gk);
        chain.Add(ch); g_sessChain.Add(ch);
        std::string ak = ApiCalled(s); api.Add(ak); g_sessApi.Add(ak);
    }
    g_sessTotal += total;
    if (!total) { Log("  PERFIL: sem amostras para este hitch"); return; }
    Log("  PERFIL %.1fms, %d amostras | modulos: %s", w.ms, total, TopList(mods, total, 6).c_str());
    Log("  PERFIL funcoes (onde estava executando): %s", TopList(leaf, total, 8).c_str());
    Log("  PERFIL API chamada pelo jogo: %s", TopList(api, total, 8).c_str());
    Log("  PERFIL codigo do jogo responsavel: %s", TopList(game, total, 6).c_str());
    Log("  PERFIL cadeias: %s", TopList(chain, total, 5).c_str());
}

static DWORD WINAPI ProfilerThread(LPVOID) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    typedef LONG(NTAPI* NtQIT_t)(HANDLE, int, PVOID, ULONG, PULONG);
    auto ntqit = (NtQIT_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    DWORD curTid = 0; HANDLE th = nullptr; NT_TIB* tib = nullptr;
    int64_t lastRefresh = 0, lastSum = Qpc(); bool sumDirty = false;
    RefreshModules();
    Log("Profiler: ativo (intervalo %d us)", g_cfg.profilerIntervalUs);
    for (;;) {
        LARGE_INTEGER due; due.QuadPart = -int64_t(g_cfg.profilerIntervalUs) * 10;
        SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject(timer, INFINITE);
        DWORD tid = g_cfg.profilerGame ? g_gameTid.load() : g_renderTid.load();
        if (!tid) continue;
        if (tid != curTid) {
            if (th) CloseHandle(th);
            th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
            curTid = tid; tib = nullptr;
            struct { LONG st; PVOID teb; PVOID pid; PVOID tid; ULONG_PTR aff; LONG pri; LONG bpri; } tbi{};
            if (th && ntqit && ntqit(th, 0, &tbi, sizeof(tbi), nullptr) == 0) tib = (NT_TIB*)tbi.teb;
            if (!th || !tib) { Log("Profiler: nao consegui abrir a thread de render"); if (th) CloseHandle(th); th = nullptr; return 0; }
        }
        int64_t now = Qpc();
        if (now - lastRefresh > g_qpf.QuadPart * 3) { RefreshModules(); lastRefresh = now; }
        if (SuspendThread(th) != (DWORD)-1) {
            CONTEXT c{}; c.ContextFlags = CONTEXT_FULL;
            Sample& s = g_ring[g_ringPos % kRing];
            s.n = 0;
            if (GetThreadContext(th, &c)) {
                uintptr_t hi = (uintptr_t)tib->StackBase, lo = (uintptr_t)tib->StackLimit;
                CaptureStack(c, lo, hi, s);
            }
            ResumeThread(th);
            s.t = now; g_ringPos++;
        }
        // processa hitches pendentes (a thread de render ja voltou a rodar)
        HitchWin q[32]; int n = 0;
        AcquireSRWLockExclusive(&g_hwLock);
        int keep = 0;
        for (int i = 0; i < g_hwN; i++) {
            if (Qpc() - g_hwQ[i].t1 > g_qpf.QuadPart / 50) q[n++] = g_hwQ[i]; else g_hwQ[keep++] = g_hwQ[i];
        }
        g_hwN = keep;
        ReleaseSRWLockExclusive(&g_hwLock);
        for (int i = 0; i < n; i++) AnalyzeHitch(q[i]);
        if (n) sumDirty = true;
        if (sumDirty && now - lastSum > g_qpf.QuadPart * 30) { ProfilerSummary(); LogFlush(); lastSum = now; sumDirty = false; }
    }
}
static void ProfilerSummary() {
    if (!g_sessTotal) return;
    Log("PERFIL ACUMULADO dos hitches (%d amostras) | funcoes: %s", g_sessTotal, TopList(g_sessLeaf, g_sessTotal, 10).c_str());
    Log("PERFIL ACUMULADO | codigo do jogo: %s", TopList(g_sessGame, g_sessTotal, 10).c_str());
    Log("PERFIL ACUMULADO | API chamada pelo jogo: %s", TopList(g_sessApi, g_sessTotal, 10).c_str());
    Log("PERFIL ACUMULADO | cadeias: %s", TopList(g_sessChain, g_sessTotal, 8).c_str());
}

// diagnostico do tecido: amostra TODAS as threads do jogo e registra as pilhas que passam pelo
// codigo de tecido (nioh RVA 0x1DD000-0x212000), para achar quem chama o passo da simulacao
static DWORD WINAPI ClothProbeThread(LPVOID) {
    typedef LONG(NTAPI* NtQIT_t)(HANDLE, int, PVOID, ULONG, PULONG);
    auto ntqit = (NtQIT_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
    uintptr_t exe = (uintptr_t)GetModuleHandleW(nullptr);
    DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    std::unordered_map<std::string, int> chains; std::unordered_map<DWORD, int> perThread; int total = 0, rounds = 0;
    int64_t lastLog = Qpc(); bool clothSeen = false; int logsWithCloth = 0;
    Sleep(20000);
    Log("ClothProbe: ativo");
    for (;;) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te{ sizeof(te) };
        std::vector<DWORD> tids;
        if (snap != INVALID_HANDLE_VALUE) { if (Thread32First(snap, &te)) do { if (te.th32OwnerProcessID == pid && te.th32ThreadID != self) tids.push_back(te.th32ThreadID); } while (Thread32Next(snap, &te)); CloseHandle(snap); }
        for (int rep = 0; rep < 100; rep++) {
            RefreshModules();
            for (DWORD tid : tids) {
                HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
                if (!th) continue;
                struct { LONG st; PVOID teb; PVOID pid; PVOID tid; ULONG_PTR aff; LONG pri; LONG bpri; } tbi{};
                NT_TIB* tib = (ntqit && ntqit(th, 0, &tbi, sizeof(tbi), nullptr) == 0) ? (NT_TIB*)tbi.teb : nullptr;
                Sample s{}; bool ok = false;
                if (tib && SuspendThread(th) != (DWORD)-1) {
                    CONTEXT c{}; c.ContextFlags = CONTEXT_FULL;
                    if (GetThreadContext(th, &c)) { CaptureStack(c, (uintptr_t)tib->StackLimit, (uintptr_t)tib->StackBase, s); ok = true; }
                    ResumeThread(th);
                }
                CloseHandle(th);
                if (!ok) continue;
                total++;
                bool cloth = false;
                for (int i = 0; i < s.n; i++) { uintptr_t r = s.f[i] - exe; if (s.f[i] >= exe && r >= 0x1DD000 && r < 0x212000) { cloth = true; break; } }
                if (!cloth) continue;
                std::string k; char b[40];
                for (int i = 0; i < s.n && i < 12; i++) { if (s.f[i] < exe || s.f[i] - exe > 0x4000000) continue; sprintf_s(b, "%s%llX", k.empty() ? "" : "<", (unsigned long long)(s.f[i] - exe)); k += b; }
                chains[k]++; perThread[tid]++;
            }
            Sleep(10);
        }
        rounds++;
        if (Qpc() - lastLog > g_qpf.QuadPart * 30) {
            std::vector<std::pair<std::string, int>> v(chains.begin(), chains.end());
            std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
            int clothN = 0; for (auto& p : v) clothN += p.second;
            Log("ClothProbe: %d amostras, %d no codigo de tecido, threads: %zu", total, clothN, perThread.size());
            if (clothN > 50) clothSeen = true;
            for (size_t i = 0; i < v.size() && i < 15; i++) Log("  tecido %dx: %s", v[i].second, v[i].first.c_str());
            for (auto& p : perThread) Log("  thread %lu: %d", p.first, p.second);
            LogFlush();
            chains.clear(); perThread.clear(); total = 0; lastLog = Qpc();
            if (clothSeen && ++logsWithCloth >= 4) { Log("ClothProbe: encerrado"); return 0; }
        }
    }
}

// --- Present / frame stats ---
static VtHook vh_Present, vh_Present1;
// ---------------------------------------------------------------------------------------
// Fisica do tecido a 120 fps: o jogo chama o passo do tecido Verlet (nioh+0x1D4C90 e +0x1D5170) com
// dt FIXO de 1/60 carregado de uma constante (nioh+0x1588778). A 120 fps o tecido andava 2x rapido em
// relacao ao corpo. Redirecionamos essas duas leituras para uma variavel nossa = delta real do frame
// (o mesmo que a animacao usa: escala do Nioh1Fix / 120).
// ---------------------------------------------------------------------------------------
static float* g_clothDt = nullptr;          // [0] dt (float), [4] roda o passo neste frame (byte)
static volatile uint8_t* g_clothRun = nullptr;
static volatile float* g_clothFactor = nullptr;   // [8]: quantos frames o passo do 'swing' cobre
// ClothScale: -1 = tecido a 60 Hz fixos (passo original de 1/60, rodado so quando passou 1/60 s de tempo real);
// >0 = passo todo frame com dt = frame * escala; 0 = original do jogo (1/60 todo frame)
// Vento da roupa: o jogo grava uma amostra de vento por quadro e a roupa avanca int((dt+0,001)*60) amostras, ou seja,
// nenhuma acima de 60 fps. Aqui as duas pontas avancam 60 amostras por segundo em qualquer fps.
static volatile float* g_wind = nullptr;   // [0] = amostras/60 para gravar, [1] = o mesmo + 0,001 para ler
static volatile float* g_verlet = nullptr; // [0] = passo em quadros de 60 fps (dt*60), [1] = quadros de 60 fps inteiros (int)
static volatile LONG g_testMode = 0;       // so o teste muda (F1): 0 = tudo, 1 = roupa sem o ajuste de passo, 2 = sem vento, 3 = sem correcao de pose
static bool g_clothTest = false;
struct ClothRec { uint32_t frame; uint8_t kind, mode; uint16_t idx; uint32_t id; float dt, root[3], out[3], freq; };
static std::vector<ClothRec> g_clothRec;
static SRWLOCK g_clothRecLock = SRWLOCK_INIT;
static volatile float* g_world = nullptr;  // [0] = tempo real do quadro, [1] = duracao de um "quadro" do jogo (1/60)
static void UpdateWorldTime() {
    namespace rt = nioh1fix::runtime; static double acc = 0;
    const bool thirty = rt::IsThirtyFpsProfile(); const float scale = rt::ReadTimingScale();
    LONG n = 1;
    if (!thirty) { acc += std::min((double)scale * rt::gCameraMul, 8.0); n = (LONG)(acc + 1e-4); acc -= n; }
    rt::gTicks60 = n;
    if (g_world) { g_world[0] = thirty ? 1.0f / 30.0f : scale / 120.0f; g_world[1] = thirty ? 1.0f / 30.0f : 1.0f / 60.0f; }
}
static void UpdateWind(bool run) {
    static LONG sum = 0; if (!g_wind) return;
    if (g_testMode == 2) { g_wind[0] = 0; g_wind[1] = 0.001f; sum = 0; return; }
    sum = std::min(sum + nioh1fix::runtime::gTicks60, 30L); if (!run) return;
    g_wind[0] = sum / 60.0f; g_wind[1] = sum / 60.0f + 0.001f; sum = 0;
}
static void PatchWind(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.worldTime || !g_cfg.fps120) return;
    uint8_t* push = base + 0x95D4C0; uint8_t* read = base + 0x1E5966;
    static const uint8_t p0[] = { 0xF3, 0x0F, 0x10, 0x15 }, r0[] = { 0xF3, 0x0F, 0x58, 0x05 }, r1[] = { 0x0F, 0x28, 0xEA };
    if (memcmp(push, p0, 4) || memcmp(read, r0, 4) || memcmp(read + 8, r1, 3) || read + 8 + *(int32_t*)(read + 4) != base + 0x1588710) { Log("Vento: rotina diferente -> nao corrigido"); return; }
    auto* w = (float*)(mem + 0x80); w[0] = 1.0f / 60.0f; w[1] = 1.0f / 60.0f + 0.001f;
    const int64_t dp = (uint8_t*)w - (push + 8), dr = (uint8_t*)(w + 1) - (read + 8); if (dp != (int32_t)dp || dr != (int32_t)dr) return;
    DWORD a, b; if (!VirtualProtect(push, 8, PAGE_EXECUTE_READWRITE, &a) || !VirtualProtect(read, 8, PAGE_EXECUTE_READWRITE, &b)) return;
    *(int32_t*)(push + 4) = (int32_t)dp;
    uint8_t code[8] = { 0xF3, 0x0F, 0x10, 0x05 }; *(int32_t*)(code + 4) = (int32_t)dr; memcpy(read, code, 8);   // movss xmm0, [amostras]
    VirtualProtect(push, 8, a, &a); VirtualProtect(read, 8, b, &b); FlushInstructionCache(GetCurrentProcess(), push, 8); FlushInstructionCache(GetCurrentProcess(), read, 8);
    g_wind = w; Log("Vento: 60 amostras por segundo em qualquer fps");
}
static void UpdateClothDt() {
    UpdateWorldTime();
    if (!g_clothDt) return;
    static int64_t last = 0; static double acc = 0;
    int64_t now = Qpc(); double real = last ? double(now - last) / double(g_qpf.QuadPart) : 1.0 / 60.0; last = now;
    float dt = 1.0f / 60.0f; uint8_t run = 1;
    bool thirty = nioh1fix::runtime::IsThirtyFpsProfile();
    if (g_cfg.clothScale < -0.5 && !thirty) {
        acc += std::min(real, 0.1);
        static int since = 0; since++;
        if (acc >= 1.0 / 60.0 - 0.0005) { acc -= 1.0 / 60.0; if (acc > 1.0 / 60.0) acc = 0; run = 1; *g_clothFactor = (float)std::min(since, 4); since = 0; } else run = 0;
    } else if (g_cfg.clothScale > 0.01 && !thirty) {
        dt = std::clamp(nioh1fix::runtime::ReadTimingScale() / 120.0f, 1.0f / 1000.0f, 1.0f / 30.0f) * (float)g_cfg.clothScale;
    }
    if (!(g_cfg.clothScale < -0.5) || thirty) *g_clothFactor = 1.0f;
    // ClothMaxHz: com fps muito alto o passo fica curto demais e a roupa atravessa o corpo (visto a 221 fps; a 165 estava boa).
    // Acima desse limite junta frames inteiros num passo so, com o tempo somado.
    static double sum = 0; static int joined = 0;
    const double minStep = g_cfg.clothMaxHz > 0 ? 1.0 / g_cfg.clothMaxHz : 0;
    if (g_cfg.clothScale > 0.01 && !thirty && dt < minStep * 0.9) {
        sum += dt; joined++;
        if (sum >= minStep * 0.95) { dt = (float)std::min(sum, 1.0 / 30.0); *g_clothFactor = (float)joined; sum = 0; joined = 0; } else run = 0;
    } else { sum = 0; joined = 0; }
    *(volatile float*)g_clothDt = dt;
    if (g_verlet) {
        static LONG ticks = 0; ticks = std::min(ticks + nioh1fix::runtime::gTicks60, 8L); const bool on = g_testMode != 1 && !thirty;
        if (run) { g_verlet[0] = on ? std::clamp(dt * 60.0f, 0.1f, 2.0f) : 1.0f; *(volatile LONG*)(g_verlet + 1) = on ? ticks : 1; ticks = 0; }
    }
    if (g_clothTest) { AcquireSRWLockExclusive(&g_clothRecLock); if (g_clothRec.size() < (1u << 20)) g_clothRec.push_back(ClothRec{ (uint32_t)g_frameNo.load(), 7, (uint8_t)g_testMode, 0, 0, (float)real, {}, {}, nioh1fix::runtime::ReadTimingScale() }); ReleaseSRWLockExclusive(&g_clothRecLock); }
    UpdateWind(run != 0);
    *g_clothRun = run;
    // mascara de quais rotinas ficam presas a 60 Hz (1 = ancoras 0x1D5170, 2 = passo Verlet 0x1D4C90, 4 = swing); as outras rodam todo frame
    int m = g_cfg.clothMask;
    volatile uint8_t* r = g_clothRun + 0x2C;
    r[0] = (m & 1) ? run : 1; r[1] = (m & 2) ? run : 1; r[2] = r[3] = (m & 4) ? run : 1;
    if (!(m & 4)) *g_clothFactor = 1.0f;
}
// Tecidos 'swing' (capas, saias): cada um tem frequencia propria em +0x170 e da round(freq * (sobra + dt)) passos por quadro.
// Com fps acima dela ha quadros sem passo nenhum: o corpo anda e a roupa fica parada, o que aparece como engasgo na corrida.
// Aqui a frequencia acompanha o quadro, para dar sempre o mesmo numero de passos. Abaixo de 50 fps vale a original.
using Swing_t = void(*)(uint8_t* self, float dt);
static Swing_t g_swing = nullptr;
struct SwingFreq { float base, written; };
static std::unordered_map<uint8_t*, SwingFreq> g_swingFreq;
static SRWLOCK g_swingLock = SRWLOCK_INIT;
static float SwingStepFreq(float base, float dt) {
    if (!(base >= 20.0f && base <= 2000.0f) || !(dt > 0.0005f) || dt > 1.0f / 50.0f) return base;
    const float x = base * dt, k = std::max(1.0f, std::floor(x + 0.5f));
    return std::fabs(x - k) < 0.01f ? base : k / dt;
}
static bool PatchJump(uint8_t* at, const uint8_t* expect, size_t n, uint8_t* to, uint8_t op);
static bool SafeRead(uint64_t at, void* out, size_t n);
// So no teste: grava por quadro a posicao do dono e de um ponto de cada tecido, para achar fora do jogo quem anda aos trancos
static DWORD WINAPI ClothRecThread(LPVOID) {
    FILE* f = _wfsopen(GamePath(L"_NiohStutterFix\\NiohStutterFix_roupa.bin").c_str(), L"wb", _SH_DENYNO); if (!f) return 0;
    std::vector<ClothRec> b; size_t total = 0;
    while (total < (300u << 20)) {
        Sleep(1000); b.clear(); b.reserve(1 << 16);
        AcquireSRWLockExclusive(&g_clothRecLock); b.swap(g_clothRec); ReleaseSRWLockExclusive(&g_clothRecLock);
        if (!b.empty()) { total += fwrite(b.data(), sizeof(ClothRec), b.size(), f) * sizeof(ClothRec); fflush(f); }
    }
    fclose(f); g_clothTest = false; Log("ROUPA: gravacao cheia"); return 0;
}
static void ClothPoint(uint8_t* c, int kind, uint32_t idx, float dt) {
    static const struct { int info, count, data, stride, at; } k[5] = { { 0x190, 4, 0x1C0, 16, 0 }, { 0x190, 8, 0x198, 0xE0, 0x30 }, { 0x1A0, 4, 0x188, 16, 0 }, { 0x188, 8, 0x190, 0x130, 0x60 }, { 0x1A0, 4, 0x188, 16, 0 } };
    const auto& q = k[kind]; uint64_t info = 0, data = 0; uint32_t n = 0; ClothRec r{ (uint32_t)g_frameNo.load(), (uint8_t)(kind + 1), (uint8_t)g_testMode, (uint16_t)idx, (uint32_t)(uintptr_t)c, dt };
    if (!SafeRead((uint64_t)c + 0x50, r.root, 12) || !SafeRead((uint64_t)c + 0x170, &r.freq, 4) || !SafeRead((uint64_t)c + q.info, &info, 8) || !SafeRead((uint64_t)c + q.data, &data, 8)) return;
    if (!info || !data || !SafeRead(info + q.count, &n, 4) || !n || n > 100000 || !SafeRead(data + (uint64_t)(n - 1) * q.stride + q.at, r.out, 12)) return;
    g_clothRec.push_back(r);
}
using Verlet_t = void(*)(uint8_t*, float, float, uint8_t);
static Verlet_t g_verletOrig = nullptr;
static void h_Verlet(uint8_t* self, float dt, float scale, uint8_t reset) {
    g_verletOrig(self, dt, scale, reset);
}
// Tecido Verlet do tipo com inercia (+0x47 = 9): a forca da mola e o amortecimento sao por passo, sem o tempo do quadro. A 165 fps
// a mola ficava 2,75x mais forte e o amortecimento tambem: a roupa dava trancos junto com o corpo. Aqui os dois seguem o tempo real.
static void PatchVerlet(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.clothStep || !g_cfg.fps120) return;
    auto* v = (float*)(mem + 0x90); v[0] = 1.0f; *(LONG*)(v + 1) = 1; v[2] = 1.0f;
    struct Site { uint32_t at; uint8_t n, expect[8]; };
    static const Site s[4] = { { 0x1E5D8D, 6, { 0xF3, 0x0F, 0x11, 0x44, 0x24, 0x44 } }, { 0x1E5DB6, 6, { 0xF3, 0x0F, 0x11, 0x4C, 0x24, 0x38 } }, { 0x1E6093, 6, { 0x03, 0x83, 0x88, 0x00, 0x00, 0x00 } }, { 0x1E6957, 8, { 0xF3, 0x0F, 0x5E, 0x2D } } };
    for (auto& p : s) if (memcmp(base + p.at, p.expect, p.n == 8 ? 4 : p.n)) { Log("Tecido Verlet: rotina diferente em nioh+0x%X -> sem ajuste de passo", p.at); return; }
    uint8_t* hundred = base + 0x1E6957 + 8 + *(int32_t*)(base + 0x1E6957 + 4);
    for (int i = 0; i < 4; i++) {
        uint8_t* c = mem + 0x300 + i * 0x40; uint8_t* w = c;
        auto put = [&](std::initializer_list<uint8_t> b) { for (uint8_t x : b) *w++ = x; };
        auto rip = [&](const void* to) { *(int32_t*)w = (int32_t)((const uint8_t*)to - (w + 4)); w += 4; };
        if (i < 2) { put({ 0x80, 0x7B, 0x47, 0x09, 0x75, 0x08, 0xF3, 0x0F, 0x59, (uint8_t)(i ? 0x0D : 0x05) }); rip(v); memcpy(w, s[i].expect, 6); w += 6; }
        else if (i == 2) { put({ 0x0F, 0xAF, 0x05 }); rip(v + 1); memcpy(w, s[i].expect, 6); w += 6; }
        else {   // r = r / (r + (1 - r) * passo), perto de r elevado ao passo
            put({ 0xF3, 0x0F, 0x5E, 0x2D }); rip(hundred); put({ 0xF3, 0x0F, 0x10, 0x15 }); rip(v + 2); put({ 0xF3, 0x0F, 0x5C, 0xD5, 0xF3, 0x0F, 0x59, 0x15 }); rip(v);
            put({ 0xF3, 0x0F, 0x58, 0xD5, 0xF3, 0x0F, 0x5E, 0xEA });
        }
        *w++ = 0xE9; rip(base + s[i].at + s[i].n);
    }
    FlushInstructionCache(GetCurrentProcess(), mem, 0x1000); int ok = 0;
    for (int i = 0; i < 4; i++) { uint8_t now[8]; memcpy(now, base + s[i].at, s[i].n); ok += PatchJump(base + s[i].at, now, s[i].n, mem + 0x300 + i * 0x40, 0xE9); }
    g_verlet = v; Log("Tecido Verlet: mola e amortecimento pelo tempo do quadro (%d de 4)", ok);
}
static void h_Swing(uint8_t* self, float dt) {
    // O tempo chega multiplicado duas vezes pela escala de fps (a 165 fps: 0,0022 s num quadro de 0,0061 s): a roupa andava
    // devagar em relacao ao corpo. Tira uma das escalas; a 60 fps ela vale 1 e nada muda.
    const float in = dt, per60 = nioh1fix::runtime::ReadTimingScale() * 0.5f;
    if (g_testMode != 1 && !nioh1fix::runtime::IsThirtyFpsProfile() && per60 > 0.05f && per60 < 1.0f) dt = std::min(dt / per60, 1.0f / 15.0f);
    if (g_clothTest && in > 0) {
        static volatile LONG lines = 0;
        if (lines < 12 && InterlockedIncrement(&lines) <= 12) {
            void* fr[12]{}; const USHORT c = RtlCaptureStackBackTrace(1, 12, fr, nullptr); const auto b = (uintptr_t)GetModuleHandleW(nullptr); char who[200]{}; int len = 0;
            for (USHORT i = 0; i < c; i++) len += sprintf_s(who + len, sizeof(who) - len, " %llX", (unsigned long long)((uintptr_t)fr[i] - b) & 0xFFFFFFFFFFull);
            Log("ROUPA tempo: chegou %.5f, escala %.3f, usado %.5f, de%s", in, per60, dt, who);
        }
    }
    struct Kind { int array, count, rest; };
    static const Kind kinds[5] = { { 0x30, 0x18, 0x1B0 }, { 0x48, 0x1C, 0x174 }, { 0x38, 0x20, 0x180 }, { 0x40, 0x24, 0x174 }, { 0x50, 0x28, 0x180 } };
    AcquireSRWLockExclusive(&g_swingLock);
    if (g_swingFreq.size() > 4096) {
        // sem apagar frequencia ja alterada: devolve a original antes de esquecer os objetos deste grupo
        for (auto it = g_swingFreq.begin(); it != g_swingFreq.end();) it = it->second.written == it->second.base ? g_swingFreq.erase(it) : std::next(it);
    }
    for (int k = 0; k < 5; k++) {
        auto** list = *(uint8_t***)(self + kinds[k].array); const uint32_t count = *(uint32_t*)(self + kinds[k].count);
        if (!list || count > 256) continue;
        for (uint32_t i = 0; i < count; i++) {
            uint8_t* c = list[i]; if (!c) continue;
            float& freq = *(float*)(c + 0x170); auto [it, fresh] = g_swingFreq.try_emplace(c, SwingFreq{ freq, freq }); SwingFreq& s = it->second;
            if (!fresh && freq != s.written) { s.base = s.written = freq; fresh = true; }   // o jogo recriou o tecido neste endereco
            const float want = SwingStepFreq(s.base, dt);
            if (fresh) { static int lines = 0; if (lines < 80) { lines++; Log("ROUPA tipo %d: frequencia %.1f Hz, quadro %.5f s -> %.1f Hz", k + 1, s.base, dt, want); } }
            if (want != s.base) *(float*)(c + kinds[k].rest) = 0;
            freq = s.written = want;
        }
    }
    ReleaseSRWLockExclusive(&g_swingLock);
    g_swing(self, dt);
    if (!g_clothTest || !(dt > 0)) return;
    AcquireSRWLockExclusive(&g_clothRecLock);
    if (g_clothRec.size() < (1u << 20)) for (int k = 0; k < 5; k++) {
        auto** list = *(uint8_t***)(self + kinds[k].array); const uint32_t count = *(uint32_t*)(self + kinds[k].count); if (!list || count > 256) continue;
        for (uint32_t i = 0; i < count; i++) if (list[i]) ClothPoint(list[i], k, i, dt);
    }
    ReleaseSRWLockExclusive(&g_clothRecLock);
}
static void PatchClothDt() {
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    struct Site { uint32_t rva; uint8_t pre[4]; uint8_t post[4]; uint32_t call; uint32_t target; };
    static const Site sites[2] = {
        { 0x95D4C0, { 0xF3, 0x0F, 0x10, 0x15 }, { 0x48, 0x8D, 0x55, 0xE8 }, 0x95D4DE, 0x1D5170 },   // xmm2 -> call 0x1D5170
        { 0x95D4EE, { 0xF3, 0x0F, 0x10, 0x0D }, { 0x48, 0x8B, 0xCE, 0xE8 }, 0x95D4F9, 0x1D4C90 },   // xmm1 -> call 0x1D4C90
    };
    // memoria a menos de 2 GB do codigo (enderecamento relativo de 32 bits): variaveis + stubs
    uint8_t* mem = nullptr;
    for (uintptr_t a = ((uintptr_t)base - 0x100000) & ~0xFFFFull; !mem && a > (uintptr_t)base - 0x70000000ull; a -= 0x100000)
        mem = (uint8_t*)VirtualAlloc((void*)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { Log("Tecido: sem memoria proxima ao executavel -> correcao desligada"); return; }
    g_clothDt = (float*)mem; *g_clothDt = 1.0f / 60.0f;
    g_clothRun = mem + 4; *g_clothRun = 1;
    g_clothFactor = (float*)(mem + 8); *g_clothFactor = 1.0f;
    memset((void*)(g_clothRun + 0x2C), 1, 4);   // liberacao por rotina (ver UpdateClothDt)
    int ok = 0, gated = 0;
    for (int n = 0; n < 2; n++) {
        auto& st = sites[n];
        uint8_t* p = base + st.rva;
        if (memcmp(p, st.pre, 4) || memcmp(p + 8, st.post, 4)) { Log("Tecido: bytes diferentes em nioh+0x%X -> nao corrigido", st.rva); continue; }
        uint8_t* tgt = p + 8 + *(int32_t*)(p + 4);
        if (*(float*)tgt != 1.0f / 60.0f) { Log("Tecido: constante em nioh+0x%X nao e 1/60 (%f)", st.rva, *(float*)tgt); continue; }
        int64_t nd = (int64_t)((uint8_t*)g_clothDt - (p + 8));
        if (nd < INT32_MIN || nd > INT32_MAX) continue;
        DWORD old; VirtualProtect(p + 4, 4, PAGE_EXECUTE_READWRITE, &old);
        *(int32_t*)(p + 4) = (int32_t)nd;
        VirtualProtect(p + 4, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 8);
        ok++;
        // stub: se g_clothRun == 0, pula o passo do tecido neste frame; senao segue para a funcao original
        uint8_t* c = base + st.call;
        if (c[0] != 0xE8 || (uint32_t)(c + 5 + *(int32_t*)(c + 1) - base) != st.target) { Log("Tecido: chamada em nioh+0x%X diferente -> sem 60 Hz", st.call); continue; }
        uint8_t* stub = mem + 0x100 + n * 0x40;
        int i = 0;
        stub[i++] = 0x48; stub[i++] = 0xB8; *(uint64_t*)(stub + i) = (uint64_t)g_clothRun; i += 8;   // mov rax, &run
        stub[i++] = 0xF0; stub[i++] = 0x48; stub[i++] = 0xFF; stub[i++] = 0x40; stub[i++] = (uint8_t)(0x3C + n * 8);   // lock inc qword [rax+cnt]
        stub[i++] = 0x80; stub[i++] = 0x78; stub[i++] = (uint8_t)(0x2C + n); stub[i++] = 0x00;   // cmp byte [rax+run_n], 0
        stub[i++] = 0x75; stub[i++] = 0x01;                                                       // jne +1
        stub[i++] = 0xC3;                                                                         // ret
        stub[i++] = 0xFF; stub[i++] = 0x25; *(int32_t*)(stub + i) = 0; i += 4;                    // jmp [rip]
        if (n == 1) g_verletOrig = (Verlet_t)(base + st.target);
        *(uint64_t*)(stub + i) = n == 1 ? (uint64_t)&h_Verlet : (uint64_t)(base + st.target); i += 8;
        FlushInstructionCache(GetCurrentProcess(), stub, 0x40);
        int64_t rel = (int64_t)(stub - (c + 5));
        if (rel < INT32_MIN || rel > INT32_MAX) continue;
        VirtualProtect(c + 1, 4, PAGE_EXECUTE_READWRITE, &old);
        *(int32_t*)(c + 1) = (int32_t)rel;
        VirtualProtect(c + 1, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), c, 5);
        gated++;
    }
    // tecido 'swing' (Graphics::CClothSwingModelObject -> nioh+0x1D8340): recebe o delta de movimento em xmm1.
    // No modo 60 Hz roda so nos frames do passo, com o delta multiplicado pelos frames acumulados.
    g_swing = (Swing_t)(base + 0x1D8340);
    static const uint8_t swingHead[] = { 0x40, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x48, 0x83, 0xEC, 0x40 };
    const bool stepFix = g_cfg.clothStep && g_cfg.fps120 && !memcmp(base + 0x1D8340, swingHead, sizeof(swingHead));
    Log("Tecido swing: passo por quadro %s", stepFix ? "ligado" : "desligado");
    for (int n = 0; n < 2; n++) {
        static const uint32_t calls[2] = { 0x99CC1D, 0x99CC5D };
        uint8_t* c = base + calls[n];
        if (c[0] != 0xE8 || (uint32_t)(c + 5 + *(int32_t*)(c + 1) - base) != 0x1D8340) { Log("Tecido swing: chamada em nioh+0x%X diferente", calls[n]); continue; }
        uint8_t* stub = mem + 0x200 + n * 0x40;
        int i = 0;
        stub[i++] = 0x48; stub[i++] = 0xB8; *(uint64_t*)(stub + i) = (uint64_t)g_clothRun; i += 8;   // mov rax, &run
        stub[i++] = 0xF0; stub[i++] = 0x48; stub[i++] = 0xFF; stub[i++] = 0x40; stub[i++] = (uint8_t)(0x4C + n * 8);   // lock inc qword [rax+cnt]
        stub[i++] = 0x80; stub[i++] = 0x78; stub[i++] = (uint8_t)(0x2E + n); stub[i++] = 0x00;   // cmp byte [rax+run_n], 0
        stub[i++] = 0x75; stub[i++] = 0x01;                                                       // jne +1
        stub[i++] = 0xC3;                                                                         // ret
        stub[i++] = 0xF3; stub[i++] = 0x0F; stub[i++] = 0x59; stub[i++] = 0x48; stub[i++] = 0x04; // mulss xmm1, [rax+4]
        stub[i++] = 0xFF; stub[i++] = 0x25; *(int32_t*)(stub + i) = 0; i += 4;                    // jmp [rip]
        *(uint64_t*)(stub + i) = stepFix ? (uint64_t)&h_Swing : (uint64_t)(base + 0x1D8340); i += 8;
        FlushInstructionCache(GetCurrentProcess(), stub, 0x40);
        int64_t rel = (int64_t)(stub - (c + 5));
        if (rel < INT32_MIN || rel > INT32_MAX) continue;
        DWORD o2; VirtualProtect(c + 1, 4, PAGE_EXECUTE_READWRITE, &o2);
        *(int32_t*)(c + 1) = (int32_t)rel;
        VirtualProtect(c + 1, 4, o2, &o2); FlushInstructionCache(GetCurrentProcess(), c, 5);
        gated++;
    }
    PatchWind(base, mem);
    PatchVerlet(base, mem);
    g_clothTest = g_cfg.log && GetPrivateProfileIntW(L"Debug", L"KusarigamaTest", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    if (g_clothTest) g_testMode = GetPrivateProfileIntW(L"Debug", L"ClothTestMode", 0, GamePath(L"NiohStutterFix.ini").c_str());
    if (g_clothTest) { HANDLE h = CreateThread(nullptr, 0, ClothRecThread, nullptr, 0, nullptr); if (h) CloseHandle(h); }
    Log("Tecido: %d de 2 pontos corrigidos, %d de 4 com controle de 60 Hz; modo ClothScale %.2f", ok, gated, g_cfg.clothScale);}
static std::atomic<uint64_t> g_prevPresentUs{0};
static bool g_profStarted = false;
static int64_t g_lastPresent = 0;
static double g_ema = 0;
static double g_prevDt = 0;   // duracao do frame anterior (ms)
static std::atomic<uint64_t> s_preRenN{0}, s_preRenUs{0};
static uint64_t g_frames = 0, g_hitches = 0;
static std::vector<float> g_win;
static double g_lastSummary = 0;
static uint64_t g_sumMapSlow[3] = {}, g_sumMapSlowUs = 0, g_sumPoolHit = 0, g_sumPoolMiss = 0;
static ID3D11Device* g_gameDev = nullptr;
static volatile LONG* g_activeProfile = nullptr;
static uint8_t* g_profileTable = nullptr;    // linhas de 12 bytes: float fps, int, int
static bool g_limiterTried = false, g_limiterOn = false;
static int64_t g_limNext = 0;
static HANDLE g_limTimer = nullptr;
static std::atomic<uint64_t> s_limWaitUs{0}, s_limLate{0};

static void SafeCopyPage(void* d, const void* s) { __try { memcpy(d, s, 0x1000); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
// diagnostico: grava a imagem ja decifrada do nioh.exe (SteamStub) como PE analisavel offline
static void DumpImage() {
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* dos = (IMAGE_DOS_HEADER*)base; auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    SIZE_T size = nt->OptionalHeader.SizeOfImage;
    std::vector<uint8_t> img(size, 0);
    for (SIZE_T o = 0; o < size; o += 0x1000) {
        MEMORY_BASIC_INFORMATION mi{};
        if (VirtualQuery(base + o, &mi, sizeof(mi)) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            SafeCopyPage(&img[o], base + o);
    }
    auto* nt2 = (IMAGE_NT_HEADERS*)(img.data() + dos->e_lfanew);
    nt2->OptionalHeader.FileAlignment = nt2->OptionalHeader.SectionAlignment;
    nt2->OptionalHeader.ImageBase = (ULONGLONG)base;
    auto* sec = IMAGE_FIRST_SECTION(nt2);
    for (int i = 0; i < nt2->FileHeader.NumberOfSections; i++) { sec[i].PointerToRawData = sec[i].VirtualAddress; sec[i].SizeOfRawData = sec[i].Misc.VirtualSize; }
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH);
    wchar_t* slash = wcsrchr(p, L'\\'); if (!slash) return;
    wcscpy_s(slash + 1, MAX_PATH - (slash + 1 - p), L"_NiohStutterFix\\nioh_dump.bin");
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) { DWORD w; WriteFile(h, img.data(), (DWORD)size, &w, nullptr); CloseHandle(h); }
    Log("DumpImage: %llu bytes gravados (base %p)", (unsigned long long)size, base);
}
// ---------------------------------------------------------------------------------------
// Trava de passos: no Windows o laco principal do jogo (nioh+0xA9F550, chamado em 0xA9D70B) roda
// 2,5 vezes por Present (alterna 2 e 3). Isso deixa o jogo 25% rapido e faz o personagem tremer.
// Aqui limitamos a exatamente N passos por Present (padrao 2, como no Linux): o passo extra espera
// o proximo Present (com tempo maximo, para nunca travar o jogo).
// ---------------------------------------------------------------------------------------
typedef bool(__fastcall* GameTick_t)(void*);
static GameTick_t g_gameTickOrig = nullptr;
static volatile LONG g_ticksSincePresent = 0;
static HANDLE g_presentEvt = nullptr;
static std::atomic<uint64_t> s_tickWaits{0}, s_tickTimeouts{0};
static std::atomic<uint64_t> s_gameTicks{0};
// Ritmo por credito: cada Present libera tickLock passos; o jogo pode adiantar 1 frame (lead), para a
// thread do jogo e a de render trabalharem em paralelo (sem isso as duas se alternam e o fps cai).
static volatile LONG64 g_tickCount = 0, g_presentCount = 0;
// Traversal cap: quando o jogo esta carregando uma area (hitch ou rajada de texturas/buffers),
// o limitador usa TraversalCap por TraversalHoldMs depois do ultimo sinal; depois volta ao FpsCap.
static std::atomic<int64_t> g_travUntil{0};
static std::atomic<uint64_t> s_travOn{0}, s_travFrames{0};
static float TravApply(float fps) {
    if (g_cfg.travCap > 0 && g_cfg.fpsCap > 0 && fps > (float)g_cfg.travCap && !nioh1fix::runtime::IsThirtyFpsProfile() && Qpc() < g_travUntil.load())
        { s_travFrames++; return (float)g_cfg.travCap; }
    return fps;
}
// fps alvo do limitador (tabela de perfis do jogo / FpsCap); 0 = solto
static float LimiterFps() {
    if (!g_activeProfile || !g_profileTable) return 0.f;
    const bool thirty = nioh1fix::runtime::IsThirtyFpsProfile();
    if (g_cfg.fpsCap == 0 && !thirty) return 0.f;
    LONG idx = *g_activeProfile;
    float fps = (idx >= 0 && idx < 4) ? *(float*)(g_profileTable + idx * 12) : 60.f;
    if (!(fps >= 10.f && fps <= 1000.f)) fps = 60.f;
    if (g_cfg.fpsCap > 0 && !thirty) fps = (float)g_cfg.fpsCap;
    return g_cfg.travCap > 0 && g_cfg.fpsCap > 0 && !thirty && Qpc() < g_travUntil.load() ? std::min(fps, (float)g_cfg.travCap) : fps;
}
// Baixa latencia (estilo Reflex): o ritmo do frame e dado no INICIO da logica do jogo (onde ele le o controle),
// e nao depois do Present. Assim a leitura do controle acontece o mais tarde possivel e o frame vai direto
// para a tela, sem ficar parado esperando o limitador. O fps e o mesmo; muda so quando cada frame comeca.
static int64_t g_simNext = 0;
static HANDLE g_simTimer = nullptr;
static std::atomic<uint64_t> s_llWaitUs{0}, s_llTicks{0};
static std::atomic<int64_t> g_llLastPace{0};
static bool LowLatencyActive() {   // usado pelo Present: o ritmo esta sendo dado na logica (recente)
    if (!g_cfg.lowLatency || nioh1fix::runtime::IsThirtyFpsProfile()) return false;
    int64_t t = g_llLastPace.load();
    return t && Qpc() - t < g_qpf.QuadPart / 4;
}
// v2: o limitador do Present continua dando o ritmo (frames lisos). A logica so espera ate
// (proximo inicio de render - folga), com folga = maior duracao recente da logica + 1,5 ms.
static std::atomic<int64_t> g_tickDurMax{0};   // maior duracao recente de um passo da logica (qpc), decai devagar
static void LowLatencyPace() {
    if (!g_cfg.lowLatency || !g_limiterOn) return;
    const float fps = LimiterFps();
    if (fps <= 0.f || nioh1fix::runtime::IsThirtyFpsProfile()) return;
    const int64_t period = int64_t(double(g_qpf.QuadPart) / fps);
    const int64_t next = *(volatile int64_t*)&g_limNext;   // proximo inicio de frame liberado pelo limitador do Present
    int64_t now = Qpc();
    if (!next || next <= now) return;
    g_llLastPace = now;
    const int64_t head = std::min<int64_t>(g_tickDurMax.load() + g_qpf.QuadPart * 15 / 10000, period * 3 / 4);
    g_simNext = std::min(next - head, now + period);
    if (now < g_simNext) {
        if (!g_simTimer) g_simTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        const int64_t spin = int64_t(g_cfg.limiterSpinUs) * g_qpf.QuadPart / 1000000;
        const int64_t remain = g_simNext - now;
        if (g_simTimer && remain > spin) {
            LARGE_INTEGER due; due.QuadPart = -int64_t(QpcToUs(remain - spin)) * 10;
            if (SetWaitableTimerEx(g_simTimer, &due, 0, nullptr, nullptr, nullptr, 0)) WaitForSingleObject(g_simTimer, 100);
        }
        while (Qpc() < g_simNext) YieldProcessor();
        s_llWaitUs += QpcToUs(Qpc() - now);
    }
    g_simNext += period; s_llTicks++;
}
static std::atomic<int64_t> g_tickBegin{0}, g_tickEnd{0};   // ultimo passo da logica (so para o registro de quadros fora do ritmo)
// Scripts do cenario. Os roteiros das fases (nioh+0x8871C0) e dos objetos (nioh+0x94FD10: portas, relampagos, armadilhas) contam o
// tempo em passos do jogo, feitos para 60 por segundo. A 228 fps corriam 3,8x rapidos: o relampago piscava sem parar e a porta era
// retirada antes de terminar a animacao. O mesmo vale para os movimentos que eles pedem (nioh+0x95FFF0). Aqui andam 60 vezes por segundo.
static volatile LONG g_scriptTicks = 1;   // passos de 1/60 s neste passo do jogo; so a thread do jogo escreve, antes de tudo rodar
static std::atomic<uint64_t> s_scMission{0}, s_scObject{0}, s_scObjectRun{0}, s_scMissionRun{0};
typedef bool (*ScriptTick_t)(void*);
typedef void (*ScriptMove_t)(void*, float);
static ScriptTick_t g_missionTick = nullptr, g_objectTick = nullptr;
static ScriptMove_t g_objectMove = nullptr;
static void UpdateScriptTicks() {
    namespace rt = nioh1fix::runtime; static double acc = 0;
    if (rt::IsThirtyFpsProfile()) { acc = 0; g_scriptTicks = 1; return; }
    acc += std::clamp((double)rt::ReadTimingScale() * rt::gCameraMul, 0.0, 4.0);
    const LONG n = (LONG)(acc + 1e-4); acc -= n; g_scriptTicks = n;
}
// Roteiro da fase: roda em TODO passo, como no jogo original, para nao perder avisos que duram um passo so (ex.: o jogador
// renasceu -> tirar o cinza da morte e voltar o HUD). Nos passos que nao completam 1/60 s, os relogios dele sao devolvidos
// ao valor de antes, entao as esperas continuam contando 60 por segundo. Relogios: +0x0C, +0x14, +0x24 e +0x44 de cada sub-roteiro.
static bool SafeReadU(const void* p, uint32_t* v) { __try { *v = *(const volatile uint32_t*)p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
static void SafeWriteU(void* p, uint32_t v) { __try { *(volatile uint32_t*)p = v; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
struct ScriptClock { uint8_t* at; uint32_t v; };
static int CollectSubClocks(uint8_t* s, ScriptClock* out, int max) {
    int n = 0; __try {
        uint8_t* head = *(uint8_t**)(s + 0x40); if (!head) return 0;
        uint8_t* stack[64]; int sp = 0; uint8_t* node = *(uint8_t**)(head + 8);   // raiz
        for (int guard = 0; guard < 4096 && (sp || (node && !node[0x19])); guard++) {
            if (node && !node[0x19]) { if (sp == 64) break; stack[sp++] = node; node = *(uint8_t**)node; continue; }
            node = stack[--sp]; if (n < max) { out[n].at = node + 0x44; out[n].v = *(uint32_t*)(node + 0x44); n++; }
            node = *(uint8_t**)(node + 0x10);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return n;
}
static std::atomic<uint64_t> s_scMissionHeld{0};
static bool h_MissionTick(void* s) {
    s_scMission++; const LONG ticks = g_scriptTicks;
    if (!g_cfg.scripts60) { s_scMissionRun++; return g_missionTick(s); }
    if (g_cfg.scripts60 == 1 || ticks > 0) { bool r = true; for (LONG i = ticks; i > 0; i--) { s_scMissionRun++; r = g_missionTick(s); } return r; }
    auto* p = (uint8_t*)s; static const int offs[3] = { 0x0C, 0x14, 0x24 }; uint32_t main[3]{}; ScriptClock sub[64]; bool okMain = true;
    for (int k = 0; k < 3; k++) okMain &= SafeReadU(p + offs[k], &main[k]);
    const int ns = CollectSubClocks(p, sub, 64);
    const bool r = g_missionTick(s); s_scMissionRun++; s_scMissionHeld++;
    if (okMain) for (int k = 0; k < 3; k++) { uint32_t now; if (SafeReadU(p + offs[k], &now) && now == main[k] + 1) SafeWriteU(p + offs[k], main[k]); }
    if (ns) { ScriptClock cur[64]; const int nc = CollectSubClocks(p, cur, 64);   // so os sub-roteiros que ainda existem e andaram 1
        for (int i = 0; i < nc; i++) for (int j = 0; j < ns; j++) if (cur[i].at == sub[j].at && cur[i].v == sub[j].v + 1) { SafeWriteU(cur[i].at, sub[j].v); break; } }
    return r;
}

// Interacao (santuario, porta): o objeto (dono do roteiro = [roteiro+0x28], com [dono+0x78] == roteiro) tem areas de
// interacao em [dono+0x98] (0x120 bytes cada) e a area que ele espera em [dono+0x30C]. Quando o jogador interage, o byte +0x2A
// da area fica ligado por um passo so; o roteiro pergunta por ele (Interaction::IsInteraction). Com o roteiro a 60/s, a
// 228 fps esse passo era perdido 3 vezes em 4 e o santuario nao abria o menu. Aqui o aviso fica guardado ate o proximo
// 1/60 s do roteiro, que o ve ligado uma vez, como no jogo original. Nada roda a mais.
static LONG s_scInteract = 0;
// 4 areas por objeto (o bloco tem 0x4D0 bytes: 0x20 de cabecalho + 4 x 0x120). Guarda quais areas ligaram fora do 1/60 s.
struct HeldArea { void* s; uint8_t mask; };
static HeldArea g_heldArea[64]; static int g_heldAreas = 0; static LONG s_areaSeen = 0;
static uint8_t* AreaBase(void* s) {
    __try { uint8_t* x = *(uint8_t**)((uint8_t*)s + 0x28); if (!x || *(void**)(x + 0x78) != s) return nullptr; return *(uint8_t**)(x + 0x98); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}
static uint8_t AreaMask(uint8_t* a) { uint8_t m = 0; __try { for (int i = 0; i < 4; i++) if (a[0x20 + i * 0x120 + 0x0A]) m |= 1 << i; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } return m; }
static bool h_ObjectTick(void* s) { s_scObject++; if (!g_cfg.scripts60) return g_objectTick(s);
    if (g_cfg.holdInteract) {
        uint8_t* a = AreaBase(s); const uint8_t now = a ? AreaMask(a) : 0; int at = -1;
        if (now) InterlockedIncrement(&s_areaSeen);
        for (int i = 0; i < g_heldAreas; i++) if (g_heldArea[i].s == s) { at = i; break; }
        if (g_scriptTicks == 0) {
            if (now) { if (at < 0 && g_heldAreas < 64) g_heldArea[g_heldAreas++] = { s, now }; else if (at >= 0) g_heldArea[at].mask |= now; }
            return true;
        }
        if (at >= 0) {
            const uint8_t add = g_heldArea[at].mask & ~now; g_heldArea[at] = g_heldArea[--g_heldAreas];
            if (a && add) { InterlockedIncrement(&s_scInteract);
                for (int i = 0; i < 4; i++) if (add & (1 << i)) a[0x20 + i * 0x120 + 0x0A] = 1;
                bool r = true; for (LONG i = g_scriptTicks; i > 0 && r; i--) { s_scObjectRun++; r = g_objectTick(s); }
                for (int i = 0; i < 4; i++) if ((add & (1 << i)) && a[0x20 + i * 0x120 + 0x0A] == 1) a[0x20 + i * 0x120 + 0x0A] = 0;
                return r; }
        }
    }
    bool r = true; for (LONG i = g_scriptTicks; i > 0 && r; i--) { s_scObjectRun++; r = g_objectTick(s); } return r; }
static void h_ObjectMove(void* m, float frames) { if (!g_cfg.scripts60) { g_objectMove(m, frames); return; } for (LONG i = g_scriptTicks; i > 0; i--) g_objectMove(m, frames); }
static void PatchScripts(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.fps120 || !g_cfg.worldTime) return;
    struct { uint32_t at, op, to; int stub; } const sites[] = {   // at = instrucao, op = bytes antes do deslocamento
        { 0x882123, 1, 0x8871C0, 0 }, { 0xE33C86, 1, 0x94FD10, 1 }, { 0xE33F29, 1, 0x94FD10, 1 }, { 0xE37302, 1, 0x94FD10, 1 }, { 0x77F599, 2, 0x94FD10, 1 }, { 0xE3679B, 1, 0x95FFF0, 2 } };
    for (auto& s : sites) {
        const uint8_t* p = base + s.at; const bool op = s.op == 1 ? p[0] == 0xE8 : p[0] == 0x0F && p[1] == 0x85;
        if (!op || (uint32_t)(p + s.op + 4 + *(const int32_t*)(p + s.op) - base) != s.to) { Log("Scripts: codigo diferente em nioh+0x%X -> ritmo original", s.at); return; }
    }
    g_missionTick = (ScriptTick_t)(base + 0x8871C0); g_objectTick = (ScriptTick_t)(base + 0x94FD10); g_objectMove = (ScriptMove_t)(base + 0x95FFF0);
    void* const to[] = { (void*)&h_MissionTick, (void*)&h_ObjectTick, (void*)&h_ObjectMove };
    for (int i = 0; i < 3; i++) { uint8_t* m = mem + i * 16; m[0] = 0xFF; m[1] = 0x25; *(int32_t*)(m + 2) = 0; *(uint64_t*)(m + 6) = (uint64_t)to[i]; }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    int n = 0;
    for (auto& s : sites) {
        uint8_t* p = base + s.at + s.op; DWORD old; if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old)) continue;
        *(int32_t*)p = (int32_t)(mem + s.stub * 16 - (p + 4)); VirtualProtect(p, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 4); n++;
    }
    Log("Scripts: modo %d (0 = original, 1 = fase e objetos a 60/s, 2 = fase em todo passo com relogio a 60/s) (%d de %d pontos)", g_cfg.scripts60, n, (int)std::size(sites));
}
static bool __fastcall h_GameTick(void* obj) {
    UpdateScriptTicks();
    s_gameTicks++;
    if (!g_gameTid.load()) g_gameTid = GetCurrentThreadId();
    if (g_cfg.tickLock > 0 && g_presentEvt && !nioh1fix::runtime::IsThirtyFpsProfile()) {
        const LONG64 lead = g_cfg.tickLead;
        LONG64 p = InterlockedCompareExchange64(&g_presentCount, 0, 0) * g_cfg.tickLock;
        if (g_tickCount < p - g_cfg.tickLock) g_tickCount = p - g_cfg.tickLock;   // sem rajadas de recuperacao
        if (g_tickCount >= p + lead * g_cfg.tickLock) {
            s_tickWaits++;
            int64_t until = Qpc() + g_qpf.QuadPart / 40;   // no maximo 25 ms
            while (g_tickCount >= InterlockedCompareExchange64(&g_presentCount, 0, 0) * g_cfg.tickLock + lead * g_cfg.tickLock) {
                int64_t left = until - Qpc();
                if (left <= 0) { s_tickTimeouts++; g_tickCount = InterlockedCompareExchange64(&g_presentCount, 0, 0) * g_cfg.tickLock; break; }
                WaitForSingleObject(g_presentEvt, (DWORD)(left * 1000 / g_qpf.QuadPart) + 1);
            }
        }
        g_tickCount++;
    }
    const int64_t ts = Qpc();
    g_lastTickStart = ts;
    g_tickBegin = ts; const bool r = g_gameTickOrig(obj); g_tickEnd = Qpc();
    { const int64_t d = Qpc() - ts, cur = g_tickDurMax.load();   // maior duracao recente (decai ~1% por passo)
      if (d < g_qpf.QuadPart / 20) g_tickDurMax = d > cur ? d : cur - cur / 100; }
    return r;
}
static void TickLockOnPresent() {
    InterlockedIncrement64(&g_presentCount);
    if (g_presentEvt) SetEvent(g_presentEvt);
}// Kusarigama: as rotinas da corrente (nioh+0x7916D0) e do peso (nioh+0x792510) so trabalham quando o passo do
// frame e >= 1.0 (1 = 1/60 s). Acima de 60 fps o passo e sempre menor, e a arma ficava parada, invisivel ou sem acertar.
// Corrente: so copia a pose da animacao -> todo frame. Peso: fisica por passo (gravidade e velocidade sem dt)
// -> 60 vezes por segundo, com a posicao interpolada entre os passos e presa ao ponto atual da corrente.
typedef void (*ChainPart_t)(void* st, const float* step);
static ChainPart_t g_chainOrig = nullptr, g_chainBody = nullptr, g_chainTail = nullptr;
static uint8_t* (*g_modelBone)(void* model, int64_t bone) = nullptr;
static volatile LONG g_chainMode = 0;        // 0 = corrigido, 1 = sem interpolar, 2 = original (so o teste muda)
static volatile LONG s_chainCalls = 0, s_chainTicks = 0, s_chainStopped = 0;
struct ChainEntry { void* st; int64_t last; double acc; bool valid; float pos[2][5][4]; float rot[2][5][16]; };
static ChainEntry g_chainTab[64]; static SRWLOCK g_chainLock = SRWLOCK_INIT;
static ChainEntry* ChainFind(void* st) {     // cada arma e atualizada por uma thread so; a trava protege a tabela
    const int64_t now = Qpc();
    AcquireSRWLockExclusive(&g_chainLock);
    ChainEntry* e = nullptr; ChainEntry* old = g_chainTab;
    for (auto& x : g_chainTab) { if (x.st == st) { e = &x; break; } if (x.last < old->last) old = &x; }
    if (!e) { e = old; e->st = st; e->last = 0; }
    if (now - e->last > g_qpf.QuadPart / 4) { e->acc = 1.0; e->valid = false; }   // nova ou parada ha 250 ms
    e->last = now;
    ReleaseSRWLockExclusive(&g_chainLock);
    return e;
}
static bool ChainAnchor(uint8_t* st, float* out) {   // mesmo ponto que o jogo usa para prender o peso (nioh+0x792819)
    uint8_t* obj = *(uint8_t**)st; if (!obj) return false;
    uint8_t* owner = *(uint8_t**)(obj + 0x1A8);
    uint8_t* from = owner && st[0x1458] ? owner : obj;
    void* model = *(void**)(from + 0x18);
    uint8_t* m = model ? g_modelBone(model, from == owner ? 0x6D : 0x1F) : nullptr;
    if (model && !m) return false;
    memcpy(out, m ? m + 0x30 : from + 0xF0, 12);
    return std::isfinite(out[0]) && std::isfinite(out[1]) && std::isfinite(out[2]);
}
// ---- registro do teste da kusarigama ([Debug] KusarigamaTest=1): eventos da corrente, efeitos pedidos e posicao do peso ----
static bool g_chainTest = false;
static volatile LONG g_chainTrace = 0;       // frames que ainda serao registrados depois de um evento
static void (*g_chainEventOrig)(void*, int) = nullptr;
typedef void* (*FxRequest_t)(void*, void*, uint32_t, const void*, const float*, void*, void*, char, int);
static FxRequest_t g_fxOrig = nullptr;
static void h_ChainEvent(void* st, int ev) {
    const int b = *(int*)((uint8_t*)st + 8), c = *(int*)((uint8_t*)st + 0xC);
    g_chainEventOrig(st, ev);
    const int b2 = *(int*)((uint8_t*)st + 8), c2 = *(int*)((uint8_t*)st + 0xC);
    if (b != b2 || c != c2) { InterlockedExchange(&g_chainTrace, 150); Log("CORRENTE %p evento %d: corrente %d->%d peso %d->%d", st, ev, b, b2, c, c2); }
}
static void* h_FxRequest(void* m, void* out, uint32_t id, const void* name, const float* mtx, void* obj, void* a7, char a8, int a9) {
    if (g_chainTrace > 0) {
        void* fr[6]{}; const USHORT n = RtlCaptureStackBackTrace(1, 6, fr, nullptr); const auto base = (uintptr_t)GetModuleHandleW(nullptr);
        char who[96]{}; int len = 0; for (USHORT i = 0; i < n && i < 5; i++) len += sprintf_s(who + len, sizeof(who) - len, " %llX", (unsigned long long)((uintptr_t)fr[i] - base) & 0xFFFFFFFFFFull);
        Log("EFEITO id=%u obj=%p pos=(%.1f %.1f %.1f) de%s", id, obj, mtx ? mtx[12] : 0.f, mtx ? mtx[13] : 0.f, mtx ? mtx[14] : 0.f, who);
    }
    return g_fxOrig(m, out, id, name, mtx, obj, a7, a8, a9);
}
static void ChainTrace(uint8_t* st, float step, double expected) {
    if (!g_chainTest || g_chainTrace <= 0) return;
    InterlockedDecrement(&g_chainTrace);
    uint8_t* obj = *(uint8_t**)st; uint8_t* owner = *(uint8_t**)(obj + 0x1A8); void* model = *(void**)(obj + 0x18);
    uint8_t* w = model ? g_modelBone(model, 0x65) : nullptr; uint8_t* h = model ? g_modelBone(model, 0x1F) : nullptr;
    const float zero[16]{}; const float* p = w ? (float*)(w + 0x30) : zero; const float* q = h ? (float*)(h + 0x30) : zero;
    const float* o = (float*)(owner + 0xF0); const float* v = (float*)(st + 0x1420);
    Log("PESO %p %d/%d passo=%.3f/%.3f dono=(%.1f %.1f %.1f) peso=(%.1f %.1f %.1f) inicio=(%.1f %.1f %.1f) vel=(%.2f %.2f %.2f)", st, *(int*)(st + 8), *(int*)(st + 0xC), step, expected,
        o[0], o[1], o[2], p[0] - o[0], p[1] - o[1], p[2] - o[2], q[0] - o[0], q[1] - o[1], q[2] - o[2], v[0], v[1], v[2]);
}
static void ChainUpdateFixed(void* state, const float* step);
static void h_ChainUpdate(void* state, const float* step) {
    ChainUpdateFixed(state, step);
    if (g_chainTest && *(uint8_t**)state && *(uint8_t**)(*(uint8_t**)state + 0x1A8)) ChainTrace((uint8_t*)state, *step, 60.0 / (double)nioh1fix::runtime::GetGameplayReferenceFps());
}
static void ChainUpdateFixed(void* state, const float* step) {
    auto* st = (uint8_t*)state;
    if (g_chainMode == 2 || !*(uint8_t**)st || !*(uint8_t**)(*(uint8_t**)st + 0x1A8)) { g_chainOrig(state, step); return; }
    const double expected = 60.0 / (double)nioh1fix::runtime::GetGameplayReferenceFps();
    if (!(*step >= expected * 0.75)) { InterlockedIncrement(&s_chainStopped); g_chainOrig(state, step); return; }   // pausa ou golpe congelado: parada, como no original
    InterlockedIncrement(&s_chainCalls);
    const float one = 1.0f, zero = 0.0f;
    ChainEntry* e = ChainFind(state);
    e->acc += expected;
    const bool tick = e->acc >= 0.999;
    if (tick) { e->acc = std::clamp(e->acc - 1.0, 0.0, 0.999); InterlockedIncrement(&s_chainTicks); }
    g_chainBody(state, &one);
    const int mode = *(int*)(st + 0xC);
    const bool physics = mode == 1 || mode == 4;
    float anchor[3]; const bool hasAnchor = ChainAnchor(st, anchor);
    uint8_t keep[0x30];                      // velocidade (+1420), posicao anterior (+1430) e do dono (+1440): so mudam no passo
    if (tick || !physics) {
        memcpy(keep, st + 0x1420, sizeof(keep));
        g_chainTail(state, &one);
        if (tick) memcpy(st + 0x1440, *(uint8_t**)(*(uint8_t**)st + 0x1A8) + 0xF0, 16);
        else memcpy(st + 0x1420, keep, sizeof(keep));
    }
    if (!hasAnchor) { e->valid = false; if (tick || !physics) return; }
    if (tick && hasAnchor) {
        memcpy(e->pos[0], e->pos[1], sizeof(e->pos[0])); memcpy(e->rot[0], e->rot[1], sizeof(e->rot[0]));
        memcpy(e->pos[1], st + 0x1100, sizeof(e->pos[1])); memcpy(e->rot[1], st + 0x1150, sizeof(e->rot[1]));
        for (auto& p : e->pos[1]) for (int k = 0; k < 3; k++) p[k] -= anchor[k];
        if (!e->valid) { memcpy(e->pos[0], e->pos[1], sizeof(e->pos[0])); memcpy(e->rot[0], e->rot[1], sizeof(e->rot[0])); e->valid = true; }
    }
    if (!physics || expected > 0.99) return;
    if (tick && g_chainMode == 1) return;
    uint8_t pose[0x190]; memcpy(pose, st + 0x1100, sizeof(pose)); memcpy(keep, st + 0x1420, sizeof(keep));
    if (e->valid) {
        const float a = g_chainMode == 1 ? 1.0f : (float)e->acc;
        auto* p = (float*)(st + 0x1100); auto* r = (float*)(st + 0x1150);
        for (int i = 0; i < 5; i++) {
            for (int k = 0; k < 3; k++) p[i * 4 + k] = anchor[k] + e->pos[0][i][k] + (e->pos[1][i][k] - e->pos[0][i][k]) * a;
            for (int row = 0; row < 3; row++) {
                const float* x = &e->rot[0][i][row * 4]; const float* y = &e->rot[1][i][row * 4]; float* o = r + i * 16 + row * 4;
                const float yy = y[0] * y[0] + y[1] * y[1] + y[2] * y[2], xy = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
                if (!(xy > 0.2f * yy)) { memcpy(o, y, 12); continue; }   // giro grande demais para interpolar
                float v[3]; for (int k = 0; k < 3; k++) v[k] = x[k] + (y[k] - x[k]) * a;
                const float s = std::sqrt(yy / (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
                for (int k = 0; k < 3; k++) o[k] = v[k] * s;
            }
        }
    }
    g_chainTail(state, &zero);               // passo < 1: o jogo so escreve a pose nos ossos
    memcpy(st + 0x1100, pose, sizeof(pose)); memcpy(st + 0x1420, keep, sizeof(keep));
}
static void PatchChain(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.fps120 || !GetPrivateProfileIntW(L"Fps120", L"KusarigamaFix", 1, GamePath(L"NiohStutterFix.ini").c_str())) return;
    static const struct { uint32_t call, target; } chk[] = { { 0x77B94B, 0x794F00 }, { 0x794F10, 0x7916D0 }, { 0x794F1B, 0x792510 } };
    for (auto& p : chk) { uint8_t* c = base + p.call; if (c[0] != 0xE8 || (uint32_t)(c + 5 + *(int32_t*)(c + 1) - base) != p.target) { Log("Kusarigama: ponto nioh+0x%X diferente -> correcao desligada", p.call); return; } }
    static const uint8_t bone[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xFA };
    if (memcmp(base + 0x6EFDE0, bone, sizeof(bone))) { Log("Kusarigama: rotina de ossos diferente -> correcao desligada"); return; }
    g_chainOrig = (ChainPart_t)(base + 0x794F00); g_chainBody = (ChainPart_t)(base + 0x7916D0); g_chainTail = (ChainPart_t)(base + 0x792510);
    g_modelBone = (uint8_t*(*)(void*, int64_t))(base + 0x6EFDE0);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_ChainUpdate;
    FlushInstructionCache(GetCurrentProcess(), mem, 16);
    uint8_t* c = base + 0x77B94B; DWORD old;
    if (!VirtualProtect(c, 5, PAGE_EXECUTE_READWRITE, &old)) return;
    *(int32_t*)(c + 1) = (int32_t)(mem - (c + 5));
    VirtualProtect(c, 5, old, &old); FlushInstructionCache(GetCurrentProcess(), c, 5);
    Log("Kusarigama: corrente e peso corrigidos para mais de 60 fps");
    g_chainTest = g_cfg.log && GetPrivateProfileIntW(L"Debug", L"KusarigamaTest", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    if (!g_chainTest) return;
    static const struct { uint32_t at, target; uint8_t op; int slot; } pts[] = { { 0x76B339, 0x793E10, 0xE9, 0 }, { 0x83FFF5, 0x83F500, 0xE8, 1 }, { 0x841047, 0x83F500, 0xE8, 1 },
        { 0x8410B5, 0x83F500, 0xE8, 1 }, { 0x841126, 0x83F500, 0xE8, 1 }, { 0x84116B, 0x83F500, 0xE8, 1 }, { 0x8411D8, 0x83F500, 0xE8, 1 } };
    for (auto& p : pts) { uint8_t* a = base + p.at; if (a[0] != p.op || (uint32_t)(a + 5 + *(int32_t*)(a + 1) - base) != p.target) { Log("Kusarigama: registro desligado (nioh+0x%X)", p.at); return; } }
    g_chainEventOrig = (void(*)(void*, int))(base + 0x793E10); g_fxOrig = (FxRequest_t)(base + 0x83F500);
    const uint64_t dst[2] = { (uint64_t)&h_ChainEvent, (uint64_t)&h_FxRequest };
    for (int i = 0; i < 2; i++) { uint8_t* m = mem + 16 + i * 16; m[0] = 0xFF; m[1] = 0x25; *(int32_t*)(m + 2) = 0; *(uint64_t*)(m + 6) = dst[i]; }
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    for (auto& p : pts) {
        uint8_t* a = base + p.at; DWORD o2; if (!VirtualProtect(a, 5, PAGE_EXECUTE_READWRITE, &o2)) continue;
        *(int32_t*)(a + 1) = (int32_t)(mem + 16 + p.slot * 16 - (a + 5));
        VirtualProtect(a, 5, o2, &o2); FlushInstructionCache(GetCurrentProcess(), a, 5);
    }
    Log("Kusarigama: registro ligado");
}
// Pose entre dois quadros da animacao (ver pose_fix.hpp) e tempo da camera
static posefix::CurveEval_t g_curveEval = nullptr;
static volatile LONG s_poseFixed = 0, s_poseLogged = 0;
static volatile LONG s_poseHeld = 0;
// So no teste: grava uma vez cada animacao com troca em grupo, para conferir as poses fora do jogo
static void PoseDump(const uint8_t* clip) {
    static const void* done[24]; static int count = 0; static SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    bool skip = count >= 24; for (int i = 0; i < count && !skip; i++) skip = done[i] == clip;
    const int id = count; if (!skip) done[count++] = clip;
    ReleaseSRWLockExclusive(&lock);
    if (skip) return;
    const uint32_t bones = *(const uint16_t*)(clip + 0x20); const uint32_t* index = *(const uint32_t* const*)(clip + 0x30); const uint8_t* data = *(const uint8_t* const*)(clip + 0x38);
    uint32_t dataEnd = 0, keys = 0;
    for (uint32_t i = 0; i < bones; i++) {
        uint32_t at = (index[i] >> 16) * 4;
        for (uint32_t c = index[i] & 0xF; c; c--) { const auto* t = (const uint16_t*)(data + at); const uint32_t n = t[1]; keys = std::max(keys, *(const uint32_t*)(t + 2) + std::max(n, 1u)); at += 8 + (n + 1) / 2 * 4; }
        dataEnd = std::max(dataEnd, at);
    }
    const uint32_t head[4] = { 0x45534F50, bones, dataEnd, keys };
    wchar_t name[64]; swprintf_s(name, L"_NiohStutterFix\\pose_clipe_%02d.bin", id);
    FILE* f = _wfsopen(GamePath(name).c_str(), L"wb", _SH_DENYNO); if (!f) return;
    fwrite(head, 1, sizeof(head), f); fwrite(clip, 1, 0x48, f); fwrite(index, 4, bones, f); fwrite(data, 1, dataEnd, f); fwrite(*(const uint8_t* const*)(clip + 0x40), 32, keys, f); fclose(f);
    Log("POSE clipe %p gravado: %d (%u ossos, %u quadros)", clip, id, bones, (unsigned)*(const uint16_t*)(clip + 0x1C));
}
static void h_PoseRotation(const uint8_t* clip, float* out, const uint16_t* track, uint32_t time) {
    if (g_testMode == 3) { const auto s = posefix::Find(clip, track, time); g_curveEval(out, s.key, (float)s.delta, (float)(s.len << 16)); return; }
    float off = 0;
    const auto how = posefix::Sample(g_curveEval, clip, out, track, time, &off);
    if (how == posefix::kOriginal || !g_chainTest) return;
    InterlockedIncrement(&s_poseFixed);
    if (how == posefix::kWhole) InterlockedIncrement(&s_poseHeld);
    if (g_chainTrace <= 0) return;
    if (InterlockedIncrement(&s_poseLogged) <= 1500)
        Log("POSE clipe %p fps=%.0f quadro=%.2f curva=%u corrigida em %.0f graus (%s)", clip, *(const float*)(clip + 0x18), time / 65536.0, (unsigned)track[1], off * 57.29578f, how == posefix::kWhole ? "grupo" : "sozinha");
    if (how == posefix::kWhole) PoseDump(clip);
}
static bool PatchJump(uint8_t* at, const uint8_t* expect, size_t n, uint8_t* to, uint8_t op) {
    if (memcmp(at, expect, n)) return false;
    DWORD old; if (!VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    uint8_t b[16]; memset(b, 0x90, sizeof(b)); b[0] = op; *(int32_t*)(b + 1) = (int32_t)(to - (at + 5)); memcpy(at, b, n);
    VirtualProtect(at, n, old, &old); FlushInstructionCache(GetCurrentProcess(), at, n);
    return true;
}
static void PatchPose(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.fps120 || !GetPrivateProfileIntW(L"Fps120", L"PoseFix", 1, GamePath(L"NiohStutterFix.ini").c_str())) return;
    static const uint8_t sample[] = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18 }, eval[] = { 0x48, 0x83, 0xEC, 0x28, 0x4C, 0x8B, 0x02 };
    if (memcmp(base + 0x350520, sample, sizeof(sample)) || memcmp(base + 0x34E7C0, eval, sizeof(eval))) { Log("Pose: rotina diferente -> correcao desligada"); return; }
    g_curveEval = (posefix::CurveEval_t)(base + 0x34E7C0);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_PoseRotation;
    FlushInstructionCache(GetCurrentProcess(), mem, 16);
    int ok = 0;
    for (uint32_t p : { 0x34FE35u, 0x34FF89u }) {   // as duas leituras de rotacao usadas para montar a pose
        uint8_t e[5] = { 0xE8 }; *(int32_t*)(e + 1) = (int32_t)(0x350520 - (p + 5));
        ok += PatchJump(base + p, e, 5, mem, 0xE8);
    }
    Log("Pose: rotacao entre quadros corrigida (%d de 2 pontos)", ok);
}
// [Debug] AnimCamLog=1 (so com Log=1): registra a camera das execucoes a cada passo (olho, alvo e distancia), para achar
// onde ela sai do angulo perto de parede. AnimationCameraMode::Update = vtable nioh+0x11EE1D0, slot 4 (nioh+0x84BED0).
typedef uint64_t(__fastcall* AnimCamUpdate_t)(void*, uint8_t*, float, void*);
static AnimCamUpdate_t g_animCamUpdate = nullptr, g_gameCamUpd2 = nullptr;
// Camera dos golpes em par: quando o jogo desfaz o teleporte e empurra os personagens, ele leva a camera junto
// (nioh+0x9175C0/0x9175E0 -> 0x84DCF0/0x84DD50), mas so se a camera do golpe ja estiver no topo (tipo 3). Com o fps alto o
// empurrao chega no quadro antes dela entrar e se perde: a camera fica no lugar do golpe, metros longe deles.
// [Fps120] CamFollowPush=1: o empurrao perdido fica guardado e entra no primeiro quadro da camera do golpe.
static bool g_camPushFix = false; static float g_pendE[4], g_pendF[4]; static bool g_pendOn = false; static ULONGLONG g_pendT = 0;
static uint8_t* g_camBase = nullptr; static LONG s_camPend = 0; static float g_pushAcc[4]; static bool g_pushOn = false; static LONG s_camPushOwner = 0;
typedef void(__fastcall* ModeShift_t)(void*, const float*);
static ULONGLONG g_acamLast = 0; static uint64_t g_acamStartFrame = 0; static bool g_acamOn = false;
static void CamLine(const char* tag, void* self, uint8_t* cam, float dt, const float* e0, bool anim);
// registro com memoria: fora das cenas guarda as ultimas linhas e, quando uma execucao comeca, grava o que veio antes
static bool g_acamDbg = false; static char g_camRing[4096][168]; static ULONGLONG g_acRingT[4096]; static unsigned g_acRingN = 0;
static void DLog(const char* fmt, ...) {
    if (!g_acamDbg) return; char b[168]; va_list a; va_start(a, fmt); _vsnprintf_s(b, sizeof(b), _TRUNCATE, fmt, a); va_end(a);
    if (GetTickCount64() - g_acamLast < 1500) { Log("%s", b); return; }
    const unsigned i = g_acRingN++ & 4095; memcpy(g_camRing[i], b, sizeof(b)); g_acRingT[i] = GetTickCount64();
}
static void DumpRing() {
    const ULONGLONG now = GetTickCount64(); const unsigned n = g_acRingN < 4096 ? g_acRingN : 4096;
    for (unsigned k = g_acRingN - n; k != g_acRingN; k++) { const unsigned i = k & 4095; if (now - g_acRingT[i] < 700) Log("PRE -%llums %s", now - g_acRingT[i], g_camRing[i]); }
    g_acRingN = 0;
}
static uint64_t __fastcall h_GameCamLog(void* self, uint8_t* cam, float dt, void* b) {
    float e0[4] = {}; __try { memcpy(e0, cam + 0x10, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    const uint64_t r = g_gameCamUpd2(self, cam, dt, b);
    if (GetTickCount64() - g_acamLast < 4000) CamLine("GCAM", self, cam, dt, e0, false);
    return r;
}
static uint64_t __fastcall h_AnimCamUpdate(void* self, uint8_t* cam, float dt, void* b) {
    float e0[4] = {}; __try { memcpy(e0, cam + 0x10, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (GetTickCount64() - g_acamLast > 1000) { g_acamStartFrame = g_frameNo.load(); if (g_acamDbg) DumpRing(); }
    if (g_pushOn) { namespace rt = nioh1fix::runtime;
        const float stp = rt::IsThirtyFpsProfile() ? 2.0f : (float)(rt::ReadTimingScale() * rt::gCameraMul);
        if ((float)(g_frameNo.load() - g_acamStartFrame) * stp >= 2.0f) { g_pushOn = false;
            g_pushAcc[1] = 0.0f;   // so na horizontal: a altura do empurrao jogava a camera para baixo, olhando de baixo para cima
            const float m = sqrtf(g_pushAcc[0] * g_pushAcc[0] + g_pushAcc[1] * g_pushAcc[1] + g_pushAcc[2] * g_pushAcc[2]);
            if (m > 30.0f) __try { ((ModeShift_t)(g_camBase + 0x84BC20))(self, g_pushAcc);
                const LONG k = InterlockedIncrement(&s_camPushOwner);
                if (k <= 50) Log("CamFollowPush: saldo de %.0f cm dos empurroes do comeco levado para a camera (%ld)", m, k);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
            DLog("SHIFT saldo %.2f %.2f %.2f", g_pushAcc[0], g_pushAcc[1], g_pushAcc[2]); } }
    if (g_pendOn) { g_pendOn = false;
        if (GetTickCount64() - g_pendT < 150) __try {
            ((ModeShift_t)(g_camBase + 0x84BC20))(self, g_pendE); ((ModeShift_t)(g_camBase + 0x84BC90))(self, g_pendF);
            const LONG k = InterlockedIncrement(&s_camPend);
            if (k <= 50) Log("CamFollowPush: empurrao de %.0f cm aplicado na camera do golpe (%ld)", sqrtf(g_pendF[0]*g_pendF[0]+g_pendF[1]*g_pendF[1]+g_pendF[2]*g_pendF[2]) + sqrtf(g_pendE[0]*g_pendE[0]+g_pendE[1]*g_pendE[1]+g_pendE[2]*g_pendE[2]), k);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
        memset(g_pendE, 0, 16); memset(g_pendF, 0, 16); }
    const uint64_t r = g_animCamUpdate(self, cam, dt, b); g_acamLast = GetTickCount64();
    if (g_acamDbg) CamLine("ACAM", self, cam, dt, e0, true);
    return r;
}
static void CamLine(const char* tag, void* self, uint8_t* cam, float dt, const float* e0, bool anim) {
    static LONG n = 0; static float last[3] = {};
    __try { const float* e = (const float*)(cam + 0x10); const float* t = (const float*)(cam + 0x20);
        const float d = sqrtf((e[0]-t[0])*(e[0]-t[0]) + (e[1]-t[1])*(e[1]-t[1]) + (e[2]-t[2])*(e[2]-t[2]));
        const float j = sqrtf((e[0]-last[0])*(e[0]-last[0]) + (e[1]-last[1])*(e[1]-last[1]) + (e[2]-last[2])*(e[2]-last[2]));
        if (n < 20000) { n++; Log("%s dt %.4f olho %.1f %.1f %.1f alvo %.1f %.1f %.1f dist %.1f salto %.1f (antes %.1f %.1f %.1f) quadro %.2f zoom %.3f", tag, dt, e[0], e[1], e[2], t[0], t[1], t[2], d, j, e0[0], e0[1], e0[2], anim ? *(const float*)((uint8_t*)self + 0x68) : 0.0f, *(const float*)(cam + 0x148)); }
        memcpy(last, e, 12); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
typedef void(__fastcall* CamShift_t)(void*, const float*);
static CamShift_t g_camShiftE = nullptr, g_camShiftF = nullptr; static uint8_t* g_acBase = nullptr;
static void CamShiftLog(char k, void* o, const float* v, void* ra) {
    static LONG n = 0; if (n++ > 200000) return;
    __try { DLog("SHIFT %c de nioh+0x%llX %.2f %.2f %.2f", k, (unsigned long long)((uint8_t*)ra - g_acBase), v[0], v[1], v[2]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
static int TopCamType() {   // tipo do modo no topo do gerenciador de camera; -1 se nao der para ler
    __try { uint8_t* m = *(uint8_t**)(g_camBase + 0x189F418); if (!m) return -1;
        void** b = *(void***)m; void** e = *(void***)(m + 8); if (e == b) return -1;
        void* top = e[-1]; typedef int(__fastcall* T_t)(void*); return ((T_t)(*(void***)top)[6])(top); } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
static bool PendShift(float* acc, void* o, const float* v, char k) {
    if (!g_camPushFix || !o) return false;
    __try { if (!*((uint8_t*)o + 0x34)) return false; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    const int t = TopCamType(); if (t == 3 || t < 0) return false;
    __try { if (!g_pendOn || GetTickCount64() - g_pendT > 150) { memset(g_pendE, 0, 16); memset(g_pendF, 0, 16); }
        acc[0] += v[0]; acc[1] += v[1]; acc[2] += v[2]; g_pendOn = true; g_pendT = GetTickCount64();
        DLog("SHIFT %c guardado (modo %d) %.2f %.2f %.2f", k, t, v[0], v[1], v[2]); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return true;
}
static void __fastcall h_CamShiftE(void* o, const float* v) { CamShiftLog('E', o, v, _ReturnAddress()); if (!PendShift(g_pendE, o, v, 'E')) g_camShiftE(o, v); }
// O empurrao do corrimao (nioh+0x76FD96) so vai para a camera se o personagem levado for o dono dela. Quando quem e levado
// e o inimigo, a camera do golpe fica no lugar do golpe e os dois ficam metros para tras. No comeco da execucao esse
// empurrao vai para a camera mesmo assim (pelo caminho que move o olho, nioh+0x84DCF0).
static void __fastcall h_CamShiftF(void* o, const float* v) {
    CamShiftLog('F', o, v, _ReturnAddress());
    namespace rt = nioh1fix::runtime;
    const float stp = rt::IsThirtyFpsProfile() ? 2.0f : (float)(rt::ReadTimingScale() * rt::gCameraMul);
    if (g_camPushFix && o && (uint8_t*)_ReturnAddress() == g_camBase + 0x76FD9B && GetTickCount64() - g_acamLast < 300
        && (float)(g_frameNo.load() - g_acamStartFrame) * stp < 2.0f) {
        bool own = true; float m = 0;
        __try { own = *((uint8_t*)o + 0x34) != 0; m = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (m > 0.0f) {   // todos os empurroes do comeco, do dono e do outro: o vai-e-vem entre os dois se anula no saldo
            // soma os empurroes do comeco (2 passos de 1/60 s) e aplica so o saldo no fim: vai-e-vem de um lado e do outro se anula
            if (!g_pushOn) { memset(g_pushAcc, 0, 16); g_pushOn = true; }
            g_pushAcc[0] += v[0]; g_pushAcc[1] += v[1]; g_pushAcc[2] += v[2];
            DLog("SHIFT F somado para a camera %.2f %.2f %.2f", v[0], v[1], v[2]);
            return;
        }
    }
    if (!PendShift(g_pendF, o, v, 'F')) g_camShiftF(o, v);
}
typedef float*(__fastcall* FollowPos_t)(void*, float*);
typedef void*(__fastcall* Ray_t)(void*, void*, void*, void*, void*, void*, uint8_t);
static FollowPos_t g_followPos = nullptr; static Ray_t g_ray = nullptr;
// idade da ligacao "personagem segue ponto": passos seguidos em que o jogo leu este ponto (0 = ligacao nova neste passo)
static struct FollowAge { void* o; uint64_t last; uint32_t age; } g_fAge[64]; static uint32_t g_curFollowAge = 0;
static float* __fastcall h_FollowPos(void* o, float* out) {
    float* r = g_followPos(o, out);
    { const uint64_t f = g_frameNo.load(); FollowAge* e = nullptr; FollowAge* old = &g_fAge[0];
      for (auto& x : g_fAge) { if (x.o == o) { e = &x; break; } if (x.last < old->last) old = &x; }
      if (!e) { e = old; e->o = o; e->age = 0; } else if (e->last + 1 == f) e->age++; else if (e->last != f) e->age = 0;
      e->last = f; g_curFollowAge = e->age; }
    if (g_acamDbg) { static void* lo[64]; static float lp[64][3]; int j = (int)(((uintptr_t)o >> 4) & 63); __try {
        const float d = fabsf(r[0] - lp[j][0]) + fabsf(r[1] - lp[j][1]) + fabsf(r[2] - lp[j][2]);
        if (lo[j] != o || d > 1.0f) DLog("FOLLOW %p %.1f %.1f %.1f idade %u passo %ld", o, r[0], r[1], r[2], g_curFollowAge, (long)g_scriptTicks);
        lo[j] = o; memcpy(lp[j], r, 12); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    return r;
}
// Golpes em par perto de parede: quando o ponto que o personagem segue salta mais de 35 cm num passo, o jogo traca um raio
// do lugar antigo ao novo e, se bater em parede, empurra o personagem de volta (nioh+0x76DE08 e nioh+0x76C721). No comeco
// de uma execucao os dois sao teleportados ao lugar do golpe; a 60 fps isso passa, mas com o fps alto o teste pega o
// teleporte inteiro (ate 3,6 m), bate no corrimao e devolve os dois, deixando a camera do golpe longe deles.
// [Fps120] TeleportPush=1: com o fps alto, salto de mais de 1 m num passo e teleporte, nao movimento -> sem empurrao.
static bool g_teleportFix = false; static LONG s_teleportSkip = 0;
// golpe com a ligacao ja existente: a 60 fps o teleporte e o reinicio da ligacao caem no mesmo passo; com o fps alto o
// teleporte chega 1-2 quadros antes do reinicio. Salto grande que bate: a decisao espera ate 1/60 s (posicao antiga
// guardada); se a ligacao reiniciar, vale o teleporte como a 60; se nao, o jogo confere e empurra como sempre.
static bool g_linkFix = false; static LONG s_linkSkip = 0, s_linkStart = 0, s_linkDefer = 0;
static struct LinkAge { uint8_t* c; uint64_t start, last, defer; float old[4], pos[4]; } g_link[64];
static LinkAge* g_wallCur = nullptr;
// [Fps120] PartnerReach=1: salto grande que bate na parede, com o fps alto. O lugar do golpe fica junto do outro personagem,
// que esta em pe no chao. Se do outro personagem ate o lugar do golpe nao ha parede, o lugar e do mesmo lado dele (na ponte)
// e o salto vale, como a 60 fps. Se ha parede (lugar fora da ponte), o jogo empurra de volta como sempre.
static bool g_reachFix = false; static LONG s_reach = 0, s_reachNo = 0;
static void* __fastcall h_FollowRay(void* a, void* b, void* c, void* d, void* e, void* f, uint8_t g) {
    if (g_teleportFix) { namespace rt = nioh1fix::runtime;
        const float step = rt::IsThirtyFpsProfile() ? 2.0f : (float)(rt::ReadTimingScale() * rt::gCameraMul);
        const float* p = (const float*)b; const float* q = (const float*)c;
        const float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        // a 60 fps o teleporte do golpe chega no passo seguinte ao inicio da camera da execucao e o jogo nao testa a parede
        // (registro: salto de 4-5 m sem raio); com o fps alto ele chega 1 a 2 quadros depois e o raio roda e bate no corrimao.
        // So nesse comeco da execucao (2 passos de 1/60 s) um salto grande e teleporte; fora dele a parede vale normal.
        const float since = (float)(g_frameNo.load() - g_acamStartFrame + 1) * step;
        if (step < 0.95f && g_acamOn && since <= 2.0f && dx * dx + dy * dy + dz * dz > 90.0f * 90.0f) {
            const LONG k = InterlockedIncrement(&s_teleportSkip);
            if (k <= 50) Log("TeleportPush: salto de %.0f cm no inicio da execucao tratado como teleporte (%ld)", sqrtf(dx * dx + dy * dy + dz * dz) + 10.0f, k);
            return nullptr;
        }
    }
    void* r = g_ray(a, b, c, d, e, f, g);
    if (r && g_reachFix && g_wallCur) { namespace rt = nioh1fix::runtime;
        const float stp = rt::IsThirtyFpsProfile() ? 2.0f : (float)(rt::ReadTimingScale() * rt::gCameraMul);
        const float* p = (const float*)b; const float* q = (const float*)c;
        const float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        if (stp < 0.95f && dx * dx + dy * dy + dz * dz > 80.0f * 80.0f) {
            // o outro personagem: quem tambem segue alguem neste quadro ou no anterior, o mais perto do lugar do golpe
            float pp[4] = {}; bool okp = false; float best = 400.0f * 400.0f; const uint64_t fn = g_frameNo.load();
            for (auto& x : g_link) { if (!x.c || &x == g_wallCur || x.last + 2 < fn) continue;
                const float ex = q[0] - x.pos[0], ey = q[1] - x.pos[1], ez = q[2] - x.pos[2]; const float d2 = ex * ex + ey * ey + ez * ez;
                if (d2 < best) { best = d2; memcpy(pp, x.pos, 16); okp = true; } }
            if (!okp) { const LONG k = InterlockedIncrement(&s_reachNo); if (k <= 50) Log("PartnerReach: salto de %.0f cm sem o outro personagem por perto (%ld)", sqrtf(dx * dx + dy * dy + dz * dz) + 10.0f, k); }
            if (okp) { const float ex = q[0] - pp[0], ey = q[1] - pp[1], ez = q[2] - pp[2]; const float dd = sqrtf(ex * ex + ey * ey + ez * ez);
                void* r2 = dd < 400.0f ? g_ray(a, pp, c, d, e, f, g) : r;
                if (!r2) { const LONG k = InterlockedIncrement(&s_reach);
                    if (k <= 50) Log("PartnerReach: salto de %.0f cm aceito, lugar a %.0f cm do outro sem parede no meio (%ld)", sqrtf(dx * dx + dy * dy + dz * dz) + 10.0f, dd, k);
                    DLog("REACH aceito %p", g_wallCur->c); g_wallCur = nullptr; return nullptr; }
                const LONG k = InterlockedIncrement(&s_reachNo);
                if (k <= 50) Log("PartnerReach: salto de %.0f cm recusado, parede entre o outro e o lugar (%.0f cm) (%ld)", sqrtf(dx * dx + dy * dy + dz * dz) + 10.0f, dd, k); }
        }
    }
    if (r && g_linkFix && g_wallCur) { namespace rt = nioh1fix::runtime; LinkAge* L = g_wallCur; g_wallCur = nullptr;
        const float* p = (const float*)b; const float* q = (const float*)c;
        const float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
        if (dx * dx + dy * dy + dz * dz > 80.0f * 80.0f) {
            if (!L->defer) { L->defer = g_frameNo.load(); __try { memcpy(L->old, L->c + 0x210, 16); } __except (EXCEPTION_EXECUTE_HANDLER) { L->defer = 0; } }
            if (L->defer) { const LONG k = InterlockedIncrement(&s_linkDefer);
                if (k <= 50) Log("LinkStart: salto de %.0f cm bateu, decisao adiada ate 1/60 s (%ld)", sqrtf(dx * dx + dy * dy + dz * dz) + 10.0f, k);
                DLog("LINK adiado %p", L->c); return nullptr; }
        }
    }
    g_wallCur = nullptr;
    if (g_acamDbg) { static LONG n = 0; if (n++ < 200000) __try { const float* p = (const float*)b; const float* q = (const float*)c;
        DLog("FOLLOWRAY %s idade %u nioh+0x%llX de %.1f %.1f %.1f ate %.1f %.1f %.1f", r ? "BATEU" : "livre", g_curFollowAge, (unsigned long long)((uint8_t*)_ReturnAddress() - g_acBase), p[0], p[1], p[2], q[0], q[1], q[2]); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    return r;
}
static void* DetourExact(uint8_t* p, const uint8_t* pro, size_t len, void* hook, const char* name);
typedef void(__fastcall* CharMove_t)(uint8_t*, float*);
static CharMove_t g_charMove = nullptr;
static void __fastcall h_CharMove(uint8_t* c, float* dt) {
    float p0[4] = {}; __try { memcpy(p0, c + 0x140, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    g_charMove(c, dt);
    if (GetTickCount64() - g_acamLast < 1500) { static LONG n = 0; if (n++ < 60000) __try { const float* p = (const float*)(c + 0x140);
        Log("CHAR %p dt %.3f pos %.1f %.1f %.1f andou %.1f %.1f %.1f segue %p", c, *dt, p[0], p[1], p[2], p[0]-p0[0], p[1]-p0[1], p[2]-p0[2], *(void**)(c + 0x250)); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
}
// Golpes em par (execucao, pulo por tras): CActModuleActionMotNode, slot 20 (nioh+0x701600), gruda um personagem no outro
// e leva a camera junto. O jogo foi feito para rodar isso a 60/s; com 1 passo por quadro a 228 fps a correcao briga com
// a colisao perto de parede e arrasta personagem e camera por metros. [Fps120] SyncAttach60=1 roda so nos passos de 1/60 s.
typedef void(__fastcall* SyncAttach_t)(void*, void*);
static SyncAttach_t g_syncAttach = nullptr; static LONG s_syncRun = 0, s_syncSkip = 0; static int g_syncMode = 1;
static bool NodePos(uint8_t* n, float* out) {   // como o jogo: [n+8] e a tabela, slot 0 devolve a posicao
    __try { if (!n) return false; auto** vt = *(void***)(n + 8); auto f = (const float* (__fastcall*)(void*))vt[0]; const float* m = f(n); if (!m) return false; memcpy(out, m, 12); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
static void __fastcall h_SyncAttach(void* a, void* b) {
    if (g_syncMode == 1 && g_scriptTicks <= 0) { s_syncSkip++; return; }
    s_syncRun++; g_syncAttach(a, b);
    if (g_syncMode >= 1 && g_acamDbg) { static LONG n = 0; if (n++ < 30000) { uint8_t* x = (uint8_t*)a; float p[3] = {}, q[3] = {}; uint8_t* l = nullptr; uint8_t* f = nullptr;
        __try { l = *(uint8_t**)(x + 0x50); f = *(uint8_t**)(x + 0x5B0); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        const bool okl = NodePos(l, p), okf = NodePos(f, q); if (!okf) return;
        DLog("SYNC %p lider %d %.1f %.1f %.1f outro %d %.1f %.1f %.1f passo %ld", a, okl, p[0], p[1], p[2], okf, q[0], q[1], q[2], (long)g_scriptTicks); } }
}
static void PatchSyncAttach(uint8_t* base) {
    g_syncMode = (int)GetPrivateProfileIntW(L"Fps120", L"SyncAttach60", 1, GamePath(L"NiohStutterFix.ini").c_str());
    if (!g_cfg.fps120 || !g_syncMode) return;
    auto** slot = (void**)(base + 0x11A3530 + 20 * 8);
    if (*slot != base + 0x701600) { Log("SyncAttach: tabela diferente -> sem correcao"); return; }
    DWORD old; if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) return;
    g_syncAttach = (SyncAttach_t)*slot; *slot = (void*)&h_SyncAttach; VirtualProtect(slot, 8, old, &old);
    Log("SyncAttach: modo %d (1 = golpes em par a 60/s, 2 = so registro)", g_syncMode);
}
static void PatchTeleportPush(uint8_t* base, uint8_t* mem) {
    g_teleportFix = g_cfg.fps120 && GetPrivateProfileIntW(L"Fps120", L"TeleportPush", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    const bool log = g_cfg.log && GetPrivateProfileIntW(L"Debug", L"AnimCamLog", 0, GamePath(L"NiohStutterFix.ini").c_str()); g_acamDbg = log;
    if (!g_teleportFix && !log) return;
    g_acBase = base; g_ray = (Ray_t)(base + 0x7D2BF0); g_followPos = (FollowPos_t)(base + 0x766050);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_FollowRay;
    mem[16] = 0xFF; mem[17] = 0x25; *(int32_t*)(mem + 18) = 0; *(uint64_t*)(mem + 22) = (uint64_t)&h_FollowPos;
    FlushInstructionCache(GetCurrentProcess(), mem, 32);
    int ok = 0;
    {   // inicio de cada execucao: a camera dela (AnimationCameraMode, slot 4) marca o quadro
        auto** slot = (void**)(base + 0x11EE1D0 + 4 * 8); DWORD old;
        if (*slot == base + 0x84BED0 && VirtualProtect(slot, 8, PAGE_READWRITE, &old)) {
            g_animCamUpdate = (AnimCamUpdate_t)*slot; *slot = (void*)&h_AnimCamUpdate; VirtualProtect(slot, 8, old, &old); g_acamOn = true; ok++;
        }
    }
    if (log) for (uint32_t at : { 0x76DC56u, 0x76C5AFu }) {
        uint8_t* p = base + at; if (p[0] != 0xE8 || (uint32_t)(p + 5 + *(int32_t*)(p + 1) - base) != 0x766050u) continue;
        uint8_t e[5]; memcpy(e, p, 5); ok += PatchJump(p, e, 5, mem + 16, 0xE8);
    }
    for (uint32_t at : { 0x76DE08u, 0x76C721u }) {
        uint8_t* p = base + at; if (p[0] != 0xE8 || (uint32_t)(p + 5 + *(int32_t*)(p + 1) - base) != 0x7D2BF0u) continue;
        uint8_t e[5]; memcpy(e, p, 5); ok += PatchJump(p, e, 5, mem, 0xE8);
    }
    Log("TeleportPush: %s (%d de 5 pontos)", g_teleportFix ? "teleporte do golpe sem empurrao no fps alto" : "so registro", ok);
}
// Golpes em par perto do corrimao: quando um personagem passa a seguir o outro, o jogo nao confere a parede no primeiro
// passo ([c+0x438] = 0) e o teleporte do golpe passa. A 60 fps esse passo cobre 1/60 s e o teleporte cai nele; com o fps
// alto ele cobre so 1 quadro e o teleporte chega 1 a 2 quadros depois, ja conferido -> bate no corrimao e a camera fica
// longe. [Fps120] LinkStart60=1: o comeco sem conferir dura 1/60 s em qualquer fps, como a 60.
static bool __fastcall h_WallCheck(uint8_t* c) {
    const bool flag = c[0x438] != 0; const uint64_t f = g_frameNo.load();
    LinkAge* e = nullptr; LinkAge* old = &g_link[0];
    for (auto& x : g_link) { if (x.c == c) { e = &x; break; } if (x.last < old->last) old = &x; }
    if (!e) { e = old; e->c = c; e->start = 0; e->defer = 0; }
    e->last = f; g_wallCur = nullptr; __try { memcpy(e->pos, c + 0x210, 16); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!flag) { e->start = f; e->defer = 0; InterlockedIncrement(&s_linkStart); DLog("LINK inicio %p", c); return false; }
    if (!g_linkFix) { g_wallCur = g_reachFix ? e : nullptr; return true; }
    namespace rt = nioh1fix::runtime;
    const float step = rt::IsThirtyFpsProfile() ? 2.0f : (float)(rt::ReadTimingScale() * rt::gCameraMul);
    if (step >= 0.95f) { e->defer = 0; return true; }
    if (e->start && (float)(f - e->start) * step < 1.0f) { InterlockedIncrement(&s_linkSkip); DLog("LINK sem conferir %p quadro %llu", c, f - e->start); return false; }
    if (e->defer) {   // salto adiado: volta a comparar a partir da posicao antiga
        __try { memcpy(c + 0x210, e->old, 16); } __except (EXCEPTION_EXECUTE_HANDLER) { e->defer = 0; }
        if (e->defer && (float)(f - e->defer) * step >= 1.0f) { DLog("LINK adiado %p venceu, jogo confere", c); e->defer = 0; return true; }
    }
    g_wallCur = e; return true;
}
static void PatchLinkStart(uint8_t* base) {
    g_linkFix = g_cfg.fps120 && GetPrivateProfileIntW(L"Fps120", L"LinkStart60", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    g_reachFix = g_cfg.fps120 && GetPrivateProfileIntW(L"Fps120", L"PartnerReach", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    if (g_reachFix) Log("PartnerReach: salto do golpe vale se o lugar for alcancavel pelo outro personagem");
    if (!g_linkFix && !g_reachFix && !g_acamDbg) return;
    uint8_t* mem = nullptr;
    for (uintptr_t a = ((uintptr_t)base - 0x300000) & ~0xFFFFull; !mem && a > (uintptr_t)base - 0x70000000ull; a -= 0x100000)
        mem = (uint8_t*)VirtualAlloc((void*)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { Log("LinkStart: sem memoria proxima"); return; }
    static const uint8_t pat1[13] = { 0x44, 0x38, 0xA6, 0x38, 0x04, 0x00, 0x00, 0x0F, 0x84, 0x47, 0x02, 0x00, 0x00 };
    static const uint8_t pat2[13] = { 0x80, 0xBE, 0x38, 0x04, 0x00, 0x00, 0x00, 0x0F, 0x84, 0x17, 0x03, 0x00, 0x00 };
    struct Site { uint32_t at; const uint8_t* pat; uint32_t skip; } sites[] = { { 0x76DCB7u, pat1, 0x76DF0Bu }, { 0x76C5B4u, pat2, 0x76C8D8u } };
    int ok = 0; uint8_t* s = mem;
    for (auto& st : sites) {
        uint8_t* p = base + st.at; if (memcmp(p, st.pat, 13) != 0) continue;
        static const uint8_t pre[] = { 0x50, 0x51, 0x52, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xF1, 0x48, 0xB8 };
        static const uint8_t post[] = { 0xFF, 0xD0, 0x84, 0xC0, 0x48, 0x8D, 0x64, 0x24, 0x28, 0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x5A, 0x59, 0x58, 0x74, 0x0E };
        uint8_t* q = s; memcpy(q, pre, sizeof(pre)); q += sizeof(pre); *(uint64_t*)q = (uint64_t)&h_WallCheck; q += 8;
        memcpy(q, post, sizeof(post)); q += sizeof(post);
        q[0] = 0xFF; q[1] = 0x25; *(int32_t*)(q + 2) = 0; *(uint64_t*)(q + 6) = (uint64_t)(p + 13); q += 14;
        q[0] = 0xFF; q[1] = 0x25; *(int32_t*)(q + 2) = 0; *(uint64_t*)(q + 6) = (uint64_t)(base + st.skip); q += 14;
        FlushInstructionCache(GetCurrentProcess(), s, q - s);
        DWORD old; if (!VirtualProtect(p, 13, PAGE_EXECUTE_READWRITE, &old)) continue;
        uint8_t b[13]; b[0] = 0xE9; *(int32_t*)(b + 1) = (int32_t)(s - (p + 5)); memset(b + 5, 0x90, 8);
        memcpy(p, b, 13); VirtualProtect(p, 13, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 13);
        s = q + 2; ok++;
    }
    Log("LinkStart: %s (%d de 2 pontos)", g_linkFix ? "comeco do golpe em par sem conferir a parede por 1/60 s, como a 60 fps" : "so registro", ok);
}
static void PatchAnimCamLog(uint8_t* base, uint8_t* mem) {
    g_camBase = base;
    g_camPushFix = g_cfg.fps120 && GetPrivateProfileIntW(L"Fps120", L"CamFollowPush", 1, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    const bool camLog = g_cfg.log && GetPrivateProfileIntW(L"Debug", L"AnimCamLog", 0, GamePath(L"NiohStutterFix.ini").c_str());
    if (!camLog && !g_camPushFix) return;
    auto** slot = (void**)(base + 0x11EE1D0 + 4 * 8); DWORD old;
    if (*slot != (void*)&h_AnimCamUpdate) {
        if (*slot != base + 0x84BED0) { Log("ACAM: tabela diferente"); return; }
        if (!VirtualProtect(slot, 8, PAGE_READWRITE, &old)) return;
        g_animCamUpdate = (AnimCamUpdate_t)*slot; *slot = (void*)&h_AnimCamUpdate; VirtualProtect(slot, 8, old, &old);
    }
    auto** gs = (void**)(base + 0x11EE120 + 4 * 8);
    if (camLog && *gs == base + 0x855250 && VirtualProtect(gs, 8, PAGE_READWRITE, &old)) { g_gameCamUpd2 = (AnimCamUpdate_t)*gs; *gs = (void*)&h_GameCamLog; VirtualProtect(gs, 8, old, &old); }
    g_acBase = base; g_camShiftE = (CamShift_t)(base + 0x9175C0); g_camShiftF = (CamShift_t)(base + 0x9175E0);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_CamShiftE;
    mem[16] = 0xFF; mem[17] = 0x25; *(int32_t*)(mem + 18) = 0; *(uint64_t*)(mem + 22) = (uint64_t)&h_CamShiftF;
    FlushInstructionCache(GetCurrentProcess(), mem, 32);
    int ok = 0;
    for (uint32_t at : { 0x6FF3B1u, 0x76FCABu, 0x76FCBDu, 0x701AFCu, 0x76FD96u }) {
        uint8_t* p = base + at; const uint32_t tgt = at == 0x701AFCu || at == 0x76FD96u ? 0x9175E0u : 0x9175C0u;
        if (p[0] != 0xE8 || (uint32_t)(p + 5 + *(int32_t*)(p + 1) - base) != tgt) continue;
        uint8_t e[5]; memcpy(e, p, 5); ok += PatchJump(p, e, 5, tgt == 0x9175C0u ? mem : mem + 16, 0xE8);
    }
    g_followPos = (FollowPos_t)(base + 0x766050); g_ray = (Ray_t)(base + 0x7D2BF0);
    mem[32] = 0xFF; mem[33] = 0x25; *(int32_t*)(mem + 34) = 0; *(uint64_t*)(mem + 38) = (uint64_t)&h_FollowPos;
    mem[48] = 0xFF; mem[49] = 0x25; *(int32_t*)(mem + 50) = 0; *(uint64_t*)(mem + 54) = (uint64_t)&h_FollowRay;
    FlushInstructionCache(GetCurrentProcess(), mem, 64);
    for (auto pr : std::initializer_list<std::pair<uint32_t, uint32_t>>{}) {
        uint8_t* p = base + pr.first; if (p[0] != 0xE8 || (uint32_t)(p + 5 + *(int32_t*)(p + 1) - base) != pr.second) continue;
        uint8_t e[5]; memcpy(e, p, 5); ok += PatchJump(p, e, 5, pr.second == 0x766050u ? mem + 32 : mem + 48, 0xE8);
    }
    Log("ACAM: %s%s (%d desvios)", g_camPushFix ? "empurrao do golpe levado para a camera" : "", camLog ? " + registro" : "", ok);
}
// Camera: a aceleracao do giro (nioh+0x85339F) e o tempo sem mexer nela (nioh+0x853505) somam um valor por passo.
static void PatchCamera(uint8_t* base, uint8_t* mem) {
    auto* scale = (uint8_t*)nioh1fix::runtime::g.timingData;
    if (!g_cfg.fps120 || !scale) { Log("Camera: escala de tempo indisponivel"); return; }
    scale += 10 * sizeof(LONG);
    auto rel = [&](uint8_t* p, const uint8_t* to) { const int64_t d = to - (p + 4); if (d != (int32_t)d) return false; *(int32_t*)p = (int32_t)d; return true; };
    static const uint8_t ramp[] = { 0xF3, 0x41, 0x0F, 0x58, 0x96, 0xFC, 0x00, 0x00, 0x00 }, idle[] = { 0xF3, 0x0F, 0x58, 0x0D, 0x33, 0x52, 0xD3, 0x00 };
    uint8_t* a = mem; uint8_t* b = mem + 64;
    static const uint8_t mul2[] = { 0xF3, 0x0F, 0x59, 0x15 }, ld0[] = { 0xF3, 0x0F, 0x10, 0x05 }, mul0[] = { 0xF3, 0x0F, 0x59, 0x05 }, add10[] = { 0xF3, 0x0F, 0x58, 0xC8 };
    memcpy(a, mul2, 4); memcpy(a + 8, ramp, 9); a[17] = 0xE9;                                        // xmm2 *= passo; original; volta
    memcpy(b, ld0, 4); memcpy(b + 8, mul0, 4); memcpy(b + 16, add10, 4); b[20] = 0xE9;               // xmm1 += 0.005 * passo (xmm0 e reescrito logo depois)
    if (!rel(a + 4, scale) || !rel(a + 18, base + 0x8533A8) || !rel(b + 4, base + 0x1588740) || !rel(b + 12, scale) || !rel(b + 21, base + 0x85350D)) { Log("Camera: memoria longe demais"); return; }
    FlushInstructionCache(GetCurrentProcess(), mem, 128);
    const bool r = PatchJump(base + 0x85339F, ramp, sizeof(ramp), a, 0xE9), i = PatchJump(base + 0x853505, idle, sizeof(idle), b, 0xE9);
    Log("Camera: giro na velocidade de 60 fps (aceleracao %d, tempo parado %d, passo %.3f)", r, i, *(float*)scale);
}
// Camera das execucoes e dialogos (AnimationCameraMode, nioh+0x84BED0): a animacao tem 60 poses por segundo e cortes entre angulos.
// Acima de 60 fps o jogo lia o meio do corte (um angulo que nao existe). Aqui: entre duas poses vizinhas a camera anda em linha
// reta; se ha corte entre elas, fica na primeira ate a hora da segunda.
using CamSample_t = void(*)(uint8_t* cam, int64_t unused, const uint8_t* clip, int track, float seconds);
static CamSample_t g_camSample = nullptr;
struct CamPose { float eye[4], at[4], p148, p150, p15C; };
static void CamGet(const uint8_t* c, CamPose& p) { memcpy(p.eye, c + 0x10, 16); memcpy(p.at, c + 0x20, 16); p.p148 = *(const float*)(c + 0x148); p.p150 = *(const float*)(c + 0x150); p.p15C = *(const float*)(c + 0x15C); }
static void CamSet(uint8_t* c, const CamPose& p) { memcpy(c + 0x10, p.eye, 16); memcpy(c + 0x20, p.at, 16); *(float*)(c + 0x148) = p.p148; *(float*)(c + 0x150) = p.p150; *(float*)(c + 0x15C) = p.p15C; }
// angulo entre as direcoes (graus) e distancia entre as posicoes em relacao a distancia do alvo
static void CamDiff(const CamPose& a, const CamPose& b, float& turn, float& move) {
    float da[3], db[3], la = 0, lb = 0, dot = 0, m = 0;
    for (int i = 0; i < 3; i++) { da[i] = a.at[i] - a.eye[i]; db[i] = b.at[i] - b.eye[i]; la += da[i] * da[i]; lb += db[i] * db[i]; dot += da[i] * db[i]; m += (b.eye[i] - a.eye[i]) * (b.eye[i] - a.eye[i]); }
    la = std::sqrt(la); lb = std::sqrt(lb); const float l = std::max(std::min(la, lb), 1e-3f);
    turn = la > 1e-3f && lb > 1e-3f ? std::acos(std::clamp(dot / (la * lb), -1.0f, 1.0f)) * 57.29578f : 0; move = std::sqrt(m) / l;
}
static void h_CamSample(uint8_t* cam, int64_t unused, const uint8_t* clip, int track, float seconds) {
    const float fps = *(const float*)(clip + 0x18), at = seconds * fps; const int end = *(const uint16_t*)(clip + 0x1C);
    const int k = (int)at; const float f = at - k;
    if (!(fps > 1) || !(at >= 0) || k >= end || f < 0.002f || f > 0.998f) { g_camSample(cam, unused, clip, track, seconds); return; }
    CamPose a, b, mid{};
    const bool log = g_chainTest; if (log) { g_camSample(cam, unused, clip, track, seconds); CamGet(cam, mid); }
    g_camSample(cam, unused, clip, track, (k + 4e-4f) / fps); CamGet(cam, a);
    g_camSample(cam, unused, clip, track, (k + 1 + 4e-4f) / fps); CamGet(cam, b);
    float turn, move; CamDiff(a, b, turn, move);
    const float zoom = std::fabs(b.p148 - a.p148), zoomMax = std::max(std::fabs(a.p148), std::fabs(b.p148));
    bool cut = turn > 10.0f || move > 0.35f || zoom > 0.15f * zoomMax;
    // Corte de verdade = um salto muito maior que o movimento das poses vizinhas. Camera que so anda rapido (a da morte gira perto
    // do corpo) tem passos parecidos dos dois lados: antes era tratada como corte e andava aos saltos de 60 por segundo (tremia).
    if (cut) {
        auto size = [](const CamPose& p, const CamPose& q) { float t, m; CamDiff(p, q, t, m); const float zm = std::max(std::fabs(p.p148), std::fabs(q.p148));
            return std::max({ t / 10.0f, m / 0.35f, zm > 0 ? std::fabs(q.p148 - p.p148) / (0.15f * zm) : 0.0f }); };
        const float self = std::max(size(a, b), 1e-4f); float nb = 0; CamPose o;
        if (k >= 1) { g_camSample(cam, unused, clip, track, (k - 1 + 4e-4f) / fps); CamGet(cam, o); nb = std::max(nb, size(o, a)); }
        if (k + 2 <= end) { g_camSample(cam, unused, clip, track, (k + 2 + 4e-4f) / fps); CamGet(cam, o); nb = std::max(nb, size(b, o)); }
        if (nb > 0.4f * self) cut = false;
        g_camSample(cam, unused, clip, track, (k + 1 + 4e-4f) / fps);   // o resto da camera fica como antes (pose seguinte)
    }
    CamPose r = a;
    if (!cut) {
        for (int i = 0; i < 4; i++) { r.eye[i] += (b.eye[i] - a.eye[i]) * f; r.at[i] += (b.at[i] - a.at[i]) * f; }
        r.p148 += (b.p148 - a.p148) * f; r.p150 += (b.p150 - a.p150) * f; r.p15C += (b.p15C - a.p15C) * f;
    }
    CamSet(cam, r);
    if (!log) return;
    float offTurn, offMove; CamDiff(r, mid, offTurn, offMove); static int lines = 0; static const void* lastClip = nullptr;
    if (lastClip != clip) { lastClip = clip; if (lines < 1500) { lines++; Log("CAMERA animacao %p: %d quadros a %.0f", clip, end, fps); } }
    if ((cut || offTurn > 1.0f || offMove > 0.05f) && lines < 1500) { lines++; Log("CAMERA animacao %p quadro %.2f%s: entre as poses %.1f graus / %.2f; o jogo mostraria %.1f graus / %.2f fora", clip, at, cut ? " CORTE" : "", turn, move, offTurn, offMove); }
}
static void PatchCamAnim(uint8_t* base, uint8_t* mem) {
    if (!g_cfg.camFix || !g_cfg.fps120) return;
    static const uint8_t head[] = { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x4C, 0x24, 0x08 };
    if (memcmp(base + 0x34D5B0, head, sizeof(head))) { Log("Camera de execucao: rotina diferente -> nao corrigida"); return; }
    g_camSample = (CamSample_t)(base + 0x34D5B0);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_CamSample; FlushInstructionCache(GetCurrentProcess(), mem, 16);
    uint8_t e[5] = { 0xE8 }; *(int32_t*)(e + 1) = (int32_t)(0x34D5B0 - (0x84C116 + 5));
    Log("Camera de execucao: cortes de angulo corrigidos (%d)", PatchJump(base + 0x84C116, e, 5, mem, 0xE8));
}
// Relogio do mundo: com o perfil de 120 fps o jogo usa 1/120 s fixo por quadro (nioh+0xE7D1C0 e 0xE7D190): certo a 120, 37% rapido
// a 165. Quem recebe "tempo do quadro" passa a receber o tempo real; quem converte "quadros" em segundos (fades) usa 1/60.
// Os 5 pontos de trajetoria (0xE28677..0xE28E69) ficam como no jogo: ali o passo so define o numero de pontos da curva.
static volatile uint64_t* g_worldSeen = nullptr;   // [0] = laco do jogo, [1] = ultima animacao de interface por quadro
static void PatchWorld(uint8_t* base, uint8_t* mem) {
    namespace rt = nioh1fix::runtime;
    auto* slots = (uint8_t*)rt::g.timingData;
    if (!g_cfg.worldTime || !g_cfg.fps120 || g_cfg.tickLock <= 0) return;
    if (!slots) { Log("Mundo: escala de tempo indisponivel"); return; }
    static const uint32_t real[] = { 0x87CAB8, 0x99AF76, 0xE2A556, 0xE2CD6A }, loopOne = 0xA9F775, loop = 0xA9F77E;
    static const uint32_t frames[] = { 0x78CB85, 0x78D53A, 0x872F1F, 0x872F3C, 0x8730AD, 0x8730CA, 0x87C088, 0x87C3F9, 0x88270B, 0x8827B9, 0x8A7B6D, 0x8A7B87, 0x8A828E, 0x8A82A8, 0x8A848A, 0x8A84A4,
        0x8A8F61, 0x8A901E, 0x8C5DAA, 0x8CA9A4, 0x8D0510, 0x8D3D10, 0x8D5D69, 0x93936E, 0x939411, 0xD0D40E, 0xD0E132, 0xDEB060, 0xDEB0B0, 0xDEB140, 0xDEC399, 0xDEC3B0, 0xDEC3E8, 0xDEC980, 0xDEC998, 0xDECA77, 0xDEDC39 };
    auto calls = [&](uint32_t at, uint32_t to) { const uint8_t* c = base + at; return c[0] == 0xE8 && (uint32_t)(c + 5 + *(const int32_t*)(c + 1) - base) == to; };
    bool same = calls(loopOne, 0xE7D190) && calls(loop, 0xE7D1C0);
    for (uint32_t a : real) same = same && calls(a, 0xE7D1C0);
    for (uint32_t a : frames) same = same && calls(a, 0xE7D1C0);
    static const uint8_t step[] = { 0xF3, 0x0F, 0x10, 0x41, 0x28 };   // movss xmm0, [rcx+28h]
    same = same && !memcmp(base + 0x53371A, step, 5) && base[0x53371F] == 0xE9;
    if (!same) { Log("Mundo: codigo diferente -> relogio do jogo mantido"); return; }
    auto* vals = (float*)(mem + 0x600); auto* seen = (uint64_t*)(mem + 0x640); vals[0] = rt::ReadTimingScale() / 120.0f; vals[1] = 1.0f / 60.0f;
    uint8_t* speed = base + 0x17AA8D0; bool ok = true;
    uint8_t* p = mem;
    auto rip = [&](std::initializer_list<uint8_t> op, const void* to) { for (uint8_t b : op) *p++ = b; const int64_t d = (const uint8_t*)to - (p + 4); ok = ok && d == (int32_t)d; *(int32_t*)p = (int32_t)d; p += 4; };
    auto begin = [&](int i) { p = mem + i * 0x40; return p; };
    uint8_t* sReal = begin(0); rip({ 0xF3, 0x0F, 0x10, 0x05 }, vals); rip({ 0xF3, 0x0F, 0x59, 0x05 }, speed); *p++ = 0xC3;
    uint8_t* sFrames = begin(1); rip({ 0xF3, 0x0F, 0x10, 0x05 }, vals + 1); rip({ 0xF3, 0x0F, 0x59, 0x05 }, speed); *p++ = 0xC3;
    uint8_t* sOne = begin(2); rip({ 0xF3, 0x0F, 0x10, 0x05 }, vals); *p++ = 0xC3;
    uint8_t* sLoop = begin(3); rip({ 0x48, 0x89, 0x35 }, seen); rip({ 0xF3, 0x0F, 0x10, 0x05 }, vals); rip({ 0xF3, 0x0F, 0x59, 0x05 }, speed); *p++ = 0xC3;   // guarda rsi para o log
    uint8_t* sStep = begin(4); for (uint8_t b : step) *p++ = b; rip({ 0xF3, 0x0F, 0x59, 0x05 }, slots + 12 * sizeof(LONG)); rip({ 0x48, 0x89, 0x0D }, seen + 1); rip({ 0xE9 }, base + 0x53371F);
    FlushInstructionCache(GetCurrentProcess(), mem, 0x200);
    if (!ok) { Log("Mundo: memoria longe demais"); return; }
    g_world = vals; g_worldSeen = seen;
    int n = 0;
    auto redirect = [&](uint32_t at, uint8_t* to) { uint8_t e[5]; memcpy(e, base + at, 5); n += PatchJump(base + at, e, 5, to, 0xE8); };
    n += PatchJump(base + 0x53371A, step, 5, sStep, 0xE9);
    for (uint32_t a : real) redirect(a, sReal);
    for (uint32_t a : frames) redirect(a, sFrames);
    redirect(loopOne, sOne); redirect(loop, sLoop);
    rt::gWorldLive = true;
    Log("Mundo: relogio segue o quadro real (%d de %d pontos)", n, (int)(std::size(real) + std::size(frames) + 3));
}
// Troca dos filtros de cor do ambiente (nioh+0x9CBBE0): a transicao desconta 1 quadro fixo por passo, ou seja, 2,6x rapida a 157 fps.
// A instrucao passa a ler o passo real em quadros de 60 fps (slot [12]).
static void PatchFilterFade(uint8_t* base) {
    static const uint8_t expect[8] = { 0xF3, 0x0F, 0x10, 0x35, 0x2A, 0xCD, 0xBB, 0x00 };   // movss xmm6, [nioh+0x1588938] (1.0)
    uint8_t* at = base + 0x9CBC06; auto* slots = (uint8_t*)nioh1fix::runtime::g.timingData;
    if (!nioh1fix::runtime::gWorldLive || !slots) return;
    const int64_t d = slots + 12 * sizeof(LONG) - (at + 8);
    if (memcmp(at, expect, 8) || d != (int32_t)d) { Log("Filtros de cor: codigo diferente ou memoria longe -> originais"); return; }
    DWORD old; if (!VirtualProtect(at, 8, PAGE_EXECUTE_READWRITE, &old)) return;
    InterlockedExchange((volatile LONG*)(at + 4), (LONG)d); VirtualProtect(at, 8, old, &old); FlushInstructionCache(GetCurrentProcess(), at, 8);
    Log("Filtros de cor: transicao segue o quadro real");
}
static bool SafeRead(uint64_t at, void* out, size_t n) { __try { memcpy(out, (const void*)at, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
static void WorldStats() {
    if (const uint64_t m = s_scMission.exchange(0), o = s_scObject.exchange(0), mr = s_scMissionRun.exchange(0), r = s_scObjectRun.exchange(0); m || o) Log("  Scripts: fase %llu passos do jogo -> %llu executados (%llu com relogio parado); objetos %llu -> %llu (%ld interacoes guardadas, %ld passos com area ligada)", m, mr, s_scMissionHeld.exchange(0), o, r, InterlockedExchange(&s_scInteract, 0), InterlockedExchange(&s_areaSeen, 0));
    if (!g_world || !g_worldSeen) return;
    auto* slots = (volatile float*)nioh1fix::runtime::g.timingData; float dt = 0, grass[4] = {}, ui[6] = {}; uint64_t ctx = 0;
    if (g_worldSeen[0] && SafeRead(g_worldSeen[0] + 0x50, &ctx, 8) && ctx) { SafeRead(ctx + 0x18322C, &dt, 4); SafeRead(ctx + 0x182EC0 + 0x2C, grass, 16); }
    if (g_worldSeen[1]) SafeRead(g_worldSeen[1] + 0x24, ui, 24);
    Log("  Mundo: tempo do quadro %.6f (real %.6f) | mar recebe %.6f, nuvem %.6f | passo 60 fps %.3f | grama [+2C] %g %g %g %g | menu: pos %g passo %g inicio %g fim %g taxa %g", dt, g_world[0], slots[13], slots[14], slots[12],
        grass[0], grass[1], grass[2], grass[3], ui[0], ui[1], ui[2], ui[3], ui[4]);
}
// --- copias grandes do jogo (memcpy, caminho 'rep movsb' em nioh+0x10FAF90): a geometria de uma area inteira passa por aqui ---
static std::atomic<uint64_t> s_gcN{0}, s_gcB{0}, s_gcUs{0}; static uint64_t g_gcN = 0, g_gcB = 0, g_gcUs = 0;
static struct { std::atomic<uint8_t*> d{nullptr}; std::atomic<const uint8_t*> s{nullptr}; std::atomic<size_t> n{0}, next{0}; std::atomic<int> open{0}, inside{0}; HANDLE sem = nullptr; SRWLOCK one = SRWLOCK_INIT; } g_gc;
static constexpr size_t kGcChunk = 256 << 10;
static void GcRun() { const size_t n = g_gc.n; uint8_t* d = g_gc.d; const uint8_t* s = g_gc.s; for (;;) { const size_t o = g_gc.next.fetch_add(kGcChunk); if (o >= n) return; memcpy(d + o, s + o, std::min(kGcChunk, n - o)); } }
static DWORD WINAPI GcWorker(LPVOID) { SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); for (;;) { WaitForSingleObject(g_gc.sem, INFINITE); g_gc.inside++; if (g_gc.open) GcRun(); g_gc.inside--; } }
static void GcCopy(uint8_t* d, const uint8_t* s, size_t n) {
    const bool apart = d + n <= s || s + n <= d;
    if (n < (1u << 20) || !apart || !g_gc.sem || !TryAcquireSRWLockExclusive(&g_gc.one)) { __movsb(d, s, n); return; }
    g_gc.d = d; g_gc.s = s; g_gc.n = n; g_gc.next = 0; g_gc.open = 1;
    ReleaseSemaphore(g_gc.sem, 3, nullptr); GcRun(); g_gc.open = 0;
    while (g_gc.inside) _mm_pause();   // so espera pedacos ja comecados
    ReleaseSRWLockExclusive(&g_gc.one);
}
static void* h_BigCopy(uint8_t* d, const uint8_t* s, size_t n, void* ret) {
    if (n < (64u << 10) || !OnRenderThread()) { __movsb(d, s, n); return ret; }
    const int64_t t0 = Qpc(); if (g_cfg.gameCopy == 2) GcCopy(d, s, n); else __movsb(d, s, n);
    s_gcN++; s_gcB += n; s_gcUs += QpcToUs(Qpc() - t0); return ret;
}
static void PatchGameCopy(uint8_t* base) {
    if (!g_cfg.gameCopy) return;
    static const uint8_t expect[19] = { 0x57, 0x56, 0x49, 0x8B, 0xC3, 0x48, 0x8B, 0xF9, 0x49, 0x8B, 0xC8, 0x49, 0x8B, 0xF2, 0xF3, 0xA4, 0x5E, 0x5F, 0xC3 };
    uint8_t* p = base + 0x10FAF90; if (memcmp(p, expect, 19)) { Log("Copia do jogo: bytes diferentes -> original"); return; }
    if (g_cfg.gameCopy == 2) {
        g_gc.sem = CreateSemaphoreW(nullptr, 0, 64, nullptr);
        for (int i = 0; i < 3 && g_gc.sem; i++) if (HANDLE h = CreateThread(nullptr, 0, GcWorker, nullptr, 0, nullptr)) CloseHandle(h);
        // autoteste: tamanhos e alinhamentos variados tem de sair identicos, sem tocar fora da area
        std::vector<uint8_t> a(6u << 20), b(6u << 20); for (size_t i = 0; i < a.size(); i++) a[i] = (uint8_t)((i * 2654435761u) >> 13); int bad = 0;
        for (int i = 0; i < 60; i++) { const size_t n = (1u << 20) + size_t(i) * 70001 % (4u << 20), so = i * 7 % 61, dof = 64 + i * 13 % 63; memset(b.data(), 0xCD, b.size()); GcCopy(b.data() + dof, a.data() + so, n);
            if (memcmp(b.data() + dof, a.data() + so, n) || b[dof - 1] != 0xCD || b[dof + n] != 0xCD) bad++; }
        Log("Copia do jogo: autoteste 60 copias, %d erradas", bad); if (bad) return;
    }
    uint8_t j[19] = { 0x49, 0x8B, 0xD2, 0x4D, 0x8B, 0xCB, 0x48, 0xB8 }; *(uint64_t*)(j + 8) = (uint64_t)&h_BigCopy; j[16] = 0xFF; j[17] = 0xE0; j[18] = 0xCC;   // rdx=r10, r9=r11, jmp
    DWORD old; if (!VirtualProtect(p, 19, PAGE_EXECUTE_READWRITE, &old)) return; memcpy(p, j, 19); VirtualProtect(p, 19, old, &old); FlushInstructionCache(GetCurrentProcess(), p, 19);
    Log("Copia do jogo: modo %d ativo", g_cfg.gameCopy);
}
static void PatchGameTick() {    static bool done = false; if (done) return; done = true;
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    uint8_t* c = base + 0xA9D70B;
    if (c[0] != 0xE8 || (uint32_t)(c + 5 + *(int32_t*)(c + 1) - base) != 0xA9F550) { Log("Passos: chamada do laco em nioh+0xA9D70B diferente -> trava desligada"); return; }
    uint8_t* mem = nullptr;
    for (uintptr_t a = ((uintptr_t)base - 0x200000) & ~0xFFFFull; !mem && a > (uintptr_t)base - 0x70000000ull; a -= 0x100000)
        mem = (uint8_t*)VirtualAlloc((void*)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { Log("Passos: sem memoria proxima -> trava desligada"); return; }
    g_gameTickOrig = (GameTick_t)(base + 0xA9F550);
    g_presentEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    mem[0] = 0xFF; mem[1] = 0x25; *(int32_t*)(mem + 2) = 0; *(uint64_t*)(mem + 6) = (uint64_t)&h_GameTick;   // jmp [rip]
    FlushInstructionCache(GetCurrentProcess(), mem, 16);
    DWORD old; VirtualProtect(c + 1, 4, PAGE_EXECUTE_READWRITE, &old);
    *(int32_t*)(c + 1) = (int32_t)(mem - (c + 5));
    VirtualProtect(c + 1, 4, old, &old); FlushInstructionCache(GetCurrentProcess(), c, 5);
    Log("Passos: laco do jogo travado em %d passo(s) por frame", g_cfg.tickLock);
    PatchChain(base, mem + 64);
    PatchPose(base, mem + 0x100);
    PatchCamera(base, mem + 0x140);
    PatchSyncAttach(base);
    PatchTeleportPush(base, mem + 0xF80); PatchLinkStart(base);
    PatchAnimCamLog(base, mem + 0xF00);
    PatchWorld(base, mem + 0x200); PatchFilterFade(base);
    PatchCamAnim(base, mem + 0x900);
    PatchScripts(base, mem + 0xA00);
}

// Pop-in: o jogo tem escalas globais da distancia de corte dos modelos (scripts Graphics::SetSetModel/
// SetPartsModelDistCullingScale, padrao 1.0). Multiplicamos o valor que o jogo define.
static void ApplyCullScale() {
    if (g_cfg.cullScale == 1.0f) return;
    static auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    static float* v[2] = { (float*)(base + 0x17767F0), (float*)(base + 0x17766E0) };
    static float written[2] = { -1, -1 }, orig[2] = { 1, 1 };
    for (int i = 0; i < 2; i++) {
        float cur = *v[i];
        if (cur != written[i]) { if (cur > 0.0f && cur < 100.0f) orig[i] = cur; }
        written[i] = orig[i] * g_cfg.cullScale; *v[i] = written[i];
    }
}
// v3 baixa latencia: a liberacao do proximo passo da logica (que le o controle) e adiada para dentro da
// espera do limitador do Present, perto do inicio do proximo frame. Uma espera so, na thread de render.
static bool g_releasePending = false;
static bool LowLatencyWanted() { return g_cfg.lowLatency && g_limiterOn && g_gameTickOrig && g_cfg.tickLock > 0 && !nioh1fix::runtime::IsThirtyFpsProfile(); }
static void ReleaseTick() { if (g_releasePending) { g_releasePending = false; TickLockOnPresent(); } }
static bool g_tickLater = false;      // a liberacao do passo do jogo fica para depois da espera (ver PaceDeliver)
static int64_t g_deliver = 0;         // hora da ultima entrega
// So no teste: quando a mira liga ou desliga, grava os botoes do controle e as acoes do jogador
static void AimLog() {
    auto* slots = nioh1fix::runtime::g.timingData; auto* mod = (uint8_t*)nioh1fix::runtime::gActionModule; if (!g_clothTest || !slots) return;
    static LONG last = 0; static bool on = false; static int idle = 0, lines = 0; static uint64_t seen = 0;
    const LONG c = slots[2]; const bool moved = c != last; last = c; idle = moved ? 0 : idle + 1;
    const bool start = moved && !on, stop = on && idle > 10; if (!on && !start) return;
    uint64_t mgr = 0, act[5] = {}; uint32_t btn = 0, axes[4] = {}; const auto base = (uint64_t)GetModuleHandleW(nullptr);
    if (SafeRead(base + 0x2C5B2C8, &mgr, 8) && mgr) { SafeRead(mgr + 0x2C, &btn, 4); SafeRead(mgr + 0x144, axes, 16); }
    if (mod) SafeRead((uint64_t)mod + 0x50, act, sizeof(act));
    if (start || stop) { on = start; lines = 0; } else if (act[1] == seen || ++lines > 40) return;
    seen = act[1];
    Log("MIRA %s: botoes %08X, direcionais %u %u %u %u, acoes %llX (antes %llX, entrada %llX, outra %llX %llX)", start ? "LIGOU" : stop ? "DESLIGOU" : "segue", btn, axes[0], axes[1], axes[2], axes[3],
        (unsigned long long)act[1], (unsigned long long)act[2], (unsigned long long)act[0], (unsigned long long)act[3], (unsigned long long)act[4]);
}
// O que a thread de render fez no quadro atual (para o registro de quadros fora do ritmo)
struct FrameOps { uint64_t us[OP_COUNT], n[OP_COUNT], pres, tex, buf, srv, crUs, stgN, stgUs, stgCpUs, stgB, slow, slowUs, freeUs, sl0; double tickUs; };
static FrameOps g_fo{};
static IDXGIDevice1* g_dxgiDev = nullptr; static int g_mfl = 0;
static void FrameTick() {
    const int64_t ftIn = Qpc();
    if (LowLatencyWanted()) g_releasePending = true; else { g_releasePending = false; if (!g_tickLater) TickLockOnPresent(); }
    AimLog();
    ApplyCullScale();
    if (g_frameNo == 300) PatchGameTick();    g_frameNo++;
    UpdateClothDt();
    // F6: registro frame a frame (240 frames) do que o jogo avanca em cada frame
    {
        static int capLeft = 0; static bool f6prev = false; static int64_t lastT = 0;
        static LONG pIn = 0, pMo = 0, pCs = 0, pAc = 0; static uint64_t pCl = 0, pSw = 0;
        static std::string buf;
        bool f6 = g_cfg.hotkeys && (g_frameNo % 2) == 0 && (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
        if (f6 && !f6prev && capLeft == 0) { capLeft = 241; buf.clear(); Beep(1500, 60); }
        if (g_cfg.hotkeys && (g_frameNo % 2) == 0) f6prev = f6;
        auto& G = nioh1fix::runtime::g;
        LONG in = G.inputUpdates, mo = G.motionCalls, cs = G.controlScriptTicks, ac = G.inputAccepted;
        uint64_t cl = 0, sw = 0;
        if (g_clothRun) { auto* cn = (volatile uint64_t*)((uint8_t*)g_clothRun + 0x3C); cl = cn[1]; sw = cn[2] + cn[3]; }
        int64_t now = Qpc();
        if (capLeft > 0) {
            if (capLeft <= 240) {
                char ln[160];
                sprintf_s(ln, "%3d dt=%5.2fms logica=%ld movim=%ld script=%ld entrada=%ld tecido=%llu swing=%llu run=%d esc=%.3f\n", 240 - capLeft,
                    double(now - lastT) * 1000.0 / g_qpf.QuadPart, in - pIn, mo - pMo, cs - pCs, ac - pAc,
                    (unsigned long long)(cl - pCl), (unsigned long long)(sw - pSw), g_clothRun ? (int)*g_clothRun : -1, nioh1fix::runtime::ReadTimingScale());
                buf += ln;
            }
            if (--capLeft == 0) { Log("REGISTRO frame a frame:\n%s", buf.c_str()); Beep(1500, 60); Beep(1500, 60); }
        }
        pIn = in; pMo = mo; pCs = cs; pAc = ac; pCl = cl; pSw = sw; lastT = now;
    }    // SpeedCorrection=auto: o Nioh1Fix assume (Linux) que a logica do jogo roda 2 passos por Present.
    // No Windows medimos quantas vezes o jogo atualiza a entrada (1 por passo de logica) por Present e
    // ajustamos: correcao = 2 / passos_por_frame.
    // A trava de passos (TickLock) da 1 passo por frame, mas so se estiver instalada e se o jogo passar de ~40 fps: abaixo disso a
    // espera de 25 ms libera passos extras (ex.: 2 por frame a 20 fps). Por isso a correcao segue sempre os passos MEDIDOS;
    // com a trava funcionando a medida da exatamente TickLock e a correcao fica em 2/TickLock, como antes.
    if (g_cfg.log && g_cfg.fps120 && !nioh1fix::runtime::IsThirtyFpsProfile()) {   // v1.6c (diagnostico): passos de logica em cada quadro, a cada 10 s
        static LONG pin = 0; static uint64_t h[4] = {}; static int64_t t0 = 0; static int seq = 0, seqMax = 0, alt = 0; static LONG prevD = -1;
        const LONG in = nioh1fix::runtime::g.inputUpdates, d = in - pin; pin = in;
        if (d >= 0 && d < 100) { h[std::min<LONG>(d, 3)]++; if (prevD >= 0 && d != prevD) alt++; prevD = d; }
        const int64_t now = Qpc(); if (!t0) t0 = now; else if (now - t0 > g_qpf.QuadPart * 10) {
            Log("Passos de logica por quadro (10 s): 0=%llu 1=%llu 2=%llu 3+=%llu, trocas %d", (unsigned long long)h[0], (unsigned long long)h[1], (unsigned long long)h[2], (unsigned long long)h[3], alt);
            h[0] = h[1] = h[2] = h[3] = 0; alt = 0; t0 = now; }
    }
    if (g_cfg.fps120 && g_cfg.fps120Speed == 0.0 && (g_frameNo % 60) == 0) {
        static LONG lp = 0, li = 0; static int64_t lastLog = 0; static double lastR = 0;
        const double locked = g_cfg.tickLock > 0 && g_gameTickOrig ? (double)g_cfg.tickLock : 0.0;
        LONG p = nioh1fix::runtime::g.presentCalls, in = nioh1fix::runtime::g.inputUpdates;
        LONG dp = p - lp, di = in - li; lp = p; li = in;
        if (dp >= 30 && !nioh1fix::runtime::IsThirtyFpsProfile()) {
            double r = double(di) / dp;
            if (r >= 0.8 && r <= 4.0) {
                double cur = nioh1fix::runtime::gSpeedCorrection;
                if (locked && std::fabs(r - locked) < locked * 0.05) nioh1fix::runtime::gSpeedCorrection = 2.0 / locked;   // trava ok: valor exato
                else nioh1fix::runtime::gSpeedCorrection = cur * 0.7 + (2.0 / r) * 0.3;
                const bool changed = std::fabs(r - lastR) > 0.1; lastR = r;
                if (Qpc() - lastLog > g_qpf.QuadPart * 15 || (changed && Qpc() - lastLog > g_qpf.QuadPart)) {
                    Log("Velocidade auto: %.2f passos de logica por frame -> correcao %.3f (trava de passos %s)", r, nioh1fix::runtime::gSpeedCorrection, locked ? "instalada" : "fora");
                    lastLog = Qpc();
                }
            }
        }
    }    { static bool dumped = false; if (g_cfg.dumpExe && !dumped && g_frameNo >= 900) { dumped = true; DumpImage(); } }
    static bool mapTried = false;
    if (g_gameCtx && !mapTried && (g_cfg.mapStats || g_cfg.bufferPool)) {
        mapTried = true;
        void* m = (*(void***)g_gameCtx)[14];
        if (m != (void*)&h_Map && !DetourMap(m)) {
            // ReShade (ou outro wrapper) na frente: a vtable aponta para o Map dele, que chama o Map real do d3d11.
            // Instala o detour direto no Map do d3d11 (RVA conhecido, conferido pelo prologo)
            if (auto* d = (uint8_t*)GetModuleHandleW(L"d3d11.dll")) { Log("Map: tentando o Map do d3d11 por tras do wrapper"); DetourMap(d + 0x171CD0); }
        }
        if (g_cfg.stagingToDynamic) { DetourMap2(); g_mapDetoursReady = g_mapTramp && g_mapTramp2; Log("S2D: %s", g_mapDetoursReady ? "ativo" : "desligado (Map nao interceptado)"); }
    }
    if (g_gameCtx && mapTried && !g_mapTramp && vh_Op[OP_MAP].Reassert(g_gameCtx, 14, (void*)&h_Map)) { static int nre = 0; if (nre++ < 8) Log("Map: hook reaplicado (o d3d11 tinha reescrito a entrada)"); }
    PoolSweep();
    TexSweep();
    // S2DPreRename: em frames calmos, faz um Map(DISCARD)+Unmap vazio em alguns buffers S2D parados no pool.
    // O jogo continua recebendo DISCARD normal (o grafico nao muda); a ideia e o driver ja ter a memoria
    // renomeada pronta quando vier a rajada da troca de area.
    if (g_cfg.s2dPreRename > 0 && g_gameCtx && g_prevDt > 0 && g_prevDt < std::max(20.0, g_ema * 1.5)) {
        struct Item { PoolKey k; PoolFree e; };
        std::vector<Item> todo; const uint64_t f = g_frameNo.load();
        AcquireSRWLockExclusive(&g_poolLock);
        for (auto& kv : g_poolFree) {
            if (kv.first.usage != 100u && !(g_cfg.preRenameDyn && kv.first.usage == (UINT)D3D11_USAGE_DYNAMIC && (kv.first.cpu & D3D11_CPU_ACCESS_WRITE))) continue;
            auto& v = kv.second;
            for (size_t i = 0; i < v.size() && (int)todo.size() < g_cfg.s2dPreRename; ) {
                if (!v[i].pre && f - v[i].frame >= (uint64_t)g_cfg.bufferPoolQuarantine) { todo.push_back({ kv.first, v[i] }); v.erase(v.begin() + i); g_poolFreeBytes -= kv.first.bytes; }
                else i++;
            }
            if ((int)todo.size() >= g_cfg.s2dPreRename) break;
        }
        ReleaseSRWLockExclusive(&g_poolLock);
        auto* ctx = (ID3D11DeviceContext*)g_gameCtx;
        const int64_t t0 = Qpc();
        for (auto& it : todo) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(it.e.b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) ctx->Unmap(it.e.b, 0);
            it.e.pre = true;
        }
        if (!todo.empty()) { s_preRenN += todo.size(); s_preRenUs += QpcToUs(Qpc() - t0); }
        AcquireSRWLockExclusive(&g_poolLock);
        for (auto& it : todo) { g_poolFree[it.k].push_back(it.e); g_poolFreeBytes += it.k.bytes; }
        ReleaseSRWLockExclusive(&g_poolLock);
    }
    // geometria ja usada e liberada pela GPU: mapeia de novo agora, num frame calmo, para o proximo carregamento
    if (g_cfg.stagingReuseKB && g_gameCtx && g_prevDt > 0 && g_prevDt < std::max(20.0, g_ema * 1.5)) {
        std::vector<std::pair<PoolKey, PoolFree>> todo; const uint64_t f = g_frameNo.load(), dn = g_gpuDone.load();
        AcquireSRWLockExclusive(&g_poolLock);
        for (auto& kv : g_poolFree) { if (kv.first.usage != 3u) continue; auto& v = kv.second;
            for (size_t i = 0; i < v.size() && todo.size() < 24;) { if (!v[i].pre && f - v[i].frame >= 8 && v[i].frame + 1 <= dn) { todo.push_back({ kv.first, v[i] }); v.erase(v.begin() + i); g_poolFreeBytes -= kv.first.bytes; } else i++; }
            if (todo.size() >= 24) break; }
        ReleaseSRWLockExclusive(&g_poolLock);
        if (!todo.empty()) {
            const int64_t t0 = Qpc(); auto* ctx = (ID3D11DeviceContext*)g_gameCtx;
            for (auto& it : todo) { if (QpcToUs(Qpc() - t0) > 400) break; D3D11_MAPPED_SUBRESOURCE m{}; if (SUCCEEDED(ctx->Map(it.second.b, 0, D3D11_MAP_WRITE, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) { PremapAdd(it.second.b, m); it.second.pre = true; s_premapMade++; } }
            s_premapUs += QpcToUs(Qpc() - t0);
            AcquireSRWLockExclusive(&g_poolLock); for (auto& it : todo) { g_poolFree[it.first].push_back(it.second); g_poolFreeBytes += it.first.bytes; } ReleaseSRWLockExclusive(&g_poolLock);
        }
    }
    if (g_cfg.geoVerify && g_gameCtx) {   // le 4 amostras de cada buffer final, 32 buffers por quadro, e compara com o que o jogo escreveu
        static ID3D11Buffer* rb = nullptr; static std::vector<GeoVer> cur; static uint64_t at = 0; const uint64_t f = g_frameNo.load(); auto* ctx = (ID3D11DeviceContext*)g_gameCtx;
        if (!cur.empty()) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if (f - at >= 6 && SUCCEEDED(ctx->Map(rb, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) {
                for (size_t i = 0; i < cur.size(); i++) { if (!memcmp((uint8_t*)m.pData + i * 64, cur[i].exp, 64)) { s_gvOk++; continue; }
                    if (s_gvBad++ == 0) { Log("ERRO: geometria na placa diferente do que o jogo escreveu -> geometria pronta desligada"); } if (!g_cfg.geoBreak) g_premapOff = true; }
                ctx->Unmap(rb, 0); cur.clear();
            }
        } else if (!g_gv.empty()) {
            if (!rb) { ID3D11Device* dv = nullptr; ctx->GetDevice(&dv); D3D11_BUFFER_DESC bd{ 2048, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ }; if (dv) { if (FAILED(((CreateBuffer_t)vh_CreateBuffer.Orig(dv))(dv, &bd, nullptr, &rb))) rb = nullptr; dv->Release(); } }
            if (rb) { const size_t k = std::min<size_t>(32, g_gv.size()); cur.assign(g_gv.end() - k, g_gv.end()); g_gv.resize(g_gv.size() - k); at = f;
                for (size_t i = 0; i < k; i++) { for (UINT j = 0; j < 4; j++) { D3D11_BOX bx{ cur[i].off[j], 0, 0, cur[i].off[j] + 16, 1, 1 }; ctx->CopySubresourceRegion(rb, 0, UINT(i * 64 + j * 16), 0, 0, cur[i].dst, 0, &bx); } cur[i].dst->Release(); } }
        }
        if (g_gvPtr.size() > 8000) g_gvPtr.clear();
    }
    if (g_cfg.reuseTest && g_cfg.texReuse && g_gameCtx && g_frameNo > 1200) ReuseTest((ID3D11DeviceContext*)g_gameCtx);
    if (g_cfg.texReuse && g_cfg.texReuseVerify && g_gameCtx && g_frameNo % 4 == 0 && g_prevDt > 0 && g_prevDt < g_ema * 1.2) VerifyStep((ID3D11DeviceContext*)g_gameCtx);
    // consulta de evento por frame: diz ate qual frame a GPU ja terminou (S2DNoOverwrite so reaproveita buffers liberados antes disso)
    if ((g_cfg.s2dNoOverwrite || g_cfg.stagingReuseKB) && g_gameCtx) {
        static ID3D11Query* q[16] = {}; static uint64_t qf[16] = {}; static bool qfail = false;
        auto* ctx = (ID3D11DeviceContext*)g_gameCtx;
        for (int i = 0; i < 16; i++) if (q[i] && qf[i]) {
            BOOL done = FALSE;
            if (ctx->GetData(q[i], &done, sizeof(done), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && done) { if (qf[i] > g_gpuDone.load()) g_gpuDone = qf[i]; qf[i] = 0; }
        }
        const uint64_t f = g_frameNo.load(); const int slot = int(f % 16);
        if (!qf[slot] && !qfail) {
            if (!q[slot]) { ID3D11Device* dv = nullptr; ctx->GetDevice(&dv); D3D11_QUERY_DESC qd{ D3D11_QUERY_EVENT, 0 };
                if (!dv || FAILED(dv->CreateQuery(&qd, &q[slot]))) { qfail = true; Log("S2DNoOverwrite: CreateQuery falhou -> desligado"); }
                if (dv) dv->Release(); }
            if (q[slot]) { ctx->End(q[slot]); qf[slot] = f; }
        }
    }
    if (g_gameCtx && g_frameNo >= 60) { static bool ws = false; if (!ws) { ws = true; ID3D11Device* wd = nullptr; ((ID3D11DeviceContext*)g_gameCtx)->GetDevice(&wd); if (wd) { WarmStart(wd); wd->Release(); } } }
    WarmDrain((ID3D11DeviceContext*)g_gameCtx);
    int64_t now = g_tickLater && g_deliver ? g_deliver : Qpc();
    DWORD tid = GetCurrentThreadId();
    if (g_renderTid.load() != tid) { g_renderTid = tid; Log("Thread de render/present: tid=%lu", tid); }
    if (g_cfg.profiler && !g_profStarted) { g_profStarted = true; HANDLE ph = CreateThread(nullptr, 0, ProfilerThread, nullptr, 0, nullptr); if (ph) CloseHandle(ph); }
    uint64_t opUs[OP_COUNT], opCnt[OP_COUNT];
    for (int i = 0; i < OP_COUNT; i++) { opUs[i] = s_opUs[i].exchange(0); opCnt[i] = s_opCnt[i].exchange(0); }
    uint64_t presUs = g_prevPresentUs.load();
    uint64_t dstr = s_destroys.exchange(0), rtDstr = s_rtDestroys.exchange(0), rtDstrUs = s_rtDestroyUs.exchange(0), dfr = s_deferred.exchange(0);
    uint64_t rdCnt = s_rdCnt.exchange(0), rdBytes = s_rdBytes.exchange(0), rdUs = s_rdUs.exchange(0), rdMax = s_rdMaxUs.exchange(0);
    uint64_t rtRdCnt = s_rtRdCnt.exchange(0), rtRdUs = s_rtRdUs.exchange(0), opens = s_opens.exchange(0);
    uint64_t rtSl = s_rtSleepUs.exchange(0), rtSlC = s_rtSleepCalls.exchange(0);
    uint64_t rtS0 = s_rtSleep0.exchange(0), rtSpin = s_rtSpinWaits.exchange(0), rtS0Us = s_rtSleep0Us.exchange(0);
    uint64_t crUs = s_createUs.exchange(0), rtCrUs = s_rtCreateUs.exchange(0);
    uint64_t sh = s_shaders.exchange(0), nsh = s_newShaders.exchange(0), tx = s_textures.exchange(0), bf = s_buffers.exchange(0), sv = s_srvs.exchange(0);
    uint64_t msN[3], msU[3];
    for (int i = 0; i < 3; i++) { msN[i] = s_mapSlow[i].exchange(0); msU[i] = s_mapSlowUs[i].exchange(0); }
    uint64_t mDisc = s_mapDiscard.exchange(0), pHit = s_poolHits.exchange(0), pMiss = s_poolMiss.exchange(0), dynInit = s_dynInit.exchange(0), sConv = s_stagingConv.exchange(0), cReu = s_convReused.exchange(0), cMaps = s_convMaps.exchange(0);
    for (int i = 0; i < OP_COUNT; i++) { g_fo.us[i] = opUs[i]; g_fo.n[i] = opCnt[i]; }
    memcpy(g_topPrev, g_top, sizeof(g_top)); g_topPrevN = g_topN; g_topN = 0; memset(g_top, 0, sizeof(g_top));
    g_gcN = s_gcN.exchange(0); g_gcB = s_gcB.exchange(0); g_gcUs = s_gcUs.exchange(0);
    // TraversalQueue: quando o jogo manda um bloco grande (copia > 48 MB ou 64+ texturas novas), a fila da GPU sobe
    // por alguns quadros, para a parada do driver no Present nao segurar a tela; depois volta ao normal
    if (g_cfg.travQueue > 0 && g_dxgiDev) {
        static int hold = 0;
        if (g_gcB > (48ull << 20) || tx >= 64) {
            if (!hold) { g_dxgiDev->SetMaximumFrameLatency((UINT)g_cfg.travQueue); Log("TraversalQueue: fila %d (copia %.1f MB, %llu texturas)", g_cfg.travQueue, g_gcB / 1048576.0, (unsigned long long)tx); }
            hold = g_cfg.travQueueFrames;
        } else if (hold && --hold == 0) { g_dxgiDev->SetMaximumFrameLatency((UINT)(g_cfg.maxFrameLatency > 0 ? g_cfg.maxFrameLatency : 3)); Log("TraversalQueue: fila de volta a %d", g_cfg.maxFrameLatency); }
    }
    g_fo.pres = presUs; g_fo.tex = tx; g_fo.buf = bf; g_fo.srv = sv; g_fo.crUs = rtCrUs; g_fo.stgN = s_stgFrN; g_fo.stgUs = s_stgFrUs; g_fo.stgCpUs = s_stgFrCpUs; g_fo.stgB = s_stgFrBytes;
    g_fo.slow = msN[0] + msN[1] + msN[2]; g_fo.slowUs = msU[0] + msU[1] + msU[2]; g_fo.freeUs = rtDstrUs; g_fo.sl0 = rtS0; g_fo.tickUs = double(QpcToUs(Qpc() - ftIn));
    g_sumMapSlow[0] += msN[0]; g_sumMapSlow[1] += msN[1]; g_sumMapSlow[2] += msN[2];
    g_sumMapSlowUs += msU[0] + msU[1] + msU[2]; g_sumPoolHit += pHit; g_sumPoolMiss += pMiss;
    // F9: alterna a correcao de velocidade do modo 120 (1.0 -> 0.75 -> 0.5) e grava no .ini
    if (g_cfg.fps120 && g_cfg.hotkeys && !g_migoto && (g_frameNo % 6) == 0) {   // com 3DMigoto as teclas F8-F10 sao dele   // teclas lidas a cada 6 frames (GetAsyncKeyState custa tempo na thread de render)
        // F1 (so com [Debug] KusarigamaTest=1): 1 bip = fps do .ini, 2 bips = 60 fps, os dois com a correcao
        static const bool chainTest = GetPrivateProfileIntW(L"Debug", L"KusarigamaTest", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
        if (chainTest && g_chainOrig) {
            static bool f1prev = false; static int64_t next = 0;
            const bool f1 = (GetAsyncKeyState(VK_F1) & 0x8000) != 0;
            if (f1 && !f1prev) {
                const int m = (g_testMode + 1) % 4;
                g_testMode = m; Log("F1: modo %d da roupa", m + 1);
                HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { for (int i = 0; i <= (int)(uintptr_t)p; i++) { Beep(1100, 110); Sleep(90); } return 0; }, (void*)(uintptr_t)m, 0, nullptr);
                if (bt) CloseHandle(bt);
            }
            f1prev = f1;
            if (Qpc() > next) {
                next = Qpc() + g_qpf.QuadPart * 5; const LONG c = InterlockedExchange(&s_chainCalls, 0), k = InterlockedExchange(&s_chainTicks, 0), p = InterlockedExchange(&s_chainStopped, 0);
                if (c || p) Log("Kusarigama 5s: modo %ld, %ld chamadas, %ld passos de fisica, %ld paradas, %ld poses corrigidas (%ld em grupo), camera %.3f", g_chainMode, c, k, p, InterlockedExchange(&s_poseFixed, 0), InterlockedExchange(&s_poseHeld, 0), nioh1fix::runtime::g.timingData ? *(volatile float*)(nioh1fix::runtime::g.timingData + 9) : 0.f);
            }
        }
        static bool f9prev = false;
        bool f9 = g_cfg.testKeys && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (f9 && !f9prev) {
            static const double lv[] = { 1.0, 0.75, 0.5 };
            int cur = 0; for (int i = 0; i < 3; i++) if (std::fabs(nioh1fix::runtime::gSpeedCorrection - lv[i]) < 0.01) cur = i;
            double nv = lv[(cur + 1) % 3];
            nioh1fix::runtime::gSpeedCorrection = nv;
            wchar_t b[16]; swprintf_s(b, L"%.2f", nv);
            WritePrivateProfileStringW(L"Fps120", L"SpeedCorrection", b, GamePath(L"NiohStutterFix.ini").c_str());
            Log("F9: SpeedCorrection = %.2f (gravado no .ini)", nv);
            int freq = nv > 0.9 ? 1000 : nv > 0.6 ? 750 : 500;
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { Beep((DWORD)(uintptr_t)p, 120); return 0; }, (void*)(uintptr_t)freq, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f9prev = f9;
        // F10: alterna a correcao do tecido para comparar ao vivo (1 bip = 1.0, 2 = 0.5, 3 = 2.0, longo = original do jogo)
        static bool f10prev = false;
        bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (f10 && !f10prev && g_clothDt) {
            static const double cs[] = { -1.0, 1.0, 2.0, 0.0 };
            int cur = 0; for (int i = 0; i < 4; i++) if (std::fabs(g_cfg.clothScale - cs[i]) < 0.01) cur = i;
            int ni = (cur + 1) % 4; g_cfg.clothScale = cs[ni];
            wchar_t b[16]; swprintf_s(b, L"%.2f", cs[ni]);
            WritePrivateProfileStringW(L"Fps120", L"ClothScale", b, GamePath(L"NiohStutterFix.ini").c_str());
            Log("F10: ClothScale = %.2f%s", cs[ni], ni == 0 ? " (tecido a 60 Hz fixos)" : ni == 3 ? " (tecido como o jogo original, dt 1/60)" : "");
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { int n = (int)(uintptr_t)p; if (n == 3) Beep(400, 500); else for (int i = 0; i <= n; i++) { Beep(900, 90); Sleep(70); } return 0; }, (void*)(uintptr_t)ni, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f10prev = f10;
        // F11: onde a correcao de velocidade e aplicada (1 bip = animacao+jogabilidade, 2 = so jogabilidade, 3 = so animacao)
        static bool f11prev = false;
        bool f11 = g_cfg.testKeys && (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (f11 && !f11prev) {
            static const double mul[3] = { 2.0, 1.0, 4.0 };
            int nm = 0; for (int q = 0; q < 3; q++) if (mul[q] == nioh1fix::runtime::gRefMul) nm = (q + 1) % 3;
            nioh1fix::runtime::gRefMul = mul[nm];
            wchar_t b[16]; swprintf_s(b, L"%.1f", mul[nm]);
            WritePrivateProfileStringW(L"Fps120", L"RefMul", b, GamePath(L"NiohStutterFix.ini").c_str());
            Log("F11: RefMul = %.1f", mul[nm]);
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { for (int i = 0; i <= (int)(uintptr_t)p; i++) { Beep(1200, 90); Sleep(70); } return 0; }, (void*)(uintptr_t)nm, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f11prev = f11;
        // F8: quais rotinas de tecido ficam presas a 60 Hz (1 bip = todas, 2 = ancoras livres, 3 = passo livre, 4 = swing livre)
        static bool f8prev = false;
        bool f8 = g_cfg.testKeys && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
        if (f8 && !f8prev) {
            static const int masks[4] = { 7, 6, 5, 3 };
            int k = 0; for (int q = 0; q < 4; q++) if (masks[q] == g_cfg.clothMask) k = q;
            k = (k + 1) % 4; g_cfg.clothMask = masks[k];
            wchar_t b[8]; swprintf_s(b, L"%d", g_cfg.clothMask);
            WritePrivateProfileStringW(L"Fps120", L"ClothMask", b, GamePath(L"NiohStutterFix.ini").c_str());
            Log("F8: ClothMask = %d", g_cfg.clothMask);
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { for (int i = 0; i <= (int)(uintptr_t)p; i++) { Beep(900, 90); Sleep(70); } return 0; }, (void*)(uintptr_t)k, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f8prev = f8;
        // F7: intensidade do motion blur (1 bip = original, 2 = metade, 3 = desligado)
        static bool f7prev = false;
        bool f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
        if (f7 && !f7prev) {
            static const float vals[3] = { 1.0f, 0.5f, 0.0f };
            int k = 0; for (int q = 0; q < 3; q++) if (vals[q] == g_cfg.mbScale) k = q;
            k = (k + 1) % 3; g_cfg.mbScale = vals[k];
            wchar_t b[16]; swprintf_s(b, L"%.2f", g_cfg.mbScale);
            WritePrivateProfileStringW(L"Fps120", L"MotionBlurScale", b, GamePath(L"NiohStutterFix.ini").c_str());
            Log("F7: MotionBlurScale = %.2f (shader encontrado: %s, parametros lidos: %s)", g_cfg.mbScale, g_mbVelCS ? "sim" : "nao", g_mbHave ? "sim" : "nao");
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { for (int i = 0; i <= (int)(uintptr_t)p; i++) { Beep(600, 90); Sleep(70); } return 0; }, (void*)(uintptr_t)k, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f7prev = f7;
        // F5: liga/desliga a compensacao dos passos 2/3 (1 bip = desligada, 2 = ligada)
        static bool f5prev = false;
        bool f5 = g_cfg.testKeys && (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
        if (f5 && !f5prev) {
            int v = g_cfg.tickLock ? 0 : 1; g_cfg.tickLock = v ? 1 : 0;
            WritePrivateProfileStringW(L"Fps120", L"TickLock", v ? L"1" : L"0", GamePath(L"NiohStutterFix.ini").c_str());
            Log("F5: TickLock = %d", g_cfg.tickLock);
            HANDLE bt = CreateThread(nullptr, 0, [](void* p) -> DWORD { for (int i = 0; i <= (int)(uintptr_t)p; i++) { Beep(1000, 90); Sleep(70); } return 0; }, (void*)(uintptr_t)v, 0, nullptr);
            if (bt) CloseHandle(bt);
        }
        f5prev = f5;    }
    std::string bufHist, texHist;
    if (!g_lastPresent) { g_lastPresent = now; BufHistTake(false); return; }
    double dt = double(now - g_lastPresent) * 1000.0 / double(g_qpf.QuadPart);
    {
        double thr0 = g_cfg.hitchMs > 0 ? g_cfg.hitchMs : std::max(25.0, g_ema * 2.0);
        bufHist = BufHistTake(g_frames > 300 && dt > thr0 && dt < 5000);
        texHist = TexHistTake(g_frames > 300 && dt > thr0 && dt < 5000);
    }
    int64_t frameStart = g_lastPresent;
    uint64_t stgN = s_stgFrN.exchange(0), stgUs = s_stgFrUs.exchange(0), stgCpUs = s_stgFrCpUs.exchange(0), stgBytes = s_stgFrBytes.exchange(0);
    g_lastPresent = now;
    g_prevDt = dt;
    g_frames++;
    g_win.push_back((float)dt);
    double thr = g_cfg.hitchMs > 0 ? g_cfg.hitchMs : std::max(25.0, g_ema * 2.0);
    if (g_cfg.travCap > 0 && g_frames > 300 && ((dt > thr && dt < 5000) || stgN >= 16 || tx >= 32 || bf >= 300)) {
        if (now >= g_travUntil.load()) s_travOn++;
        g_travUntil = now + int64_t(g_cfg.travHoldMs) * g_qpf.QuadPart / 1000;
    }
    if (g_frames > 300 && dt > thr && dt < 5000) {
        g_hitches++;
        Log("HITCH %.1fms (media %.1fms) | RENDER: Sleep(0) %llux (esperas %llu, %.1fms), Sleep(n) %llux %.1fms, disco %llu leituras %.1fms, D3D create %.1fms | "
            "TODAS: disco %llu leituras %.1fMB %.1fms (max %.1fms), opens %llu, D3D create %.1fms, shaders %llu (novos %llu), tex %llu, buf %llu, srv %llu",
            dt, g_ema, rtS0, rtSpin, rtS0Us / 1000.0, rtSlC, rtSl / 1000.0, rtRdCnt, rtRdUs / 1000.0, rtCrUs / 1000.0,
            rdCnt, rdBytes / 1048576.0, rdUs / 1000.0, rdMax / 1000.0, opens, crUs / 1000.0, sh, nsh, tx, bf, sv);
        std::string ops; char ob[96];
        for (int i = 0; i < OP_COUNT; i++) if (opCnt[i]) { sprintf_s(ob, "%s%s %llux %.1fms", ops.empty() ? "" : ", ", kOpName[i], opCnt[i], opUs[i] / 1000.0); ops += ob; }
        Log("  RENDER contexto: Present anterior %.1fms%s%s | destruicoes buf/tex %llu (adiadas %llu, na render %llu = %.1fms)",
            presUs / 1000.0, ops.empty() ? "" : ", ", ops.c_str(), dstr, dfr, rtDstr, rtDstrUs / 1000.0);
        Log("  MAP lentos na render(>20us): buffer novo %llux %.1fms, buffer antigo %llux %.1fms, textura %llux %.1fms | DISCARD %llu | pool: reaproveitados %llu, criados %llu | DYNAMIC com dados iniciais (fora do pool) %llu | STAGING->DYNAMIC %llu (reaproveitados %llu, Maps convertidos %llu) | sem renomear (total) %llu",
            msN[0], msU[0] / 1000.0, msN[1], msU[1] / 1000.0, msN[2], msU[2] / 1000.0, mDisc, pHit, pMiss, dynInit, sConv, cReu, cMaps, (unsigned long long)s_freshNoOv.load());
        if (!bufHist.empty()) Log("  BUFFERS criados no frame: %s", bufHist.c_str());
        if (!texHist.empty()) Log("  TEXTURAS criadas no frame: %s", texHist.c_str());
        if (stgN) Log("  ENVIO de texturas: %llu texturas, %.1f MB, %.1fms no total (copia de memoria %.1fms)", stgN, stgBytes / 1048576.0, stgUs / 1000.0, stgCpUs / 1000.0);
        if (g_cfg.profiler) {
            AcquireSRWLockExclusive(&g_hwLock);
            if (g_hwN < 32) g_hwQ[g_hwN++] = { frameStart, now, dt };
            ReleaseSRWLockExclusive(&g_hwLock);
        }
    }
    // media movel com todos os frames (limitados), para 30 fps estaveis nao contarem como hitch
    double dtc = std::min(dt, 100.0);
    g_ema = g_ema == 0 ? dtc : g_ema * 0.97 + dtc * 0.03;
    double t = NowMs();
    if (t - g_lastSummary > 30000 && g_win.size() > 10) {
        std::vector<float> v = g_win; std::sort(v.begin(), v.end());
        double sum = 0; for (float x : v) sum += x;
        auto lowFps = [&](double frac) { size_t n = std::max<size_t>(1, size_t(v.size() * frac)); double s2 = 0; for (size_t i = v.size() - n; i < v.size(); i++) s2 += v[i]; return 1000.0 / (s2 / n); };
        Log("RESUMO 30s: %zu frames, media %.2fms (%.0f fps), 1%% low %.0f fps, 0.1%% low %.0f fps, p99 %.1fms, max %.1fms, hitches total %llu",
            v.size(), sum / v.size(), 1000.0 / (sum / v.size()), lowFps(0.01), lowFps(0.001), v[size_t(v.size() * 0.99)], v.back(), g_hitches);
        { static uint64_t lf = 0; uint64_t fr = g_frames - lf; lf = g_frames; Log("  Laco do jogo: %.2f passos por frame", fr ? double(s_gameTicks.exchange(0)) / fr : 0.0); }
        Log("  Passos: travados em %d por frame, esperas %llu, tempo maximo atingido %llu", g_cfg.tickLock, (unsigned long long)s_tickWaits.exchange(0), (unsigned long long)s_tickTimeouts.exchange(0));
        if (g_clothRun) { auto* cn = (volatile uint64_t*)((uint8_t*)g_clothRun + 0x3C); WorldStats(); Log("  Tecido: chamadas Verlet %llu/%llu, swing %llu/%llu, modo %.2f", cn[0], cn[1], cn[2], cn[3], g_cfg.clothScale); for (int q = 0; q < 4; q++) cn[q] = 0; }
        Log("  Texturas: criadas com dados %llu / sem dados %llu | pool de texturas: reaproveitadas %llu, novas %llu, livres %.1f MB | envio por STAGING %llu (novas %llu, %.0f MB), via UpdateSubresource %llu",
            s_texData.exchange(0), s_texNoData.exchange(0), s_texHits.exchange(0), s_texMiss.exchange(0), g_texFreeBytes / 1048576.0, s_stgUploads.exchange(0), s_stgNew.exchange(0), g_stgBytes / 1048576.0, s_stgFallback.exchange(0));
        {   // tipos de textura que mais faltaram no pool (historico x pre-criado x faltas)
            std::vector<std::pair<uint32_t, std::string>> v; std::string out;
            AcquireSRWLockExclusive(&g_warmLock);
            for (auto& e : g_texMissK) v.push_back({ e.second, e.first });
            std::sort(v.rbegin(), v.rend());
            for (size_t i = 0; i < v.size() && i < 8; i++) {
                auto f = g_warmFile.find(v[i].second); auto m = g_warmMadeK.find(v[i].second);
                char b[200]; snprintf(b, sizeof(b), "%s[faltas %u, historico %u, pre-criadas %u]; ", v[i].second.c_str(), v[i].first,
                    f == g_warmFile.end() ? 0 : f->second, m == g_warmMadeK.end() ? 0 : m->second);
                out += b;
            }
            g_texMissK.clear();
            ReleaseSRWLockExclusive(&g_warmLock);
            if (!out.empty()) Log("  Texturas que faltaram: %s", out.c_str());
        }
        {
            AcquireSRWLockShared(&g_poolLock);
            size_t used = g_poolUsed.size(); uint64_t freeB = g_poolFreeBytes;
            ReleaseSRWLockShared(&g_poolLock);
            Log("  D3D: Map lentos %llu (novo %llu / antigo %llu / textura %llu) = %.0fms | pool: reaproveitados %llu, criados %llu, rastreados %zu, livres %.1f MB",
                g_sumMapSlow[0] + g_sumMapSlow[1] + g_sumMapSlow[2], g_sumMapSlow[0], g_sumMapSlow[1], g_sumMapSlow[2], g_sumMapSlowUs / 1000.0,
                g_sumPoolHit, g_sumPoolMiss, used, freeB / 1048576.0);
            g_sumMapSlow[0] = g_sumMapSlow[1] = g_sumMapSlow[2] = 0; g_sumMapSlowUs = g_sumPoolHit = g_sumPoolMiss = 0;
        }
        if (g_cfg.texReuse) Log("  Texturas iguais: reaproveitadas %llu (~%.0f MB) em %.1f ms, alteradas pelo jogo %llu | conferidas na placa: iguais %llu, DIFERENTES %llu, na fila %zu%s", (unsigned long long)s_reuN.exchange(0), s_reuB.exchange(0) / 1048576.0, s_reuUs.exchange(0) / 1000.0, (unsigned long long)s_reuDirty.exchange(0), (unsigned long long)s_reuOk.load(), (unsigned long long)s_reuBad.load(), g_ver.size(), g_texReuseOff ? " | DESLIGADO" : "");
        if (g_cfg.stagingReuseKB) Log("  Ordem da geometria: copias vazias dispensadas %llu, com conteudo (caminho original) %llu | conferida na placa: iguais %llu, DIFERENTES %llu, na fila %zu%s", (unsigned long long)s_geoSkip.exchange(0), (unsigned long long)s_geoKeep.exchange(0), (unsigned long long)s_gvOk.load(), (unsigned long long)s_gvBad.load(), g_gv.size(), g_premapOff ? " | DESLIGADO" : "");
        if (g_cfg.stagingReuseKB) Log("  Ja mapeados: usados %llu, feitos %llu em %.1f ms, prontos %d", (unsigned long long)s_premapUsed.exchange(0), (unsigned long long)s_premapMade.exchange(0), s_premapUs.exchange(0) / 1000.0, g_premapN.load());
        if (g_cfg.stagingReuseKB) Log("  Geometria: reaproveitados %llu, novos %llu, esperas pela GPU %llu, memoria preparada %.0f MB (faltam %zu)", (unsigned long long)s_geoHits.exchange(0), (unsigned long long)s_geoNew.exchange(0), (unsigned long long)s_geoWait.exchange(0), s_prepB.load() / 1048576.0, g_prep.size());
        if (g_limiterOn) Log("  Limitador proprio: espera total %.0fms, frames atrasados %llu (perfil ativo %ld)",
            s_limWaitUs.exchange(0) / 1000.0, s_limLate.exchange(0), *g_activeProfile);
        { uint64_t n = s_latN.exchange(0), sum = s_latSumUs.exchange(0), mx = s_latMaxUs.exchange(0), llw = s_llWaitUs.exchange(0), llt = s_llTicks.exchange(0);
          Log("  Latencia: logica->tela media %.1fms (max %.1fms, %llu frames) | baixa latencia %s: espera antes da logica %.0fms em %llu passos",
              n ? sum / 1000.0 / n : 0.0, mx / 1000.0, n, g_cfg.lowLatency ? (LowLatencyActive() ? "ativa" : "ligada (inativa agora)") : "desligada", llw / 1000.0, llt);
          static LONG pa = 0, ps = 0; LONG a = nioh1fix::runtime::g.inputAccepted, s = nioh1fix::runtime::g.inputSkipped;
          Log("  Controle: leituras aceitas %ld, descartadas %ld", a - pa, s - ps); pa = a; ps = s;
          if (g_cfg.s2dPreRename) { uint64_t n = s_preRenN.exchange(0), us = s_preRenUs.exchange(0);
              Log("  S2DPreRename: %llu buffers renomeados em frames calmos, %.1f ms no total (%.1f us cada)", (unsigned long long)n, us / 1000.0, n ? double(us) / n : 0.0); }
          if (g_cfg.s2dNoOverwrite) Log("  S2DNoOverwrite: %llu buffers reaproveitados sem renomear (GPU terminou ate o frame %llu, atual %llu)",
              (unsigned long long)s_s2dIdle.exchange(0), (unsigned long long)g_gpuDone.load(), (unsigned long long)g_frameNo.load());
          if (g_cfg.travCap > 0) Log("  Traversal cap (%d fps por %d ms): ativado %llux, %llu frames limitados", g_cfg.travCap, g_cfg.travHoldMs,
              (unsigned long long)s_travOn.exchange(0), (unsigned long long)s_travFrames.exchange(0)); }
        g_win.clear(); g_lastSummary = t;
        if (g_shFile) { EnterCriticalSection(&g_shCs); fflush(g_shFile); LeaveCriticalSection(&g_shCs); }
        LogFlush();
    }
}

// ---------------------------------------------------------------------------
// Limitador de frames: o motor (Katana) chama, logo apos cada Present, uma funcao
// limitadora baseada em QPC (assinatura documentada pelo projeto Nioh1Fix, MIT,
// RobertTausig). O profiler mostrou que ~25-30% do tempo dos hitches fica nela
// (nioh+0xA9C2F0) e os hitches agrupam em multiplos de 16.67ms: um frame lento
// e empurrado ate o proximo slot da grade. Substituimos por um limitador proprio
// que mantem o alvo do perfil ativo (60/30) mas, apos um frame atrasado, segue
// imediatamente (sem arredondar para o proximo slot e sem tentar recuperar).
// ---------------------------------------------------------------------------
static bool MatchPat(const uint8_t* p, const char* pat, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char a = pat[2 * i], b = pat[2 * i + 1];
        if (a == '?') continue;
        auto hx = [](char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
        if (p[i] != uint8_t(hx(a) * 16 + hx(b))) return false;
    }
    return true;
}
// procura padrao unico nas secoes executaveis do exe; retorna nullptr se 0 ou >1 ocorrencias
static uint8_t* FindUnique(const char* pat, int* count) {
    size_t n = strlen(pat) / 2;
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    auto* dos = (IMAGE_DOS_HEADER*)base;
    auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* hit = nullptr; int c = 0;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; s++) {
        if (!(sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* secA = base + sec[s].VirtualAddress;
        uint8_t* secEnd = secA + sec[s].Misc.VirtualSize;
        uint8_t first = 0; bool firstFixed = pat[0] != '?';
        if (firstFixed) { auto hx = [](char ch) { return ch <= '9' ? ch - '0' : ch - 'A' + 10; }; first = uint8_t(hx(pat[0]) * 16 + hx(pat[1])); }
        // percorre so regioes commitadas e legiveis (a secao pode ter paginas reservadas/guard)
        for (uint8_t* r = secA; r < secEnd;) {
            MEMORY_BASIC_INFORMATION mbi;
            if (!VirtualQuery(r, &mbi, sizeof(mbi))) break;
            uint8_t* rEnd = std::min(secEnd, (uint8_t*)mbi.BaseAddress + mbi.RegionSize);
            DWORD pr = mbi.Protect & 0xFF;
            bool readable = mbi.State == MEM_COMMIT && !(mbi.Protect & PAGE_GUARD) &&
                (pr == PAGE_EXECUTE_READ || pr == PAGE_EXECUTE_READWRITE || pr == PAGE_EXECUTE_WRITECOPY || pr == PAGE_READONLY || pr == PAGE_READWRITE || pr == PAGE_WRITECOPY);
            if (readable && size_t(rEnd - r) >= n) {
                for (uint8_t* p = r; p + n <= rEnd; p++) {
                    if (firstFixed && *p != first) continue;
                    if (MatchPat(p, pat, n)) { if (!hit) hit = p; c++; }
                }
            }
            r = rEnd;
        }
    }
    if (count) *count = c;
    return c == 1 ? hit : nullptr;
}
static const char kPatLimiter[] =
    "48895C240848896C2410488974241848897C242041564883EC20803900488B"
    "F94863EA75318B410485C07413";
static const char kPatGameplay[] = "486305????????488D0C40488D05????????F30F100488C3";

// diagnostico: descobre o que e d3d11+0x171CD0 (hotspot dos hitches) no device REAL do jogo
// so roda com Log=1 e protegido: com ReShade o device/contexto e o objeto dele, com vtable menor
static void DiagHotspotImpl();
static void DiagHotspot() {
    if (!g_cfg.log) return;
    __try { DiagHotspotImpl(); } __except (EXCEPTION_EXECUTE_HANDLER) { Log("DIAG: scan interrompido (objeto de outro programa, ex.: ReShade)"); }
}
static void DiagHotspotImpl() {
    auto* nb = (uint8_t*)GetModuleHandleW(nullptr);
    auto* db = (uint8_t*)GetModuleHandleW(L"d3d11.dll");
    const DWORD sites[] = { 0x2BDDD9, 0x2DB507, 0xA9C2F0 };
    for (DWORD s : sites) {
        char hex[200]; int o = 0;
        for (int i = -24; i < 8; i++) o += sprintf_s(hex + o, sizeof(hex) - o, "%02X%s", nb[s + i], i == -1 ? "|" : "");
        Log("DIAG nioh+0x%X: %s", s, hex);
    }
    const DWORD targets[] = { 0x171CD0, 0x17A380, 0x1C36B0 };
    auto scan = [&](const char* nm, void* obj, int cnt) {
        if (!obj || !db) return;
        void** vt = *(void***)obj;
        for (int i = 0; i < cnt; i++) {
            // le o ponteiro atual; se for hook nosso, usa o original salvo em VtHook nao e trivial -> compara direto e via jmp
            uint8_t* a = (uint8_t*)vt[i];
            for (DWORD t : targets) {
                uint8_t* tg = db + t;
                bool hit = a == tg;
                if (!hit && a[0] == 0xE9 && a + 5 + *(int32_t*)(a + 1) == tg) hit = true;
                if (hit) Log("DIAG d3d11+0x%X = %s[%d]", t, nm, i);
            }
        }
    };
    if (g_gameDev) {
        scan("Device", g_gameDev, 43);
        ID3D11Device5* d5 = nullptr; if (SUCCEEDED(g_gameDev->QueryInterface(IID_PPV_ARGS(&d5)))) { scan("Device5", d5, 70); d5->Release(); }
    }
    if (g_gameCtx) {
        scan("Context", g_gameCtx, 115);
        ID3D11DeviceContext4* c4 = nullptr; if (SUCCEEDED(g_gameCtx->QueryInterface(IID_PPV_ARGS(&c4)))) { scan("Context4", c4, 150); c4->Release(); }
        ID3D11Multithread* mt = nullptr; if (SUCCEEDED(g_gameCtx->QueryInterface(IID_PPV_ARGS(&mt)))) { scan("Multithread", mt, 7); mt->Release(); }
    }
    if (g_gameCtx) {
        void** vt = *(void***)g_gameCtx;
        Log("DIAG ctx vt atual=%p (d3d11+0x%llX) Map=%p Flush=%p | hooks Map: n=%d vt0=%p ; Flush: n=%d vt0=%p",
            vt, (unsigned long long)((uint8_t*)vt - db), vt[14], vt[111], vh_Op[OP_MAP].n, vh_Op[OP_MAP].n ? vh_Op[OP_MAP].slots[0].vt : nullptr,
            vh_Op[OP_FLUSH].n, vh_Op[OP_FLUSH].n ? vh_Op[OP_FLUSH].slots[0].vt : nullptr);
    }
    Log("DIAG: fim do scan de vtables"); LogFlush();
}

static void SetupLimiter() {
    static bool diag = false; if (!diag) { diag = true; DiagHotspot(); }
    g_limiterTried = true;
    if (g_cfg.fps120) {
        // modo 120: a logica do Nioh1Fix (iniciada no carregamento da DLL, antes das threads do jogo)
        // desativa o limitador do motor e muda a tabela para 120. Aqui so esperamos ela publicar a tabela.
        uint8_t* table = nioh1fix::runtime::gProfileTable;
        volatile LONG* active = nioh1fix::runtime::g.activeProfile;
        if (!table || !active) {
            static uint64_t waits = 0;
            if (waits++ < 36000) g_limiterTried = false;   // tenta de novo no proximo Present (ate ~5 min)
            else Log("Fps120: a logica do Nioh1Fix nao ficou pronta; limitador proprio desligado");
            return;
        }
        g_activeProfile = active; g_profileTable = table;
        g_limTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        g_limiterOn = true;
        if (g_cfg.clothFix) PatchClothDt();
    { static bool gc = false; if (!gc) { gc = true; PatchGameCopy((uint8_t*)GetModuleHandleW(nullptr)); } }
        PatchGameTick();
        Log("Fps120: Nioh1Fix pronto (perfil ativo %ld = %.0f fps). Limitador proprio segue o fps da tabela.", *active, *(float*)(table + *active * 12));
        return;
    }
    Log("Limitador: procurando assinaturas..."); LogFlush();
    int cL = 0, cG = 0;
    uint8_t* lim = FindUnique(kPatLimiter, &cL);
    uint8_t* gp = FindUnique(kPatGameplay, &cG);
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    if (!lim || !gp) { Log("Limitador: assinaturas nao encontradas (limiter %d, perfil %d ocorrencias) -> mantendo o limitador original", cL, cG); return; }
    auto* active = (volatile LONG*)(gp + 7 + *(int32_t*)(gp + 3));
    auto* table = gp + 11 + 7 + *(int32_t*)(gp + 14);  // lea rax,[rip+X] comeca no byte 11
    LONG idx = *active;
    float f0 = *(float*)(table), f1 = *(float*)(table + 12), f3 = *(float*)(table + 36);
    if (idx < 0 || idx > 3 || f0 != 60.f || f1 != 30.f || f3 != 60.f) {
        Log("Limitador: tabela de perfis inesperada (idx %ld, %.1f/%.1f/%.1f) -> mantendo o original", idx, f0, f1, f3); return;
    }
    g_activeProfile = active; g_profileTable = table;
    DWORD old;
    if (!VirtualProtect(lim, 6, PAGE_EXECUTE_READWRITE, &old)) { Log("Limitador: VirtualProtect falhou"); return; }
    static const uint8_t patch[6] = { 0xC3, 0x90, 0x90, 0x90, 0x90, 0x90 };
    memcpy(lim, patch, 6);
    VirtualProtect(lim, 6, old, &old);
    FlushInstructionCache(GetCurrentProcess(), lim, 6);
    g_limTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    g_limiterOn = true;
    Log("Limitador: original em nioh+0x%llX desativado; perfis em nioh+0x%llX (ativo %ld = %.0f fps). Usando limitador proprio sem quantizacao.",
        (unsigned long long)(lim - base), (unsigned long long)(table - base), idx, *(float*)(table + idx * 12));
}

static void LatencyOnPresent() {
    if (!g_cfg.log) return;
    int64_t ts = g_renderTickStart.exchange(0);
    if (ts) { uint64_t us = QpcToUs(Qpc() - ts); if (us < 200000) { s_latSumUs += us; s_latN++; if (us > s_latMaxUs) s_latMaxUs = us; } }
    g_renderStartPending = true;
}
// [Limiter] Pace=1: a espera fica logo antes do Present (como o RivaTuner). O quadro pronto espera a hora certa, entao o
// intervalo entre as entregas nao depende de quanto cada quadro demorou. Pace=0: espera depois do Present, como antes.
static bool PaceFront() { return g_cfg.pace == 1 && !g_cfg.lowLatency && g_limiterOn; }
// Trocar o FpsCap no .ini com o jogo aberto vale em ate 1 segundo
static int g_capIni = 0;
// FpsCap=auto: Hz do monitor em que o jogo esta, menos FpsCapBelowHz por cento (fica dentro do G-Sync/FreeSync). O valor e fixo;
// so muda se a janela for para outro monitor ou se a frequencia dele mudar. A consulta ao Windows roda fora da thread do jogo.
static std::atomic<HWND> g_capWnd{nullptr}; static std::atomic<int> g_autoCap{0}, g_autoHz{0};
static double MonitorHz(HWND w, bool exact = true) {
    HMONITOR mon = w ? MonitorFromWindow(w, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi); if (!GetMonitorInfoW(mon, &mi)) return 0;
    UINT32 np = 0, nm = 0;   // valor exato (239,76 em vez de 239)
    if (exact && GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) == ERROR_SUCCESS && np) {
        std::vector<DISPLAYCONFIG_PATH_INFO> p(np); std::vector<DISPLAYCONFIG_MODE_INFO> m(nm);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, p.data(), &nm, m.data(), nullptr) == ERROR_SUCCESS) for (UINT32 i = 0; i < np; i++) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME s{}; s.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME; s.header.size = sizeof(s); s.header.adapterId = p[i].sourceInfo.adapterId; s.header.id = p[i].sourceInfo.id;
            const auto& r = p[i].targetInfo.refreshRate;
            if (DisplayConfigGetDeviceInfo(&s.header) == ERROR_SUCCESS && !wcscmp(s.viewGdiDeviceName, mi.szDevice) && r.Denominator) return double(r.Numerator) / r.Denominator;
        }
    }
    DEVMODEW dm{}; dm.dmSize = sizeof(dm); return EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) ? (double)dm.dmDisplayFrequency : 0;
}
static int AutoCapFor(double hz) { return hz >= 40 && hz <= 1000 ? std::max(30, int(std::lround(hz) * (100 - g_cfg.capBelow) / 100)) : 0; }
static DWORD WINAPI AutoCapThread(LPVOID) {
    for (;; Sleep(2000)) { const double hz = MonitorHz(g_capWnd); if (const int c = AutoCapFor(hz)) { g_autoHz = (int)std::lround(hz); g_autoCap = c; } }
}
static void StartAutoCap() { static std::atomic<bool> on{false}; if (!on.exchange(true)) if (HANDLE h = CreateThread(nullptr, 0, AutoCapThread, nullptr, 0, nullptr)) CloseHandle(h); }
static void SetCap(int cap) { g_cfg.fpsCap = cap; nioh1fix::runtime::gStableTargetFps = cap; }
static void ReloadCap() {
    if (g_cfg.capAuto && g_cfg.fps120) if (const int c = g_autoCap; c && c != g_cfg.fpsCap) { SetCap(c); Log("FpsCap automatico: monitor %d Hz -> %d fps (%d%% abaixo)", g_autoHz.load(), c, g_cfg.capBelow); }
    static int64_t next = 0; static FILETIME seen{}; const int64_t now = Qpc();
    if (g_cfg.fps120) return;   // v1.6: sem trava propria no fps alto
    if (!g_cfg.pace || !g_cfg.fps120 || now < next) return;
    next = now + g_qpf.QuadPart; const std::wstring ini = GamePath(L"NiohStutterFix.ini");
    WIN32_FILE_ATTRIBUTE_DATA fa{}; if (!GetFileAttributesExW(ini.c_str(), GetFileExInfoStandard, &fa)) return;
    if (!memcmp(&seen, &fa.ftLastWriteTime, sizeof(seen))) return;
    const bool first = !seen.dwLowDateTime && !seen.dwHighDateTime; seen = fa.ftLastWriteTime;
    int cap = GetPrivateProfileIntW(L"Fps120", L"FpsCap", g_cfg.fpsCap, ini.c_str());
    { wchar_t b[16]{}; GetPrivateProfileStringW(L"Fps120", L"FpsCap", L"", b, 16, ini.c_str()); if (!_wcsicmp(b, L"auto")) cap = -2; }
    const int below = std::clamp((int)GetPrivateProfileIntW(L"Fps120", L"FpsCapBelowHz", 5, ini.c_str()), 0, 50);
    if (below != g_cfg.capBelow) { g_cfg.capBelow = below; if (g_autoHz) g_autoCap = AutoCapFor(g_autoHz); }
    if (first) { g_capIni = g_cfg.capAuto ? -2 : g_cfg.fpsCap; return; }
    if (cap == -2) { if (g_capIni != -2) { g_capIni = -2; g_cfg.capAuto = true; StartAutoCap(); Log("FpsCap trocado no .ini: auto"); } return; }
    if (cap == g_capIni || (cap != 0 && (cap < 30 || cap > 1000))) return;
    g_capIni = cap; g_cfg.capAuto = false; SetCap(cap);
    Log("FpsCap trocado no .ini: %d", cap);
}
// Ritmo real das entregas, medido imediatamente antes do Present do sistema
static std::vector<float> g_paceErr; static uint32_t g_paceLate = 0; static int64_t g_paceUntil = 0;
static void PaceStats() {
    if (!g_cfg.log || g_cfg.fpsCap <= 0 || nioh1fix::runtime::IsThirtyFpsProfile()) return;
    static int64_t last = 0; static int cap = 0; auto& err = g_paceErr; auto& late = g_paceLate; auto& until = g_paceUntil;
    const int64_t now = Qpc(); const double period = 1e6 / g_cfg.fpsCap;
    if (cap != g_cfg.fpsCap) { cap = g_cfg.fpsCap; last = now; until = now + g_qpf.QuadPart * 10; err.clear(); late = 0; return; }
    const double us = double(now - last) * 1e6 / double(g_qpf.QuadPart); last = now;
    if (us > period * 1.25) late++; else err.push_back((float)std::fabs(us - period));
}
static void PaceReport() {   // depois da entrega, para a conta nao atrasar um quadro
    auto& err = g_paceErr; auto& late = g_paceLate; auto& until = g_paceUntil; const int cap = g_cfg.fpsCap;
    if (!g_cfg.log || err.size() < 100) return; const int64_t now = Qpc(); if (now < until) return;
    std::sort(err.begin(), err.end()); double sum = 0; for (float e : err) sum += e;
    Log("Ritmo %d fps (Pace=%d): %zu quadros, erro medio %.1f us, p99 %.1f us, pior %.1f us; %u atrasados pelo jogo", cap, g_cfg.pace, err.size(), sum / err.size(), err[err.size() * 99 / 100], err.back(), late);
    err.clear(); late = 0; until = now + g_qpf.QuadPart * 10;
}
static int64_t g_waitOver = 0;   // quanto a espera passou da hora
static void LimiterWait() {    if (g_cfg.fpsCap == 0 && !nioh1fix::runtime::IsThirtyFpsProfile()) return;   // fps solto
    LONG idx = *g_activeProfile;
    float fps = (idx >= 0 && idx < 4) ? *(float*)(g_profileTable + idx * 12) : 60.f;
    if (!(fps >= 10.f && fps <= 1000.f)) fps = 60.f;
    if (g_cfg.fpsCap > 0 && !nioh1fix::runtime::IsThirtyFpsProfile()) fps = (float)g_cfg.fpsCap;
    fps = TravApply(fps);
    int64_t period = int64_t(double(g_qpf.QuadPart) / fps);
    int64_t now = Qpc();
    if (!g_limNext) { g_limNext = now + period; return; }
    if (now >= g_limNext) {
        // atrasado: segue ja; proximo prazo conta a partir de agora (sem grade, sem recuperar)
        if (now - g_limNext > period / 8) s_limLate++;
        g_limNext = now + period;
        return;
    }
    int64_t start = now;
    int64_t spin = int64_t(g_cfg.limiterSpinUs) * g_qpf.QuadPart / 1000000;
    auto waitUntil = [&](int64_t until) {
        int64_t remain = until - Qpc();
        if (g_limTimer && remain > spin) {
            LARGE_INTEGER due; due.QuadPart = -int64_t(QpcToUs(remain - spin)) * 10;
            if (SetWaitableTimerEx(g_limTimer, &due, 0, nullptr, nullptr, nullptr, 0)) WaitForSingleObject(g_limTimer, 100);
        }
        while (Qpc() < until) YieldProcessor();
    };
    if (g_releasePending) {
        // baixa latencia: libera a logica so perto do proximo frame (folga = maior passo recente + 1,5 ms)
        const int64_t head = std::min<int64_t>(g_tickDurMax.load() + g_qpf.QuadPart * 15 / 10000, period * 3 / 4);
        const int64_t rel = g_limNext - head;
        if (rel > now) { waitUntil(rel); s_llWaitUs += QpcToUs(Qpc() - now); s_llTicks++; g_llLastPace = Qpc(); }
        ReleaseTick();
    }
    waitUntil(g_limNext);
    const int64_t done = Qpc(); s_limWaitUs += QpcToUs(done - start); g_waitOver = done - g_limNext;
    g_limNext = done + period;   // conta da entrega de verdade: se a espera acordou tarde, o quadro seguinte nao sai mais curto
}

static bool g_flipOn = false;
static int g_vrrAuto = -1;   // NoVSync=2: 1 = VRR detectado (sem v-sync), 0 = v-sync
static bool NoVsyncNow() { return g_cfg.noVsync == 1 || (g_cfg.noVsync == 2 && g_vrrAuto == 1); }   // swapchain convertida para flip model com tearing (G-Sync em janela sem v-sync)
static DXGI_FORMAT NoSrgb(DXGI_FORMAT f) {
    if (f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) return DXGI_FORMAT_R8G8B8A8_UNORM;
    if (f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return DXGI_FORMAT_B8G8R8A8_UNORM;
    return f;
}
typedef HRESULT(STDMETHODCALLTYPE* Present_t)(IDXGISwapChain*, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* Present1_t)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
// Entrega na hora exata: a espera e a ULTIMA coisa antes do Present do Windows. Com o ReShade na frente, o nosso Present roda antes
// dos efeitos dele; por isso a espera vai para o Present de verdade, que o ReShade chama no fim.
static VtHook vh_InPresent, vh_InPresent1;
static bool g_inner = false, g_innerWant = false;
// Registro dos quadros fora do ritmo (>8%): para cima = demorou, para baixo = saiu cedo; com o motivo
static int64_t g_presIn = 0;   // hora em que o jogo pediu a entrega
struct OddFrame { double ms, work, shade, cpu, over, tickAgo, tickMs; bool tickOn; };
static OddFrame g_odd{}; static bool g_oddSet = false; static uint32_t g_oddShort = 0, g_oddLong = 0;
static void PaceDeliver() {
    const int64_t ready = Qpc(); g_waitOver = 0;
    LimiterWait(); TickLockOnPresent(); PaceStats();
    const int64_t prev = g_deliver, now = Qpc(); g_deliver = now; if (!g_cfg.log || g_cfg.fpsCap <= 0) return;
    static uint64_t cyc = 0; static int64_t cycT = 0; static bool was30 = true; uint64_t c = 0; QueryThreadCycleTime(GetCurrentThread(), &c);
    static const int64_t tsc0 = (int64_t)__rdtsc(); static const int64_t q0 = now;
    auto ms = [](int64_t d) { return double(d) * 1000.0 / double(g_qpf.QuadPart); };
    const double per = 1000.0 / g_cfg.fpsCap, dt = ms(now - prev); const bool is30 = nioh1fix::runtime::IsThirtyFpsProfile();
    if (prev && !is30 && !was30 && now > q0 && std::fabs(dt - per) > per * 0.08 && dt < 2000) {
        const double tscPerMs = double((int64_t)__rdtsc() - tsc0) / ms(now - q0); const int64_t tb = g_tickBegin, te = g_tickEnd;
        g_odd = { dt, ms(g_presIn - prev), ms(ready - g_presIn), cycT ? double(c - cyc) / tscPerMs : 0.0, ms(g_waitOver), ms(now - tb), ms((te >= tb ? te : now) - tb), te < tb };
        if (g_cfg.profiler && dt > per * 1.25) { AcquireSRWLockExclusive(&g_hwLock); if (g_hwN < 32) g_hwQ[g_hwN++] = { prev, now, dt }; ReleaseSRWLockExclusive(&g_hwLock); }
        g_oddSet = true; if (dt < per) g_oddShort++; else g_oddLong++;
    }
    was30 = is30; cyc = c; cycT = now;
}
// So no teste ([Debug] LatencyTest=1): depois de cada grupo de atrasos troca a fila da GPU entre 1 e 3, para comparar na mesma partida
static void LatencyTest() {
    static const bool on = GetPrivateProfileIntW(L"Debug", L"LatencyTest", 0, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    if (!on || !g_dxgiDev) return; static bool pending = false; static int64_t last = 0; const int64_t now = Qpc();
    if (g_oddSet) { pending = true; last = now; return; }
    if (!pending || now - last < g_qpf.QuadPart * 2) return; pending = false; g_mfl = g_mfl == 1 ? 3 : 1;
    g_dxgiDev->SetMaximumFrameLatency((UINT)g_mfl);
}
static void OddReport() {   // depois da entrega
    LatencyTest();    if (!g_oddSet) return; g_oddSet = false; static int lines = 0; if (++lines > 3000) return; const OddFrame& f = g_odd; const double per = 1000.0 / g_cfg.fpsCap;
    Log("QUADRO %s %.2f ms (certo %.2f): jogo entregou em %.2f, ReShade+nosso %.2f, render ocupada %.2f, espera passou %.3f | logica: comecou ha %.2f, durou %.2f%s | curtos %u longos %u",
        f.ms < per ? "CURTO" : "LONGO", f.ms, per, f.work, f.shade, f.cpu, f.over, f.tickAgo, f.tickMs, f.tickOn ? " (ainda rodando)" : "", g_oddShort, g_oddLong);
    const FrameOps& q = g_fo; std::string ops; char ob[96];
    for (int i = 0; i < OP_COUNT; i++) if (q.n[i]) { sprintf_s(ob, " %s %llux %.2f", kOpName[i], (unsigned long long)q.n[i], q.us[i] / 1000.0); ops += ob; }
    Log("  DETALHE fila %d | Present anterior %.2f | D3D:%s | criar %.2f (tex %llu buf %llu srv %llu) | envio %llu tex %.1f MB %.2f (copia %.2f) | Map lentos %llu %.2f | soltar %.2f | nosso %.2f | Sleep0 %llu",
        g_mfl, q.pres / 1000.0, ops.c_str(), q.crUs / 1000.0, (unsigned long long)q.tex, (unsigned long long)q.buf, (unsigned long long)q.srv, (unsigned long long)q.stgN, q.stgB / 1048576.0, q.stgUs / 1000.0, q.stgCpUs / 1000.0,
        (unsigned long long)q.slow, q.slowUs / 1000.0, q.freeUs / 1000.0, q.tickUs / 1000.0, (unsigned long long)q.sl0);
    if (g_gcN) Log("  COPIA DO JOGO: %llu copias, %.1f MB em %.2f ms", (unsigned long long)g_gcN, g_gcB / 1048576.0, g_gcUs / 1000.0);
    if (g_topPrevN) { std::string tp; for (int i = 0; i < g_topPrevN; i++) { auto& e = g_topPrev[i]; sprintf_s(ob, " %.2fms/%s%uKB/%u>%u", e.us / 1000.0, e.tex ? "tex" : "", e.bytes / 1024, e.orig, e.type); tp += ob; } Log("  MAPS LENTOS:%s", tp.c_str()); }
}static HRESULT STDMETHODCALLTYPE h_InPresent(IDXGISwapChain* sc, UINT si, UINT fl) {
    if (g_innerWant && !(fl & DXGI_PRESENT_TEST)) { g_innerWant = false; PaceDeliver(); }
    return ((Present_t)vh_InPresent.Orig(sc))(sc, si, fl);
}
static HRESULT STDMETHODCALLTYPE h_InPresent1(IDXGISwapChain1* sc, UINT si, UINT fl, const DXGI_PRESENT_PARAMETERS* p) {
    if (g_innerWant && !(fl & DXGI_PRESENT_TEST)) { g_innerWant = false; PaceDeliver(); }
    return ((Present1_t)vh_InPresent1.Orig(sc))(sc, si, fl, p);
}
static bool InSystemDxgi(uint64_t a) {
    HMODULE m = nullptr; wchar_t p[MAX_PATH]{}, s[MAX_PATH]{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)a, &m) || !m) return false;
    GetModuleFileNameW(m, p, MAX_PATH); GetSystemDirectoryW(s, MAX_PATH); wcscat_s(s, L"\\dxgi.dll"); return !_wcsicmp(p, s);
}
static void SetupInner(IDXGISwapChain* sc) {
    static bool tried = false; if (tried) return; tried = true;
    uint64_t vt = 0; if (!SafeRead((uint64_t)sc, &vt, 8)) return;
    if (InSystemDxgi(vt)) { Log("Entrega: direto no Present do Windows"); return; }
    for (int i = 1; i <= 8; i++) {
        uint64_t in = 0, ivt = 0; if (!SafeRead((uint64_t)sc + i * 8, &in, 8) || !in || (in & 7) || !SafeRead(in, &ivt, 8) || !InSystemDxgi(ivt)) continue;
        IDXGISwapChain* real = nullptr; if (FAILED(((IUnknown*)in)->QueryInterface(__uuidof(IDXGISwapChain), (void**)&real)) || !real) continue;
        vh_InPresent.Patch(real, 8, (void*)&h_InPresent);
        IDXGISwapChain1* r1 = nullptr; if (SUCCEEDED(real->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&r1)) && r1) { vh_InPresent1.Patch(r1, 22, (void*)&h_InPresent1); r1->Release(); }
        real->Release(); g_inner = vh_InPresent.n > 0; Log("Entrega: espera movida para depois do ReShade (%d)", (int)g_inner); return;
    }
    Log("Entrega: Present do Windows nao achado atras do wrapper; espera antes dele");
}
static void InnerDone() {   // o wrapper nao chamou o Present do Windows: volta para a espera antiga
    if (!g_innerWant) return; g_innerWant = false; static int miss = 0; TickLockOnPresent();
    if (++miss == 120) { g_inner = false; Log("Entrega: Present do Windows nao passou pela espera; voltando para antes do ReShade"); }
}
static HRESULT STDMETHODCALLTYPE h_Present(IDXGISwapChain* sc, UINT si, UINT fl) {
    if (fl & DXGI_PRESENT_TEST) return ((Present_t)vh_Present.Orig(sc))(sc, si, fl);
    if (g_cfg.replaceLimiter && !g_limiterTried) SetupLimiter();
    ReloadCap();
    g_presIn = Qpc(); const bool front = PaceFront(); if (front) SetupInner(sc);
    g_tickLater = front; FrameTick();
    if (NoVsyncNow()) { si = 0; if (g_flipOn) fl |= 0x200; } else if (g_cfg.noVsync == 2 && si == 0) si = 1;   // sem v-sync; ALLOW_TEARING para o G-Sync/VRR
    if (!front) PaceStats(); else if (g_inner) g_innerWant = true; else PaceDeliver();
    int64_t t0 = Qpc();
    HRESULT hr = ((Present_t)vh_Present.Orig(sc))(sc, si, fl);
    InnerDone(); PaceReport(); OddReport();
    g_prevPresentUs = QpcToUs(Qpc() - t0);
    LatencyOnPresent();
    if (g_limiterOn && !front) LimiterWait();   // o Present sempre da o ritmo; com baixa latencia a logica e liberada dentro da espera
    ReleaseTick();
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_Present1(IDXGISwapChain1* sc, UINT si, UINT fl, const DXGI_PRESENT_PARAMETERS* p) {
    if (fl & DXGI_PRESENT_TEST) return ((Present1_t)vh_Present1.Orig(sc))(sc, si, fl, p);
    if (g_cfg.replaceLimiter && !g_limiterTried) SetupLimiter();
    ReloadCap();
    g_presIn = Qpc(); const bool front = PaceFront(); if (front) SetupInner(sc);
    g_tickLater = front; FrameTick();
    if (!front) PaceStats(); else if (g_inner) g_innerWant = true; else PaceDeliver();
    int64_t t0 = Qpc();
    HRESULT hr = ((Present1_t)vh_Present1.Orig(sc))(sc, si, fl, p);
    InnerDone(); PaceReport(); OddReport();
    g_prevPresentUs = QpcToUs(Qpc() - t0);
    LatencyOnPresent();
    if (g_limiterOn && !front) LimiterWait();   // o Present sempre da o ritmo; com baixa latencia a logica e liberada dentro da espera
    ReleaseTick();
    return hr;
}
static VtHook vh_Resize;
typedef HRESULT(STDMETHODCALLTYPE* Resize_t)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
static HRESULT STDMETHODCALLTYPE h_Resize(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT fmt, UINT fl) {
    if (g_flipOn) { fl |= 2048; fmt = NoSrgb(fmt); if (n == 1) n = 2; }
    return ((Resize_t)vh_Resize.Orig(sc))(sc, n, w, h, fmt, fl);
}
static void HookSwapChain(IUnknown* u) {    IDXGISwapChain* sc = nullptr;
    if (SUCCEEDED(u->QueryInterface(__uuidof(IDXGISwapChain), (void**)&sc)) && sc) {
        vh_Present.Patch(sc, 8, (void*)&h_Present);
        vh_Resize.Patch(sc, 13, (void*)&h_Resize);
        IDXGISwapChain1* sc1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1)) && sc1) {
            vh_Present1.Patch(sc1, 22, (void*)&h_Present1);
            sc1->Release();
        }
        sc->Release();
        Log("SwapChain hookado (Present)");
    }
}

// --- Factory ---
static VtHook vh_CreateSwapChain, vh_CreateSCForHwnd;
typedef HRESULT(STDMETHODCALLTYPE* CreateSwapChain_t)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
static HRESULT STDMETHODCALLTYPE h_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* desc, IDXGISwapChain** out) {
    HRESULT hr = E_FAIL;
    if (g_cfg.noVsync == 2 && desc) {
        // automatico (G-Sync/FreeSync): sem v-sync so se o Windows/driver aceita tearing (necessario para VRR em janela)
        // e o monitor e de 120 Hz ou mais; senao o v-sync fica ligado (sem tearing em monitores sem VRR)
        BOOL tear = FALSE; IDXGIFactory5* f5 = nullptr;
        if (SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory5), (void**)&f5)) && f5) { f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tear, sizeof(tear)); f5->Release(); }
        DWORD hz = 0; HMONITOR mon = MonitorFromWindow(desc->OutputWindow, MONITOR_DEFAULTTOPRIMARY); MONITORINFOEXW mi{}; mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) { DEVMODEW dm{}; dm.dmSize = sizeof(dm); if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm)) hz = dm.dmDisplayFrequency; }
        g_vrrAuto = tear && hz >= 119 ? 1 : 0;
        Log("Tela: deteccao automatica de G-Sync/FreeSync: tearing %s, monitor %lu Hz -> %s", tear ? "aceito" : "nao aceito", hz, g_vrrAuto ? "v-sync desligado (VRR)" : "v-sync ligado");
    }
    if (g_cfg.flipModel && desc && desc->Windowed && desc->SampleDesc.Count <= 1) {
        DXGI_SWAP_CHAIN_DESC d = *desc;
        d.SwapEffect = (DXGI_SWAP_EFFECT)4;   // FLIP_DISCARD
        d.BufferCount = d.BufferCount < 2 ? 2 : (d.BufferCount > 3 ? 3 : d.BufferCount);
        d.BufferDesc.Format = NoSrgb(d.BufferDesc.Format);
        d.Flags |= 2048;                      // ALLOW_TEARING
        hr = ((CreateSwapChain_t)vh_CreateSwapChain.Orig(f))(f, dev, &d, out);
        g_flipOn = SUCCEEDED(hr);
        Log("Tela: flip model com tearing %s (formato %d -> %d)", g_flipOn ? "ativo (sem v-sync, G-Sync livre)" : "recusado pelo driver -> modo original", (int)desc->BufferDesc.Format, (int)d.BufferDesc.Format);
    }
    if (!g_flipOn) hr = ((CreateSwapChain_t)vh_CreateSwapChain.Orig(f))(f, dev, desc, out);
    if (SUCCEEDED(hr) && out && *out) {
        if (desc) g_capWnd = desc->OutputWindow;
        if (desc) Log("CreateSwapChain %ux%u @%u/%u Hz, buffers=%u, windowed=%d, swapEffect=%d",
            desc->BufferDesc.Width, desc->BufferDesc.Height, desc->BufferDesc.RefreshRate.Numerator,
            desc->BufferDesc.RefreshRate.Denominator, desc->BufferCount, desc->Windowed, desc->SwapEffect);
        HookSwapChain(*out);
    }
    return hr;
}
typedef HRESULT(STDMETHODCALLTYPE* CreateSCForHwnd_t)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
static HRESULT STDMETHODCALLTYPE h_CreateSCForHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w, const DXGI_SWAP_CHAIN_DESC1* d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* o, IDXGISwapChain1** out) {
    HRESULT hr = ((CreateSCForHwnd_t)vh_CreateSCForHwnd.Orig(f))(f, dev, w, d, fs, o, out);
    if (SUCCEEDED(hr) && out && *out) HookSwapChain(*out);
    return hr;
}
static void HookFactory(IUnknown* u) {
    IDXGIFactory* f = nullptr;
    if (SUCCEEDED(u->QueryInterface(__uuidof(IDXGIFactory), (void**)&f)) && f) {
        vh_CreateSwapChain.Patch(f, 10, (void*)&h_CreateSwapChain);
        IDXGIFactory2* f2 = nullptr;
        if (SUCCEEDED(f->QueryInterface(__uuidof(IDXGIFactory2), (void**)&f2)) && f2) {
            vh_CreateSCForHwnd.Patch(f2, 15, (void*)&h_CreateSCForHwnd);
            f2->Release();
        }
        f->Release();
    }
}

// ---- bloqueio de ganchos de Direct3D de terceiros (SCSKiller, 3DMigoto, ReShade...) ----
// um d3d11.dll/dxgi.dll na pasta do jogo fica no meio de toda chamada de video e trouxe os stutters de volta.
// O jogo passa a usar sempre o Direct3D do Windows, e o arquivo de fora e movido para _d3d_bloqueados
// (assim na proxima abertura ele nem e carregado). Os .asi (ex.: ARFix) continuam funcionando.
// ReShade e permitido (o usuario quer usa-lo): reconhecido pela descricao do arquivo
#pragma comment(lib, "version.lib")
static bool IsReShadeFile(const std::wstring& path) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(path.c_str(), &h);
    if (!n) return false;
    std::vector<uint8_t> buf(n);
    if (!GetFileVersionInfoW(path.c_str(), 0, n, buf.data())) return false;
    // le os idiomas reais do recurso (o ReShade 6.x usa 0400/04b0, nao 0409)
    std::vector<std::wstring> langs = { L"040904b0", L"000004b0", L"040004b0", L"040904e4" };
    struct LangCp { WORD lang, cp; }; LangCp* tr = nullptr; UINT trLen = 0;
    if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &trLen) && tr)
        for (UINT i = 0; i < trLen / sizeof(LangCp); i++) { wchar_t k[16]; swprintf_s(k, L"%04x%04x", tr[i].lang, tr[i].cp); langs.insert(langs.begin(), k); }
    for (auto& lg : langs) for (const wchar_t* field : { L"ProductName", L"FileDescription", L"CompanyName" }) {
        std::wstring key = L"\\StringFileInfo\\" + lg + L"\\" + field;
        wchar_t* v = nullptr; UINT len = 0;
        if (VerQueryValueW(buf.data(), key.c_str(), (void**)&v, &len) && v && len) {
            std::wstring s(v); for (auto& c : s) c = towlower(c);
            if (s.find(L"reshade") != std::wstring::npos || s.find(L"crosire") != std::wstring::npos) return true;
        }
    }
    return false;
}
static bool IsForeignModule(HMODULE m) {
    wchar_t mp[MAX_PATH] = {}, sp[MAX_PATH] = {};
    if (!m || !GetModuleFileNameW(m, mp, MAX_PATH)) return false;
    GetSystemDirectoryW(sp, MAX_PATH);
    return _wcsnicmp(mp, sp, wcslen(sp)) != 0 && !IsReShadeFile(mp);
}
static FARPROC SystemD3DProc(const wchar_t* dll, const char* name) {
    wchar_t sp[MAX_PATH] = {}; GetSystemDirectoryW(sp, MAX_PATH);
    std::wstring p = std::wstring(sp) + L"\\" + dll;
    HMODULE m = LoadLibraryExW(p.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    return m ? GetProcAddress(m, name) : nullptr;
}
static void QuarantineD3DMods() {
    if (!g_cfg.blockD3DMods) return;
    static const wchar_t* names[] = { L"d3d11.dll", L"dxgi.dll", L"d3d12.dll", L"d3d9.dll", L"d3d10.dll", L"d3d10_1.dll", L"d3d10core.dll" };
    std::wstring dir = GamePath(L"_d3d_bloqueados");
    for (auto n : names) {
        std::wstring p = GamePath(n);
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
        if (IsReShadeFile(p)) { Log("Bloqueio D3D: %ls e o ReShade, permitido", n); continue; }
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring dst = dir + L"\\" + n;
        if (MoveFileExW(p.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING)) Log("Bloqueio D3D: %ls de outro programa movido para _d3d_bloqueados", n);
        else Log("Bloqueio D3D: nao consegui mover %ls (erro %lu); ele sera ignorado mesmo assim", n, GetLastError());
    }
}static HRESULT (WINAPI* o_CreateDXGIFactory)(REFIID, void**) = nullptr;
static HRESULT WINAPI h_CreateDXGIFactory(REFIID riid, void** out) {
    if (g_cfg.blockD3DMods && IsForeignModule(GetModuleHandleW(L"dxgi.dll"))) { static FARPROC sys = SystemD3DProc(L"dxgi.dll", "CreateDXGIFactory"); if (sys) { Log("Bloqueio D3D: dxgi.dll de fora ignorado, usando o do Windows"); o_CreateDXGIFactory = (decltype(o_CreateDXGIFactory))sys; } }
    HRESULT hr = o_CreateDXGIFactory(riid, out);
    if (SUCCEEDED(hr) && out && *out) HookFactory((IUnknown*)*out);
    return hr;
}

typedef HRESULT(WINAPI* D3D11CreateDevice_t)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT, ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
static D3D11CreateDevice_t o_D3D11CreateDevice = nullptr;
static bool g_warmStarted = false;
static HRESULT WINAPI h_D3D11CreateDevice(IDXGIAdapter* ad, D3D_DRIVER_TYPE dt, HMODULE sw, UINT flags, const D3D_FEATURE_LEVEL* fl, UINT nfl, UINT sdk,
                                          ID3D11Device** dev, D3D_FEATURE_LEVEL* ofl, ID3D11DeviceContext** ctx) {
    { wchar_t mp[MAX_PATH] = {}, sp[MAX_PATH] = {}; HMODULE m = GetModuleHandleW(L"d3d11.dll"); GetSystemDirectoryW(sp, MAX_PATH);
      if (m && GetModuleFileNameW(m, mp, MAX_PATH) && _wcsnicmp(mp, sp, wcslen(sp)) != 0) { if (!g_migoto) Log("Compatibilidade: d3d11.dll de mod (3DMigoto?) em %ls: shaders do mod passam normalmente", mp); g_migoto = true; } }
    if (g_cfg.blockD3DMods && g_migoto && IsForeignModule(GetModuleHandleW(L"d3d11.dll"))) { static FARPROC sys = SystemD3DProc(L"d3d11.dll", "D3D11CreateDevice"); if (sys) { Log("Bloqueio D3D: d3d11.dll de fora ignorado, usando o do Windows"); o_D3D11CreateDevice = (D3D11CreateDevice_t)sys; g_migoto = false; } }
    if (g_cfg.loadPlugins) LoadPlugins();   // reserva, se o gancho do CRT nao rodou
    HRESULT hr = o_D3D11CreateDevice(ad, dt, sw, flags, fl, nfl, sdk, dev, ofl, ctx);
    Log("D3D11CreateDevice flags=0x%X hr=0x%08lX", flags, hr);
    if (SUCCEEDED(hr) && dev && *dev) {
        WarmStart(*dev);   // pre-aquecimento ja na criacao do dispositivo, antes do menu aparecer
        ID3D11Device* d = *dev;
        g_gameDev = d; if (ctx && *ctx) g_gameCtx = *ctx;
        HookDevice(d);
        if (g_cfg.maxFrameLatency > 0) { IDXGIDevice1* dx = nullptr; if (SUCCEEDED(d->QueryInterface(__uuidof(IDXGIDevice1), (void**)&dx)) && dx) { HRESULT h = dx->SetMaximumFrameLatency((UINT)g_cfg.maxFrameLatency); if (!g_dxgiDev) { dx->AddRef(); g_dxgiDev = dx; g_mfl = g_cfg.maxFrameLatency; } Log("Latencia: frames na fila da GPU limitados a %d (hr=0x%08lX)", g_cfg.maxFrameLatency, h); dx->Release(); } }
        if (ctx && *ctx) HookContext(*ctx);
        static bool defStarted = false;
        if (g_cfg.deferRelease && !defStarted) {
            if (flags & D3D11_CREATE_DEVICE_SINGLETHREADED) { g_cfg.deferRelease = 0; Log("DeferRelease: device SINGLETHREADED, desativado"); }
            else { defStarted = true; HANDLE th = CreateThread(nullptr, 0, DeferredReleaseThread, nullptr, 0, nullptr); if (th) CloseHandle(th); }
        }
        // factory from device too (covers the case the game doesn't use CreateDXGIFactory for the swapchain)
        IDXGIDevice* xd = nullptr;
        if (SUCCEEDED(d->QueryInterface(__uuidof(IDXGIDevice), (void**)&xd)) && xd) {
            IDXGIAdapter* a = nullptr;
            if (SUCCEEDED(xd->GetAdapter(&a)) && a) {
                DXGI_ADAPTER_DESC ds{}; a->GetDesc(&ds);
                Log("GPU: %ls (VRAM %llu MB)", ds.Description, (unsigned long long)(ds.DedicatedVideoMemory >> 20));
                IDXGIFactory* f = nullptr;
                if (SUCCEEDED(a->GetParent(__uuidof(IDXGIFactory), (void**)&f)) && f) { HookFactory(f); f->Release(); }
                a->Release();
            }
            xd->Release();
        }
        if (g_cfg.shaderWarmup && !g_warmStarted) {
            if (flags & D3D11_CREATE_DEVICE_SINGLETHREADED) {
                Log("ShaderWarmup: device SINGLETHREADED, warmup desativado");
            } else {
                g_warmStarted = true;
                d->AddRef(); g_warmDev = d;
                HANDLE th = CreateThread(nullptr, 0, WarmupThread, nullptr, 0, nullptr);
                if (th) CloseHandle(th); else { d->Release(); g_warmDev = nullptr; }
            }
        }
    }
    return hr;
}

// ---------------------------------------------------------------------------------------
// Install
// ---------------------------------------------------------------------------------------
#include "luma.hpp"
#include "ultrawide.hpp"
#include "borderless.hpp"
// Carrega plugins de outros mods (mesmo esquema do Ultimate ASI Loader e do Cursor Hider):
// *.asi na pasta do jogo, em scripts\ e em plugins\, e *.dll em DLLMods\. Roda na 1a chamada do
// CRT do jogo a GetSystemTimeAsFileTime, antes do WinMain, como o ASI Loader faz.
static void LoadFolder(const std::wstring& dir, const wchar_t* pattern) {
    WIN32_FIND_DATAW fd; HANDLE fh = FindFirstFileW((dir + L"\\" + pattern).c_str(), &fd);
    if (fh == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (ultrawide::Replaces(fd.cFileName)) { Log("Plugins: %ls nao carregado (o suporte a ultrawide do mod faz o mesmo)", fd.cFileName); continue; }
        std::wstring p = dir + L"\\" + fd.cFileName;
        HMODULE m = LoadLibraryW(p.c_str());
        Log("Plugins: %ls %s", p.c_str(), m ? "carregado" : "FALHOU");
    } while (FindNextFileW(fh, &fd));
    FindClose(fh);
}
static void LoadPlugins() {
    static std::atomic<bool> done{false};
    if (done.exchange(true)) return;
    LoadFolder(g_gameDir, L"*.asi");
    LoadFolder(GamePath(L"scripts"), L"*.asi");
    LoadFolder(GamePath(L"plugins"), L"*.asi");
    LoadFolder(GamePath(L"DLLMods"), L"*.dll");
    LogFlush();
}
static void (WINAPI* o_GetSystemTimeAsFileTime)(LPFILETIME) = nullptr;
static void WINAPI h_GetSystemTimeAsFileTime(LPFILETIME ft) {
    ultrawide::Apply();   // codigo ja decifrado e WinMain ainda nao rodou
    if (g_cfg.loadPlugins) LoadPlugins();
    o_GetSystemTimeAsFileTime(ft);
}static void InstallIatHooks() {
    HMODULE exe = GetModuleHandleW(nullptr);
    struct H { const char* dll; const char* fn; void* hook; void** orig; bool on; };
    H hooks[] = {
        { "KERNEL32.dll", "Sleep",                 (void*)&h_Sleep,                 (void**)&o_Sleep,                 true },
        { "KERNEL32.dll", "GetSystemTimeAsFileTime", (void*)&h_GetSystemTimeAsFileTime, (void**)&o_GetSystemTimeAsFileTime, g_cfg.loadPlugins != 0 || ultrawide::g_on },
        { "KERNEL32.dll", "SetThreadAffinityMask", (void*)&h_SetThreadAffinityMask, (void**)&o_SetThreadAffinityMask, true },
        { "KERNEL32.dll", "SetThreadPriority",     (void*)&h_SetThreadPriority,     (void**)&o_SetThreadPriority,     true },
        { "KERNEL32.dll", "CreateFileW",           (void*)&h_CreateFileW,           (void**)&o_CreateFileW,           true },
        { "KERNEL32.dll", "ReadFile",              (void*)&h_ReadFile,              (void**)&o_ReadFile,              true },
        { "KERNEL32.dll", "WriteFile",             (void*)&h_WriteFile,             (void**)&o_WriteFile,             g_cfg.log != 0 || g_cfg.skipUserFlush != 0 },
        { "KERNEL32.dll", "FlushFileBuffers",      (void*)&h_FlushFileBuffers,      (void**)&o_FlushFileBuffers,      g_cfg.log != 0 || g_cfg.skipUserFlush != 0 },
        { "KERNEL32.dll", "CloseHandle",           (void*)&h_CloseHandle,           (void**)&o_CloseHandle,           g_cfg.log != 0 || g_cfg.skipUserFlush != 0 },
        { "d3d11.dll",    "D3D11CreateDevice",     (void*)&h_D3D11CreateDevice,     (void**)&o_D3D11CreateDevice,     g_cfg.hookD3D != 0 },
        { "dxgi.dll",     "CreateDXGIFactory",     (void*)&h_CreateDXGIFactory,     (void**)&o_CreateDXGIFactory,     g_cfg.hookD3D != 0 },
    };
    static int pass = 0;
    pass++;
    for (auto& h : hooks) {
        if (!h.on) continue;
        void* before = h.orig ? *h.orig : nullptr;
        bool ok = PatchIAT(exe, h.dll, h.fn, h.hook, h.orig);
        if (pass == 1 || !ok || before != *h.orig)
            Log("IAT %s!%s (passo %d): %s", h.dll, h.fn, pass, ok ? "ok" : "FALHOU");
    }
}

static LONG CALLBACK CrashLogger(EXCEPTION_POINTERS* e) {
    DWORD code = e->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != 0xC0000409) return EXCEPTION_CONTINUE_SEARCH;
    static std::atomic<int> n{0}; if (n++ > 4) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t ip = (uintptr_t)e->ExceptionRecord->ExceptionAddress; uintptr_t base = (uintptr_t)GetModuleHandleW(nullptr);
    Log("EXCECAO 0x%08lX em %p (nioh+0x%llX) leitura/escrita %llu em %p | S2D convertidos %llu, GetDesc convertidos %llu, Maps convertidos %llu", code, (void*)ip, (unsigned long long)(ip - base),
        (unsigned long long)e->ExceptionRecord->ExceptionInformation[0], (void*)e->ExceptionRecord->ExceptionInformation[1], (unsigned long long)s_stagingConv.load(), (unsigned long long)s_convGetDesc.load(), (unsigned long long)s_convMaps.load());
    LogFlush();
    return EXCEPTION_CONTINUE_SEARCH;
}
static void Init() {    QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&g_qpcStart);
    InitializeCriticalSection(&g_logCs);
    InitializeCriticalSection(&g_shCs);
    GetModuleFileNameW(nullptr, g_gameDir, MAX_PATH);
    wchar_t* exeName = g_gameDir;
    if (wchar_t* s = wcsrchr(g_gameDir, L'\\')) { *s = 0; exeName = s + 1; }
    // O nioh_launcher.exe tambem importa dinput8.dll: nele a DLL e so um proxy, sem hooks.
    if (_wcsicmp(exeName, L"nioh.exe") != 0 && _wcsicmp(exeName, L"smoketest.exe") != 0) return;
    WideCharToMultiByte(CP_ACP, 0, exeName, -1, g_exeA, sizeof(g_exeA), nullptr, nullptr);
    LoadConfig();
    if (g_cfg.log) {
        {   // o lancador da Steam abre o jogo duas vezes: se o log foi escrito ha poucos segundos, acrescenta em vez de apagar
        std::wstring lp = GamePath(L"NiohStutterFix.log"); bool recent = false;
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (GetFileAttributesExW(lp.c_str(), GetFileExInfoStandard, &fa)) {
            FILETIME now; GetSystemTimeAsFileTime(&now);
            ULARGE_INTEGER a{ fa.ftLastWriteTime.dwLowDateTime, fa.ftLastWriteTime.dwHighDateTime }, b{ now.dwLowDateTime, now.dwHighDateTime };
            recent = b.QuadPart >= a.QuadPart && b.QuadPart - a.QuadPart < 10ull * 10000000ull;
        }
        g_log = _wfsopen(lp.c_str(), recent ? L"a" : L"w", _SH_DENYNO);
    }
        if (g_log) setvbuf(g_log, nullptr, _IOFBF, 64 * 1024);
    }
    if (g_log) if (HANDLE h = CreateThread(nullptr, 0, [](LPVOID) -> DWORD { for (;;) { Sleep(2000); LogFlush(); } }, nullptr, 0, nullptr)) CloseHandle(h);   // se o PC travar, o log mostra ate onde foi
    Log("NiohStutterFix v1.7 carregado. Pasta: %ls", g_gameDir);
    SYSTEM_INFO si; GetSystemInfo(&si);
    DWORD_PTR pm = 0, sm = 0; GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm);
    MEMORYSTATUSEX ms{ sizeof(ms) }; GlobalMemoryStatusEx(&ms);
    Log("CPUs logicas=%lu, afinidade do processo=0x%llX, RAM total=%llu MB livre=%llu MB", si.dwNumberOfProcessors,
        (unsigned long long)pm, ms.ullTotalPhys >> 20, ms.ullAvailPhys >> 20);
    Log("Config: TimerResolution=%d PreciseSleep=%d DisablePowerThrottling=%d AboveNormalPriority=%d IgnoreThreadAffinity=%d MinThreadPriority=%d SpinFix=%d(%d/%dus/%dus) "
        "StripNoBuffering=%d Prefetch=%d HookD3D=%d ShaderCache=%d ShaderWarmup=%d",
        g_cfg.timerResolution, g_cfg.preciseSleep, g_cfg.disablePowerThrottling, g_cfg.aboveNormalPriority, g_cfg.ignoreThreadAffinity, g_cfg.minThreadPriority, g_cfg.spinFix, g_cfg.spinThreshold, g_cfg.spinLongUs, g_cfg.spinWaitUs,
        g_cfg.stripNoBuffering, g_cfg.prefetch, g_cfg.hookD3D, g_cfg.shaderCache, g_cfg.shaderWarmup);

    ApplyTimerResolution();
    if (g_cfg.disablePowerThrottling) {
        PROCESS_POWER_THROTTLING_STATE st{};
        st.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        st.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION;
        st.StateMask = 0;
        BOOL ok = SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof(st));
        Log("Power throttling desativado: %s", ok ? "ok" : "falhou");
    }
    if (g_cfg.aboveNormalPriority) {
        BOOL ok = SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
        Log("Prioridade ABOVE_NORMAL: %s", ok ? "ok" : "falhou");
    }
    if (g_cfg.shaderCache) {
        // carrega hashes ja gravados para nao duplicar no arquivo
        auto recs = LoadShaderCache();
        for (auto& r : recs) g_shSeen.insert(Fnv1a(r.code.data(), r.code.size()) ^ r.type);
        Log("ShaderCache: %zu shaders conhecidos", g_shSeen.size());
    }
    luma::Start();
    ultrawide::Start();
    borderless::Start();
    QuarantineD3DMods();
    InstallIatHooks();
    AddVectoredExceptionHandler(1, CrashLogger);
    if (g_cfg.clothProbe) CloseHandle(CreateThread(nullptr, 0, ClothProbeThread, nullptr, 0, nullptr));
    if (g_cfg.fps120) {
        // inicia ja no carregamento (como o ASI original): ela espera o SteamStub decifrar o codigo e aplica
        // os patches antes das threads do jogo rodarem esse codigo (aplicar no meio do jogo causou crash)
        nioh1fix::runtime::gSpeedCorrection = g_cfg.fps120Speed > 0 ? g_cfg.fps120Speed : 0.8;
        nioh1fix::runtime::gPresentFlags = (UINT)g_cfg.fps120PresentFlags;
        nioh1fix::runtime::gSpeedMode = std::clamp(g_cfg.speedMode, 0, 2);
        nioh1fix::runtime::gTickSmooth = g_cfg.tickSmooth;
        nioh1fix::runtime::gHitchHide = g_cfg.hitchHide; nioh1fix::runtime::gHitchHideRatio = g_cfg.hitchRatio; nioh1fix::runtime::gHitchHideMaxMs = g_cfg.hitchMaxMs; nioh1fix::runtime::gHitchHideLog = g_cfg.log != 0;
        Log("HitchHide=%d (quadro isolado > %.2fx o normal e < %d ms nao vira passo grande)", g_cfg.hitchHide, g_cfg.hitchRatio, (int)g_cfg.hitchMaxMs);
        nioh1fix::runtime::gCameraMul = 0.5f;   // a escala do Nioh1Fix vale 2 por passo de 1/60 s
        { wchar_t b[16]; GetPrivateProfileStringW(L"Fps120", L"CameraSpeed", L"1.0", b, 16, GamePath(L"NiohStutterFix.ini").c_str()); const double v = _wtof(b); nioh1fix::runtime::gCameraSpeed = (v >= 0.25 && v <= 3) ? (float)v : 1.0f; }
        { wchar_t b[16]; GetPrivateProfileStringW(L"Fps120", L"RefMul", L"2", b, 16, GamePath(L"NiohStutterFix.ini").c_str()); double v = _wtof(b); nioh1fix::runtime::gRefMul = (g_cfg.testKeys && v >= 0.5 && v <= 8) ? v : 2.0; }
        if (g_cfg.iniSpeed) Log("Velocidade: o .ini tinha TickLock, SpeedCorrection, SpeedMode ou ClothMask alterados -> usando os valores corretos");
        // fps solto (FpsCap=0) ou outro alvo: o intervalo do frame nao e arredondado para 120
        if (g_cfg.capAuto) { const double hz = MonitorHz(nullptr, false);   /* dentro do DllMain: so a consulta simples */ if (const int c = AutoCapFor(hz)) g_cfg.fpsCap = c; Log("FpsCap automatico: monitor %.2f Hz -> %d fps (%d%% abaixo)", hz, g_cfg.fpsCap, g_cfg.capBelow); StartAutoCap(); }
        if (g_cfg.fpsCap == 0) nioh1fix::runtime::gStableTargetFps = 0;
        else if (g_cfg.fpsCap > 0) nioh1fix::runtime::gStableTargetFps = g_cfg.fpsCap;
        Log("Controle: lido em todo passo, repeticao dos menus a 60 Hz; fps %s", g_cfg.fpsCap == 0 ? "solto" : "travado");
        nioh1fix::runtime::gLogEnabled = g_cfg.log != 0;
        nioh1fix::runtime::Start(g_self);
        Log("Fps120: logica de tempo do Nioh1Fix iniciada (SpeedCorrection %.3f, PresentFlags %d); log dela em Nioh1Fix.log",
            g_cfg.fps120Speed, g_cfg.fps120PresentFlags);
    }
    if (g_cfg.prefetch) { HANDLE th = CreateThread(nullptr, 0, PrefetchThread, nullptr, 0, nullptr); if (th) CloseHandle(th); }
    LogFlush();
}

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        Init();
    } else if (reason == DLL_PROCESS_DETACH) {
        Log("Encerrando. Hitches totais: %llu", g_hitches);
        if (g_shFile) fflush(g_shFile);
        LogFlush();
    }
    return TRUE;
}

// ---------------------------------------------------------------------------------------
// dinput8 exports
// ---------------------------------------------------------------------------------------
extern "C" {
HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE hinst, DWORD ver, REFIID riid, LPVOID* out, LPUNKNOWN outer) {
    InstallIatHooks();   // re-aplica caso o stub do Steam tenha reescrito a IAT
    auto f = RealProc<HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN)>("DirectInput8Create");
    return f ? f(hinst, ver, riid, out, outer) : E_FAIL;
}
HRESULT WINAPI Proxy_DllCanUnloadNow() { auto f = RealProc<HRESULT(WINAPI*)()>("DllCanUnloadNow"); return f ? f() : S_FALSE; }
HRESULT WINAPI Proxy_DllGetClassObject(REFCLSID c, REFIID r, LPVOID* o) {
    auto f = RealProc<HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*)>("DllGetClassObject"); return f ? f(c, r, o) : E_FAIL;
}
HRESULT WINAPI Proxy_DllRegisterServer() { auto f = RealProc<HRESULT(WINAPI*)()>("DllRegisterServer"); return f ? f() : E_FAIL; }
HRESULT WINAPI Proxy_DllUnregisterServer() { auto f = RealProc<HRESULT(WINAPI*)()>("DllUnregisterServer"); return f ? f() : E_FAIL; }
LPCVOID WINAPI Proxy_GetdfDIJoystick() { auto f = RealProc<LPCVOID(WINAPI*)()>("GetdfDIJoystick"); return f ? f() : nullptr; }
}
