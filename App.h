#pragma once
#include "pch.h"
#include "ImageDecoder.h"
#include "ImageCache.h"
#include "PrefetchManager.h"

//=============================================================================
// File list entry (Phase 2)
//=============================================================================
struct FileEntry
{
    std::wstring path;
    std::wstring name;
    FILETIME     creationTime = {};
};

//=============================================================================
// Sort modes (matches config.ini DefaultSort values)
//=============================================================================
enum class SortMode { NameAsc, NameDesc, DateAsc, DateDesc };

//=============================================================================
// View modes (Phase 5)
//=============================================================================
enum class ViewMode { SingleImage, VerticalScroll };

//=============================================================================
// Scale modes for single-image view
//   FitWindow       – fit both width and height (zoom in/out)
//   FitWindowShrink – same but never upscale beyond 1:1
//=============================================================================
enum class SingleScaleMode { FitWindow, FitWindowShrink };

//=============================================================================
// Scale modes for vertical-scroll view
//   FitWidth       – always stretch/shrink to viewport width
//   FitWidthShrink – shrink only (original behaviour)
//=============================================================================
enum class VScrollScaleMode { FitWidth, FitWidthShrink };

//=============================================================================
// Per-image slot for vertical scroll mode (Phase 5)
//=============================================================================
struct ImageSlot
{
    ID2D1Bitmap* pBitmap     = nullptr;
    UINT         imageWidth  = 0;      // raw pixel width  (0 = unknown)
    UINT         imageHeight = 0;      // raw pixel height (0 = unknown)
    bool         sizeKnown   = false;
    bool         decodeFailed = false;
};

//=============================================================================
// HotKey – modifier (Ctrl/Shift/Alt/0=none) + virtual key (0=unset)
//=============================================================================
struct HotKey
{
    UINT modifier = 0;  // VK_CONTROL / VK_SHIFT / VK_MENU / 0
    UINT key      = 0;  // virtual key code; 0 = unset / disabled
};

//=============================================================================
// Application class encapsulating all Win32 / Direct2D / WIC state.
//=============================================================================
class App
{
public:
    App();
    ~App();

    // Called once from wWinMain.  Returns false on fatal init failure.
    bool Initialize(HINSTANCE hInstance, LPWSTR lpCmdLine, int nCmdShow);

    // Runs the message loop until WM_QUIT.  Returns wParam of WM_QUIT.
    int Run();

private:
    //------------------------------------------------------------------------
    // Win32
    //------------------------------------------------------------------------
    HINSTANCE m_hInst        = nullptr;
    HWND      m_hwnd         = nullptr;
    HACCEL    m_hAccel       = nullptr;

    //------------------------------------------------------------------------
    // Phase 3: seekbar controls
    //------------------------------------------------------------------------
    HWND      m_hwndTrackBar = nullptr;
    HWND      m_hwndLabel    = nullptr;

    //------------------------------------------------------------------------
    // Mouse-over UI visibility (overlay UI)
    //------------------------------------------------------------------------
    HMENU     m_hMenuBar        = nullptr;  // popup menu root (never attached via SetMenu)
    bool      m_topUIVisible    = false;    // title bar shown
    bool      m_bottomUIVisible = false;    // trackbar shown
    bool      m_mouseTracking   = false;    // TME_LEAVE (client) active
    bool      m_ncMouseTracking = false;    // TME_NONCLIENT|TME_LEAVE active
    int       m_hoveredTitleBtn = 0;        // 0=none 1=min 2=max 3=close
    int       m_topHotZoneH     = 60;       // hot-zone height for top UI trigger (px)
    int       m_bottomHotZoneH  = 60;       // hot-zone height for bottom UI trigger (px)

    //------------------------------------------------------------------------
    // Direct2D  (device-independent)
    //------------------------------------------------------------------------
    ID2D1Factory*          m_pFactory  = nullptr;

    //------------------------------------------------------------------------
    // DirectWrite  (device-independent, for error message rendering)
    //------------------------------------------------------------------------
    IDWriteFactory*        m_pDWrite         = nullptr;
    IDWriteTextFormat*     m_pTextFormat     = nullptr;  // error message (20pt, center)
    IDWriteTextFormat*     m_pTitleFormat    = nullptr;  // title bar text (12pt, left)
    IDWriteTextFormat*     m_pTitleBtnFormat = nullptr;  // title bar buttons (12pt, center)

    //------------------------------------------------------------------------
    // Direct2D  (device-dependent, recreated on device loss)
    //------------------------------------------------------------------------
    ID2D1HwndRenderTarget* m_pRT      = nullptr;
    ID2D1Bitmap*           m_pBitmap  = nullptr;

    // Title bar overlay brushes (recreated from config colors on device loss)
    ID2D1SolidColorBrush*  m_pTitleBgBrush         = nullptr;
    ID2D1SolidColorBrush*  m_pTitleTextBrush        = nullptr;
    ID2D1SolidColorBrush*  m_pTitleSymBrush         = nullptr;
    ID2D1SolidColorBrush*  m_pTitleHovNormalBrush   = nullptr;
    ID2D1SolidColorBrush*  m_pTitleHovCloseBrush    = nullptr;

    //------------------------------------------------------------------------
    // WIC
    //------------------------------------------------------------------------
    IWICImagingFactory*    m_pWIC     = nullptr;

    //------------------------------------------------------------------------
    // State
    //------------------------------------------------------------------------
    std::wstring m_imagePath;      // currently displayed image path
    std::wstring m_configPath;     // absolute path to config.ini
    std::wstring m_errorMessage;   // set when decode fails; cleared on next load

    // TitleBar / TrackBar config (read from [TitleBar] in config.ini)
    int          m_titleBarH         = 30;          // title bar overlay height (px)
    int          m_trackBarH         = 30;          // seek-bar overlay height (px)
    std::wstring m_titleFontName;                   // title bar font family
    float        m_titleFontSize     = 12.0f;       // font size in points
    bool         m_titleFontBold     = false;       // bold
    bool         m_titleFontItalic   = false;       // italic
    bool         m_titleFontUnderline= false;       // underline
    DWORD        m_titleBgColorRgb   = 0x1E1E2E;   // title bar background RGB
    DWORD        m_titleTextColorRgb = 0xCCCCCC;   // title bar text RGB

    //------------------------------------------------------------------------
    // Phase 4: decoder factory & pixel limit
    //------------------------------------------------------------------------
    DecoderFactory m_decoders;
    UINT64         m_maxPixels = 150'000'000;

    //------------------------------------------------------------------------
    // File list (Phase 2)
    //------------------------------------------------------------------------
    std::vector<FileEntry>  m_files;
    int                     m_currentIndex  = -1;
    SortMode                m_sortMode      = SortMode::NameAsc;
    std::wstring            m_pendingStartPath; // preferred file after indexing

    //------------------------------------------------------------------------
    // Phase 5: vertical scroll view state
    //------------------------------------------------------------------------
    ViewMode                m_viewMode        = ViewMode::SingleImage;
    SingleScaleMode         m_singleScaleMode = SingleScaleMode::FitWindow;
    VScrollScaleMode        m_vScrollScaleMode= VScrollScaleMode::FitWidthShrink;
    double                  m_scrollY         = 0.0;
    int                     m_gapPx           = 4;
    int                     m_wheelScrollPx   = 200;
    float                   m_defaultSlotH    = 600.0f;
    std::vector<ImageSlot>  m_slots;

    //------------------------------------------------------------------------
    // Phase 6: LRU cache & prefetch
    //------------------------------------------------------------------------
    ImageCache       m_cache;
    PrefetchManager  m_prefetch;
    int              m_prefetchCount   = 5;
    int              m_threadCount     = 0;    // Phase 8: 0=自動(CPU半分)
    int              m_cacheLimitMB    = 512;  // Phase 8

    //------------------------------------------------------------------------
    // Phase 8: background color / checker
    //------------------------------------------------------------------------
    int              m_bgType          = 0;         // 0=solid, 1=checker
    DWORD            m_bgColorRgb      = 0x1A1A1A;  // [View] BackgroundColor
    DWORD            m_checkerColorA   = 0x808080;  // [View] CheckerColorA
    DWORD            m_checkerColorB   = 0x606060;  // [View] CheckerColorB

    // Phase 8: checker pattern brush (device-dependent)
    ID2D1BitmapBrush* m_pCheckerBrush  = nullptr;

    //------------------------------------------------------------------------
    // Phase 8: configurable key bindings
    //------------------------------------------------------------------------
    UINT             m_keyNext          = VK_RIGHT;  // [Navigation] Key_Next
    UINT             m_keyPrev          = VK_LEFT;   // [Navigation] Key_Prev
    UINT             m_keyToggleView    = static_cast<UINT>('V'); // Key_ToggleView
    int              m_keyPageScrollPct = 50;        // [Navigation] KeyPageScrollPct

    //------------------------------------------------------------------------
    // Phase 8: subfolder depth (cached from config.ini)
    //------------------------------------------------------------------------
    int              m_subfolderDepth   = 0;         // [Folder] SubfolderDepth

    //------------------------------------------------------------------------
    // Phase 7: ファイル操作 宛先パス + ホットキー
    //------------------------------------------------------------------------
    std::wstring  m_movePaths[10];    // [Move] Path1..Path10
    std::wstring  m_copyPaths[10];    // [Copy] Path1..Path10
    HotKey        m_copyHotKeys[10];  // [Copy] Key1..Key10
    HotKey        m_moveHotKeys[10];  // [Move] Key1..Key10

    //------------------------------------------------------------------------
    // Drag-out state (Phase 7.5)
    //------------------------------------------------------------------------
    POINT m_dragStart   = {};
    bool  m_dragPending = false;

    //------------------------------------------------------------------------
    // Background indexer (Phase 2)
    //------------------------------------------------------------------------
    std::thread             m_indexThread;
    std::atomic<bool>       m_cancelIndex{false};
    std::mutex              m_pendingMutex;
    std::vector<FileEntry>  m_pendingFiles;  // staging area for background thread
    std::wstring            m_currentFolder; // folder currently indexed
    bool                    m_isReloading = false; // true when F5 reload in progress

    //------------------------------------------------------------------------
    // Setup helpers
    //------------------------------------------------------------------------
    bool    RegisterWindowClass();
    bool    CreateMainWindow();
    HRESULT InitD2D();
    HRESULT InitWIC();
    void    InitDecoders();

    //------------------------------------------------------------------------
    // Device-dependent resource management
    //------------------------------------------------------------------------
    HRESULT CreateDeviceResources();
    void    DiscardDeviceResources();

    //------------------------------------------------------------------------
    // Image loading
    //------------------------------------------------------------------------
    HRESULT LoadImageBitmap(const std::wstring& path);

    //------------------------------------------------------------------------
    // File management (Phase 2)
    //------------------------------------------------------------------------
    void OpenFolderDialog();
    void OpenPath(const std::wstring& path);
    void StartIndexing(const std::wstring& folder);
    void ReloadFolder();
    void StopIndexer();
    void IndexerThread(std::wstring folder, int maxDepth);
    void IndexFolderRecurse(const std::wstring& dir, int depth, int maxDepth,
                            std::vector<FileEntry>& out);
    void SortFileList();
    void NavigateTo(int index);

    // Phase 5: vertical scroll view
    void    SwitchViewMode(ViewMode mode);
    void    RenderSingleImage();
    void    RenderVerticalScroll();
    void    ClearSlots();
    void    EnsureBitmapLoaded(int index);
    void    ReleaseOffscreenBitmaps(int firstKeep, int lastKeep);
    float   GetSlotDisplayHeight(int index) const;
    float   GetSlotDisplayWidth(int index) const;
    double  GetImageY(int index) const;
    double  GetTotalVirtualHeight() const;
    void    ScrollBy(double dy);
    void    ScrollToImage(int index);
    int     FindFocusImage() const;
    void    ClampScrollY();
    void    UpdateViewMenu();

    // Phase 7.5: OLE drag-out
    void    StartDragDrop();
    void    UpdateSortMenu();

    // Phase 7: ファイル操作
    void    LoadFileOperationPaths();
    void    MoveCurrentImage(int slot);   // slot: 0-based (0=Path1, 9=Path10)
    void    CopyCurrentImage(int slot);   // slot: 0-based
    void    ShowContextMenu(int x, int y);

    //------------------------------------------------------------------------
    // Phase 6: cache / prefetch helpers
    //------------------------------------------------------------------------
    void TriggerPrefetch();

    //------------------------------------------------------------------------
    // Rendering / UI helpers
    //------------------------------------------------------------------------
    void        Render();
    void        RenderTitleBar();
    void        UpdateTitle();
    void        UpdateTrackBar();
    D2D1_SIZE_U GetImageAreaSize() const;
    void        SetTopUIVisible(bool visible);
    void        SetBottomUIVisible(bool visible);
    void        StartMouseTracking();
    void        StartNcMouseTracking();

    //------------------------------------------------------------------------
    // Phase 8: settings dialog
    //------------------------------------------------------------------------
    void ShowSettingsDialog();
    void WriteAllSettings() const;
    HRESULT CreateCheckerBrush();
    static UINT             ParseVirtualKey(const wchar_t* name);
    static std::wstring     FormatVirtualKey(UINT vk);
    static HotKey           ParseHotKey(const wchar_t* text);
    void InitDefaultHotKeys();  // [Copy]/[Move] スロットにデフォルトキーを設定

    //------------------------------------------------------------------------
    // Window layout (config.ini [Window])
    //------------------------------------------------------------------------
    void LoadWindowLayout(int& x, int& y, int& cx, int& cy) const;
    void SaveWindowLayout() const;

    //------------------------------------------------------------------------
    // Window procedure
    //------------------------------------------------------------------------
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg,
                                    WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
};
