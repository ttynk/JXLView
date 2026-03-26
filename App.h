#pragma once
#include "pch.h"

// Application class encapsulating all Win32 / Direct2D / WIC state for Phase 1.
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
    HINSTANCE m_hInst  = nullptr;
    HWND      m_hwnd   = nullptr;

    //------------------------------------------------------------------------
    // Direct2D  (device-independent)
    //------------------------------------------------------------------------
    ID2D1Factory*          m_pFactory = nullptr;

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
    std::wstring m_imagePath;   // currently loaded image (empty if none)
    std::wstring m_configPath;  // absolute path to config.ini

    //------------------------------------------------------------------------
    // Setup helpers
    //------------------------------------------------------------------------
    bool    RegisterWindowClass();
    bool    CreateMainWindow();   // creates but does NOT show the window
    HRESULT InitD2D();
    HRESULT InitWIC();

    //------------------------------------------------------------------------
    // Device-dependent resource management
    //------------------------------------------------------------------------
    HRESULT CreateDeviceResources();   // idempotent; recreates after device loss
    void    DiscardDeviceResources();  // releases RT and bitmap

    //------------------------------------------------------------------------
    // Image
    //------------------------------------------------------------------------
    // Decodes 'path' via WIC and stores result in m_pBitmap.
    // Requires m_pRT to exist.
    HRESULT LoadImageBitmap(const std::wstring& path);

    //------------------------------------------------------------------------
    // Rendering / UI helpers
    //------------------------------------------------------------------------
    void Render();
    void UpdateTitle();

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
