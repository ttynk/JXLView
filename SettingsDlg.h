#pragma once
#include "pch.h"
#include "App.h"       // ViewMode, SingleScaleMode, VScrollScaleMode, SortMode

// ─────────────────────────────────────────────────────────────────────────────
// SettingsData  –  App の全設定を PropertySheet との間で受け渡すための POD
// ─────────────────────────────────────────────────────────────────────────────
struct SettingsData
{
    // [View] ─────────────────────────────────────────────────────────────────
    ViewMode         viewMode          = ViewMode::SingleImage;
    SingleScaleMode  singleScaleMode   = SingleScaleMode::FitWindow;
    VScrollScaleMode vScrollScaleMode  = VScrollScaleMode::FitWidthShrink;
    int              bgType            = 0;         // 0=solid, 1=checker
    DWORD            bgColorRgb        = 0x1A1A1A;
    DWORD            checkerColorA     = 0x808080;
    DWORD            checkerColorB     = 0x606060;
    int              gapPx             = 4;

    // [Navigation] ────────────────────────────────────────────────────────────
    int              wheelScrollPx     = 200;
    int              keyPageScrollPct  = 50;
    UINT             keyNext           = VK_RIGHT;
    UINT             keyPrev           = VK_LEFT;
    UINT             keyToggleView     = static_cast<UINT>('V');

    // [Prefetch] ──────────────────────────────────────────────────────────────
    int              prefetchCount     = 5;
    int              threadCount       = 0;   // 0 = auto (half CPU)
    int              cacheLimitMB      = 512;

    // [Folder] ────────────────────────────────────────────────────────────────
    int              subfolderDepth    = 0;
    SortMode         defaultSort       = SortMode::NameAsc;
};

// ─────────────────────────────────────────────────────────────────────────────
// VirtualKey helpers  (used by SettingsDlg.cpp and App.cpp)
// ─────────────────────────────────────────────────────────────────────────────
UINT         ParseVirtualKey(const wchar_t* name);
std::wstring FormatVirtualKey(UINT vk);

// ─────────────────────────────────────────────────────────────────────────────
// Settings property sheet entry-point
// ─────────────────────────────────────────────────────────────────────────────
// Returns true  if the user clicked OK (data is written back).
// Returns false if the user clicked Cancel (data is unchanged).
bool ShowSettingsPropertySheet(HWND hwndParent, HINSTANCE hInst,
                               SettingsData& data);
