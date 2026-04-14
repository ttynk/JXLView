#include "pch.h"
#include "App.h"
#include "SettingsDlg.h"
#include <commdlg.h>
#include <prsht.h>

namespace
{
    constexpr wchar_t kClassName[]   = L"JXLViewWnd";
    constexpr wchar_t kWindowTitle[] = L"JXLView";
    constexpr int     kDefaultW      = 1280;
    constexpr int     kDefaultH      = 720;

    // Menu command IDs -------------------------------------------------------
    constexpr UINT IDM_FILE_OPEN_FOLDER = 1001;
    constexpr UINT IDM_FILE_EXIT        = 1002;
    constexpr UINT IDM_FILE_SETTINGS    = 1003;  // Phase 8: 設定ダイアログ
    constexpr UINT IDM_SORT_NAME_ASC    = 1010;
    constexpr UINT IDM_SORT_NAME_DESC   = 1011;
    constexpr UINT IDM_SORT_DATE_ASC    = 1012;
    constexpr UINT IDM_SORT_DATE_DESC   = 1013;
    constexpr UINT IDM_VIEW_SINGLE      = 1020;
    constexpr UINT IDM_VIEW_VSCROLL     = 1021;
    // Scale mode for single-image view
    constexpr UINT IDM_VIEW_SINGLE_FIT_WINDOW        = 1022;
    constexpr UINT IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK = 1023;
    // Scale mode for vertical-scroll view
    constexpr UINT IDM_VIEW_VSCROLL_FIT_WIDTH        = 1024;
    constexpr UINT IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK = 1025;

    // Supported image extensions (lower case) --------------------------------
    constexpr const wchar_t* kSupportedExts[] =
        { L".jpg", L".jpeg", L".png", L".bmp", L".gif", L".webp", L".jxl" };

    // Custom WM_APP message: background indexing finished -------------------
    constexpr UINT WM_APP_INDEX_DONE    = WM_APP + 1;

    // Custom WM_APP message: prefetch decode completed (Phase 6) ------------
    constexpr UINT WM_APP_PREFETCH_DONE = WM_APP + 2;

    // Phase 7: Move / Copy command IDs (10 slots each) --------------------
    constexpr UINT IDM_MOVE_BASE = 1101;   // IDM_MOVE_BASE+0 .. IDM_MOVE_BASE+9
    constexpr UINT IDM_COPY_BASE = 1111;   // IDM_COPY_BASE+0 .. IDM_COPY_BASE+9

    // Phase 3: seekbar layout constants ------------------------------------
    constexpr int  kLabelW      = 90;    // width of the "N/Total" label (px)
    constexpr int  kTitleBtnW   = 46;    // title bar button width (px)
    constexpr UINT IDC_TRACKBAR = 2001;
    constexpr UINT IDC_LABEL    = 2002;

    // Subclass proc: make trackbar jump to clicked position on WM_LBUTTONDOWN
    LRESULT CALLBACK TrackBarSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
        UINT_PTR /*uIdSubclass*/, DWORD_PTR /*dwRefData*/)
    {
        if (msg == WM_NCHITTEST)
        {
            // マウスが親ウィンドウの下端リサイズ境界内にあれば HTTRANSPARENT を返し
            // 親の WM_NCHITTEST にヒット判定を委譲する（下端リサイズを有効化）
            HWND hwndParent = GetParent(hwnd);
            if (hwndParent)
            {
                POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                RECT wr = {};
                GetWindowRect(hwndParent, &wr);
                const UINT dpi = GetDpiForWindow(hwndParent);
                const int  bw  = std::max(4,
                    GetSystemMetricsForDpi(SM_CYSIZEFRAME,    dpi) +
                    GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi));
                if (pt.y >= wr.bottom - bw)
                    return HTTRANSPARENT;
            }
        }
        if (msg == WM_LBUTTONDOWN)
        {
            int mouseX = (short)LOWORD(lParam);

            // TBM_GETCHANNELRECT gives the exact area in which the thumb travels
            // (client coords of the trackbar).  rcClient.right is NOT the right
            // base because the channel has internal left/right margins.
            RECT rcChannel = {};
            SendMessageW(hwnd, TBM_GETCHANNELRECT, 0, reinterpret_cast<LPARAM>(&rcChannel));

            RECT rcThumb = {};
            SendMessageW(hwnd, TBM_GETTHUMBRECT, 0, reinterpret_cast<LPARAM>(&rcThumb));
            int thumbHalfW = (rcThumb.right - rcThumb.left) / 2;

            int rangeMin = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMIN, 0, 0));
            int rangeMax = static_cast<int>(SendMessageW(hwnd, TBM_GETRANGEMAX, 0, 0));
            int range    = rangeMax - rangeMin;

            // Thumb centre travels from (channelLeft + thumbHalfW)
            // to (channelRight - thumbHalfW)
            int trackStart = rcChannel.left  + thumbHalfW;
            int trackEnd   = rcChannel.right - thumbHalfW;
            int trackW     = trackEnd - trackStart;

            if (trackW > 0 && range > 0)
            {
                int newPos = rangeMin + static_cast<int>(
                    round(static_cast<double>(mouseX - trackStart) / trackW * range));
                newPos = std::max(rangeMin, std::min(rangeMax, newPos));
                SendMessageW(hwnd, TBM_SETPOS, TRUE, newPos);
                SendMessageW(GetParent(hwnd), WM_HSCROLL,
                    MAKEWPARAM(TB_THUMBPOSITION, newPos),
                    reinterpret_cast<LPARAM>(hwnd));
            }
            // Fall through to DefSubclassProc so the trackbar can start drag
        }
        return DefSubclassProc(hwnd, msg, wParam, lParam);
    }

    // =========================================================================
    // Phase 7.5: OLE Drag Source – IDropSource implementation
    // =========================================================================
    class DropSource final : public IDropSource
    {
    public:
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
        {
            if (riid == IID_IUnknown || riid == IID_IDropSource)
            {
                *ppv = static_cast<IDropSource*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef()  override { return InterlockedIncrement(&m_ref); }
        ULONG STDMETHODCALLTYPE Release() override
        {
            ULONG r = InterlockedDecrement(&m_ref);
            if (r == 0) delete this;
            return r;
        }
        HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL fEscape, DWORD grfKeyState) override
        {
            if (fEscape)                      return DRAGDROP_S_CANCEL;
            if (!(grfKeyState & MK_LBUTTON))  return DRAGDROP_S_DROP;
            return S_OK;
        }
        HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override
        {
            return DRAGDROP_S_USEDEFAULTCURSORS;
        }
    private:
        LONG m_ref = 1;
    };

    // =========================================================================
    // Phase 7.5: OLE Drag Source – CF_HDROP IDataObject implementation
    // =========================================================================
    class FileDropObject final : public IDataObject
    {
    public:
        // Takes ownership of hDropFiles (a CF_HDROP HGLOBAL)
        explicit FileDropObject(HGLOBAL hDropFiles) : m_hDropFiles(hDropFiles) {}
        ~FileDropObject()
        {
            if (m_hDropFiles) { GlobalFree(m_hDropFiles); m_hDropFiles = nullptr; }
        }

        // IUnknown
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override
        {
            if (riid == IID_IUnknown || riid == IID_IDataObject)
            {
                *ppv = static_cast<IDataObject*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        ULONG STDMETHODCALLTYPE AddRef()  override { return InterlockedIncrement(&m_ref); }
        ULONG STDMETHODCALLTYPE Release() override
        {
            ULONG r = InterlockedDecrement(&m_ref);
            if (r == 0) delete this;
            return r;
        }

        // IDataObject::GetData – CF_HDROP のみサポート
        HRESULT STDMETHODCALLTYPE GetData(FORMATETC* pFmt, STGMEDIUM* pMed) override
        {
            if (!pFmt || !pMed) return E_INVALIDARG;
            if (!(pFmt->cfFormat == CF_HDROP && (pFmt->tymed & TYMED_HGLOBAL)))
                return DV_E_FORMATETC;

            const SIZE_T sz    = GlobalSize(m_hDropFiles);
            HGLOBAL      hCopy = GlobalAlloc(GHND, sz);
            if (!hCopy) return E_OUTOFMEMORY;

            void* pSrc = GlobalLock(m_hDropFiles);
            void* pDst = GlobalLock(hCopy);
            if (!pSrc || !pDst)
            {
                if (pSrc) GlobalUnlock(m_hDropFiles);
                if (pDst) GlobalUnlock(hCopy);
                GlobalFree(hCopy);
                return E_UNEXPECTED;
            }
            memcpy(pDst, pSrc, sz);
            GlobalUnlock(m_hDropFiles);
            GlobalUnlock(hCopy);

            pMed->tymed          = TYMED_HGLOBAL;
            pMed->hGlobal        = hCopy;
            pMed->pUnkForRelease = nullptr;
            return S_OK;
        }

        HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* pFmt) override
        {
            if (pFmt && pFmt->cfFormat == CF_HDROP && (pFmt->tymed & TYMED_HGLOBAL))
                return S_OK;
            return DV_E_FORMATETC;
        }

        // 未使用の IDataObject メソッド
        HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*)               override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* pOut) override
        {
            if (pOut) pOut->ptd = nullptr;
            return E_NOTIMPL;
        }
        HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL)              override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**)             override { return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*)   override { return OLE_E_ADVISENOTSUPPORTED; }
        HRESULT STDMETHODCALLTYPE DUnadvise(DWORD)                                   override { return OLE_E_ADVISENOTSUPPORTED; }
        HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**)                       override { return OLE_E_ADVISENOTSUPPORTED; }

    private:
        LONG    m_ref        = 1;
        HGLOBAL m_hDropFiles = nullptr;
    };

    // CF_HDROP HGLOBAL を単一ファイルパスから構築するヘルパー
    HGLOBAL BuildDropFilesGlobal(const std::wstring& path)
    {
        // レイアウト: DROPFILES + パス文字列 + ダブルNUL終端
        const size_t cchPath   = path.size() + 1;  // L'\0' を含む
        const size_t totalSize = sizeof(DROPFILES) + (cchPath + 1) * sizeof(wchar_t);

        HGLOBAL hGlobal = GlobalAlloc(GHND, totalSize);
        if (!hGlobal) return nullptr;

        auto* pDrop = static_cast<DROPFILES*>(GlobalLock(hGlobal));
        if (!pDrop) { GlobalFree(hGlobal); return nullptr; }
        pDrop->pFiles      = sizeof(DROPFILES);
        pDrop->pt          = {};
        pDrop->fNC         = FALSE;
        pDrop->fWide       = TRUE;

        auto* pStr = reinterpret_cast<wchar_t*>(pDrop + 1);
        wmemcpy(pStr, path.c_str(), cchPath);  // パス + L'\0'
        pStr[cchPath] = L'\0';                 // ダブルNUL終端（2個目）

        GlobalUnlock(hGlobal);
        return hGlobal;
    }

} // anonymous namespace

//=============================================================================
// Construction / Destruction
//=============================================================================

App::App() = default;

App::~App()
{
    m_prefetch.Stop();   // stop background decode threads first
    StopIndexer();       // cancel background thread before releasing resources
    ClearSlots();        // Phase 5: release slot bitmaps
    m_cache.Clear();     // Phase 6: release cached D2D bitmaps
    DiscardDeviceResources();
    SafeRelease(m_pTitleBtnFormat);
    SafeRelease(m_pTitleFormat);
    SafeRelease(m_pTextFormat);
    SafeRelease(m_pDWrite);
    SafeRelease(m_pFactory);
    SafeRelease(m_pWIC);
    if (m_hAccel)
    {
        DestroyAcceleratorTable(m_hAccel);
        m_hAccel = nullptr;
    }
    if (m_hMenuBar)
    {
        DestroyMenu(m_hMenuBar);
        m_hMenuBar = nullptr;
    }
    OleUninitialize();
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

    //-- MaxPixels from config.ini [ImageLimit] ------------------------------
    {
        const int raw = GetPrivateProfileIntW(
            L"ImageLimit", L"MaxPixels", 150000000, m_configPath.c_str());
        m_maxPixels = (raw > 0) ? static_cast<UINT64>(raw) : 150'000'000ULL;
    }

    //-- Scroll gap and wheel scroll from config.ini -------------------------
    m_gapPx = GetPrivateProfileIntW(
        L"View", L"ScrollGapPx", 4, m_configPath.c_str());
    if (m_gapPx < 0) m_gapPx = 4;
    m_wheelScrollPx = GetPrivateProfileIntW(
        L"Navigation", L"WheelScrollPx", 200, m_configPath.c_str());
    if (m_wheelScrollPx < 1) m_wheelScrollPx = 200;

    //-- Phase 7: Move / Copy destination paths ------------------------------
    LoadFileOperationPaths();

    //-- Phase 8: Background color / checker --------------------------------
    {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(L"View", L"BackgroundType",
            L"solid", buf, _countof(buf), m_configPath.c_str());
        m_bgType = (_wcsicmp(buf, L"checker") == 0) ? 1 : 0;

        auto readHexView = [&](const wchar_t* key, DWORD def) -> DWORD
        {
            wchar_t b[16] = {};
            GetPrivateProfileStringW(L"View", key, L"", b, _countof(b),
                m_configPath.c_str());
            if (b[0] != L'\0')
            {
                const wchar_t* p =
                    (b[0]==L'0' && (b[1]==L'x'||b[1]==L'X')) ? b+2 : b;
                wchar_t* end = nullptr;
                const DWORD v = static_cast<DWORD>(wcstoul(p, &end, 16));
                if (end != p) return v;
            }
            return def;
        };
        m_bgColorRgb    = readHexView(L"BackgroundColor", 0x1A1A1A);
        m_checkerColorA = readHexView(L"CheckerColorA",   0x808080);
        m_checkerColorB = readHexView(L"CheckerColorB",   0x606060);
    }

    //-- Phase 8: ViewMode restore ------------------------------------------
    {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(L"View", L"ViewMode",
            L"single_image", buf, _countof(buf), m_configPath.c_str());
        m_viewMode = (_wcsicmp(buf, L"vertical_scroll") == 0)
            ? ViewMode::VerticalScroll : ViewMode::SingleImage;
    }

    //-- Phase 8: Key bindings ----------------------------------------------
    {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(L"Navigation", L"Key_Next",
            L"VK_RIGHT", buf, _countof(buf), m_configPath.c_str());
        m_keyNext = ParseVirtualKey(buf);
        if (m_keyNext == 0) m_keyNext = VK_RIGHT;

        GetPrivateProfileStringW(L"Navigation", L"Key_Prev",
            L"VK_LEFT", buf, _countof(buf), m_configPath.c_str());
        m_keyPrev = ParseVirtualKey(buf);
        if (m_keyPrev == 0) m_keyPrev = VK_LEFT;

        GetPrivateProfileStringW(L"Navigation", L"Key_ToggleView",
            L"V", buf, _countof(buf), m_configPath.c_str());
        m_keyToggleView = ParseVirtualKey(buf);
        if (m_keyToggleView == 0) m_keyToggleView = static_cast<UINT>('V');

        m_keyPageScrollPct = GetPrivateProfileIntW(
            L"Navigation", L"KeyPageScrollPct", 50, m_configPath.c_str());
        if (m_keyPageScrollPct < 1 || m_keyPageScrollPct > 100)
            m_keyPageScrollPct = 50;
    }

    //-- Phase 8: SubfolderDepth (cached member) ----------------------------
    m_subfolderDepth = GetPrivateProfileIntW(
        L"Folder", L"SubfolderDepth", 0, m_configPath.c_str());
    m_subfolderDepth = std::max(0, std::min(10, m_subfolderDepth));

    //-- Phase 8: Default sort ----------------------------------------------
    {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(L"Folder", L"DefaultSort",
            L"name_asc", buf, _countof(buf), m_configPath.c_str());
        if      (_wcsicmp(buf, L"name_desc") == 0) m_sortMode = SortMode::NameDesc;
        else if (_wcsicmp(buf, L"date_asc")  == 0) m_sortMode = SortMode::DateAsc;
        else if (_wcsicmp(buf, L"date_desc") == 0) m_sortMode = SortMode::DateDesc;
        else                                        m_sortMode = SortMode::NameAsc;
    }

    //-- Scale modes from config.ini [View] ----------------------------------
    {
        wchar_t buf[64] = {};
        GetPrivateProfileStringW(L"View", L"SingleScaleMode",
            L"fit_window", buf, _countof(buf), m_configPath.c_str());
        if (_wcsicmp(buf, L"fit_window_shrink") == 0)
            m_singleScaleMode = SingleScaleMode::FitWindowShrink;
        else
            m_singleScaleMode = SingleScaleMode::FitWindow;

        GetPrivateProfileStringW(L"View", L"VScrollScaleMode",
            L"fit_width_shrink", buf, _countof(buf), m_configPath.c_str());
        if (_wcsicmp(buf, L"fit_width") == 0)
            m_vScrollScaleMode = VScrollScaleMode::FitWidth;
        else
            m_vScrollScaleMode = VScrollScaleMode::FitWidthShrink;
    }

    //-- TitleBar / TrackBar settings from config.ini [TitleBar] ------------
    {
        m_titleBarH = GetPrivateProfileIntW(
            L"TitleBar", L"Height", 30, m_configPath.c_str());
        if (m_titleBarH < 16) m_titleBarH = 16;

        m_trackBarH = GetPrivateProfileIntW(
            L"TitleBar", L"TrackBarHeight", 30, m_configPath.c_str());
        if (m_trackBarH < 16) m_trackBarH = 16;

        m_topHotZoneH = GetPrivateProfileIntW(
            L"TitleBar", L"TopHotZoneH", 60, m_configPath.c_str());
        if (m_topHotZoneH < 1) m_topHotZoneH = 60;

        m_bottomHotZoneH = GetPrivateProfileIntW(
            L"TitleBar", L"BottomHotZoneH", 60, m_configPath.c_str());
        if (m_bottomHotZoneH < 1) m_bottomHotZoneH = 60;

        wchar_t fontBuf[LF_FACESIZE] = {};
        GetPrivateProfileStringW(L"TitleBar", L"Font",
            L"Segoe UI", fontBuf, LF_FACESIZE, m_configPath.c_str());
        m_titleFontName = fontBuf;

        const int rawFontSize = GetPrivateProfileIntW(
            L"TitleBar", L"FontSize", 12, m_configPath.c_str());
        m_titleFontSize = (rawFontSize >= 6 && rawFontSize <= 144)
                          ? static_cast<float>(rawFontSize) : 12.0f;

        m_titleFontBold      = GetPrivateProfileIntW(L"TitleBar", L"Bold",      0, m_configPath.c_str()) != 0;
        m_titleFontItalic    = GetPrivateProfileIntW(L"TitleBar", L"Italic",    0, m_configPath.c_str()) != 0;
        m_titleFontUnderline = GetPrivateProfileIntW(L"TitleBar", L"Underline", 0, m_configPath.c_str()) != 0;

        // Colors: 6-digit hex RGB without '0x' prefix (e.g. "1E1E2E")
        auto readRgb = [&](const wchar_t* key, DWORD def) -> DWORD
        {
            wchar_t buf[16] = {};
            GetPrivateProfileStringW(L"TitleBar", key, L"", buf, _countof(buf),
                m_configPath.c_str());
            if (buf[0] != L'\0')
            {
                wchar_t* end = nullptr;
                const DWORD v = static_cast<DWORD>(wcstoul(buf, &end, 16));
                if (end != buf) return v;
            }
            return def;
        };
        m_titleBgColorRgb   = readRgb(L"BgColor",   0x1E1E2E);
        m_titleTextColorRgb = readRgb(L"TextColor", 0xCCCCCC);
    }

    //-- COM + OLE (OleInitialize is required for DoDragDrop) ---------------
    HRESULT hr = OleInitialize(nullptr);
    if (FAILED(hr)) return false;

    //-- Common Controls (required for TrackBar / seekbar) ------------------
    {
        INITCOMMONCONTROLSEX icex = {};
        icex.dwSize = sizeof(icex);
        icex.dwICC  = ICC_WIN95_CLASSES;
        InitCommonControlsEx(&icex);
    }

    //-- Direct2D factory (device-independent) ------------------------------
    hr = InitD2D();
    if (FAILED(hr)) return false;

    //-- WIC factory --------------------------------------------------------
    hr = InitWIC();
    if (FAILED(hr)) return false;

    //-- Decoder factory (Phase 4) ------------------------------------------
    InitDecoders();

    //-- Parse command-line: a single image or folder path ------------------
    std::wstring cmdPath;
    if (lpCmdLine && lpCmdLine[0] != L'\0')
    {
        // PathUnquoteSpacesW removes surrounding double-quotes if present.
        wchar_t buf[32768] = {};
        wcsncpy_s(buf, lpCmdLine, _TRUNCATE);
        PathUnquoteSpacesW(buf);
        // Trim leading whitespace
        wchar_t* p = buf;
        while (*p == L' ' || *p == L'\t') ++p;
        if (*p) cmdPath = p;
    }

    //-- Win32 window -------------------------------------------------------
    if (!RegisterWindowClass()) return false;
    if (!CreateMainWindow())    return false;

    //-- Device-dependent resources (render target) -------------------------
    hr = CreateDeviceResources();
    if (FAILED(hr)) return false;

    //-- Phase 6: prefetch / cache config -----------------------------------
    {
        m_prefetchCount = GetPrivateProfileIntW(
            L"Prefetch", L"PrefetchCount", 5, m_configPath.c_str());
        if (m_prefetchCount < 0) m_prefetchCount = 5;

        int threadCount = GetPrivateProfileIntW(
            L"Prefetch", L"ThreadCount", 0, m_configPath.c_str());
        if (threadCount <= 0)
            threadCount = std::max(1,
                static_cast<int>(std::thread::hardware_concurrency()) / 2);

        int cacheMB = GetPrivateProfileIntW(
            L"Prefetch", L"CacheLimitMB", 512, m_configPath.c_str());
        if (cacheMB < 1) cacheMB = 512;
        m_cache.SetMaxBytes(static_cast<size_t>(cacheMB) * 1024 * 1024);

        m_prefetch.Start(threadCount, m_hwnd, WM_APP_PREFETCH_DONE,
                         &m_decoders, m_maxPixels);
    }

    //-- Accelerator table (Ctrl+O = Open Folder) ---------------------------
    {
        ACCEL accel[] = { { FVIRTKEY | FCONTROL, 'O', IDM_FILE_OPEN_FOLDER } };
        m_hAccel = CreateAcceleratorTableW(accel, 1);
    }

    //-- Open path supplied on the command line (if any) --------------------
    if (!cmdPath.empty())
        OpenPath(cmdPath);

    //-- Show the window (restore maximized state if saved) -----------------
    {
        const int savedMax = GetPrivateProfileIntW(
            L"Window", L"Maximized", 0, m_configPath.c_str());
        ShowWindow(m_hwnd, savedMax ? SW_SHOWMAXIMIZED : nCmdShow);
    }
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
        if (!m_hAccel || !TranslateAcceleratorW(m_hwnd, m_hAccel, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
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

    //-- Build menu bar -------------------------------------------------------
    HMENU hMenuBar = CreateMenu();
    HMENU hFile    = CreatePopupMenu();
    HMENU hView    = CreatePopupMenu();
    HMENU hSort    = CreatePopupMenu();

    AppendMenuW(hFile, MF_STRING,    IDM_FILE_OPEN_FOLDER,
                L"\u30d5\u30a9\u30eb\u30c0\u3092\u958b\u304f(&O)\tCtrl+O");
    AppendMenuW(hFile, MF_SEPARATOR, 0,                   nullptr);
    AppendMenuW(hFile, MF_STRING,    IDM_FILE_SETTINGS,
                L"\u8a2d\u5b9a(&E)...\tCtrl+,");
    AppendMenuW(hFile, MF_SEPARATOR, 0,                   nullptr);
    AppendMenuW(hFile, MF_STRING,    IDM_FILE_EXIT,
                L"\u7d42\u4e86(&X)");

    AppendMenuW(hSort, MF_STRING,    IDM_SORT_NAME_ASC,
                L"\u30d5\u30a1\u30a4\u30eb\u540d \u6607\u9806(&1)");
    AppendMenuW(hSort, MF_STRING,    IDM_SORT_NAME_DESC,
                L"\u30d5\u30a1\u30a4\u30eb\u540d \u964d\u9806(&2)");
    AppendMenuW(hSort, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hSort, MF_STRING,    IDM_SORT_DATE_ASC,
                L"\u4f5c\u6210\u65e5\u6642 \u6607\u9806(&3)");
    AppendMenuW(hSort, MF_STRING,    IDM_SORT_DATE_DESC,
                L"\u4f5c\u6210\u65e5\u6642 \u964d\u9806(&4)");

    AppendMenuW(hView, MF_STRING,    IDM_VIEW_SINGLE,
                L"1\u679a\u8868\u793a(&S)");
    AppendMenuW(hView, MF_STRING,    IDM_VIEW_VSCROLL,
                L"\u7e26\u30b9\u30af\u30ed\u30fc\u30eb(&V)");
    AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hView, MF_STRING,    IDM_VIEW_SINGLE_FIT_WINDOW,
                L"\u30a6\u30a3\u30f3\u30c9\u30a6\u306b\u5408\u308f\u305b\u308b(&W)");
    AppendMenuW(hView, MF_STRING,    IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK,
                L"\u30a6\u30a3\u30f3\u30c9\u30a6\u306b\u5408\u308f\u305b\u308b\uff08\u7e2e\u5c0f\u306e\u307f\uff09(&R)");
    AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hView, MF_STRING,    IDM_VIEW_VSCROLL_FIT_WIDTH,
                L"\u6a2a\u5e45\u306b\u5408\u308f\u305b\u308b(&F)");
    AppendMenuW(hView, MF_STRING,    IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK,
                L"\u6a2a\u5e45\u306b\u5408\u308f\u305b\u308b\uff08\u7e2e\u5c0f\u306e\u307f\uff09(&G)");

    AppendMenuW(hMenuBar, MF_POPUP,
                reinterpret_cast<UINT_PTR>(hFile),
                L"\u30d5\u30a1\u30a4\u30eb(&F)");
    AppendMenuW(hMenuBar, MF_POPUP,
                reinterpret_cast<UINT_PTR>(hView),
                L"\u8868\u793a(&V)");
    AppendMenuW(hMenuBar, MF_POPUP,
                reinterpret_cast<UINT_PTR>(hSort),
                L"\u30bd\u30fc\u30c8(&S)");

    // メニューバーは m_hMenuBar に保存し、初期状態では非表示にする
    m_hMenuBar = hMenuBar;

    m_hwnd = CreateWindowExW(
        0,
        kClassName,
        kWindowTitle,
        WS_POPUP | WS_THICKFRAME | WS_SYSMENU | WS_CLIPCHILDREN |
        WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
        x, y, cx, cy,
        nullptr, nullptr,   // メニューバーは初期非表示
        m_hInst,
        this);   // passed as lpCreateParams; retrieved in WM_NCCREATE

    if (!m_hwnd)
    {
        DestroyMenu(hMenuBar);   // also destroys child menus
        return false;
    }

    DragAcceptFiles(m_hwnd, TRUE);

    // DWM: 影・角丸を維持しつつ NC 領域を除去 (WM_NCCALCSIZE と連携)
    {
        MARGINS margins = { 0, 0, 0, 1 };
        DwmExtendFrameIntoClientArea(m_hwnd, &margins);
    }

    // WS_CAPTION 追加後に起動直後のシステム描画タイトルバーが表示されないよう
    // WM_NCCALCSIZE を即座に再実行させて NC 領域を除去する
    SetWindowPos(m_hwnd, nullptr, 0, 0, 0, 0,
        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);

    UpdateSortMenu();
    UpdateViewMenu();

    //-- Phase 3: seekbar (TrackBar) and position label at bottom ----------
    //   オーバーレイ配置: WS_VISIBLE なし（マウスオーバーで表示）
    {
        RECT rcClient = {};
        GetClientRect(m_hwnd, &rcClient);
        const int fullW = rcClient.right;
        const int fullH = rcClient.bottom;
        const int barY  = fullH > m_trackBarH ? fullH - m_trackBarH : 0;

        m_hwndTrackBar = CreateWindowExW(
            0, TRACKBAR_CLASSW, nullptr,
            WS_CHILD | TBS_HORZ | TBS_NOTICKS | TBS_TOOLTIPS,   // WS_VISIBLE なし
            0, barY, fullW - kLabelW, m_trackBarH,
            m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_TRACKBAR)), m_hInst, nullptr);

        // Subclass the trackbar so that clicking the channel jumps to exact position
        if (m_hwndTrackBar)
            SetWindowSubclass(m_hwndTrackBar, TrackBarSubclassProc, 0, 0);

        m_hwndLabel = CreateWindowExW(
            0, L"STATIC", L"0/0",
            WS_CHILD | SS_CENTER | SS_CENTERIMAGE,               // WS_VISIBLE なし
            fullW - kLabelW, barY, kLabelW, m_trackBarH,
            m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(IDC_LABEL)), m_hInst, nullptr);
    }

    return true;
}

//=============================================================================
// InitD2D
//=============================================================================

HRESULT App::InitD2D()
{
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &m_pFactory);
    if (FAILED(hr)) return hr;

    hr = DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(&m_pDWrite));
    if (FAILED(hr)) return hr;

    // エラーメッセージ表示用テキストフォーマット
    hr = m_pDWrite->CreateTextFormat(
        L"Segoe UI", nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        20.0f,
        L"ja-JP",
        &m_pTextFormat);
    if (SUCCEEDED(hr))
    {
        m_pTextFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        m_pTextFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    // タイトルバー用テキストフォーマット (左揃え・垂直中央)
    {
        const wchar_t* const titleFont =
            m_titleFontName.empty() ? L"Segoe UI" : m_titleFontName.c_str();
        const DWRITE_FONT_WEIGHT titleWeight =
            m_titleFontBold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        const DWRITE_FONT_STYLE titleStyle =
            m_titleFontItalic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
        if (SUCCEEDED(hr))
            hr = m_pDWrite->CreateTextFormat(
                titleFont, nullptr,
                titleWeight,
                titleStyle,
                DWRITE_FONT_STRETCH_NORMAL,
                m_titleFontSize, L"ja-JP",
                &m_pTitleFormat);
        if (SUCCEEDED(hr))
        {
            m_pTitleFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            m_pTitleFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }

        // タイトルバーボタン用テキストフォーマット (中央揃え、スタイルなし固定)
        if (SUCCEEDED(hr))
            hr = m_pDWrite->CreateTextFormat(
                titleFont, nullptr,
                DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL,
                m_titleFontSize, L"ja-JP",
                &m_pTitleBtnFormat);
        if (SUCCEEDED(hr))
        {
            m_pTitleBtnFormat->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            m_pTitleBtnFormat->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        }
    }

    return hr;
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
// InitDecoders  –  デコーダを優先順に登録 (Phase 4)
//=============================================================================
void App::InitDecoders()
{
    // 専用デコーダを先に登録することで WicImageDecoder より優先させる
    m_decoders.Register(std::make_unique<WebpImageDecoder>());
    m_decoders.Register(std::make_unique<JxlImageDecoder>());
    m_decoders.Register(std::make_unique<WicImageDecoder>());
}

//=============================================================================
// CreateDeviceResources  – idempotent; also used for device-loss recovery
//=============================================================================

HRESULT App::CreateDeviceResources()
{
    if (m_pRT) return S_OK;  // already created

    const D2D1_SIZE_U sz = GetImageAreaSize();

    HRESULT hr = m_pFactory->CreateHwndRenderTarget(
        D2D1::RenderTargetProperties(),
        D2D1::HwndRenderTargetProperties(
            m_hwnd,
            sz),
        &m_pRT);

    // After device-loss recovery: reload the bitmap we had before
    if (SUCCEEDED(hr) && m_pBitmap == nullptr && !m_imagePath.empty())
        (void)LoadImageBitmap(m_imagePath);  // errors shown as placeholder

    // Title bar brushes (non-fatal; just skip rendering if creation fails)
    if (SUCCEEDED(hr))
    {
        (void)m_pRT->CreateSolidColorBrush(D2D1::ColorF(m_titleBgColorRgb),    &m_pTitleBgBrush);
        (void)m_pRT->CreateSolidColorBrush(D2D1::ColorF(m_titleTextColorRgb),  &m_pTitleTextBrush);
        (void)m_pRT->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White),  &m_pTitleSymBrush);
        (void)m_pRT->CreateSolidColorBrush(D2D1::ColorF(0x3A3A3A),             &m_pTitleHovNormalBrush);
        (void)m_pRT->CreateSolidColorBrush(D2D1::ColorF(0xC42B1C),             &m_pTitleHovCloseBrush);
    }

    // Phase 8: checker brush (non-fatal)
    if (SUCCEEDED(hr))
        (void)CreateCheckerBrush();

    return hr;
}

//=============================================================================
// DiscardDeviceResources
//=============================================================================

void App::DiscardDeviceResources()
{
    SafeRelease(m_pBitmap);
    m_cache.Clear();   // Phase 6: D2D bitmaps are device-dependent
    // Phase 5: release device-dependent slot bitmaps (keep size info)
    for (auto& s : m_slots)
    {
        SafeRelease(s.pBitmap);
        s.decodeFailed = false;  // allow retry after device recreation
    }
    SafeRelease(m_pTitleBgBrush);
    SafeRelease(m_pTitleTextBrush);
    SafeRelease(m_pTitleSymBrush);
    SafeRelease(m_pTitleHovNormalBrush);
    SafeRelease(m_pTitleHovCloseBrush);
    SafeRelease(m_pCheckerBrush);   // Phase 8
    SafeRelease(m_pRT);
}

//=============================================================================
// CreateCheckerBrush  – Phase 8: 16×16 チェッカーパターンの BitmapBrush を生成
//=============================================================================

HRESULT App::CreateCheckerBrush()
{
    if (!m_pRT) return E_FAIL;
    SafeRelease(m_pCheckerBrush);

    // 16×16 の互換 RT に 2 色の 8×8 正方形を 4 つ描画
    ID2D1BitmapRenderTarget* pTileRT = nullptr;
    HRESULT hr = m_pRT->CreateCompatibleRenderTarget(
        D2D1::SizeF(16.0f, 16.0f),
        D2D1::SizeU(16, 16),
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        D2D1_COMPATIBLE_RENDER_TARGET_OPTIONS_NONE,
        &pTileRT);
    if (FAILED(hr)) return hr;

    ID2D1SolidColorBrush* pBrA = nullptr;
    ID2D1SolidColorBrush* pBrB = nullptr;
    hr = pTileRT->CreateSolidColorBrush(D2D1::ColorF(m_checkerColorA), &pBrA);
    if (SUCCEEDED(hr))
        hr = pTileRT->CreateSolidColorBrush(D2D1::ColorF(m_checkerColorB), &pBrB);

    if (SUCCEEDED(hr))
    {
        pTileRT->BeginDraw();
        pTileRT->FillRectangle(D2D1::RectF( 0.f,  0.f, 8.f, 8.f), pBrA); // 左上
        pTileRT->FillRectangle(D2D1::RectF( 8.f,  8.f,16.f,16.f), pBrA); // 右下
        pTileRT->FillRectangle(D2D1::RectF( 8.f,  0.f,16.f, 8.f), pBrB); // 右上
        pTileRT->FillRectangle(D2D1::RectF( 0.f,  8.f, 8.f,16.f), pBrB); // 左下
        hr = pTileRT->EndDraw();
    }
    SafeRelease(pBrA);
    SafeRelease(pBrB);

    if (SUCCEEDED(hr))
    {
        ID2D1Bitmap* pTileBmp = nullptr;
        hr = pTileRT->GetBitmap(&pTileBmp);
        if (SUCCEEDED(hr))
        {
            D2D1_BITMAP_BRUSH_PROPERTIES bbp;
            bbp.extendModeX = D2D1_EXTEND_MODE_WRAP;
            bbp.extendModeY = D2D1_EXTEND_MODE_WRAP;
            bbp.interpolationMode = D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR;
            hr = m_pRT->CreateBitmapBrush(pTileBmp, bbp, &m_pCheckerBrush);
            SafeRelease(pTileBmp);
        }
    }
    SafeRelease(pTileRT);
    return hr;
}

//=============================================================================
// ParseVirtualKey / FormatVirtualKey  – Phase 8 (App:: 静的版; SettingsDlg の関数に委譲)
//=============================================================================

UINT App::ParseVirtualKey(const wchar_t* name)
{
    return ::ParseVirtualKey(name);
}

std::wstring App::FormatVirtualKey(UINT vk)
{
    return ::FormatVirtualKey(vk);
}

HotKey App::ParseHotKey(const wchar_t* text)
{
    return ::ParseHotKey(text);
}

//=============================================================================
// ShowSettingsDialog  – Phase 8: 設定プロパティシートを開いて変更を適用
//=============================================================================

void App::ShowSettingsDialog()
{
    SettingsData data;
    // 現在の設定をコピー
    data.viewMode          = m_viewMode;
    data.singleScaleMode   = m_singleScaleMode;
    data.vScrollScaleMode  = m_vScrollScaleMode;
    data.bgType            = m_bgType;
    data.bgColorRgb        = m_bgColorRgb;
    data.checkerColorA     = m_checkerColorA;
    data.checkerColorB     = m_checkerColorB;
    data.gapPx             = m_gapPx;
    data.wheelScrollPx     = m_wheelScrollPx;
    data.keyPageScrollPct  = m_keyPageScrollPct;
    data.keyNext           = m_keyNext;
    data.keyPrev           = m_keyPrev;
    data.keyToggleView     = m_keyToggleView;
    data.prefetchCount     = m_prefetchCount;
    data.threadCount       = m_threadCount;
    data.cacheLimitMB      = m_cacheLimitMB;
    data.subfolderDepth    = m_subfolderDepth;
    data.defaultSort       = m_sortMode;
    for (int i = 0; i < 10; ++i)
    {
        data.copyHotKeys[i] = m_copyHotKeys[i];
        data.moveHotKeys[i] = m_moveHotKeys[i];
        data.copyPaths[i]   = m_copyPaths[i];
        data.movePaths[i]   = m_movePaths[i];
    }

    if (!ShowSettingsPropertySheet(m_hwnd, m_hInst, data))
        return;   // キャンセル

    // 背景変更 → デバイスリソース再構築が必要
    const bool bgChanged = (data.bgType       != m_bgType       ||
                            data.bgColorRgb   != m_bgColorRgb   ||
                            data.checkerColorA!= m_checkerColorA||
                            data.checkerColorB!= m_checkerColorB);
    const bool viewModeChanged = (data.viewMode != m_viewMode);

    // メンバーに反映
    m_viewMode         = data.viewMode;
    m_singleScaleMode  = data.singleScaleMode;
    m_vScrollScaleMode = data.vScrollScaleMode;
    m_bgType           = data.bgType;
    m_bgColorRgb       = data.bgColorRgb;
    m_checkerColorA    = data.checkerColorA;
    m_checkerColorB    = data.checkerColorB;
    m_gapPx            = data.gapPx;
    m_wheelScrollPx    = data.wheelScrollPx;
    m_keyPageScrollPct = data.keyPageScrollPct;
    m_keyNext          = data.keyNext;
    m_keyPrev          = data.keyPrev;
    m_keyToggleView    = data.keyToggleView;
    m_prefetchCount    = data.prefetchCount;
    m_threadCount      = data.threadCount;
    m_cacheLimitMB     = data.cacheLimitMB;
    m_subfolderDepth   = data.subfolderDepth;
    m_sortMode         = data.defaultSort;
    for (int i = 0; i < 10; ++i)
    {
        m_copyHotKeys[i] = data.copyHotKeys[i];
        m_moveHotKeys[i] = data.moveHotKeys[i];
    }

    if (bgChanged)
    {
        // チェッカーブラシのみ再生成（シングルスレッドなので安全）
        (void)CreateCheckerBrush();
    }

    if (viewModeChanged)
        SwitchViewMode(m_viewMode);

    WriteAllSettings();
    UpdateSortMenu();
    UpdateViewMenu();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//=============================================================================
// LoadImageBitmap  – WIC path → ID2D1Bitmap
//=============================================================================

HRESULT App::LoadImageBitmap(const std::wstring& path)
{
    if (!m_pRT) return E_FAIL;

    SafeRelease(m_pBitmap);
    m_errorMessage.clear();

    // Phase 6: キャッシュヒットチェック
    m_pBitmap = m_cache.Get(path);
    if (m_pBitmap)
        return S_OK;

    // Phase 4: デコーダファクトリ経由でデコード
    IImageDecoder* pDecoder = m_decoders.FindDecoder(path);
    if (!pDecoder)
    {
        m_errorMessage = L"未対応のファイル形式です";
        return E_NOTIMPL;
    }

    IWICBitmapSource* pSource = nullptr;
    HRESULT hr = pDecoder->Decode(path, m_pWIC, m_maxPixels, &pSource);

    if (hr == E_IMAGE_TOO_LARGE)
    {
        m_errorMessage = L"画像サイズが上限 (MaxPixels) を超えています";
        return hr;
    }
    if (FAILED(hr))
    {
        m_errorMessage = L"画像を読み込めませんでした";
        return hr;
    }

    hr = m_pRT->CreateBitmapFromWicBitmap(pSource, nullptr, &m_pBitmap);
    SafeRelease(pSource);

    if (FAILED(hr))
        m_errorMessage = L"ビットマップの生成に失敗しました";

    // Phase 6: キャッシュに格納
    if (m_pBitmap)
        m_cache.Put(path, m_pBitmap);

    return hr;
}

//=============================================================================
// Render  (dispatches to mode-specific renderer)
//=============================================================================

void App::Render()
{
    if (m_viewMode == ViewMode::VerticalScroll)
        RenderVerticalScroll();
    else
        RenderSingleImage();
}

//=============================================================================
// RenderSingleImage  – original single-image rendering (Phase 1)
//=============================================================================

void App::RenderSingleImage()
{
    if (FAILED(CreateDeviceResources())) return;

    m_pRT->BeginDraw();
    // Phase 8: 動的背景
    if (m_bgType == 1 && m_pCheckerBrush)
    {
        const D2D1_SIZE_F sz = m_pRT->GetSize();
        m_pRT->Clear(D2D1::ColorF(m_checkerColorB));
        m_pRT->FillRectangle(D2D1::RectF(0.f, 0.f, sz.width, sz.height), m_pCheckerBrush);
    }
    else
    {
        m_pRT->Clear(D2D1::ColorF(m_bgColorRgb));
    }

    if (m_pBitmap)
    {
        const D2D1_SIZE_F rtSize = m_pRT->GetSize();
        const D2D1_SIZE_U bmpPx  = m_pBitmap->GetPixelSize();

        const float imgW  = static_cast<float>(bmpPx.width);
        const float imgH  = static_cast<float>(bmpPx.height);
        const float clipW = rtSize.width;
        const float clipH = rtSize.height;

        float scale;
        switch (m_singleScaleMode)
        {
        case SingleScaleMode::FitWindow:
            scale = std::min(clipW / imgW, clipH / imgH);
            break;
        case SingleScaleMode::FitWindowShrink:
        default:
            scale = std::min(1.0f, std::min(clipW / imgW, clipH / imgH));
            break;
        }
        const float drawW = imgW * scale;
        const float drawH = imgH * scale;

        const float x = floorf((clipW - drawW) * 0.5f);
        const float y = floorf((clipH - drawH) * 0.5f);

        m_pRT->DrawBitmap(
            m_pBitmap,
            D2D1::RectF(x, y, x + drawW, y + drawH),
            1.0f,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    else if (!m_errorMessage.empty() && m_pDWrite && m_pTextFormat)
    {
        const D2D1_SIZE_F rtSize = m_pRT->GetSize();
        ID2D1SolidColorBrush* pBrush = nullptr;
        if (SUCCEEDED(m_pRT->CreateSolidColorBrush(
                D2D1::ColorF(0.90f, 0.35f, 0.35f), &pBrush)))
        {
            m_pRT->DrawTextW(
                m_errorMessage.c_str(),
                static_cast<UINT32>(m_errorMessage.size()),
                m_pTextFormat,
                D2D1::RectF(20.0f, 20.0f, rtSize.width - 20.0f, rtSize.height - 20.0f),
                pBrush);
            SafeRelease(pBrush);
        }
    }
    else
    {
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

    RenderTitleBar();   // タイトルバーオーバーレイ描画
    const HRESULT hr = m_pRT->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET)
    {
        DiscardDeviceResources();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

//=============================================================================
// RenderVerticalScroll  – Phase 5 仮想化縦スクロール描画
//=============================================================================

void App::RenderVerticalScroll()
{
    if (FAILED(CreateDeviceResources())) return;

    m_pRT->BeginDraw();
    // Phase 8: 動的背景
    if (m_bgType == 1 && m_pCheckerBrush)
    {
        const D2D1_SIZE_F sz = m_pRT->GetSize();
        m_pRT->Clear(D2D1::ColorF(m_checkerColorB));
        m_pRT->FillRectangle(D2D1::RectF(0.f, 0.f, sz.width, sz.height), m_pCheckerBrush);
    }
    else
    {
        m_pRT->Clear(D2D1::ColorF(m_bgColorRgb));
    }

    if (!m_files.empty() && !m_slots.empty())
    {
        const D2D1_SIZE_F rtSize = m_pRT->GetSize();
        const double viewH = static_cast<double>(rtSize.height);

        // --- find visible image range & compute Y of first visible --------
        double y = 0.0;
        int firstVisible = -1;
        int lastVisible  = -1;
        double firstVisibleY = 0.0;

        for (int i = 0; i < static_cast<int>(m_slots.size()); ++i)
        {
            const float h = GetSlotDisplayHeight(i);
            const double top    = y;
            const double bottom = y + h;

            if (bottom > m_scrollY && firstVisible == -1)
            {
                firstVisible  = i;
                firstVisibleY = top;
            }
            if (top < m_scrollY + viewH)
                lastVisible = i;
            else if (firstVisible >= 0)
                break;   // past visible area

            y += h + m_gapPx;
        }

        if (firstVisible < 0) { firstVisible = 0; lastVisible = 0; firstVisibleY = 0.0; }
        if (lastVisible < firstVisible) lastVisible = firstVisible;

        // --- load visible bitmaps (with small buffer), release far-away ---
        const int kBuffer = 2;
        const int loadFirst = std::max(0, firstVisible - kBuffer);
        const int loadLast  = std::min(static_cast<int>(m_slots.size()) - 1,
                                       lastVisible + kBuffer);

        for (int i = loadFirst; i <= loadLast; ++i)
            EnsureBitmapLoaded(i);
        ReleaseOffscreenBitmaps(loadFirst, loadLast);

        // --- draw visible images -----------------------------------------
        y = firstVisibleY;
        for (int i = firstVisible; i <= lastVisible; ++i)
        {
            const float h = GetSlotDisplayHeight(i);
            const float w = GetSlotDisplayWidth(i);
            const float drawY = static_cast<float>(y - m_scrollY);

            if (m_slots[i].pBitmap)
            {
                m_pRT->DrawBitmap(
                    m_slots[i].pBitmap,
                    D2D1::RectF(0.0f, drawY, w, drawY + h),
                    1.0f,
                    D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            }
            else if (m_slots[i].decodeFailed)
            {
                ID2D1SolidColorBrush* pBrush = nullptr;
                if (SUCCEEDED(m_pRT->CreateSolidColorBrush(
                        D2D1::ColorF(0.4f, 0.15f, 0.15f), &pBrush)))
                {
                    m_pRT->FillRectangle(
                        D2D1::RectF(0.0f, drawY, w, drawY + h), pBrush);
                    SafeRelease(pBrush);
                }
            }

            // Focus highlight (blue border on current image)
            if (i == m_currentIndex)
            {
                ID2D1SolidColorBrush* pBrush = nullptr;
                if (SUCCEEDED(m_pRT->CreateSolidColorBrush(
                        D2D1::ColorF(0.3f, 0.6f, 1.0f, 0.8f), &pBrush)))
                {
                    m_pRT->DrawRectangle(
                        D2D1::RectF(0.0f, drawY, w, drawY + h),
                        pBrush, 3.0f);
                    SafeRelease(pBrush);
                }
            }

            y += h + m_gapPx;
        }
    }
    else
    {
        // No images: placeholder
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

    RenderTitleBar();   // タイトルバーオーバーレイ描画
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
    // With a file list: "filename (N/Total) - JXLView"
    if (!m_files.empty() && m_currentIndex >= 0)
    {
        const wchar_t* name =
            PathFindFileNameW(m_files[m_currentIndex].path.c_str());
        wchar_t idx[32];
        swprintf_s(idx, L" (%d/%d)", m_currentIndex + 1, (int)m_files.size());
        std::wstring t = name;
        t += idx;
        t += L" - ";
        t += kWindowTitle;
        SetWindowTextW(m_hwnd, t.c_str());
        return;
    }

    // Fallback (no list, or single-image mode)
    if (!m_imagePath.empty())
    {
        const wchar_t* name = PathFindFileNameW(m_imagePath.c_str());
        std::wstring t = name;
        t += L" - ";
        t += kWindowTitle;
        SetWindowTextW(m_hwnd, t.c_str());
        return;
    }

    SetWindowTextW(m_hwnd, kWindowTitle);
}

//=============================================================================
// SetTopUIVisible  –  タイトルバーの表示/非表示 (D2D オーバーレイ描画)
//=============================================================================

void App::SetTopUIVisible(bool visible)
{
    if (m_topUIVisible == visible) return;
    m_topUIVisible = visible;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//=============================================================================
// SetBottomUIVisible  –  シークバーの表示/非表示
//=============================================================================

void App::SetBottomUIVisible(bool visible)
{
    if (m_bottomUIVisible == visible) return;
    m_bottomUIVisible = visible;
    if (m_hwndTrackBar) ShowWindow(m_hwndTrackBar, visible ? SW_SHOW : SW_HIDE);
    if (m_hwndLabel)    ShowWindow(m_hwndLabel,    visible ? SW_SHOW : SW_HIDE);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//=============================================================================
// StartMouseTracking  –  WM_MOUSELEAVE 通知を一度だけ要求する
//=============================================================================

void App::StartMouseTracking()
{
    if (!m_mouseTracking)
    {
        TRACKMOUSEEVENT tme = {};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_LEAVE;
        tme.hwndTrack = m_hwnd;
        if (TrackMouseEvent(&tme))
            m_mouseTracking = true;
    }
}

//=============================================================================
// StartNcMouseTracking  –  WM_NCMOUSELEAVE 通知を一度だけ要求する
//=============================================================================

void App::StartNcMouseTracking()
{
    if (!m_ncMouseTracking)
    {
        TRACKMOUSEEVENT tme = {};
        tme.cbSize    = sizeof(tme);
        tme.dwFlags   = TME_NONCLIENT | TME_LEAVE;
        tme.hwndTrack = m_hwnd;
        if (TrackMouseEvent(&tme))
            m_ncMouseTracking = true;
    }
}

//=============================================================================
// RenderTitleBar  –  D2D \u3067\u30ab\u30b9\u30bf\u30e0\u30bf\u30a4\u30c8\u30eb\u30d0\u30fc\u3092\u63cf\u753b (\u30aa\u30fc\u30d0\u30fc\u30ec\u30a4)
//=============================================================================

void App::RenderTitleBar()
{
    if (!m_topUIVisible || !m_pRT || !m_pTitleFormat || !m_pTitleBtnFormat) return;
    if (!m_pTitleBgBrush || !m_pTitleTextBrush || !m_pTitleSymBrush) return;

    const D2D1_SIZE_F sz = m_pRT->GetSize();
    const float w  = sz.width;
    const float bh = static_cast<float>(m_titleBarH);
    const float bw = static_cast<float>(kTitleBtnW);

    // \u80cc\u666f\u77e9\u5f62
    {
        m_pRT->FillRectangle(D2D1::RectF(0, 0, w, bh), m_pTitleBgBrush);
    }

    // \u30bf\u30a4\u30c8\u30eb\u30c6\u30ad\u30b9\u30c8
    {
        wchar_t title[512] = {};
        GetWindowTextW(m_hwnd, title, _countof(title));
        const UINT32 len = static_cast<UINT32>(wcslen(title));
        const float textW = w - bw * 3.0f - 8.0f;
        if (m_titleFontUnderline && m_pDWrite && len > 0 && textW > 0)
        {
            IDWriteTextLayout* pLayout = nullptr;
            if (SUCCEEDED(m_pDWrite->CreateTextLayout(
                    title, len, m_pTitleFormat, textW, bh, &pLayout)))
            {
                const DWRITE_TEXT_RANGE all = { 0, len };
                pLayout->SetUnderline(TRUE, all);
                m_pRT->DrawTextLayout(D2D1::Point2F(8.0f, 0), pLayout, m_pTitleTextBrush);
                SafeRelease(pLayout);
            }
        }
        else
        {
            m_pRT->DrawTextW(title, len, m_pTitleFormat,
                D2D1::RectF(8.0f, 0, w - bw * 3.0f, bh), m_pTitleTextBrush);
        }
    }

    // \u30a6\u30a3\u30f3\u30c9\u30a6\u30dc\u30bf\u30f3: [_] [\u25a1/\u274f] [\u00d7]
    struct BtnDef { float x; int id; const wchar_t* sym; };
    const BtnDef btns[] = {
        { w - bw * 3, 1, L"\u2014" },                                    // \u6700\u5c0f\u5316
        { w - bw * 2, 2, IsZoomed(m_hwnd) ? L"\u274f" : L"\u25a1" },    // \u6700\u5927\u5316/\u5fa9\u5143
        { w - bw,     3, L"\u00d7" },                                    // \u9589\u3058\u308b
    };

    for (const auto& btn : btns)
    {
        if (m_hoveredTitleBtn == btn.id)
        {
            ID2D1SolidColorBrush* pHov =
                (btn.id == 3) ? m_pTitleHovCloseBrush : m_pTitleHovNormalBrush;
            if (pHov)
                m_pRT->FillRectangle(D2D1::RectF(btn.x, 0, btn.x + bw, bh), pHov);
        }
        m_pRT->DrawTextW(btn.sym, static_cast<UINT32>(wcslen(btn.sym)),
            m_pTitleBtnFormat,
            D2D1::RectF(btn.x, 0, btn.x + bw, bh), m_pTitleSymBrush);
    }
}

//=============================================================================
// SaveWindowLayout  \u2192  config.ini  [Window]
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

    // Maximized state (Phase 8)
    WritePrivateProfileStringW(L"Window", L"Maximized",
        (wp.showCmd == SW_SHOWMAXIMIZED) ? L"1" : L"0",
        m_configPath.c_str());

    // Phase 8: call WriteAllSettings to persist all dynamic settings
    WriteAllSettings();
}

//=============================================================================
// WriteAllSettings  –  Phase 8: writes all runtime-changeable settings
//=============================================================================

void App::WriteAllSettings() const
{
    if (m_configPath.empty()) return;
    const wchar_t* ini = m_configPath.c_str();

    // ── [View] ─────────────────────────────────────────────────────────
    WritePrivateProfileStringW(L"View", L"SingleScaleMode",
        (m_singleScaleMode == SingleScaleMode::FitWindowShrink)
            ? L"fit_window_shrink" : L"fit_window", ini);
    WritePrivateProfileStringW(L"View", L"VScrollScaleMode",
        (m_vScrollScaleMode == VScrollScaleMode::FitWidth)
            ? L"fit_width" : L"fit_width_shrink", ini);
    WritePrivateProfileStringW(L"View", L"ViewMode",
        (m_viewMode == ViewMode::VerticalScroll)
            ? L"vertical_scroll" : L"single_image", ini);
    WritePrivateProfileStringW(L"View", L"BackgroundType",
        (m_bgType == 1) ? L"checker" : L"solid", ini);

    auto writeHex = [&](const wchar_t* sec, const wchar_t* key, DWORD rgb)
    {
        wchar_t buf[16];
        swprintf_s(buf, L"%06lX", rgb);
        WritePrivateProfileStringW(sec, key, buf, ini);
    };
    writeHex(L"View", L"BackgroundColor", m_bgColorRgb);
    writeHex(L"View", L"CheckerColorA",   m_checkerColorA);
    writeHex(L"View", L"CheckerColorB",   m_checkerColorB);

    {
        wchar_t buf[12];
        swprintf_s(buf, L"%d", m_gapPx);
        WritePrivateProfileStringW(L"View", L"ScrollGapPx", buf, ini);
    }

    // ── [Navigation] ───────────────────────────────────────────────────
    {
        wchar_t buf[12];
        swprintf_s(buf, L"%d", m_wheelScrollPx);
        WritePrivateProfileStringW(L"Navigation", L"WheelScrollPx", buf, ini);
        swprintf_s(buf, L"%d", m_keyPageScrollPct);
        WritePrivateProfileStringW(L"Navigation", L"KeyPageScrollPct", buf, ini);
    }
    WritePrivateProfileStringW(L"Navigation", L"Key_Next",
        FormatVirtualKey(m_keyNext).c_str(), ini);
    WritePrivateProfileStringW(L"Navigation", L"Key_Prev",
        FormatVirtualKey(m_keyPrev).c_str(), ini);
    WritePrivateProfileStringW(L"Navigation", L"Key_ToggleView",
        FormatVirtualKey(m_keyToggleView).c_str(), ini);

    // ── [Copy] / [Move] ホットキー (per-slot)
    for (int i = 0; i < 10; ++i)
    {
        wchar_t hotKey[16];
        swprintf_s(hotKey, _countof(hotKey), L"Key%d", i + 1);
        const std::wstring copyHk = ::FormatHotKey(m_copyHotKeys[i]);
        const std::wstring moveHk = ::FormatHotKey(m_moveHotKeys[i]);
        WritePrivateProfileStringW(L"Copy",
            hotKey, copyHk.empty() ? L"" : copyHk.c_str(), ini);
        WritePrivateProfileStringW(L"Move",
            hotKey, moveHk.empty() ? L"" : moveHk.c_str(), ini);
    }

    // ── [Prefetch] ─────────────────────────────────────────────────────
    {
        wchar_t buf[12];
        swprintf_s(buf, L"%d", m_prefetchCount);
        WritePrivateProfileStringW(L"Prefetch", L"PrefetchCount", buf, ini);
    }

    // ── [Folder] ───────────────────────────────────────────────────────
    {
        wchar_t buf[12];
        swprintf_s(buf, L"%d", m_subfolderDepth);
        WritePrivateProfileStringW(L"Folder", L"SubfolderDepth", buf, ini);
    }
    {
        const wchar_t* sortStr = L"name_asc";
        switch (m_sortMode)
        {
        case SortMode::NameDesc: sortStr = L"name_desc"; break;
        case SortMode::DateAsc:  sortStr = L"date_asc";  break;
        case SortMode::DateDesc: sortStr = L"date_desc"; break;
        default: break;
        }
        WritePrivateProfileStringW(L"Folder", L"DefaultSort", sortStr, ini);
    }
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
            const UINT fullW = LOWORD(lParam);
            const UINT fullH = HIWORD(lParam);
            const UINT rtH   = fullH > 0 ? fullH : 1u;  // オーバーレイ: RT は全高さ
            m_pRT->Resize(D2D1::SizeU(fullW, rtH));
            // シークバーは下端にオーバーレイ配置
            const int barY = static_cast<int>(fullH) > m_trackBarH
                             ? static_cast<int>(fullH) - m_trackBarH : 0;
            if (m_hwndTrackBar)
                SetWindowPos(m_hwndTrackBar, nullptr,
                    0, barY,
                    static_cast<int>(fullW) - kLabelW, m_trackBarH,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            if (m_hwndLabel)
                SetWindowPos(m_hwndLabel, nullptr,
                    static_cast<int>(fullW) - kLabelW, barY,
                    kLabelW, m_trackBarH,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            // Phase 5: clamp scroll position after resize
            if (m_viewMode == ViewMode::VerticalScroll)
                ClampScrollY();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_ERASEBKGND:
        // Prevent the system from painting any background; Direct2D
        // fills the entire client area every frame.
        return 1;

    case WM_NCCALCSIZE:
        // NC 領域を全消去してクライアント領域をウィンドウ全体に広げる  (カスタムタイトルバー実現)
        if (wParam == TRUE)
        {
            if (IsZoomed(m_hwnd))
            {
                // 最大化時: Windows がウィンドウをアクティブモニターのワークエリア外に拡大するので
                // フレーム分だけ内側に正しい大きさに調整する
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                const int bw = GetSystemMetrics(SM_CXSIZEFRAME)
                             + GetSystemMetrics(SM_CXPADDEDBORDER);
                const int bh = GetSystemMetrics(SM_CYSIZEFRAME)
                             + GetSystemMetrics(SM_CXPADDEDBORDER);
                params->rgrc[0].left   += bw;
                params->rgrc[0].right  -= bw;
                params->rgrc[0].top    += bh;
                params->rgrc[0].bottom -= bh;
            }
            return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);

    case WM_NCHITTEST:
    {
        // DefWindowProc に頑らず、リサイズ境界・タイトルバー・クライアントを手動判定
        POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        RECT wr;
        GetWindowRect(m_hwnd, &wr);

        // リサイズ境界幅 (SM_CXSIZEFRAME + SM_CXPADDEDBORDER, 最低 4px)
        const int bw = std::max(4,
            GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));

        const bool onLeft   = pt.x <  wr.left   + bw;
        const bool onRight  = pt.x >= wr.right  - bw;
        const bool onTop    = pt.y <  wr.top    + bw;
        const bool onBottom = pt.y >= wr.bottom - bw;

        if (onTop    && onLeft)  return HTTOPLEFT;
        if (onTop    && onRight) return HTTOPRIGHT;
        if (onBottom && onLeft)  return HTBOTTOMLEFT;
        if (onBottom && onRight) return HTBOTTOMRIGHT;
        if (onTop)               return HTTOP;
        if (onBottom)            return HTBOTTOM;
        if (onLeft)              return HTLEFT;
        if (onRight)             return HTRIGHT;

        // タイトルバー領域 (表示中のみ)
        if (m_topUIVisible)
        {
            POINT cpt = pt;
            ScreenToClient(m_hwnd, &cpt);
            // D2D は kTitleBtnW / m_titleBarH を DIP として描画するため
            // NCHITTEST の物理ピクセル境界も DPI 比で換算する
            const UINT dpi        = GetDpiForWindow(m_hwnd);
            const int  bwPhys     = MulDiv(kTitleBtnW,  (int)dpi, 96);
            const int  titleHPhys = MulDiv(m_titleBarH, (int)dpi, 96);
            if (cpt.y < titleHPhys)
            {
                RECT crc;
                GetClientRect(m_hwnd, &crc);
                const int r = crc.right;
                if (cpt.x >= r - bwPhys)       return HTCLOSE;
                if (cpt.x >= r - bwPhys * 2)   return HTMAXBUTTON;
                if (cpt.x >= r - bwPhys * 3)   return HTMINBUTTON;
                return HTCAPTION;
            }
        }
        return HTCLIENT;
    }

    case WM_DISPLAYCHANGE:
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_DESTROY:
        SaveWindowLayout();
        PostQuitMessage(0);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDM_FILE_OPEN_FOLDER:
            OpenFolderDialog();
            break;
        case IDM_FILE_SETTINGS:
            ShowSettingsDialog();
            break;
        case IDM_FILE_EXIT:
            DestroyWindow(m_hwnd);
            break;
        case IDM_SORT_NAME_ASC:
            m_sortMode = SortMode::NameAsc;
            SortFileList();  UpdateSortMenu();  UpdateTitle();  UpdateTrackBar();
            TriggerPrefetch();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_SORT_NAME_DESC:
            m_sortMode = SortMode::NameDesc;
            SortFileList();  UpdateSortMenu();  UpdateTitle();  UpdateTrackBar();
            TriggerPrefetch();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_SORT_DATE_ASC:
            m_sortMode = SortMode::DateAsc;
            SortFileList();  UpdateSortMenu();  UpdateTitle();  UpdateTrackBar();
            TriggerPrefetch();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_SORT_DATE_DESC:
            m_sortMode = SortMode::DateDesc;
            SortFileList();  UpdateSortMenu();  UpdateTitle();  UpdateTrackBar();
            TriggerPrefetch();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_VIEW_SINGLE:
            SwitchViewMode(ViewMode::SingleImage);
            break;
        case IDM_VIEW_VSCROLL:
            SwitchViewMode(ViewMode::VerticalScroll);
            break;
        case IDM_VIEW_SINGLE_FIT_WINDOW:
            m_singleScaleMode = SingleScaleMode::FitWindow;
            UpdateViewMenu();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK:
            m_singleScaleMode = SingleScaleMode::FitWindowShrink;
            UpdateViewMenu();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_VIEW_VSCROLL_FIT_WIDTH:
            m_vScrollScaleMode = VScrollScaleMode::FitWidth;
            if (m_viewMode == ViewMode::VerticalScroll) ClampScrollY();
            UpdateViewMenu();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        case IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK:
            m_vScrollScaleMode = VScrollScaleMode::FitWidthShrink;
            if (m_viewMode == ViewMode::VerticalScroll) ClampScrollY();
            UpdateViewMenu();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            break;
        default:
        {
            // Phase 7: range-based move / copy command IDs
            const UINT cmd = LOWORD(wParam);
            if (cmd >= IDM_MOVE_BASE && cmd < IDM_MOVE_BASE + 10)
                MoveCurrentImage(static_cast<int>(cmd - IDM_MOVE_BASE));
            else if (cmd >= IDM_COPY_BASE && cmd < IDM_COPY_BASE + 10)
                CopyCurrentImage(static_cast<int>(cmd - IDM_COPY_BASE));
            break;
        }
        }
        return 0;

    case WM_DROPFILES:
        {
            HDROP hDrop = reinterpret_cast<HDROP>(wParam);
            wchar_t buf[MAX_PATH] = {};
            if (DragQueryFileW(hDrop, 0, buf, MAX_PATH) > 0)
                OpenPath(buf);
            DragFinish(hDrop);
        }
        return 0;

    // Phase 7: 右クリックコンテキストメニュー ─────────────────────────────
    case WM_CONTEXTMENU:
        {
            int cx = GET_X_LPARAM(lParam);
            int cy = GET_Y_LPARAM(lParam);
            // キーボードコンテキストキー時: ウィンドウ中央に表示
            if (cx == -1 && cy == -1)
            {
                RECT rc = {};
                GetWindowRect(m_hwnd, &rc);
                cx = (rc.left + rc.right)  / 2;
                cy = (rc.top  + rc.bottom) / 2;
            }
            ShowContextMenu(cx, cy);
        }
        return 0;

    // Phase 3+5 ── keyboard & mouse navigation ──────────────────────────
    case WM_KEYDOWN:
        // F5: フォルダ再読み込み（ファイル一覧の有無によらず実行可）
        if (wParam == VK_F5)
        {
            ReloadFolder();
            return 0;
        }
        if (!m_files.empty())
        {
            if (m_viewMode == ViewMode::SingleImage)
            {
                if (wParam == m_keyNext || wParam == VK_DOWN)
                {
                    if (m_currentIndex < (int)m_files.size() - 1)
                        NavigateTo(m_currentIndex + 1);
                }
                else if (wParam == m_keyPrev || wParam == VK_UP)
                {
                    if (m_currentIndex > 0)
                        NavigateTo(m_currentIndex - 1);
                }
                else if (wParam == VK_NEXT)
                {
                    if (m_currentIndex < (int)m_files.size() - 1)
                        NavigateTo(m_currentIndex + 1);
                }
                else if (wParam == VK_PRIOR)
                {
                    if (m_currentIndex > 0)
                        NavigateTo(m_currentIndex - 1);
                }
            }
            else // VerticalScroll
            {
                if (wParam == m_keyNext || wParam == VK_DOWN)
                {
                    if (m_currentIndex < (int)m_files.size() - 1)
                        NavigateTo(m_currentIndex + 1);
                }
                else if (wParam == m_keyPrev || wParam == VK_UP)
                {
                    if (m_currentIndex > 0)
                        NavigateTo(m_currentIndex - 1);
                }
                else if (wParam == VK_NEXT)
                {
                    const double scrollAmt = m_pRT
                        ? static_cast<double>(m_pRT->GetSize().height)
                          * (m_keyPageScrollPct / 100.0) : 200.0;
                    ScrollBy(scrollAmt);
                }
                else if (wParam == VK_PRIOR)
                {
                    const double scrollAmt = m_pRT
                        ? static_cast<double>(m_pRT->GetSize().height)
                          * (m_keyPageScrollPct / 100.0) : 200.0;
                    ScrollBy(-scrollAmt);
                }
            }
        }
        // トグルキー: 表示モード切替
        if (wParam == m_keyToggleView)
            SwitchViewMode(m_viewMode == ViewMode::SingleImage
                           ? ViewMode::VerticalScroll : ViewMode::SingleImage);
        // ファイル操作: スロットごとのホットキーを小さい順にチェック (移動得×をコピーより優先)
        {
            const UINT pressedVk = static_cast<UINT>(wParam);
            bool handled = false;
            auto modOk = [](UINT mod) -> bool
            {
                if (mod == 0) return true;
                return (GetKeyState(static_cast<int>(mod)) & 0x8000) != 0;
            };
            for (int i = 0; i < 10 && !handled; ++i)
            {
                const HotKey& mk = m_moveHotKeys[i];
                if (mk.key == pressedVk && modOk(mk.modifier))
                {
                    MoveCurrentImage(i);
                    handled = true;
                }
            }
            for (int i = 0; i < 10 && !handled; ++i)
            {
                const HotKey& ck = m_copyHotKeys[i];
                if (ck.key == pressedVk && modOk(ck.modifier))
                {
                    CopyCurrentImage(i);
                    handled = true;
                }
            }
        }
        return 0;

    case WM_MOUSEWHEEL:
        if (!m_files.empty())
        {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (m_viewMode == ViewMode::SingleImage)
            {
                if (delta < 0 && m_currentIndex < (int)m_files.size() - 1)
                    NavigateTo(m_currentIndex + 1);
                else if (delta > 0 && m_currentIndex > 0)
                    NavigateTo(m_currentIndex - 1);
            }
            else
            {
                double scrollAmt = -(static_cast<double>(delta) / WHEEL_DELTA)
                                    * m_wheelScrollPx;
                ScrollBy(scrollAmt);
            }
        }
        return 0;

    case WM_HSCROLL:
        // Seekbar drag / click → navigate to the selected position
        if (m_hwndTrackBar &&
            reinterpret_cast<HWND>(lParam) == m_hwndTrackBar)
        {
            const int pos = static_cast<int>(
                SendMessageW(m_hwndTrackBar, TBM_GETPOS, 0, 0));
            if (pos != m_currentIndex)
                NavigateTo(pos);
        }
        return 0;

    // Phase 7.5: ドラッグ出力 ─────────────────────────────────────────────
    case WM_LBUTTONDOWN:
        if (m_currentIndex >= 0 && !m_files.empty())
        {
            m_dragStart   = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            m_dragPending = true;
            SetCapture(m_hwnd);
        }
        return 0;

    case WM_MOUSEMOVE:
        if (m_dragPending)
        {
            const int dx = std::abs(GET_X_LPARAM(lParam) - m_dragStart.x);
            const int dy = std::abs(GET_Y_LPARAM(lParam) - m_dragStart.y);
            if (dx >= GetSystemMetrics(SM_CXDRAG) ||
                dy >= GetSystemMetrics(SM_CYDRAG))
            {
                m_dragPending = false;
                ReleaseCapture();
                StartDragDrop();
            }
            return 0;
        }
        {
            // ホットゾーン判定: 上端 / 下端のみ UI 表示
            RECT crc = {};
            GetClientRect(m_hwnd, &crc);
            const int my = GET_Y_LPARAM(lParam);
            SetTopUIVisible(my < m_topHotZoneH);
            SetBottomUIVisible(my > crc.bottom - m_bottomHotZoneH);
            StartMouseTracking();
        }
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);

    case WM_NCMOUSEMOVE:
        {
            // 非クライアント領域 (HTCAPTION 等) でのマウス移動: ホットゾーンとボタンホバーを更新
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ScreenToClient(m_hwnd, &pt);
            RECT crc = {};
            GetClientRect(m_hwnd, &crc);
            SetTopUIVisible(pt.y < m_topHotZoneH);
            SetBottomUIVisible(pt.y > crc.bottom - m_bottomHotZoneH);

            // ボタンホバー状態を更新
            int newHover = 0;
            if (m_topUIVisible)
            {
                if      (wParam == HTCLOSE)      newHover = 3;
                else if (wParam == HTMAXBUTTON)  newHover = 2;
                else if (wParam == HTMINBUTTON)  newHover = 1;
            }
            if (newHover != m_hoveredTitleBtn)
            {
                m_hoveredTitleBtn = newHover;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            StartNcMouseTracking();
        }
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);

    case WM_MOUSELEAVE:
        m_mouseTracking = false;
        {
            // WM_MOUSELEAVE は NC 領域への移動でも発火するため
            // カーソルがウィンドウ内にあるかどうかで判断する
            POINT pt; GetCursorPos(&pt);
            RECT wr;  GetWindowRect(m_hwnd, &wr);
            if (!PtInRect(&wr, pt))
            {
                SetTopUIVisible(false);
                SetBottomUIVisible(false);
                if (m_hoveredTitleBtn != 0)
                {
                    m_hoveredTitleBtn = 0;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
            }
        }
        return 0;

    case WM_NCMOUSELEAVE:
        m_ncMouseTracking = false;
        {
            POINT pt; GetCursorPos(&pt);
            RECT wr;  GetWindowRect(m_hwnd, &wr);
            if (!PtInRect(&wr, pt))
            {
                SetTopUIVisible(false);
                SetBottomUIVisible(false);
            }
            if (m_hoveredTitleBtn != 0)
            {
                m_hoveredTitleBtn = 0;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_NCLBUTTONDOWN:
        // 最小化・最大化ボタンを明示的に処理（WS_MINIMIZEBOX / WS_MAXIMIZEBOX が必要）
        if (wParam == HTMINBUTTON)
        {
            ShowWindow(m_hwnd, SW_MINIMIZE);
            return 0;
        }
        if (wParam == HTMAXBUTTON)
        {
            ShowWindow(m_hwnd, IsZoomed(m_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);

    case WM_GETTITLEBARINFOEX:
    {
        // Win11 スナップレイアウト: タイトルバーボタン位置を通知
        auto* ptbi = reinterpret_cast<TITLEBARINFOEX*>(lParam);
        if (ptbi && ptbi->cbSize >= sizeof(TITLEBARINFOEX))
        {
            RECT wr = {};
            GetWindowRect(m_hwnd, &wr);
            const UINT dpi   = GetDpiForWindow(m_hwnd);
            const int bwPhys = MulDiv(kTitleBtnW,  (int)dpi, 96);
            const int thPhys = MulDiv(m_titleBarH, (int)dpi, 96);

            for (int i = 0; i < 6; ++i)
            {
                ptbi->rgrect[i] = {};
                ptbi->rgstate[i] = STATE_SYSTEM_UNAVAILABLE;
            }
            ptbi->rcTitleBar = { wr.left, wr.top,
                                 wr.right - bwPhys * 3, wr.top + thPhys };

            // 最小化ボタン (index 2)
            ptbi->rgrect[2]  = { wr.right - bwPhys * 3, wr.top,
                                 wr.right - bwPhys * 2, wr.top + thPhys };
            ptbi->rgstate[2] = 0;

            // 最大化ボタン (index 3)
            ptbi->rgrect[3]  = { wr.right - bwPhys * 2, wr.top,
                                 wr.right - bwPhys,     wr.top + thPhys };
            ptbi->rgstate[3] = IsZoomed(m_hwnd) ? STATE_SYSTEM_PRESSED : 0;

            // 閉じるボタン (index 5)
            ptbi->rgrect[5]  = { wr.right - bwPhys, wr.top,
                                 wr.right,           wr.top + thPhys };
            ptbi->rgstate[5] = 0;
        }
        return 0;
    }

    case WM_ACTIVATE:
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_LBUTTONUP:
        if (m_dragPending)
        {
            m_dragPending = false;
            ReleaseCapture();
            return 0;
        }
        // TODO: ここでシングルクリック処理を実装する（Phase 以降）
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);

    case WM_CAPTURECHANGED:
        m_dragPending = false;
        return 0;

    case WM_APP_INDEX_DONE:
        {
            std::vector<FileEntry> incoming;
            {
                std::lock_guard<std::mutex> lk(m_pendingMutex);
                incoming = std::move(m_pendingFiles);
            }
            if (!incoming.empty())
            {
                if (m_isReloading)
                {
                    // ── F5 リロード: 現在のファイルパスを保持したまま一覧を更新 ──
                    m_isReloading = false;

                    // リロード前の表示ファイルを記憶
                    std::wstring prevPath;
                    if (m_currentIndex >= 0 && m_currentIndex < (int)m_files.size())
                        prevPath = m_files[m_currentIndex].path;

                    // ファイル一覧を差し替え
                    m_files = std::move(incoming);
                    SortFileList();

                    // キャッシュ・スロットをクリア（差し替え後）
                    m_cache.Clear();
                    ClearSlots();
                    if (m_viewMode == ViewMode::VerticalScroll)
                        m_slots.resize(m_files.size());

                    // 同じファイルを探す
                    int target = -1;
                    if (!prevPath.empty())
                    {
                        for (int i = 0; i < (int)m_files.size(); ++i)
                        {
                            if (_wcsicmp(m_files[i].path.c_str(), prevPath.c_str()) == 0)
                            {
                                target = i;
                                break;
                            }
                        }
                    }
                    // 見つからなかった場合は近い位置（末尾クランプ）へ
                    if (target < 0)
                    {
                        if (!m_files.empty())
                            target = std::min(m_currentIndex,
                                              (int)m_files.size() - 1);
                        if (target < 0) target = 0;
                    }
                    NavigateTo(target);
                }
                else
                {
                    // ── 通常の新規フォルダ読み込み ──
                    m_files = std::move(incoming);
                    SortFileList();

                    // Phase 6: clear cache for new folder
                    m_cache.Clear();

                    // Phase 5: reset slots
                    ClearSlots();
                    if (m_viewMode == ViewMode::VerticalScroll)
                        m_slots.resize(m_files.size());
                    m_scrollY = 0.0;

                    int target = 0;
                    if (!m_pendingStartPath.empty())
                    {
                        for (int i = 0; i < (int)m_files.size(); ++i)
                        {
                            if (_wcsicmp(m_files[i].path.c_str(),
                                         m_pendingStartPath.c_str()) == 0)
                            {
                                target = i;
                                break;
                            }
                        }
                        m_pendingStartPath.clear();
                    }
                    NavigateTo(m_files.empty() ? -1 : target);
                }
            }
            else
            {
                // 0件だったケース（リロード後にファイルが消えた等）
                if (m_isReloading)
                {
                    m_isReloading = false;
                    m_files.clear();
                    ClearSlots();
                    m_cache.Clear();
                    m_scrollY = 0.0;
                    NavigateTo(-1);
                }
            }
        }
        return 0;

    // Phase 6: プリフェッチ完了通知 ─────────────────────────────────────
    case WM_APP_PREFETCH_DONE:
        {
            DecodeResult result;
            while (m_prefetch.PopResult(result))
            {
                if (!result.success)  continue;
                if (m_cache.Contains(result.path)) continue;
                if (!m_pRT) continue;

                // 生ピクセルから D2D ビットマップを生成
                D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
                    D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                      D2D1_ALPHA_MODE_PREMULTIPLIED));
                ID2D1Bitmap* pBmp = nullptr;
                HRESULT hr = m_pRT->CreateBitmap(
                    D2D1::SizeU(result.width, result.height),
                    result.pixels.data(), result.stride,
                    props, &pBmp);
                if (SUCCEEDED(hr))
                {
                    m_cache.Put(result.path, pBmp);
                    SafeRelease(pBmp);   // cache holds its own ref
                }
            }
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    default:
        return DefWindowProcW(m_hwnd, msg, wParam, lParam);
    }
}

//=============================================================================
// OpenFolderDialog  –  IFileOpenDialog でフォルダを選択
//=============================================================================

void App::OpenFolderDialog()
{
    IFileOpenDialog* pDlg = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_FileOpenDialog, nullptr,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pDlg));
    if (FAILED(hr)) return;

    FILEOPENDIALOGOPTIONS opts = 0;
    pDlg->GetOptions(&opts);
    pDlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);

    if (SUCCEEDED(pDlg->Show(m_hwnd)))
    {
        IShellItem* pItem = nullptr;
        if (SUCCEEDED(pDlg->GetResult(&pItem)))
        {
            PWSTR pszPath = nullptr;
            if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)))
            {
                OpenPath(pszPath);
                CoTaskMemFree(pszPath);
            }
            pItem->Release();
        }
    }
    pDlg->Release();
}

//=============================================================================
// OpenPath  –  ファイルまたはフォルダを開く共通エントリポイント
//=============================================================================

void App::OpenPath(const std::wstring& path)
{
    if (path.empty()) return;

    const DWORD attr = GetFileAttributesW(path.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return;

    if (attr & FILE_ATTRIBUTE_DIRECTORY)
    {
        // フォルダ: インデックス構築後、先頭画像を表示
        m_pendingStartPath.clear();
        StartIndexing(path);
    }
    else
    {
        // ファイル: 即時表示しながらバックグラウンドで親フォルダをインデックス
        m_pendingStartPath = path;

        if (_wcsicmp(path.c_str(), m_imagePath.c_str()) != 0)
        {
            m_imagePath = path;
            SafeRelease(m_pBitmap);
            if (m_pRT)
                (void)LoadImageBitmap(m_imagePath);
        }
        UpdateTitle();
        InvalidateRect(m_hwnd, nullptr, FALSE);

        // 親フォルダをバックグラウンドでインデックス
        wchar_t parent[MAX_PATH];
        wcsncpy_s(parent, path.c_str(), _TRUNCATE);
        PathRemoveFileSpecW(parent);
        StartIndexing(parent);
    }
}

//=============================================================================
// StartIndexing  –  バックグラウンドインデクサを起動
//=============================================================================

void App::StartIndexing(const std::wstring& folder)
{
    StopIndexer();   // 既存スレッドをキャンセル・待機

    m_currentFolder = folder;   // リロード用に記憶

    const int maxDepth = std::max(0, std::min(10, m_subfolderDepth));  // Phase 8: メンバー使用

    m_cancelIndex.store(false);
    m_indexThread = std::thread(&App::IndexerThread, this, folder, maxDepth);
}

//=============================================================================
// StopIndexer  –  インデクサをキャンセルしてスレッドを待機
//=============================================================================

void App::StopIndexer()
{
    m_cancelIndex.store(true);
    if (m_indexThread.joinable())
        m_indexThread.join();
    m_cancelIndex.store(false);

    std::lock_guard<std::mutex> lk(m_pendingMutex);
    m_pendingFiles.clear();
}

//=============================================================================
// ReloadFolder  –  F5 押下時: 現在のフォルダをバックグラウンドで再読み込み
//=============================================================================

void App::ReloadFolder()
{
    if (m_currentFolder.empty()) return;
    m_isReloading = true;
    StartIndexing(m_currentFolder);
}

//=============================================================================
// IndexerThread  –  バックグラウンドスレッドのエントリポイント
//=============================================================================

void App::IndexerThread(std::wstring folder, int maxDepth)
{
    std::vector<FileEntry> result;
    result.reserve(1024);

    IndexFolderRecurse(folder, 0, maxDepth, result);

    if (!m_cancelIndex.load())
    {
        {
            std::lock_guard<std::mutex> lk(m_pendingMutex);
            m_pendingFiles = std::move(result);
        }
        PostMessageW(m_hwnd, WM_APP_INDEX_DONE, 0, 0);
    }
}

//=============================================================================
// IndexFolderRecurse  –  再帰的にファイルを列挙（バックグラウンドスレッドから呼出）
//=============================================================================

void App::IndexFolderRecurse(const std::wstring& dir, int depth, int maxDepth,
                              std::vector<FileEntry>& out)
{
    if (m_cancelIndex.load()) return;

    const std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do
    {
        if (m_cancelIndex.load()) break;

        // "." と ".." をスキップ
        if (fd.cFileName[0] == L'.' &&
            (fd.cFileName[1] == L'\0' ||
             (fd.cFileName[1] == L'.' && fd.cFileName[2] == L'\0')))
            continue;

        const std::wstring fullPath = dir + L"\\" + fd.cFileName;

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (depth < maxDepth)
                IndexFolderRecurse(fullPath, depth + 1, maxDepth, out);
        }
        else
        {
            const wchar_t* ext = PathFindExtensionW(fd.cFileName);
            for (const wchar_t* e : kSupportedExts)
            {
                if (_wcsicmp(ext, e) == 0)
                {
                    FileEntry entry;
                    entry.path         = fullPath;
                    entry.name         = fd.cFileName;
                    entry.creationTime = fd.ftCreationTime;
                    out.push_back(std::move(entry));
                    break;
                }
            }
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
}

//=============================================================================
// SortFileList  –  m_sortMode に従って m_files をソート
//=============================================================================

void App::SortFileList()
{
    if (m_files.empty()) return;

    // ソート後も現在のファイルを追跡するためパスを保存
    std::wstring currentPath;
    if (m_currentIndex >= 0 && m_currentIndex < (int)m_files.size())
        currentPath = m_files[m_currentIndex].path;

    switch (m_sortMode)
    {
    case SortMode::NameAsc:
        std::sort(m_files.begin(), m_files.end(),
            [](const FileEntry& a, const FileEntry& b)
            { return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0; });
        break;
    case SortMode::NameDesc:
        std::sort(m_files.begin(), m_files.end(),
            [](const FileEntry& a, const FileEntry& b)
            { return _wcsicmp(a.name.c_str(), b.name.c_str()) > 0; });
        break;
    case SortMode::DateAsc:
        std::sort(m_files.begin(), m_files.end(),
            [](const FileEntry& a, const FileEntry& b)
            { return CompareFileTime(&a.creationTime, &b.creationTime) < 0; });
        break;
    case SortMode::DateDesc:
        std::sort(m_files.begin(), m_files.end(),
            [](const FileEntry& a, const FileEntry& b)
            { return CompareFileTime(&a.creationTime, &b.creationTime) > 0; });
        break;
    }

    // ソート後に現在のインデックスを復元
    if (!currentPath.empty())
    {
        for (int i = 0; i < (int)m_files.size(); ++i)
        {
            if (_wcsicmp(m_files[i].path.c_str(), currentPath.c_str()) == 0)
            {
                m_currentIndex = i;
                return;
            }
        }
        m_currentIndex = 0;  // フォールバック
    }
}

//=============================================================================
// NavigateTo  –  指定インデックスの画像に移動
//=============================================================================

void App::NavigateTo(int index)
{
    if (m_files.empty() || index < 0 || index >= (int)m_files.size())
    {
        m_currentIndex = -1;
        m_imagePath.clear();
        SafeRelease(m_pBitmap);
        UpdateTitle();
        UpdateTrackBar();
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    }

    m_currentIndex = index;

    if (m_viewMode == ViewMode::SingleImage)
    {
        const std::wstring& newPath = m_files[index].path;
        if (_wcsicmp(newPath.c_str(), m_imagePath.c_str()) != 0)
        {
            m_imagePath = newPath;
            SafeRelease(m_pBitmap);
            m_errorMessage.clear();
            if (m_pRT)
                (void)LoadImageBitmap(m_imagePath);
        }
    }
    else
    {
        // Scroll so the target image sits at the top of the viewport
        ScrollToImage(index);
    }

    UpdateTitle();
    UpdateTrackBar();
    TriggerPrefetch();   // Phase 6
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//=============================================================================
// UpdateSortMenu  –  ソートメニューのラジオチェックを現在のモードに同期
//=============================================================================

void App::UpdateSortMenu()
{
    HMENU hBar = GetMenu(m_hwnd);
    if (!hBar) return;
    HMENU hSort = GetSubMenu(hBar, 2);  // index 2 = Sort (0=File, 1=View, 2=Sort)
    if (!hSort) return;

    const UINT ids[] = {
        IDM_SORT_NAME_ASC, IDM_SORT_NAME_DESC,
        IDM_SORT_DATE_ASC, IDM_SORT_DATE_DESC
    };
    const UINT sel = ids[static_cast<int>(m_sortMode)];
    CheckMenuRadioItem(hSort,
        IDM_SORT_NAME_ASC, IDM_SORT_DATE_DESC,
        sel, MF_BYCOMMAND);
}

//=============================================================================
// GetImageAreaSize  –  D2D レンダーターゲットのサイズ（シークバー分を除いた画像エリア）
//=============================================================================

D2D1_SIZE_U App::GetImageAreaSize() const
{
    RECT rc = {};
    GetClientRect(m_hwnd, &rc);
    const UINT fullW = static_cast<UINT>(rc.right  - rc.left);
    const UINT fullH = static_cast<UINT>(rc.bottom - rc.top);
    // オーバーレイ方式: D2D RT はクライアント全体を使用（シークバーは重ねて表示）
    const UINT w = fullW > 0 ? fullW : 1u;
    const UINT h = fullH > 0 ? fullH : 1u;
    return D2D1::SizeU(w, h);
}

//=============================================================================
// UpdateTrackBar  –  シークバーのレンジ・位置・ラベルを現在のインデックスに同期
//=============================================================================

void App::UpdateTrackBar()
{
    if (!m_hwndTrackBar || !m_hwndLabel) return;

    const int total = static_cast<int>(m_files.size());
    if (total <= 0 || m_currentIndex < 0)
    {
        SendMessageW(m_hwndTrackBar, TBM_SETRANGE, FALSE, MAKELPARAM(0, 0));
        SendMessageW(m_hwndTrackBar, TBM_SETPOS,   TRUE,  0);
        SetWindowTextW(m_hwndLabel, L"0/0");
        return;
    }

    // TBM_SETRANGE uses MAKELPARAM which truncates to 16-bit (max 65535).
    // Use TBM_SETRANGEMIN / TBM_SETRANGEMAX to support >65535 files.
    SendMessageW(m_hwndTrackBar, TBM_SETRANGEMIN, FALSE, 0);
    SendMessageW(m_hwndTrackBar, TBM_SETRANGEMAX, FALSE,
                 static_cast<LPARAM>(total - 1));
    SendMessageW(m_hwndTrackBar, TBM_SETPOS,   TRUE,
                 static_cast<LPARAM>(m_currentIndex));

    wchar_t buf[32];
    swprintf_s(buf, L"%d/%d", m_currentIndex + 1, total);
    SetWindowTextW(m_hwndLabel, buf);
}

//=============================================================================
//  Phase 5 — 縦スクロール表示 ヘルパーメソッド群
//=============================================================================

//-----------------------------------------------------------------------------
// SwitchViewMode  –  1枚表示 ⇌ 縦スクロールの切替
//-----------------------------------------------------------------------------
void App::SwitchViewMode(ViewMode mode)
{
    if (mode == m_viewMode) return;
    m_viewMode = mode;

    if (mode == ViewMode::VerticalScroll)
    {
        // 1枚表示用ビットマップを解放
        SafeRelease(m_pBitmap);
        m_imagePath.clear();
        m_errorMessage.clear();

        ClearSlots();
        m_slots.resize(m_files.size());
        m_scrollY = 0.0;

        if (m_currentIndex >= 0 && m_currentIndex < static_cast<int>(m_slots.size()))
            ScrollToImage(m_currentIndex);
    }
    else // SingleImage
    {
        ClearSlots();
        m_scrollY = 0.0;

        if (m_currentIndex >= 0 && m_currentIndex < static_cast<int>(m_files.size()))
        {
            m_imagePath = m_files[m_currentIndex].path;
            m_errorMessage.clear();
            if (m_pRT)
                (void)LoadImageBitmap(m_imagePath);
        }
    }

    UpdateViewMenu();
    UpdateTitle();
    UpdateTrackBar();
    TriggerPrefetch();   // Phase 6
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//-----------------------------------------------------------------------------
// UpdateViewMenu  –  表示メニューのラジオチェックを現在モードに同期
//-----------------------------------------------------------------------------
void App::UpdateViewMenu()
{
    HMENU hBar = GetMenu(m_hwnd);
    if (!hBar) return;
    HMENU hView = GetSubMenu(hBar, 1);  // index 1 = 表示
    if (!hView) return;

    const bool isSingle = (m_viewMode == ViewMode::SingleImage);

    // --- View mode radio ---
    CheckMenuRadioItem(hView,
        IDM_VIEW_SINGLE, IDM_VIEW_VSCROLL,
        isSingle ? IDM_VIEW_SINGLE : IDM_VIEW_VSCROLL,
        MF_BYCOMMAND);

    // --- Single-image scale radio ---
    CheckMenuRadioItem(hView,
        IDM_VIEW_SINGLE_FIT_WINDOW, IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK,
        (m_singleScaleMode == SingleScaleMode::FitWindow)
            ? IDM_VIEW_SINGLE_FIT_WINDOW : IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK,
        MF_BYCOMMAND);

    // --- VScroll scale radio ---
    CheckMenuRadioItem(hView,
        IDM_VIEW_VSCROLL_FIT_WIDTH, IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK,
        (m_vScrollScaleMode == VScrollScaleMode::FitWidth)
            ? IDM_VIEW_VSCROLL_FIT_WIDTH : IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK,
        MF_BYCOMMAND);

    // --- Grey-out scale options that don't apply to the current view mode ---
    const UINT singleEnable  = isSingle   ? MF_ENABLED : MF_GRAYED;
    const UINT vscrollEnable = !isSingle  ? MF_ENABLED : MF_GRAYED;
    EnableMenuItem(hView, IDM_VIEW_SINGLE_FIT_WINDOW,        MF_BYCOMMAND | singleEnable);
    EnableMenuItem(hView, IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK, MF_BYCOMMAND | singleEnable);
    EnableMenuItem(hView, IDM_VIEW_VSCROLL_FIT_WIDTH,        MF_BYCOMMAND | vscrollEnable);
    EnableMenuItem(hView, IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK, MF_BYCOMMAND | vscrollEnable);
}

//-----------------------------------------------------------------------------
// ClearSlots  –  全スロットのビットマップ解放＆配列クリア
//-----------------------------------------------------------------------------
void App::ClearSlots()
{
    for (auto& s : m_slots)
        SafeRelease(s.pBitmap);
    m_slots.clear();
}

//-----------------------------------------------------------------------------
// EnsureBitmapLoaded  –  指定スロットのビットマップを必要に応じてデコード
//-----------------------------------------------------------------------------
void App::EnsureBitmapLoaded(int index)
{
    if (index < 0 || index >= static_cast<int>(m_slots.size())) return;
    if (m_slots[index].pBitmap || m_slots[index].decodeFailed) return;
    if (!m_pRT || !m_pWIC) return;

    const std::wstring& path = m_files[index].path;

    // Phase 6: キャッシュヒットチェック
    ID2D1Bitmap* cached = m_cache.Get(path);
    if (cached)
    {
        m_slots[index].pBitmap = cached;   // AddRef 済み
        const D2D1_SIZE_U px = cached->GetPixelSize();
        m_slots[index].imageWidth  = px.width;
        m_slots[index].imageHeight = px.height;
        m_slots[index].sizeKnown   = true;
        return;
    }

    IImageDecoder* pDecoder = m_decoders.FindDecoder(path);
    if (!pDecoder)
    {
        m_slots[index].decodeFailed = true;
        m_slots[index].sizeKnown    = true;
        m_slots[index].imageWidth   = 200;
        m_slots[index].imageHeight  = 150;
        return;
    }

    IWICBitmapSource* pSource = nullptr;
    HRESULT hr = pDecoder->Decode(path, m_pWIC, m_maxPixels, &pSource);
    if (FAILED(hr))
    {
        SafeRelease(pSource);
        m_slots[index].decodeFailed = true;
        m_slots[index].sizeKnown    = true;
        m_slots[index].imageWidth   = 200;
        m_slots[index].imageHeight  = 150;
        return;
    }

    // デコード成功: 生寸法を記録
    UINT w = 0, h = 0;
    pSource->GetSize(&w, &h);
    if (w > 0 && h > 0)
    {
        m_slots[index].imageWidth  = w;
        m_slots[index].imageHeight = h;
        m_slots[index].sizeKnown   = true;
    }

    ID2D1Bitmap* pBmp = nullptr;
    hr = m_pRT->CreateBitmapFromWicBitmap(pSource, nullptr, &pBmp);
    SafeRelease(pSource);

    if (FAILED(hr))
        return;   // デバイス障害の可能性 — decodeFailed は設定しない

    m_slots[index].pBitmap = pBmp;

    // Phase 6: キャッシュに格納
    m_cache.Put(path, pBmp);
}

//-----------------------------------------------------------------------------
// ReleaseOffscreenBitmaps  –  保持範囲外のビットマップを解放
//-----------------------------------------------------------------------------
void App::ReleaseOffscreenBitmaps(int firstKeep, int lastKeep)
{
    for (int i = 0; i < static_cast<int>(m_slots.size()); ++i)
    {
        if ((i < firstKeep || i > lastKeep) && m_slots[i].pBitmap)
            SafeRelease(m_slots[i].pBitmap);
    }
}

//-----------------------------------------------------------------------------
// GetSlotDisplayHeight / Width  –  現在のビューポート幅でのレンダリングサイズ
//-----------------------------------------------------------------------------
float App::GetSlotDisplayHeight(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_slots.size())
        || !m_slots[index].sizeKnown)
        return m_defaultSlotH;

    const float viewW = m_pRT ? m_pRT->GetSize().width
                               : static_cast<float>(kDefaultW);
    const float imgW  = static_cast<float>(m_slots[index].imageWidth);
    const float imgH  = static_cast<float>(m_slots[index].imageHeight);
    if (imgW <= 0.0f || imgH <= 0.0f) return m_defaultSlotH;

    float scale;
    switch (m_vScrollScaleMode)
    {
    case VScrollScaleMode::FitWidth:
        scale = viewW / imgW;
        break;
    case VScrollScaleMode::FitWidthShrink:
    default:
        scale = (imgW > viewW) ? (viewW / imgW) : 1.0f;
        break;
    }
    return imgH * scale;
}

float App::GetSlotDisplayWidth(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_slots.size())
        || !m_slots[index].sizeKnown)
    {
        return m_pRT ? m_pRT->GetSize().width
                     : static_cast<float>(kDefaultW);
    }

    const float viewW = m_pRT ? m_pRT->GetSize().width
                               : static_cast<float>(kDefaultW);
    const float imgW  = static_cast<float>(m_slots[index].imageWidth);
    if (imgW <= 0.0f) return viewW;

    float scale;
    switch (m_vScrollScaleMode)
    {
    case VScrollScaleMode::FitWidth:
        scale = viewW / imgW;
        break;
    case VScrollScaleMode::FitWidthShrink:
    default:
        scale = (imgW > viewW) ? (viewW / imgW) : 1.0f;
        break;
    }
    return imgW * scale;
}

//-----------------------------------------------------------------------------
// GetImageY  –  画像 index の仮想 Y 座標（先頭からの累積）
//-----------------------------------------------------------------------------
double App::GetImageY(int index) const
{
    double y = 0.0;
    const int n = std::min(index, static_cast<int>(m_slots.size()));
    for (int i = 0; i < n; ++i)
        y += GetSlotDisplayHeight(i) + m_gapPx;
    return y;
}

//-----------------------------------------------------------------------------
// GetTotalVirtualHeight  –  全画像の仮想合計高さ
//-----------------------------------------------------------------------------
double App::GetTotalVirtualHeight() const
{
    if (m_slots.empty()) return 0.0;
    double total = 0.0;
    for (int i = 0; i < static_cast<int>(m_slots.size()); ++i)
    {
        total += GetSlotDisplayHeight(i);
        if (i < static_cast<int>(m_slots.size()) - 1)
            total += m_gapPx;
    }
    return total;
}

//-----------------------------------------------------------------------------
// ClampScrollY  –  スクロール位置を有効範囲にクランプ
//-----------------------------------------------------------------------------
void App::ClampScrollY()
{
    const double viewH = m_pRT
        ? static_cast<double>(m_pRT->GetSize().height) : 100.0;
    const double totalH   = GetTotalVirtualHeight();
    const double maxScroll = std::max(0.0, totalH - viewH);
    m_scrollY = std::max(0.0, std::min(m_scrollY, maxScroll));
}

//-----------------------------------------------------------------------------
// ScrollBy  –  指定ピクセル分スクロールし、フォーカス画像を更新
//-----------------------------------------------------------------------------
void App::ScrollBy(double dy)
{
    m_scrollY += dy;
    ClampScrollY();
    m_currentIndex = FindFocusImage();
    UpdateTitle();
    UpdateTrackBar();
    TriggerPrefetch();   // Phase 6
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

//-----------------------------------------------------------------------------
// ScrollToImage  –  指定画像をビューポート先頭に配置
//-----------------------------------------------------------------------------
void App::ScrollToImage(int index)
{
    if (index < 0 || index >= static_cast<int>(m_slots.size())) return;
    m_scrollY = GetImageY(index);
    ClampScrollY();
}

//-----------------------------------------------------------------------------
// FindFocusImage  –  ビューポート先頭に最初に見える画像のインデックス
//-----------------------------------------------------------------------------
int App::FindFocusImage() const
{
    if (m_slots.empty()) return -1;
    double y = 0.0;
    for (int i = 0; i < static_cast<int>(m_slots.size()); ++i)
    {
        const float h = GetSlotDisplayHeight(i);
        if (y + h > m_scrollY)
            return i;
        y += h + m_gapPx;
    }
    return static_cast<int>(m_slots.size()) - 1;
}

//=============================================================================
// TriggerPrefetch  –  現在位置から前後 N 枚のプリフェッチをキューに投入 (Phase 6)
//=============================================================================

void App::TriggerPrefetch()
{
    if (m_files.empty() || m_currentIndex < 0)
        return;

    const int total = static_cast<int>(m_files.size());
    std::vector<std::wstring> paths;
    paths.reserve(static_cast<size_t>(m_prefetchCount) * 2);

    // 前方 (forward) を優先しつつ前後交互にキューイング
    for (int d = 1; d <= m_prefetchCount; ++d)
    {
        const int fwd = m_currentIndex + d;
        const int bwd = m_currentIndex - d;
        if (fwd < total && !m_cache.Contains(m_files[fwd].path))
            paths.push_back(m_files[fwd].path);
        if (bwd >= 0 && !m_cache.Contains(m_files[bwd].path))
            paths.push_back(m_files[bwd].path);
    }

    m_prefetch.UpdatePrefetch(paths);
}

//=============================================================================
// StartDragDrop  –  現在画像を CF_HDROP として OLE ドラッグ開始 (Phase 7.5)
//=============================================================================

void App::StartDragDrop()
{
    if (m_currentIndex < 0 ||
        m_currentIndex >= static_cast<int>(m_files.size()))
        return;

    const std::wstring& path = m_files[m_currentIndex].path;

    // CF_HDROP 形式の HGLOBAL を構築
    HGLOBAL hDropFiles = BuildDropFilesGlobal(path);
    if (!hDropFiles) return;

    // IDataObject と IDropSource を生成
    auto* pDataObj = new(std::nothrow) FileDropObject(hDropFiles); // hDropFiles の所有権を渡す
    if (!pDataObj) { GlobalFree(hDropFiles); return; }
    auto* pDropSrc = new(std::nothrow) DropSource();
    if (!pDropSrc) { pDataObj->Release(); return; }

    // 自ウィンドウへの再ドロップを防ぐため、DoDragDrop の間だけ
    // DragAcceptFiles によるドロップターゲット登録を一時的に解除する。
    // 解除しないと DoDragDrop がビューア内でのリリースを「自ウィンドウへの
    // ドロップ成功」と判断し WM_DROPFILES → OpenPath → 再インデックス →
    // WM_APP_INDEX_DONE → NavigateTo によるスナップバックが発生する。
    DragAcceptFiles(m_hwnd, FALSE);

    // DoDragDrop はドロップが完了するまでブロックする
    DWORD effectActual = DROPEFFECT_NONE;
    DoDragDrop(pDataObj, pDropSrc, DROPEFFECT_COPY, &effectActual);

    // ドロップターゲットを再登録する
    DragAcceptFiles(m_hwnd, TRUE);

    pDropSrc->Release();
    pDataObj->Release();

    // DoDragDrop は内部メッセージループを持つブロッキング呼び出しのため、
    // ドラッグ中に WM_MOUSEWHEEL・WM_KEYDOWN・WM_HSCROLL などが
    // メッセージキューに蓄積されることがある。
    // キャンセル後にこれらが処理されると意図しないスクロールや画像遷移が
    // 発生するため、ここで破棄する。
    {
        MSG tmp = {};
        // マウスメッセージ全体（WM_MOUSEWHEEL 0x020A を含む範囲）
        while (PeekMessageW(&tmp, m_hwnd, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {}
        // キーボードメッセージ（VK_NEXT/VK_PRIOR 等）
        while (PeekMessageW(&tmp, m_hwnd, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {}
        // シークバーからの横スクロール通知
        while (PeekMessageW(&tmp, m_hwnd, WM_HSCROLL, WM_VSCROLL, PM_REMOVE)) {}
    }
}

//=============================================================================
// InitDefaultHotKeys  –  [Copy]/[Move] スロットにデフォルトキーを設定 (Ctrl/Shift+数字)
//=============================================================================

void App::InitDefaultHotKeys()
{
    for (int i = 0; i < 10; ++i)
    {
        const UINT digit = (i == 9) ? UINT('0') : UINT('1') + i;
        m_copyHotKeys[i] = { VK_CONTROL, digit };
        m_moveHotKeys[i] = { VK_SHIFT,   digit };
    }
}

//=============================================================================
// LoadFileOperationPaths  –  config.ini [Move] / [Copy] を読み込む (Phase 7)
//=============================================================================

void App::LoadFileOperationPaths()
{
    // まずデフォルトキーを初期化
    InitDefaultHotKeys();

    wchar_t buf[MAX_PATH] = {};
    for (int i = 0; i < 10; ++i)
    {
        wchar_t pathKey[16], hotKey[16];
        swprintf_s(pathKey, _countof(pathKey), L"Path%d", i + 1);
        swprintf_s(hotKey,  _countof(hotKey),  L"Key%d",  i + 1);

        GetPrivateProfileStringW(L"Move", pathKey, L"",
            buf, MAX_PATH, m_configPath.c_str());
        m_movePaths[i] = buf;
        GetPrivateProfileStringW(L"Move", hotKey, L"",
            buf, MAX_PATH, m_configPath.c_str());
        if (buf[0] != L'\0')
        {
            const HotKey hk = ParseHotKey(buf);
            if (hk.key != 0) m_moveHotKeys[i] = hk;
        }

        GetPrivateProfileStringW(L"Copy", pathKey, L"",
            buf, MAX_PATH, m_configPath.c_str());
        m_copyPaths[i] = buf;
        GetPrivateProfileStringW(L"Copy", hotKey, L"",
            buf, MAX_PATH, m_configPath.c_str());
        if (buf[0] != L'\0')
        {
            const HotKey hk = ParseHotKey(buf);
            if (hk.key != 0) m_copyHotKeys[i] = hk;
        }
    }
}

//=============================================================================
// MoveCurrentImage  –  現在画像を指定スロットのフォルダへ移動 (Phase 7)
//=============================================================================

void App::MoveCurrentImage(int slot)
{
    if (slot < 0 || slot >= 10) return;
    if (m_movePaths[slot].empty()) return;
    if (m_currentIndex < 0 || m_currentIndex >= static_cast<int>(m_files.size()))
        return;

    const std::wstring srcPath = m_files[m_currentIndex].path;
    const std::wstring& destDir = m_movePaths[slot];

    // 宛先ディレクトリを作成（既存の場合は無視）
    SHCreateDirectoryExW(nullptr, destDir.c_str(), nullptr);

    // 宛先ファイルパスを組み立て
    const wchar_t* fileName = PathFindFileNameW(srcPath.c_str());
    std::wstring destPath = destDir;
    if (!destPath.empty() && destPath.back() != L'\\')
        destPath += L'\\';
    destPath += fileName;

    // 同名ファイルが存在する場合はスキップ（UIなし）
    if (GetFileAttributesW(destPath.c_str()) != INVALID_FILE_ATTRIBUTES)
        return;

    // D2D ビットマップをキャッシュから解放（ファイルハンドルの競合を防ぐ）
    m_cache.Remove(srcPath);

    // 縦スクロールモードのスロットビットマップも解放
    if (m_viewMode == ViewMode::VerticalScroll &&
        m_currentIndex < static_cast<int>(m_slots.size()))
    {
        SafeRelease(m_slots[m_currentIndex].pBitmap);
    }

    // 1枚表示モードで現在表示中のビットマップを解放
    if (m_viewMode == ViewMode::SingleImage)
    {
        SafeRelease(m_pBitmap);
        m_imagePath.clear();
    }

    // ファイルを移動
    if (!MoveFileExW(srcPath.c_str(), destPath.c_str(), MOVEFILE_WRITE_THROUGH))
        return;  // 移動失敗 – リストは変更しない

    // ファイルリストとスロットからエントリを削除
    m_files.erase(m_files.begin() + m_currentIndex);
    if (m_viewMode == ViewMode::VerticalScroll &&
        m_currentIndex < static_cast<int>(m_slots.size()))
    {
        m_slots.erase(m_slots.begin() + m_currentIndex);
    }

    if (m_files.empty())
    {
        m_currentIndex = -1;
        m_imagePath.clear();
        m_errorMessage.clear();
        UpdateTitle();
        UpdateTrackBar();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else
    {
        // 同インデックスに次の画像が滑り上がるか、末尾なら最後の画像
        const int newIndex = std::min(m_currentIndex,
            static_cast<int>(m_files.size()) - 1);
        m_currentIndex = -1;   // NavigateTo に強制再読み込みさせる
        NavigateTo(newIndex);
    }
}

//=============================================================================
// CopyCurrentImage  –  現在画像を指定スロットのフォルダへコピー (Phase 7)
//=============================================================================

void App::CopyCurrentImage(int slot)
{
    if (slot < 0 || slot >= 10) return;
    if (m_copyPaths[slot].empty()) return;
    if (m_currentIndex < 0 || m_currentIndex >= static_cast<int>(m_files.size()))
        return;

    const std::wstring& srcPath = m_files[m_currentIndex].path;
    const std::wstring& destDir = m_copyPaths[slot];

    // 宛先ディレクトリを作成（既存の場合は無視）
    SHCreateDirectoryExW(nullptr, destDir.c_str(), nullptr);

    // 宛先ファイルパスを組み立て
    const wchar_t* fileName = PathFindFileNameW(srcPath.c_str());
    std::wstring destPath = destDir;
    if (!destPath.empty() && destPath.back() != L'\\')
        destPath += L'\\';
    destPath += fileName;

    // 同名ファイルが存在する場合はスキップ（UIなし）
    if (GetFileAttributesW(destPath.c_str()) != INVALID_FILE_ATTRIBUTES)
        return;

    // ファイルをコピー（TRUE = 既存ファイルがあれば失敗、上で既に確認済み）
    CopyFileW(srcPath.c_str(), destPath.c_str(), TRUE);
    // コピーはリストを変更しない – 現在表示に影響なし
}

//=============================================================================
// ShowContextMenu  –  右クリックコンテキストメニューを表示 (Phase 7)
//=============================================================================

void App::ShowContextMenu(int x, int y)
{
    HMENU hMenu = CreatePopupMenu();
    if (!hMenu) return;

    // ── ファイルメニュー ─────────────────────────────────────────────
    HMENU hFile = CreatePopupMenu();
    if (hFile)
    {
        AppendMenuW(hFile, MF_STRING, IDM_FILE_OPEN_FOLDER,
            L"\u30d5\u30a9\u30eb\u30c0\u3092\u958b\u304f(&O)\tCtrl+O");
        AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hFile, MF_STRING, IDM_FILE_SETTINGS,
            L"\u8a2d\u5b9a(&E)...\tCtrl+,");
        AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hFile, MF_STRING, IDM_FILE_EXIT, L"\u7d42\u4e86(&X)");
        AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hFile),
            L"\u30d5\u30a1\u30a4\u30eb(&F)");
    }

    // ── 表示メニュー ─────────────────────────────────────────────────
    HMENU hView = CreatePopupMenu();
    if (hView)
    {
        AppendMenuW(hView,
            MF_STRING | (m_viewMode == ViewMode::SingleImage   ? MF_CHECKED : 0),
            IDM_VIEW_SINGLE,   L"1\u679a\u8868\u793a(&S)");
        AppendMenuW(hView,
            MF_STRING | (m_viewMode == ViewMode::VerticalScroll ? MF_CHECKED : 0),
            IDM_VIEW_VSCROLL,  L"\u7e26\u30b9\u30af\u30ed\u30fc\u30eb(&V)");
        AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hView,
            MF_STRING | (m_singleScaleMode == SingleScaleMode::FitWindow       ? MF_CHECKED : 0),
            IDM_VIEW_SINGLE_FIT_WINDOW,
            L"\u30a6\u30a3\u30f3\u30c9\u30a6\u306b\u5408\u308f\u305b\u308b(&W)");
        AppendMenuW(hView,
            MF_STRING | (m_singleScaleMode == SingleScaleMode::FitWindowShrink ? MF_CHECKED : 0),
            IDM_VIEW_SINGLE_FIT_WINDOW_SHRINK,
            L"\u30a6\u30a3\u30f3\u30c9\u30a6\u306b\u5408\u308f\u305b\u308b\uff08\u7e2e\u5c0f\u306e\u307f\uff09(&R)");
        AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hView,
            MF_STRING | (m_vScrollScaleMode == VScrollScaleMode::FitWidth       ? MF_CHECKED : 0),
            IDM_VIEW_VSCROLL_FIT_WIDTH,
            L"\u6a2a\u5e45\u306b\u5408\u308f\u305b\u308b(&F)");
        AppendMenuW(hView,
            MF_STRING | (m_vScrollScaleMode == VScrollScaleMode::FitWidthShrink ? MF_CHECKED : 0),
            IDM_VIEW_VSCROLL_FIT_WIDTH_SHRINK,
            L"\u6a2a\u5e45\u306b\u5408\u308f\u305b\u308b\uff08\u7e2e\u5c0f\u306e\u307f\uff09(&G)");
        AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hView),
            L"\u8868\u793a(&V)");
    }

    // ── ソートメニュー ───────────────────────────────────────────────
    HMENU hSort = CreatePopupMenu();
    if (hSort)
    {
        AppendMenuW(hSort,
            MF_STRING | (m_sortMode == SortMode::NameAsc  ? MF_CHECKED : 0),
            IDM_SORT_NAME_ASC,  L"\u30d5\u30a1\u30a4\u30eb\u540d \u6607\u9806(&1)");
        AppendMenuW(hSort,
            MF_STRING | (m_sortMode == SortMode::NameDesc ? MF_CHECKED : 0),
            IDM_SORT_NAME_DESC, L"\u30d5\u30a1\u30a4\u30eb\u540d \u964d\u9806(&2)");
        AppendMenuW(hSort, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(hSort,
            MF_STRING | (m_sortMode == SortMode::DateAsc  ? MF_CHECKED : 0),
            IDM_SORT_DATE_ASC,  L"\u4f5c\u6210\u65e5\u6642 \u6607\u9806(&3)");
        AppendMenuW(hSort,
            MF_STRING | (m_sortMode == SortMode::DateDesc ? MF_CHECKED : 0),
            IDM_SORT_DATE_DESC, L"\u4f5c\u6210\u65e5\u6642 \u964d\u9806(&4)");
        AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSort),
            L"\u30bd\u30fc\u30c8(&S)");
    }

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);

    // ── 移動先サブメニュー ────────────────────────────────────────────
    HMENU hMove = CreatePopupMenu();
    if (hMove)
    {
        bool hasMove = false;
        for (int i = 0; i < 10; ++i)
        {
            if (!m_movePaths[i].empty())
            {
                const int keyNum = (i == 9) ? 0 : (i + 1);
                wchar_t label[MAX_PATH + 32];
                const std::wstring moveMod = ::FormatHotKey(m_moveHotKeys[i]);
                swprintf_s(label, _countof(label),
                    L"&%d  %s\t%s", keyNum,
                    m_movePaths[i].c_str(), moveMod.c_str());
                AppendMenuW(hMove, MF_STRING,
                    static_cast<UINT_PTR>(IDM_MOVE_BASE + i), label);
                hasMove = true;
            }
        }
        if (!hasMove)
            AppendMenuW(hMove, MF_STRING | MF_GRAYED, 0,
                L"\uff08config.ini \u306b\u8a2d\u5b9a\u306a\u3057\uff09");

        AppendMenuW(hMenu, MF_POPUP,
            reinterpret_cast<UINT_PTR>(hMove),
            L"\u79fb\u52d5\u5148(&M)");
    }

    // ── コピー先サブメニュー ──────────────────────────────────────────
    HMENU hCopy = CreatePopupMenu();
    if (hCopy)
    {
        bool hasCopy = false;
        for (int i = 0; i < 10; ++i)
        {
            if (!m_copyPaths[i].empty())
            {
                const int keyNum = (i == 9) ? 0 : (i + 1);
                wchar_t label[MAX_PATH + 32];
                const std::wstring copyMod = ::FormatHotKey(m_copyHotKeys[i]);
                swprintf_s(label, _countof(label),
                    L"&%d  %s\t%s", keyNum,
                    m_copyPaths[i].c_str(), copyMod.c_str());
                AppendMenuW(hCopy, MF_STRING,
                    static_cast<UINT_PTR>(IDM_COPY_BASE + i), label);
                hasCopy = true;
            }
        }
        if (!hasCopy)
            AppendMenuW(hCopy, MF_STRING | MF_GRAYED, 0,
                L"\uff08config.ini \u306b\u8a2d\u5b9a\u306a\u3057\uff09");

        AppendMenuW(hMenu, MF_POPUP,
            reinterpret_cast<UINT_PTR>(hCopy),
            L"\u30b3\u30d4\u30fc\u5148(&C)");
    }

    // 画像が未ロードのときは移動/コピーをグレーアウト (位置は File/View/Sort/ セパレータの後)
    if (m_currentIndex < 0 || m_files.empty())
    {
        const int moveCopyStart = 4;  // 0=File 1=View 2=Sort 3=sep 4=Move 5=Copy
        EnableMenuItem(hMenu, moveCopyStart,     MF_BYPOSITION | MF_GRAYED);
        EnableMenuItem(hMenu, moveCopyStart + 1, MF_BYPOSITION | MF_GRAYED);
    }

    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, x, y, 0, m_hwnd, nullptr);
    DestroyMenu(hMenu);   // 子メニュー (hFile, hView, hSort, hMove, hCopy) も再帰的に破棄
}
