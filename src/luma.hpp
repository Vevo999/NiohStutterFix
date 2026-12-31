// Luma (HDR, FXAA, vinheta, brilho reduzido): mod de Pumbo (Filippo Tarpini), https://github.com/Filoppi/Luma-Framework
// Os arquivos dele vao inteiros e sem mudanca ao lado do jogo (licenca em Licenses\Luma_LICENSE.md). Aqui so fica o liga/desliga:
// o ReShade procura *.addon na pasta do jogo quando o jogo cria o Direct3D, bem depois desta DLL abrir; renomear basta.
namespace luma {
static bool g_on = false;
static bool Exists(const std::wstring& p) { const DWORD a = GetFileAttributesW(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static bool Move(const std::wstring& from, const std::wstring& to) {
    if (!Exists(from)) return false;
    if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    Log("Luma: nao consegui renomear %ls (erro %lu)", from.c_str(), GetLastError()); return false;
}
// Os efeitos do ReShade do jogador foram feitos para a imagem comum; em cima do HDR do Luma eles estragam as cores.
// Por isso o ReShade usa outra lista (vazia) com o Luma ligado, e a do jogador volta sozinha quando ele e desligado.
static void Preset() {
    const auto ini = GamePath(L"ReShade.ini"), own = GamePath(L"NiohStutterFix.ini");
    wchar_t cur[512]{}, old[512]{}; static const wchar_t* kLuma = L".\\ReShadePreset_Luma.ini";
    GetPrivateProfileStringW(L"GENERAL", L"PresetPath", L"", cur, 512, ini.c_str());
    const bool isLuma = _wcsicmp(cur, kLuma) == 0;
    if (g_on == isLuma) return;
    if (g_on) {
        // sem ReShade.ini (primeira vez), a faixa do tutorial do ReShade ficaria no alto da tela ate abrir o menu
        if (!Exists(ini)) WritePrivateProfileStringW(L"OVERLAY", L"TutorialProgress", L"4", ini.c_str());
        WritePrivateProfileStringW(L"Luma", L"PresetAntes", cur[0] ? cur : L".\\ReShadePreset.ini", own.c_str());
        WritePrivateProfileStringW(L"GENERAL", L"PresetPath", kLuma, ini.c_str());
    } else {
        GetPrivateProfileStringW(L"Luma", L"PresetAntes", L".\\ReShadePreset.ini", old, 512, own.c_str());
        WritePrivateProfileStringW(L"GENERAL", L"PresetPath", old, ini.c_str());
    }
    Log("Luma: lista de efeitos do ReShade trocada para %ls", g_on ? kLuma : old);
}
static void Start() {
    const auto on = GamePath(L"Luma-Nioh.addon"), off = GamePath(L"Luma-Nioh.addon.off");
    if (!Exists(on) && !Exists(off)) return;   // pacote sem o Luma
    const bool want = GetPrivateProfileIntW(L"Luma", L"Enable", 1, GamePath(L"NiohStutterFix.ini").c_str()) != 0;
    if (want && !Exists(on)) Move(off, on); else if (!want) Move(on, off);
    g_on = Exists(on) && Exists(GamePath(L"dxgi.dll"));
    Log("Luma: %s", g_on ? "ligado" : want ? "nao carregado (falta o dxgi.dll do ReShade)" : "desligado no .ini");
    Preset();
}
}
