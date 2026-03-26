#include "pch.h"
#include "App.h"

namespace
{
    constexpr wchar_t kClassName[]   = L"JXLViewWnd";
    constexpr wchar_t kWindowTitle[] = L"JXLView";
    constexpr int     kDefaultW      = 1280;
    constexpr int     kDefaultH      = 720;
}

//=============================================================================
// Construction / Destruction
//=============================================================================

App::App() = default;

App::~App()
{
    DiscardDeviceResources();
    SafeRelease(m_pFactory);
    SafeRelease(m_pWIC);
    CoUninitialize();
}

//=============================================================================
// Initialize
//=============================================================================

bool App::Initialize(HINSTANCE hInstance, LPWSTR lpCmdLine, int nCmdShow)
{
    m_hInst = hInstance;

    //-- config.ini path: same directory as the EXE -------------------------
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    PathRemoveFileSpecW(exe);
    PathAppendW(exe, L"config.ini");
    m_configPath = exe;

    //-- COM ----------------------------------------------------------------
    HRESULT hr = CoInitializeEx(nullptr,
        COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr)) return false;

    //-- Direct2D factory (device-independent) ------------------------------
    hr = InitD2D();
    if (FAILED(hr)) return false;

    //-- WIC factory --------------------------------------------------------
    hr = InitWIC();
    if (FAILED(hr)) return false;

    //-- Parse command-line: a single image file path -----------------------
    if (lpCmdLine && lpCmdLine[0] != L'\0')
    {
        // PathUnquoteSpacesW removes surrounding double-quotes if present.
        wchar_t buf[32768] = {};
        wcsncpy_s(buf, lpCmdLine, _TRUNCATE);
        PathUnquoteSpacesW(buf);
        // Trim leading whitespace
        wchar_t* p = buf;
        while (*p == L' ' || *p == L'\t') ++p;
        if (*p) m_imagePath = p;
    }

    //-- Win32 window -------------------------------------------------------
    if (!RegisterWindowClass()) return false;
    if (!CreateMainWindow())    return false;

    //-- Device-dependent resources (render target) -------------------------
    hr = CreateDeviceResources();
    if (FAILED(hr)) return false;

    //-- Decode the image if one was supplied on the command line -----------
    if (!m_imagePath.empty())
    {
        if (SUCCEEDED(LoadImageBitmap(m_imagePath)))
            UpdateTitle();
        // Non-fatal: window shows with a placeholder if loading fails.
    }

    //-- Show the window (triggers first WM_PAINT with resources ready) -----
    ShowWindow(m_hwnd, nCmdShow);
    UpdateWindow(m_hwnd);
    return true;
}

//=============================================================================
// Run – message loop
//=============================================================================

int App::Run()
{
    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0))
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

//=============================================================================
// RegisterWindowClass
//=============================================================================

bool App::RegisterWindowClass()
{
    WNDCLASSEXW wcex   = {};
    wcex.cbSize        = sizeof(wcex);
    wcex.style         = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc   = WndProc;
    wcex.hInstance     = m_hInst;
    wcex.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    // No hbrBackground: Direct2D paints the entire client area.
    wcex.lpszClassName = kClassName;
    return RegisterClassExW(&wcex) != 0;
}

//=============================================================================
// CreateMainWindow  – creates the window but does NOT show it
//=============================================================================

bool App::CreateMainWindow()
{
    int x, y, cx, cy;
    LoadWindowLayout(x, y, cx, cy);

    m_hwnd = CreateWindowExW(
        0,
        kClassName,
        kWindowTitle,
        WS_OVERLAPPEDWINDOW,
        x, y, cx, cy,
        nullptr, nullptr,
        m_hInst,
        this);   // passed as lpCreateParams; retrieved in WM_NCCREATE

    return m_hwnd != nullptr;
}

//=============================================================================
// InitD2D
//=============================================================================

HRESULT App::InitD2D()
{
    return D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pFactory);
}

//=============================================================================
// InitWIC
//=============================================================================

HRESULT App::InitWIC()
{
    return CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&m_pWIC));
}

//=============================================================================
// CreateDeviceResources  – idempotent; also used for device-loss recovery
//=============================================================================

HRESULT App::CreateDeviceResources()
{
    if (m_pRT) return S_OK;  // already created

    RECT rc = {};
    GetClientRect(m_hwnd, &rc);

    HRESULT hr = m_pFactory->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(
            m_hwnd,
            D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top)),
        &m_pRT);

    // After device-loss recovery: reload the bitmap we had before
    if (SUCCEEDED(hr) && m_pBitmap == nullptr && !m_imagePath.empty())
        (void)LoadImageBitmap(m_imagePath);  // errors shown as placeholder

    return hr;
}

//=============================================================================
// DiscardDeviceResources
//=============================================================================

void App::DiscardDeviceResources()
{
    SafeRelease(m_pBitmap);
    SafeRelease(m_pRT);
}

//=============================================================================
// LoadImageBitmap  – WIC path → ID2D1Bitmap
//=============================================================================

HRESULT App::LoadImageBitmap(const std::wstring& path)
{
    if (!m_pRT) return E_FAIL;

    SafeRelease(m_pBitmap);

    IWICBitmapDecoder*     pDecoder   = nullptr;
    IWICBitmapFrameDecode* pFrame     = nullptr;
    IWICFormatConverter*   pConverter = nullptr;

    // 1. Open the file
    HRESULT hr = m_pWIC->CreateDecoderFromFilename(
        path.c_str(),
        nullptr,
        GENERIC_READ,
        WICDecodeMetadataCacheOnLoad,
        &pDecoder);

    // 2. Get the first frame
    if (SUCCEEDED(hr))
        hr = pDecoder->GetFrame(0, &pFrame);

    // 3. Convert to 32bpp pre-multiplied BGRA (required by Direct2D)
    if (SUCCEEDED(hr))
        hr = m_pWIC->CreateFormatConverter(&pConverter);

    if (SUCCEEDED(hr))
        hr = pConverter->Initialize(
            pFrame,
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr, 0.0f,
            WICBitmapPaletteTypeMedianCut);

    // 4. Create the D2D bitmap from the WIC source
    if (SUCCEEDED(hr))
        hr = m_pRT->CreateBitmapFromWicBitmap(pConverter, nullptr, &m_pBitmap);

    SafeRelease(pConverter);
    SafeRelease(pFrame);
    SafeRelease(pDecoder);
    return hr;
}

//=============================================================================
// Render
//=============================================================================

void App::Render()
{
    // Lazily create / recover device resources
    if (FAILED(CreateDeviceResources())) return;

    m_pRT->BeginDraw();
    m_pRT->Clear(D2D1::ColorF(0x1A1A1A));  // dark background

    if (m_pBitmap)
    {
        const D2D1_SIZE_F rtSize = m_pRT->GetSize();
        const D2D1_SIZE_U bmpPx  = m_pBitmap->GetPixelSize();

        const float imgW  = static_cast<float>(bmpPx.width);
        const float imgH  = static_cast<float>(bmpPx.height);
        const float clipW = rtSize.width;
        const float clipH = rtSize.height;

        // "Fit width, shrink only": scale down only when wider than the window.
        // D2D1_BITMAP_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC is available in
        // D2D 1.1 (ID2D1DeviceContext); the basic HwndRenderTarget supports
        // LINEAR as the highest-quality mode and is sufficient for Phase 1.
        const float scale = (imgW > clipW) ? (clipW / imgW) : 1.0f;
        const float drawW = imgW * scale;
        const float drawH = imgH * scale;

        // Centre the image
        const float x = floorf((clipW - drawW) * 0.5f);
        const float y = floorf((clipH - drawH) * 0.5f);

        m_pRT->DrawBitmap(
            m_pBitmap,
            D2D1::RectF(x, y, x + drawW, y + drawH),
            1.0f,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    else
    {
        // Placeholder: grey rectangle indicating "no image loaded"
        const D2D1_SIZE_F rtSize = m_pRT->GetSize();
        const float cx = rtSize.width  * 0.5f;
        const float cy = rtSize.height * 0.5f;

        ID2D1SolidColorBrush* pBrush = nullptr;
        if (SUCCEEDED(m_pRT->CreateSolidColorBrush(
                D2D1::ColorF(0.35f, 0.35f, 0.35f), &pBrush)))
        {
            m_pRT->DrawRectangle(
                D2D1::RectF(cx - 120.f, cy - 90.f, cx + 120.f, cy + 90.f),
                pBrush, 2.0f);
            SafeRelease(pBrush);
        }
    }

    const HRESULT hr = m_pRT->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        DiscardDeviceResources();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

//=============================================================================
// UpdateTitle
//=============================================================================

void App::UpdateTitle()
{
    if (m_imagePath.empty())
    {
        SetWindowTextW(m_hwnd, kWindowTitle);
        return;
    }
    const wchar_t* name = PathFindFileNameW(m_imagePath.c_str());
    std::wstring title  = name;
    title += L" - ";
    title += kWindowTitle;
    SetWindowTextW(m_hwnd, title.c_str());
}

//=============================================================================
// SaveWindowLayout  →  config.ini  [Window]
//=============================================================================

void App::SaveWindowLayout() const
{
    if (!m_hwnd || m_configPath.empty()) return;

    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(m_hwnd, &wp)) return;

    // Use the "normal" (restored) bounds so that maximised sessions still
    // remember a sensible restore size.
    const RECT& r = wp.rcNormalPosition;

    auto write = [&](const wchar_t* key, LONG val)
    {
        wchar_t buf[24];
        swprintf_s(buf, L"%ld", val);
        WritePrivateProfileStringW(L"Window", key, buf, m_configPath.c_str());
    };

    write(L"X",      r.left);
    write(L"Y",      r.top);
    write(L"Width",  r.right  - r.left);
    write(L"Height", r.bottom - r.top);
}

//=============================================================================
// LoadWindowLayout  ←  config.ini  [Window]
//=============================================================================

void App::LoadWindowLayout(int& x, int& y, int& cx, int& cy) const
{
    const int sw   = GetSystemMetrics(SM_CXSCREEN);
    const int sh   = GetSystemMetrics(SM_CYSCREEN);
    const int defW = kDefaultW;
    const int defH = kDefaultH;
    const int defX = (sw - defW) / 2;
    const int defY = (sh - defH) / 2;

    auto read = [&](const wchar_t* key, int def) -> int
    {
        return GetPrivateProfileIntW(L"Window", key, def, m_configPath.c_str());
    };

    x  = read(L"X",      defX);
    y  = read(L"Y",      defY);
    cx = read(L"Width",  defW);
    cy = read(L"Height", defH);

    // Guard against corrupt / stale config values
    if (cx < 200) cx = defW;
    if (cy < 150) cy = defH;
}

//=============================================================================
// WndProc  (static trampoline → HandleMessage)
//=============================================================================

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    App* pApp = nullptr;

    if (msg == WM_NCCREATE)
    {
        auto* pcs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        pApp = static_cast<App*>(pcs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(pApp));
        pApp->m_hwnd = hwnd;
    }
    else
    {
        pApp = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (pApp)
        return pApp->HandleMessage(msg, wParam, lParam);

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

//=============================================================================
// HandleMessage
//=============================================================================

LRESULT App::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            BeginPaint(m_hwnd, &ps);
            Render();
            EndPaint(m_hwnd, &ps);
        }
        return 0;

    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED && m_pRT)
        {
            m_pRT->Resize(D2D1::SizeU(LOWORD(lParam), HIWORD(lParam)));
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_ERASEBKGND:
        // Prevent the system from painting any background; Direct2D
        // fills the entire client area every frame.
        return 1;

    case WM_DISPLAYCHANGE:
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_DESTROY:
        SaveWindowLayout();
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);
    }
}
