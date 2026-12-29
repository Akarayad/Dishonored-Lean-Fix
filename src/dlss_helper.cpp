/* 64-bit DLSS helper for leanfix.dll.
 *
 * NVIDIA ships DLSS only as 64-bit code and Dishonored is a 32-bit D3D9 game,
 * so the DLL starts this process and shares three textures with it.
 * Per frame: build motion vectors and depth from the game's scene depth, run
 * DLAA, write the result to the shared output texture.
 *
 * This software contains source code provided by NVIDIA Corporation. */
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nvsdk_ngx.h"
#include "nvsdk_ngx_helpers.h"
#include "shared.h"

static LfShared *g;
static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static ID3D11Texture2D *tColor, *tDepth, *tOut, *tMv, *tZ, *tDlss;
static ID3D11ShaderResourceView *sColor, *sDepth, *sMv, *sZ, *sDlss;
static ID3D11UnorderedAccessView *uMv, *uZ;
static ID3D11RenderTargetView *rOut;
static ID3D11ComputeShader *cs;
static ID3D11VertexShader *vs;
static ID3D11PixelShader *ps;
static ID3D11Buffer *cb;
static ID3D11Query *fence;
static struct { ID3D11Query *span, *start, *end; bool busy; } timer[4]; static UINT timerNo;
static NVSDK_NGX_Parameter *params;
static NVSDK_NGX_Handle *feature;
static bool mock, warming;

struct Constants { float reproject[16]; float size[2]; float zA, zB; float weaponDepth; int debugView; float pad[2]; };

static const char *kShaders = R"(
cbuffer C : register(b0) { row_major float4x4 reproject; float2 size; float zA, zB; float weaponDepth; int debugView; float2 pad; };
Texture2D<float4> Scene : register(t0);
RWTexture2D<float2> Mv : register(u0);
RWTexture2D<float>  Z  : register(u1);
[numthreads(8,8,1)] void Motion(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= (uint2)size)) return;
    /* the game stores view depth / 256 in scene colour alpha */
    float w = clamp(Scene[id.xy].a * 256.0, 1.0, 1000000.0);
    float2 ndc = (id.xy + 0.5) / size * float2(2, -2) + float2(-1, 1);
    float4 prev = mul(float4(ndc * w, zA * w + zB, w), reproject);
    float2 mv = 0;
    if (prev.w > 0.001 && w > weaponDepth) mv = (prev.xy / prev.w - ndc) * float2(0.5, -0.5) * size;
    Mv[id.xy] = mv;
    Z[id.xy] = saturate(1.0 - 1.0 / w);
}
Texture2D<float4> Result : register(t0);
Texture2D<float2> MvIn : register(t1);
Texture2D<float>  ZIn  : register(t2);
float4 Quad(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }
float4 Copy(float4 p : SV_Position) : SV_Target {
    int3 q = int3(p.xy, 0);
    if (debugView == 1) return float4(frac(log2(max(1, 1 / max(1e-6, 1 - ZIn.Load(q)))).xxx), 1);
    if (debugView == 2) return float4(0.5 + MvIn.Load(q) / 32.0, 0.5, 1);
    return float4(Result.Load(q).rgb, 1);
}
)";

static bool fail(const char *what, long code)
{
    snprintf(g->message, sizeof g->message, "%s (0x%08lX)", what, code);
    return false;
}
template <class T> static void drop(T *&p) { if (p) { p->Release(); p = nullptr; } }

static bool compile(const char *entry, const char *target, ID3DBlob **out)
{
    static pD3DCompile fn;
    if (!fn) {
        HMODULE m = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (m) fn = (pD3DCompile)(void *)GetProcAddress(m, "D3DCompile");
        if (!fn) return fail("d3dcompiler_47.dll not found", GetLastError());
    }
    ID3DBlob *err = nullptr;
    HRESULT hr = fn(kShaders, strlen(kShaders), nullptr, nullptr, nullptr, entry, target, 0, 0, out, &err);
    if (FAILED(hr)) { snprintf(g->message, sizeof g->message, "shader %s: %.200s", entry, err ? (char *)err->GetBufferPointer() : "?"); }
    drop(err);
    return SUCCEEDED(hr);
}

static bool initDevice()
{
    IDXGIFactory1 *f = nullptr; IDXGIAdapter1 *a = nullptr, *pick = nullptr;
    HRESULT hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void **)&f);
    if (FAILED(hr)) return fail("CreateDXGIFactory1", hr);
    for (UINT i = 0; f->EnumAdapters1(i, &a) == S_OK; i++) {     /* shared textures need the game's GPU */
        DXGI_ADAPTER_DESC1 d; a->GetDesc1(&d);
        if (d.AdapterLuid.LowPart == g->luidLow && d.AdapterLuid.HighPart == g->luidHigh) { pick = a; break; }
        a->Release();
    }
    f->Release();
    if (!pick && !mock) return fail("the game's GPU was not found", 0);
    D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
    hr = D3D11CreateDevice(pick, pick ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
                           /* no driver worker thread: Flush must really submit, in order */
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS, &want, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
    if (pick) pick->Release();
    if (FAILED(hr)) return fail("D3D11CreateDevice", hr);

    ID3DBlob *b = nullptr;
    if (!compile("Motion", "cs_5_0", &b)) return false;
    hr = dev->CreateComputeShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &cs); drop(b);
    if (FAILED(hr)) return fail("compute shader", hr);
    if (!compile("Quad", "vs_5_0", &b)) return false;
    hr = dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &vs); drop(b);
    if (FAILED(hr)) return fail("vertex shader", hr);
    if (!compile("Copy", "ps_5_0", &b)) return false;
    hr = dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &ps); drop(b);
    if (FAILED(hr)) return fail("pixel shader", hr);

    D3D11_BUFFER_DESC bd = { sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0 };
    if (FAILED(hr = dev->CreateBuffer(&bd, nullptr, &cb))) return fail("constant buffer", hr);
    D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
    if (FAILED(hr = dev->CreateQuery(&qd, &fence))) return fail("event query", hr);
    D3D11_QUERY_DESC sd = { D3D11_QUERY_TIMESTAMP_DISJOINT, 0 }, td = { D3D11_QUERY_TIMESTAMP, 0 };
    for (auto &t : timer)
        if (FAILED(hr = dev->CreateQuery(&sd, &t.span)) || FAILED(hr = dev->CreateQuery(&td, &t.start)) || FAILED(hr = dev->CreateQuery(&td, &t.end)))
            return fail("timer query", hr);
    return true;
}

static bool initNgx(const wchar_t *dllDir, const wchar_t *dataDir)
{
    if (mock) return true;
    NVSDK_NGX_FeatureCommonInfo info = {};
    const wchar_t *paths[] = { dllDir };
    info.PathListInfo.Path = paths; info.PathListInfo.Length = 1;
    NVSDK_NGX_Result r = NVSDK_NGX_D3D11_Init_with_ProjectID("6d1c1a52-5f0e-4b7c-9a53-0d15d15a0b1d", NVSDK_NGX_ENGINE_TYPE_CUSTOM,
                                                             "1.0", dataDir, dev, &info);
    if (NVSDK_NGX_FAILED(r)) return fail("NGX init: needs an RTX card and a current driver", r);
    r = NVSDK_NGX_D3D11_GetCapabilityParameters(&params);
    if (NVSDK_NGX_FAILED(r)) return fail("NGX capability query", r);
    int ok = 0; params->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &ok);
    if (!ok) {
        int why = 0; params->Get(NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &why);
        return fail("DLSS is not available on this GPU or driver", why);
    }
    return true;
}

static void dropSurfaces()
{
    if (feature) { NVSDK_NGX_D3D11_ReleaseFeature(feature); feature = nullptr; }
    drop(sColor); drop(sDepth); drop(sMv); drop(sZ); drop(sDlss); drop(uMv); drop(uZ); drop(rOut);
    drop(tColor); drop(tDepth); drop(tOut); drop(tMv); drop(tZ); drop(tDlss);
}

static bool openShared(uint32_t h, ID3D11Texture2D **t)
{
    HRESULT hr = dev->OpenSharedResource((HANDLE)(uintptr_t)h, __uuidof(ID3D11Texture2D), (void **)t);
    return SUCCEEDED(hr) || fail("OpenSharedResource", hr);
}
static bool makeTexture(DXGI_FORMAT fmt, ID3D11Texture2D **t)
{
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = g->width; d.Height = g->height; d.MipLevels = d.ArraySize = 1; d.Format = fmt; d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    HRESULT hr = dev->CreateTexture2D(&d, nullptr, t);
    return SUCCEEDED(hr) || fail("CreateTexture2D", hr);
}

static bool makeSurfaces()
{
    dropSurfaces();
    if (mock) {                                         /* Wine cannot share textures; test the rest */
        D3D11_TEXTURE2D_DESC d = {}; d.Width = g->width; d.Height = g->height; d.MipLevels = d.ArraySize = 1; d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        dev->CreateTexture2D(&d, nullptr, &tColor); dev->CreateTexture2D(&d, nullptr, &tOut);
        d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; dev->CreateTexture2D(&d, nullptr, &tDepth);
        if (!tColor || !tOut || !tDepth) return fail("mock textures", 0);
    } else if (!openShared(g->hColor, &tColor) || !openShared(g->hDepth, &tDepth) || !openShared(g->hOut, &tOut)) return false;
    if (!makeTexture(DXGI_FORMAT_R16G16_FLOAT, &tMv) || !makeTexture(DXGI_FORMAT_R32_FLOAT, &tZ) ||
        !makeTexture(DXGI_FORMAT_R8G8B8A8_UNORM, &tDlss)) return false;
    HRESULT hr;
    if (FAILED(hr = dev->CreateShaderResourceView(tColor, nullptr, &sColor)) || FAILED(hr = dev->CreateShaderResourceView(tDepth, nullptr, &sDepth)) ||
        FAILED(hr = dev->CreateShaderResourceView(tMv, nullptr, &sMv)) || FAILED(hr = dev->CreateShaderResourceView(tZ, nullptr, &sZ)) ||
        FAILED(hr = dev->CreateShaderResourceView(tDlss, nullptr, &sDlss)) || FAILED(hr = dev->CreateUnorderedAccessView(tMv, nullptr, &uMv)) ||
        FAILED(hr = dev->CreateUnorderedAccessView(tZ, nullptr, &uZ)) || FAILED(hr = dev->CreateRenderTargetView(tOut, nullptr, &rOut)))
        return fail("resource view", hr);
    if (mock) return true;

    /* DLAA: input and output are both native resolution. Colour is the finished
     * 8-bit image, so no HDR flag; the motion vectors carry no jitter. */
    NVSDK_NGX_DLSS_Create_Params c = {};
    c.Feature.InWidth = c.Feature.InTargetWidth = g->width;
    c.Feature.InHeight = c.Feature.InTargetHeight = g->height;
    c.Feature.InPerfQualityValue = NVSDK_NGX_PerfQuality_Value_DLAA;
    c.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes;
    if (g->preset) params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, (unsigned)g->preset);
    NVSDK_NGX_Result r = NGX_D3D11_CREATE_DLSS_EXT(ctx, &feature, params, &c);
    return !NVSDK_NGX_FAILED(r) || fail("creating the DLAA feature", r);
}

/* Reads a finished timer without waiting; returns the slot to use, if free. */
static int startTimer()
{
    int n = timerNo++ % 4; auto &t = timer[n];
    if (t.busy) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d; UINT64 a, b;
        if (ctx->GetData(t.span, &d, sizeof d, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK || ctx->GetData(t.start, &a, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
            ctx->GetData(t.end, &b, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return -1;
        if (!d.Disjoint && d.Frequency) g->gpuMs = (float)((b - a) * 1000.0 / d.Frequency);
        t.busy = false;
    }
    ctx->Begin(t.span); ctx->End(t.start);
    return n;
}

static bool frame()
{
    int tm = startTimer();
    Constants c = {};
    memcpy(c.reproject, g->reproject, sizeof c.reproject);
    c.size[0] = (float)g->width; c.size[1] = (float)g->height;
    c.zA = g->zA; c.zB = g->zB; c.weaponDepth = g->weaponDepth; c.debugView = g->debugView;
    ctx->UpdateSubresource(cb, 0, nullptr, &c, 0, 0);

    ID3D11UnorderedAccessView *uav[] = { uMv, uZ }, *noUav[2] = {};
    ID3D11ShaderResourceView *noSrv[3] = {};
    ctx->CSSetShader(cs, nullptr, 0);
    ctx->CSSetConstantBuffers(0, 1, &cb);
    ctx->CSSetShaderResources(0, 1, &sDepth);
    ctx->CSSetUnorderedAccessViews(0, 2, uav, nullptr);
    ctx->Dispatch((g->width + 7) / 8, (g->height + 7) / 8, 1);
    ctx->CSSetUnorderedAccessViews(0, 2, noUav, nullptr);
    ctx->CSSetShaderResources(0, 1, noSrv);

    if (!mock) {
        NVSDK_NGX_D3D11_DLSS_Eval_Params e = {};
        e.Feature.pInColor = tColor; e.Feature.pInOutput = tDlss;
        e.pInDepth = tZ; e.pInMotionVectors = tMv;
        e.InJitterOffsetX = g->jitterX; e.InJitterOffsetY = g->jitterY;
        e.InRenderSubrectDimensions.Width = g->width; e.InRenderSubrectDimensions.Height = g->height;
        e.InMVScaleX = e.InMVScaleY = 1.0f;
        e.InReset = g->reset; e.InFrameTimeDeltaInMsec = g->frameMs;
        NVSDK_NGX_Result r = NGX_D3D11_EVALUATE_DLSS_EXT(ctx, feature, params, &e);
        if (NVSDK_NGX_FAILED(r)) return fail("DLAA evaluate", r);
    }

    ctx->ClearState();                                  /* NGX changes pipeline state */
    D3D11_VIEWPORT vp = { 0, 0, c.size[0], c.size[1], 0, 1 };
    ID3D11ShaderResourceView *srv[] = { mock ? sColor : sDlss, sMv, sZ };
    ctx->OMSetRenderTargets(1, &rOut, nullptr);
    ctx->RSSetViewports(1, &vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->PSSetShader(ps, nullptr, 0);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetShaderResources(0, 3, srv);
    ctx->Draw(3, 0);
    ctx->ClearState();

    if (tm >= 0) { ctx->End(timer[tm].end); ctx->End(timer[tm].span); timer[tm].busy = true; }
    /* Normally submitting is enough: the GPU runs the game's and our work on the shared
     * textures in the order it was submitted, and nobody has to wait for it. */
    if (!g->sync && !warming) {
        ctx->Flush();
        HRESULT gone = dev->GetDeviceRemovedReason();
        return SUCCEEDED(gone) || fail("device lost", gone);
    }
    ctx->End(fence); ctx->Flush();
    ULONGLONG until = GetTickCount64() + 500;
    HRESULT hr;
    while ((hr = ctx->GetData(fence, nullptr, 0, 0)) == S_FALSE) {
        if (GetTickCount64() > until) return fail("GPU timeout", 0);
        YieldProcessor();
    }
    return SUCCEEDED(hr) || fail("device lost", dev->GetDeviceRemovedReason());
}

/* The first evaluations are slow while the driver loads the model. Run them here,
 * spaced out, while the game carries on. */
static bool prepare()
{
    if (!makeSurfaces()) return false;
    warming = true; bool ok = true;
    for (int i = 0; ok && i < 10; i++) { ok = frame(); Sleep(15); }
    warming = false;
    return ok;
}

#ifndef LF_NO_MAIN
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    int n = 0; wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!a || n < 7) return 1;                          /* only leanfix.dll starts this */
    HANDLE map = (HANDLE)(uintptr_t)wcstoul(a[1], 0, 10), request = (HANDLE)(uintptr_t)wcstoul(a[2], 0, 10),
           done = (HANDLE)(uintptr_t)wcstoul(a[3], 0, 10), game = (HANDLE)(uintptr_t)wcstoul(a[4], 0, 10);
    g = (LfShared *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(LfShared));
    if (!g || g->magic != LF_MAGIC) return 2;
    mock = n > 7 && !wcscmp(a[7], L"mock");

    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);      /* start up without disturbing the game */
    bool ok = initDevice() && initNgx(a[5], a[6]);
    g->status = ok ? LF_READY : LF_FAILED;
    SetEvent(done);
    if (!ok) return 3;

    HANDLE wait[] = { request, game };
    uint32_t generation = 0;
    while (WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0) {
        bool good = true;
        if (g->prepare || generation != g->generation) {
            good = prepare(); generation = g->generation;
            SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);  /* from now on the game waits for us */
        }
        if (good && !g->prepare) good = frame();
        g->result = good;
        if (!good) g->status = LF_FAILED;
        SetEvent(done);
        if (!good) break;
    }
    dropSurfaces();
    if (!mock) NVSDK_NGX_D3D11_Shutdown1(dev);
    return 0;
}
#endif
