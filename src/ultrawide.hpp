// Ultrawide: qualquer tela mais larga que 16:9 (21:9, 32:9, 48:9...). O formato vem da resolucao atual do monitor principal.
// Em 16:9 (ou mais estreito) nada aqui e aplicado: o jogo fica byte a byte como antes.
//   imagem   : todas as resolucoes do launcher viram a do monitor; a qualidade de render continua valendo (100% / 87% / 67%)
//   FOV      : o angulo vertical do jogo e mantido e a tela mostra mais dos lados, em todas as cameras (jogo, mira, execucoes, cutscenes)
//   videos   : os filmes gravados em 16:9 ficam centralizados, sem esticar
// Os pontos do formato (1.7778, 1080/1920, filme) sao os do Nioh Any Aspect Ratio, de TLin-Y (MIT, ver THIRD_PARTY_LICENSES.txt).
namespace ultrawide {
constexpr float kNative = 16.0f / 9.0f;
static bool g_on = false;
static int g_w = 0, g_h = 0;
static float g_aspect = kNative, g_fovMul = 1.0f, g_scale = 1.0f, g_hud = 1.0f;

static float IniFloat(const wchar_t* key, float def, float lo, float hi) {
    wchar_t b[32]{}; GetPrivateProfileStringW(L"Ultrawide", key, L"", b, 32, GamePath(L"NiohStutterFix.ini").c_str());
    const float v = b[0] ? (float)_wtof(b) : def; return v >= lo && v <= hi ? v : def;
}
static bool Detect() {
    const auto ini = GamePath(L"NiohStutterFix.ini");
    if (!GetPrivateProfileIntW(L"Ultrawide", L"Enable", 1, ini.c_str())) { Log("Ultrawide: desligado no .ini"); return false; }
    int w = GetPrivateProfileIntW(L"Ultrawide", L"Width", 0, ini.c_str()), h = GetPrivateProfileIntW(L"Ultrawide", L"Height", 0, ini.c_str());
    const bool manual = w >= 640 && h >= 360 && w <= 16384 && h <= 16384;
    if (!manual) {
        DEVMODEW dm{}; dm.dmSize = sizeof(dm);   // pixels reais, sem a escala do Windows
        if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &dm)) { Log("Ultrawide: resolucao do monitor nao lida -> jogo original"); return false; }
        w = (int)dm.dmPelsWidth; h = (int)dm.dmPelsHeight;
    }
    const float a = h > 0 ? float(w) / float(h) : 0;
    g_on = a > kNative * 1.02f;
    Log("Ultrawide: tela %dx%d (%.3f:1, %s) -> %s", w, h, a, manual ? "do .ini" : "detectada", g_on ? "ligado" : "nao e ultrawide, jogo original");
    if (!g_on) return false;
    g_w = w; g_h = h; g_aspect = a;
    g_fovMul = IniFloat(L"FovMultiplier", 1.0f, 0.5f, 2.0f); g_scale = IniFloat(L"RenderScale", 1.0f, 0.25f, 2.0f);
    g_hud = IniFloat(L"HudCorners", 1.0f, 0.0f, 1.0f);
    return true;
}

// Todas as cameras do jogo passam por aqui para montar a visao (posicao, alvo, inclinacao, FOV vertical, planos, formato)
using SetView_t = void*(*)(void* view, const void* eye, const void* at, const void* up, float roll, float fov, float zn, float zf, float aspect);
static SetView_t g_setView = nullptr;
static void* h_SetView(void* view, const void* eye, const void* at, const void* up, float roll, float fov, float zn, float zf, float aspect) {
    if (std::fabs(aspect - kNative) < 0.01f) aspect = g_aspect;
    if (g_fovMul != 1.0f && fov > 0.0f && fov < 3.0f) {   // multiplicador sobre o FOV horizontal de 16:9
        const float wide = std::min(2.0f * std::atan(std::tan(fov * 0.5f) * kNative) * g_fovMul, 2.8f);
        fov = 2.0f * std::atan(std::tan(wide * 0.5f) / kNative);
    }
    if (g_log) {   // uma linha por camera (ponto de chamada) e formato
        static void* seen[16]; static int n = 0; void* from = _ReturnAddress(); bool known = false;
        for (int i = 0; i < n; i++) known |= seen[i] == from;
        if (!known && n < 16) { seen[n++] = from; Log("Ultrawide: camera nioh+0x%llX, FOV vertical %.1f graus, formato %.4f", (unsigned long long)((uint8_t*)from - (uint8_t*)GetModuleHandleW(nullptr)), fov * 57.29578f, aspect); }
    }
    return g_setView(view, eye, at, up, roll, fov, zn, zf, aspect);
}
// Desenha o quadro do filme no retangulo dado {x, y, direita, baixo}
using DrawMovie_t = void(*)(void* ctx, int* rect, void* color, int flags, float z);
static DrawMovie_t g_drawMovie = nullptr;
static void h_DrawMovie(void* ctx, int* rect, void* color, int flags, float z) {
    const int w = rect[2], h = rect[3];
    if (rect[0] == 0 && rect[1] == 0 && w > 0 && h > 0) {
        const int fit = (int)std::lround(w * kNative / g_aspect);
        rect[0] = (w - fit) / 2; rect[2] = rect[0] + fit;
        static bool once = false; if (!once) { once = true; Log("Ultrawide: filme em 16:9 no centro (%d-%d de %d)", rect[0], rect[2], w); }
    }
    g_drawMovie(ctx, rect, color, flags, z);
}
// HUD nos cantos: cada peca da interface calcula a posicao final em 0x544E90. Nas pecas de cima dos layouts da HUD soma-se a sobra lateral da tela
using NodeWorld_t = bool(*)(uint8_t* node, const void* parent); static NodeWorld_t g_nodeWorld = nullptr; static uint8_t* g_exe = nullptr;
using Attach_t = void*(*)(uint8_t* layout, uint8_t* tree); static Attach_t g_attach = nullptr;
static std::atomic<uint8_t*> g_hudTree[32]; static float g_hudSide[32];   // layouts vivos da HUD; -1 = esquerda, 1 = direita
static const struct { uint32_t id; float side; } kHud[] = {
    { 0xC504C, -1 }, { 0x961B2, -1 }, { 0x27761, -1 }, { 0xE11C6, -1 },   // vida e ki, atalhos, aliados, icone de salvamento
    { 0x553CD, 1 }, { 0x561ED, 1 }, { 0x7415, 1 }, { 0xB5383, 1 }, { 0x5C723, 1 }, { 0x9316A, 1 }, { 0x214F4, 1 },   // postura e armas, amrita e ouro, bussola
    { 0x99D00, 1 }, { 0xDBF57, 1 } };   // avisos de online. Os icones de onmyo e ninjutsu (A1EF) seguem os atalhos sozinhos
static bool h_NodeWorld(uint8_t* node, const void* parent) {
    const bool r = g_nodeWorld(node, parent);
    if (r && !*(void**)(node + 0xB8)) {
        uint8_t* tree = *(uint8_t**)(node + 0xC0);
        for (int i = 0; i < 32; i++) if (g_hudTree[i].load(std::memory_order_relaxed) == tree && tree) {
            const uint8_t* ui = *(uint8_t**)(g_exe + 0x191D5E0); if (!ui) break;   // +AC: altura da interface em pixels; o miolo e 16:9, com a origem no centro
            const float extra = *(float*)(ui + 0xAC) * (g_aspect - kNative) * 0.5f;
            if (extra > 0) (*(float**)(node + 0xC8))[12] += extra * g_hudSide[i] * g_hud;
            break;
        }
    }
    return r;
}
static SRWLOCK g_hudLock = SRWLOCK_INIT;
static void HudSet(uint8_t* tree, float side) {   // side 0 = tira da lista
    if (!tree) return;
    AcquireSRWLockExclusive(&g_hudLock);
    for (auto& t : g_hudTree) if (t.load() == tree) t.store(nullptr);
    if (side != 0) for (int i = 0; i < 32; i++) if (!g_hudTree[i].load()) { g_hudSide[i] = side; g_hudTree[i].store(tree); break; }
    ReleaseSRWLockExclusive(&g_hudLock);
}
static void* h_Attach(uint8_t* layout, uint8_t* tree) {   // o layout recebe a arvore de pecas recem-criada
    float side = 0; const uint32_t id = *(uint32_t*)layout; for (auto& k : kHud) if (k.id == id) side = k.side;
    HudSet(tree, side); return g_attach(layout, tree);
}
using Drop_t = void*(*)(uint8_t* holder, int flags); static Drop_t g_drop = nullptr;
static void* h_Drop(uint8_t* holder, int flags) { HudSet(*(uint8_t**)(holder + 0x28), 0); return g_drop(holder, flags); }   // layout destruido
static void Write(uint8_t* p, const void* data, size_t n) {
    DWORD old; if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &old)) return;
    memcpy(p, data, n); VirtualProtect(p, n, old, &old); FlushInstructionCache(GetCurrentProcess(), p, n);
}
// Confere tudo antes de mudar qualquer byte: ou entra inteiro, ou o jogo fica original
static bool Apply() {
    static std::atomic<bool> done{false}; if (!g_on) return false; if (done) return true;
    auto* base = (uint8_t*)GetModuleHandleW(nullptr);
    constexpr uint32_t kScreen = 0x12C0BF8, kRender = 0x12C0C68, kMap = 0x12C0D50;   // 7 linhas {w, h, 0, 0}; mapa [tela][qualidade]
    static const int screens[7][2] = { {3840,2160},{2560,1440},{2048,1152},{1920,1080},{1600,900},{1366,768},{1280,720} };
    static const int renders[7][2] = { {3840,2160},{3328,1872},{2560,1440},{1920,1080},{1664,936},{1280,720},{960,540} };
    static const uint32_t cams[] = { 0x84F4F8, 0x8581B8, 0x85AC50, 0x85B678, 0x85FB1D };        // montam a visao
    static const uint32_t consts[] = { 0x84EFE4, 0x851405, 0x85A11C, 0x85AD0A, 0x85DE2C, 0x11EE384 };   // 1.7778 das cameras
    constexpr uint32_t kBlurW = 0x9DEB45;   // largura de referencia (1920) do desfoque do brilho
    static const uint8_t blur[] = { 0xC7, 0x83, 0x78, 0x11, 0x00, 0x00, 0x80, 0x07, 0x00, 0x00 };
    static const uint8_t fit[] = { 0x45, 0x8B, 0xD0 }, is169[] = { 0x44, 0x8B, 0xC2 };
    const float native = 1.7777778f, ui[2] = { 1080.0f, 1920.0f };
    auto calls = [&](uint32_t at, uint32_t to) { const uint8_t* c = base + at; return c[0] == 0xE8 && (uint32_t)(c + 5 + *(const int32_t*)(c + 1) - base) == to; };
    bool same = !memcmp(base + 0x1237B24, ui, 8) && !memcmp(base + 0x999110, fit, 3) && !memcmp(base + 0x999170, is169, 3) && calls(0x97CF50, 0x2D4DB0) && !memcmp(base + kBlurW - 6, blur, sizeof(blur));
    for (int i = 0; i < 7; i++) same = same && !memcmp(base + kScreen + i * 16, screens[i], 8) && !memcmp(base + kRender + i * 16, renders[i], 8);
    for (uint32_t c : cams) same = same && calls(c, 0x34C5B0);
    for (uint32_t c : consts) same = same && std::fabs(*(const float*)(base + c) - native) < 1e-5f;
    static const uint32_t worldSlots[] = { 0x157ED28, 0x157EE98, 0x15849C0, 0x1584B50 }; static const uint32_t attach[] = { 0xDDC19E, 0xDDCA89 };
    for (uint32_t s : worldSlots) same = same && *(uint8_t**)(base + s) == base + 0x544E90;
    same = same && *(uint8_t**)(base + 0x12AB508) == base + 0xDD4470;
    for (uint32_t c : attach) same = same && calls(c, 0xDDC1E0);
    if (!same) return false;   // ainda cifrado, outra versao do jogo ou outro mod de resolucao
    if (done.exchange(true)) return true;
    uint8_t* mem = nullptr;
    for (uintptr_t a = ((uintptr_t)base - 0x200000) & ~0xFFFFull; !mem && a > (uintptr_t)base - 0x70000000ull; a -= 0x100000)
        mem = (uint8_t*)VirtualAlloc((void*)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) { g_on = false; Log("Ultrawide: sem memoria proxima -> nada alterado"); return true; }

    const int screen[2] = { g_w, g_h };
    static const float quality[3] = { 1.0f, 3328.0f / 3840.0f, 2.0f / 3.0f };   // as mesmas proporcoes que o jogo usa em 4K
    for (int i = 0; i < 7; i++) {
        Write(base + kScreen + i * 16, screen, 8);
        for (int q = 0; q < 3; q++) Write(base + kMap + (i * 3 + q) * 4, &q, 4);
    }
    for (int q = 0; q < 3; q++) {
        const int r[2] = { std::max(8, (int)std::lround(g_w * g_scale * quality[q] / 8) * 8), std::max(8, (int)std::lround(g_h * g_scale * quality[q] / 8) * 8) };
        const bool exact = q == 0 && g_scale == 1.0f; Write(base + kRender + q * 16, exact ? screen : r, 8);
    }
    const float uiNew[2] = { 1080.0f, 1080.0f * g_aspect }; Write(base + 0x1237B24, uiNew, 8);   // area da interface
    for (uint32_t c : consts) Write(base + c, &g_aspect, 4);
    const int blurW = (int)std::lround(1080.0f * g_aspect); Write(base + kBlurW, &blurW, 4);   // sem isto o brilho das luzes ficava mais largo que alto
    // a imagem final ocupa a tela toda, sem encaixe em 16:9: rcx = {largura, altura}; e o aviso "nao e 16:9" (faixas pretas) fica em 0
    static const uint8_t full[] = { 0x89, 0x11, 0x44, 0x89, 0x41, 0x04, 0x48, 0x8B, 0xC1, 0xC3 }, no[] = { 0x31, 0xC0, 0xC3 };
    Write(base + 0x999110, full, sizeof(full)); Write(base + 0x999170, no, sizeof(no));

    g_setView = (SetView_t)(base + 0x34C5B0); g_drawMovie = (DrawMovie_t)(base + 0x2D4DB0);
    auto stub = [](uint8_t* p, void* to) { p[0] = 0xFF; p[1] = 0x25; *(int32_t*)(p + 2) = 0; *(uint64_t*)(p + 6) = (uint64_t)to; };
    stub(mem, (void*)&h_SetView); stub(mem + 16, (void*)&h_DrawMovie); stub(mem + 32, (void*)&h_Attach); FlushInstructionCache(GetCurrentProcess(), mem, 48);
    int n = 0; auto redirect = [&](uint32_t at, uint8_t* to) { uint8_t e[5]; memcpy(e, base + at, 5); n += PatchJump(base + at, e, 5, to, 0xE8); };
    for (uint32_t c : cams) redirect(c, mem);
    redirect(0x97CF50, mem + 16);
    if (g_hud > 0) {
        g_exe = base; g_nodeWorld = (NodeWorld_t)(base + 0x544E90); g_attach = (Attach_t)(base + 0xDDC1E0);
        for (uint32_t c : attach) redirect(c, mem + 32);
        void* f = (void*)&h_NodeWorld; for (uint32_t s : worldSlots) Write(base + s, &f, 8);
        g_drop = (Drop_t)(base + 0xDD4470); f = (void*)&h_Drop; Write(base + 0x12AB508, &f, 8);
    }
    Log("Ultrawide: aplicado %dx%d (%.4f:1), render %dx%d, FOV x%.2f, HUD %.2f, %d de %d desvios", g_w, g_h, g_aspect, *(int*)(base + kRender), *(int*)(base + kRender + 4), g_fovMul, g_hud, n, g_hud > 0 ? 8 : 6);
    return true;
}
// O SteamStub decifra o codigo antes do WinMain; espera por ele e aplica antes de o jogo ler a resolucao e criar a janela
static DWORD WINAPI WaitThread(void*) {
    // a decifracao anda pelo codigo aos poucos: Apply so entra quando TODOS os pontos ja estao legiveis
    for (const ULONGLONG t0 = GetTickCount64(); GetTickCount64() - t0 < 10000; SwitchToThread()) if (Apply()) return 0;
    g_on = false; Log("Ultrawide: versao do jogo diferente (ou outro mod de resolucao ja aplicado) -> nada alterado"); return 0;
}
static void Start() {
    if (!Detect()) return;
    if (HANDLE t = CreateThread(nullptr, 0, WaitThread, nullptr, 0, nullptr)) { SetThreadPriority(t, THREAD_PRIORITY_HIGHEST); CloseHandle(t); }
}
// Nioh_ARFix.asi (Nexus 44) mexe nos mesmos lugares com uma resolucao fixa no .ini dele
static bool Replaces(const wchar_t* file) { return g_on && _wcsicmp(file, L"Nioh_ARFix.asi") == 0; }
}
