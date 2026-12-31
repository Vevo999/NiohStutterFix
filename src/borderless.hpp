// Janela sem bordas em tela inteira. O jogo ja tem esse modo ("BORDER LESS" no launcher), mas abre com barra de titulo e
// so troca no primeiro quadro (~8 s) e se estiver em foco: sem foco, a barra fica e a parte de baixo da imagem sai da tela.
// Aqui o modo do proprio jogo e ligado antes de ele posicionar a janela; estilo, tamanho e posicao continuam sendo os dele.
//   [Display] Borderless: auto = aplica quando o launcher esta em BORDER LESS; 1 = sempre sem bordas; 0 = como no jogo original
namespace borderless {
static int g_mode = 2;   // 2 = auto
static DWORD WINAPI Thread(void*) {
    uint8_t* base = (uint8_t*)GetModuleHandleW(nullptr);
    constexpr uint32_t kWin = 0x177A9A0, kMode = 0x17A5EE4;   // objeto da janela; modo de tela (-1 = nao lido, 0 janela, 1 sem bordas, 2 tela cheia)
    static const uint8_t getMode[] = { 0x8B, 0x05, 0x3E, 0xC1, 0x92, 0x00, 0xC3 }, getWin[] = { 0x48, 0x8D, 0x05, 0xE2, 0x06, 0xCE, 0x00 };
    static const uint8_t toggle[] = { 0x80, 0x7B, 0x50, 0x00, 0x74, 0x21, 0x80, 0x7B, 0x4A, 0x00, 0x74, 0x17, 0x80, 0x7B, 0x49, 0x00 };
    const ULONGLONG t0 = GetTickCount64();
    auto same = [&] { return !memcmp(base + 0xE79DA0, getMode, sizeof(getMode)) && !memcmp(base + 0xA9A2B7, getWin, sizeof(getWin)) && !memcmp(base + 0xA9B616, toggle, sizeof(toggle)); };
    while (!same()) { if (GetTickCount64() - t0 > 10000) { Log("Sem bordas: versao do jogo diferente -> nada alterado"); return 0; } Sleep(1); }
    volatile LONG* mode = (volatile LONG*)(base + kMode);
    volatile uint8_t* windowed = base + kWin + 0x48; volatile uint8_t* noBorder = base + kWin + 0x49;
    HWND volatile* hwnd = (HWND volatile*)(base + kWin + 0x10);
    while (*mode == -1 || !*hwnd) { if (GetTickCount64() - t0 > 30000) { Log("Sem bordas: janela do jogo nao apareceu -> nada alterado"); return 0; } Sleep(1); }
    const LONG was = *mode;
    if (was != 1 && g_mode != 1) { Log("Sem bordas: launcher no modo %ld (0 = janela, 2 = tela cheia) -> como no jogo", was); return 0; }
    if (was != 1) *mode = 1;
    if (*windowed) *noBorder = 1;
    // confere; se o jogo ja tinha posicionado a janela com a barra, ajusta aqui do mesmo jeito que ele faz
    LONG_PTR st = 0; bool fixed = false; RECT r{};
    for (const ULONGLONG t1 = GetTickCount64(); GetTickCount64() - t1 < 3000; Sleep(20)) { st = GetWindowLongPtrA(*hwnd, GWL_STYLE); if ((st & WS_CAPTION) != WS_CAPTION) break; }
    if ((st & WS_CAPTION) == WS_CAPTION && *noBorder) {
        MONITORINFO mi{}; mi.cbSize = sizeof(mi); RECT c{}; GetClientRect(*hwnd, &c);
        if (GetMonitorInfoW(MonitorFromWindow(*hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            const int mw = mi.rcMonitor.right - mi.rcMonitor.left, mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
            SetWindowLongPtrA(*hwnd, GWL_STYLE, (LONG_PTR)0x90080000);
            SetWindowPos(*hwnd, HWND_NOTOPMOST, mi.rcMonitor.left + std::max(0, (mw - (int)c.right) / 2), mi.rcMonitor.top + std::max(0, (mh - (int)c.bottom) / 2), c.right, c.bottom, SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS);
            fixed = true; Sleep(200);
        }
    }
    GetWindowRect(*hwnd, &r); st = GetWindowLongPtrA(*hwnd, GWL_STYLE);
    Log("Sem bordas: %s%s, janela (%ld,%ld) %ldx%ld, estilo %08lX", (st & WS_CAPTION) == WS_CAPTION ? "NAO aplicado" : "ligado", fixed ? " (ajustado pelo mod)" : "", r.left, r.top, r.right - r.left, r.bottom - r.top, (unsigned long)st);
    return 0;
}
static void Start() {
    wchar_t b[16]{}; GetPrivateProfileStringW(L"Display", L"Borderless", L"auto", b, 16, GamePath(L"NiohStutterFix.ini").c_str());
    g_mode = b[0] == L'0' ? 0 : b[0] == L'1' ? 1 : 2;
    if (!g_mode) { Log("Sem bordas: desligado no .ini"); return; }
    if (HANDLE t = CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr)) { SetThreadPriority(t, THREAD_PRIORITY_HIGHEST); CloseHandle(t); }
}
}
