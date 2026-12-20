// KatanaEngine - modelo inicial: proxy dinput8.dll que mede os engasgos de um jogo DirectX 11.
// So mede: nao muda nada no jogo. Grava katana_log.txt ao lado do executavel.
#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <cstdio>
#include <share.h>
#pragma comment(lib, "d3d11.lib")

static const wchar_t* kExe = L"jogo.exe";   // TROQUE pelo executavel do jogo (o launcher costuma carregar a mesma DLL)
static const double kFactor = 1.6;          // registra quadros 60% mais longos que a media

static FILE* g_log;
static int64_t g_freq;
static int64_t Now() { LARGE_INTEGER t; QueryPerformanceCounter(&t); return t.QuadPart; }
static double Ms(int64_t d) { return d * 1000.0 / g_freq; }

// Troca uma entrada da tabela de funcoes COM e devolve a original
static void* Swap(void* obj, int slot, void* hook) {
    void** vt = *(void***)obj; DWORD old; void* orig = vt[slot];
    if (orig == hook || !VirtualProtect(&vt[slot], 8, PAGE_READWRITE, &old)) return nullptr;
    vt[slot] = hook; VirtualProtect(&vt[slot], 8, old, &old);
    return orig;
}

static std::atomic<uint32_t> g_nBuf, g_nTex;
static std::atomic<uint64_t> g_bufBytes; static std::atomic<int64_t> g_create;

typedef HRESULT(STDMETHODCALLTYPE* CreateBuffer_t)(ID3D11Device*, const D3D11_BUFFER_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Buffer**);
typedef HRESULT(STDMETHODCALLTYPE* CreateTex_t)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, const D3D11_SUBRESOURCE_DATA*, ID3D11Texture2D**);
typedef HRESULT(STDMETHODCALLTYPE* Present_t)(IDXGISwapChain*, UINT, UINT);
static CreateBuffer_t o_Buffer; static CreateTex_t o_Tex; static Present_t o_Present;

static HRESULT STDMETHODCALLTYPE h_Buffer(ID3D11Device* d, const D3D11_BUFFER_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Buffer** c) {
    const int64_t t = Now(); const HRESULT hr = o_Buffer(d, a, b, c);
    g_create += Now() - t; g_nBuf++; if (a) g_bufBytes += a->ByteWidth;
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_Tex(ID3D11Device* d, const D3D11_TEXTURE2D_DESC* a, const D3D11_SUBRESOURCE_DATA* b, ID3D11Texture2D** c) {
    const int64_t t = Now(); const HRESULT hr = o_Tex(d, a, b, c);
    g_create += Now() - t; g_nTex++;
    return hr;
}
static HRESULT STDMETHODCALLTYPE h_Present(IDXGISwapChain* s, UINT sync, UINT flags) {
    if (flags & DXGI_PRESENT_TEST) return o_Present(s, sync, flags);
    static int64_t last = 0; static double avg = 0; static uint64_t frame = 0;
    const int64_t now = Now(); const double ms = last ? Ms(now - last) : 0; last = now; frame++;
    const uint32_t nb = g_nBuf.exchange(0), nt = g_nTex.exchange(0);
    const uint64_t by = g_bufBytes.exchange(0); const double cr = Ms(g_create.exchange(0));
    if (avg > 0 && ms > avg * kFactor)
        fprintf(g_log, "quadro %llu: %.2f ms (media %.2f) | criar %.2f ms: %u buffers (%.1f MB), %u texturas\n",
                (unsigned long long)frame, ms, avg, cr, nb, by / 1048576.0, nt);
    if (ms > 0) avg = avg ? avg * 0.95 + (ms < avg * 2 ? ms : avg * 2) * 0.05 : ms;
    return o_Present(s, sync, flags);
}

// Cria um dispositivo de teste so para achar as tabelas de funcoes; o dispositivo do jogo usa as mesmas
static DWORD WINAPI Setup(LPVOID) {
    HWND w = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 8, 8, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC sd{}; sd.BufferCount = 1; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = w; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    ID3D11Device* d = nullptr; IDXGISwapChain* s = nullptr; ID3D11DeviceContext* c = nullptr;
    const HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &s, &d, nullptr, &c);
    if (FAILED(hr)) { fprintf(g_log, "falha ao criar o dispositivo: 0x%08lX\n", hr); return 0; }
    // guarda a original ANTES de trocar: outra thread pode chamar no mesmo instante
    o_Buffer = (CreateBuffer_t)(*(void***)d)[3]; o_Tex = (CreateTex_t)(*(void***)d)[5]; o_Present = (Present_t)(*(void***)s)[8];
    Swap(d, 3, (void*)h_Buffer); Swap(d, 5, (void*)h_Tex); Swap(s, 8, (void*)h_Present);
    fprintf(g_log, "ganchos instalados\n");
    c->Release(); s->Release(); d->Release(); DestroyWindow(w);
    return 0;
}

static HMODULE Real() {
    static HMODULE m = [] { wchar_t p[MAX_PATH]; GetSystemDirectoryW(p, MAX_PATH); wcscat_s(p, L"\\dinput8.dll"); return LoadLibraryW(p); }();
    return m;
}
extern "C" HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID* o, LPUNKNOWN u) {
    auto f = (HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN))GetProcAddress(Real(), "DirectInput8Create");
    return f ? f(h, v, r, o, u) : E_FAIL;
}
BOOL APIENTRY DllMain(HMODULE h, DWORD why, LPVOID) {
    if (why != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(h);
    wchar_t p[MAX_PATH]; GetModuleFileNameW(nullptr, p, MAX_PATH); wchar_t* name = wcsrchr(p, L'\\') + 1;
    if (_wcsicmp(name, kExe)) return TRUE;   // no launcher, so repassa as chamadas
    wcscpy_s(name, MAX_PATH - (name - p), L"katana_log.txt");
    g_log = _wfsopen(p, L"w", _SH_DENYNO); if (!g_log) return TRUE;
    setvbuf(g_log, nullptr, _IONBF, 0);      // sem cache: se o jogo cair, o log mostra ate onde foi
    LARGE_INTEGER f; QueryPerformanceFrequency(&f); g_freq = f.QuadPart;
    if (HANDLE t = CreateThread(nullptr, 0, Setup, nullptr, 0, nullptr)) CloseHandle(t);   // nada de D3D dentro do DllMain
    return TRUE;
}
