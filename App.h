#pragma once
#include "pch.h"
#include "ImageDecoder.h"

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
    // Direct2D  (device-independent)
    //------------------------------------------------------------------------
    ID2D1Factory*          m_pFactory  = nullptr;

    //------------------------------------------------------------------------
    // DirectWrite  (device-independent, for error message rendering)
    //------------------------------------------------------------------------
    IDWriteFactory*        m_pDWrite      = nullptr;
    IDWriteTextFormat*     m_pTextFormat  = nullptr;

    //------------------------------------------------------------------------
    // Direct2D  (device-dependent, recreated on device loss)
    //------------------------------------------------------------------------
    ID2D1HwndRenderTarget* m_pRT      = nullptr;
    ID2D1Bitmap*           m_pBitmap  = nullptr;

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
    // Background indexer (Phase 2)
    //------------------------------------------------------------------------
    std::thread             m_indexThread;
    std::atomic<bool>       m_cancelIndex{false};
    std::mutex              m_pendingMutex;
    std::vector<FileEntry>  m_pendingFiles;  // staging area for background thread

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
    void StopIndexer();
    void IndexerThread(std::wstring folder, int maxDepth);
    void IndexFolderRecurse(const std::wstring& dir, int depth, int maxDepth,
                            std::vector<FileEntry>& out);
    void SortFileList();
    void NavigateTo(int index);
    void UpdateSortMenu();

    //------------------------------------------------------------------------
    // Rendering / UI helpers
    //------------------------------------------------------------------------
    void        Render();
    void        UpdateTitle();
    void        UpdateTrackBar();
    D2D1_SIZE_U GetImageAreaSize() const;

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
