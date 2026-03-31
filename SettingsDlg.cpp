#include "pch.h"
#include "SettingsDlg.h"
#include "resource.h"
#include <commdlg.h>
#include <prsht.h>

// ─────────────────────────────────────────────────────────────────────────────
// VirtualKey name  ↔  UINT  conversion helpers
// ─────────────────────────────────────────────────────────────────────────────

namespace
{
    struct VkEntry { const wchar_t* name; UINT vk; };

    constexpr VkEntry kVkTable[] = {
        { L"VK_LEFT",    VK_LEFT    }, { L"VK_RIGHT",  VK_RIGHT  },
        { L"VK_UP",      VK_UP      }, { L"VK_DOWN",   VK_DOWN   },
        { L"VK_PRIOR",   VK_PRIOR   }, { L"VK_NEXT",   VK_NEXT   },
        { L"VK_HOME",    VK_HOME    }, { L"VK_END",    VK_END    },
        { L"VK_INSERT",  VK_INSERT  }, { L"VK_DELETE", VK_DELETE },
        { L"VK_RETURN",  VK_RETURN  }, { L"VK_SPACE",  VK_SPACE  },
        { L"VK_ESCAPE",  VK_ESCAPE  }, { L"VK_TAB",    VK_TAB    },
        { L"VK_BACK",    VK_BACK    },
        { L"VK_F1",  VK_F1  }, { L"VK_F2",  VK_F2  }, { L"VK_F3",  VK_F3  },
        { L"VK_F4",  VK_F4  }, { L"VK_F5",  VK_F5  }, { L"VK_F6",  VK_F6  },
        { L"VK_F7",  VK_F7  }, { L"VK_F8",  VK_F8  }, { L"VK_F9",  VK_F9  },
        { L"VK_F10", VK_F10 }, { L"VK_F11", VK_F11 }, { L"VK_F12", VK_F12 },
    };
} // namespace

UINT ParseVirtualKey(const wchar_t* name)
{
    if (!name || !name[0]) return 0;

    // Single char: A-Z or 0-9
    if (name[1] == L'\0')
    {
        wchar_t c = towupper(name[0]);
        if (c >= L'A' && c <= L'Z') return static_cast<UINT>(c);
        if (c >= L'0' && c <= L'9') return static_cast<UINT>(c);
    }

    for (const auto& e : kVkTable)
        if (_wcsicmp(name, e.name) == 0) return e.vk;

    // Numeric hex e.g. "0x27"
    wchar_t* end = nullptr;
    const UINT raw = static_cast<UINT>(wcstoul(name, &end, 0));
    if (end && end != name) return raw;

    return 0;
}

std::wstring FormatVirtualKey(UINT vk)
{
    if (vk >= static_cast<UINT>('A') && vk <= static_cast<UINT>('Z'))
        return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= static_cast<UINT>('0') && vk <= static_cast<UINT>('9'))
        return std::wstring(1, static_cast<wchar_t>(vk));

    for (const auto& e : kVkTable)
        if (e.vk == vk) return e.name;

    wchar_t buf[12];
    swprintf_s(buf, L"0x%02X", vk);
    return buf;
}

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

// Update a color-selection button label: "変更(&X)...  #RRGGBB"
static void SetColorBtnLabel(HWND hwndDlg, int btnId, DWORD rgb)
{
    wchar_t text[32];
    swprintf_s(text, L"#%06lX  変更...", rgb);
    SetDlgItemTextW(hwndDlg, btnId, text);
}

// Open ChooseColorW, update the DWORD and button label on success.
// Returns true if the user confirmed.
static bool PickColor(HWND hwndDlg, int btnId, DWORD& colorRgb)
{
    static COLORREF aCustColors[16] = {};

    const COLORREF init = RGB(
        static_cast<BYTE>((colorRgb >> 16) & 0xFF),
        static_cast<BYTE>((colorRgb >>  8) & 0xFF),
        static_cast<BYTE>( colorRgb        & 0xFF));

    CHOOSECOLORW cc  = {};
    cc.lStructSize   = sizeof(cc);
    cc.hwndOwner     = hwndDlg;
    cc.rgbResult     = init;
    cc.lpCustColors  = aCustColors;
    cc.Flags         = CC_FULLOPEN | CC_RGBINIT;

    if (!ChooseColorW(&cc)) return false;

    const COLORREF r = cc.rgbResult;
    colorRgb = (static_cast<DWORD>(GetRValue(r)) << 16)
             | (static_cast<DWORD>(GetGValue(r)) <<  8)
             |  static_cast<DWORD>(GetBValue(r));
    SetColorBtnLabel(hwndDlg, btnId, colorRgb);
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// IDD_KEY_CAPTURE  –  モーダルキャプチャダイアログ
// ─────────────────────────────────────────────────────────────────────────────

struct KeyCaptureParam { UINT vk; };

static INT_PTR CALLBACK KeyCaptureDlgProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        auto* p = reinterpret_cast<KeyCaptureParam*>(lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(p));
        SetDlgItemTextW(hwnd, IDC_STATIC_KEY_CURRENT, FormatVirtualKey(p->vk).c_str());
        return TRUE;
    }
    case WM_KEYDOWN:
    {
        // Ignore lone modifier keys
        switch (wParam) {
        case VK_SHIFT: case VK_CONTROL: case VK_MENU:
        case VK_LSHIFT: case VK_RSHIFT:
        case VK_LCONTROL: case VK_RCONTROL:
        case VK_LMENU: case VK_RMENU:
        case VK_CAPITAL: case VK_NUMLOCK: case VK_SCROLL:
        case VK_LWIN: case VK_RWIN:
            return TRUE;
        default:
            break;
        }
        auto* p = reinterpret_cast<KeyCaptureParam*>(
            GetWindowLongPtrW(hwnd, DWLP_USER));
        if (p) p->vk = static_cast<UINT>(wParam);
        SetDlgItemTextW(hwnd, IDC_STATIC_KEY_CURRENT,
            FormatVirtualKey(static_cast<UINT>(wParam)).c_str());
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
            EndDialog(hwnd, LOWORD(wParam));
        return TRUE;
    }
    return FALSE;
}

// Capture a key: returns true and updates `vk` on OK.
static bool CaptureKey(HWND hwndParent, UINT& vk)
{
    KeyCaptureParam param{ vk };
    const INT_PTR res = DialogBoxParamW(
        GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(IDD_KEY_CAPTURE),
        hwndParent,
        KeyCaptureDlgProc,
        reinterpret_cast<LPARAM>(&param));
    if (res == IDOK) { vk = param.vk; return true; }
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// Page 1: IDD_SETTINGS_VIEW
// ─────────────────────────────────────────────────────────────────────────────

static INT_PTR CALLBACK ViewPageProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        auto* pPsp  = reinterpret_cast<LPPROPSHEETPAGEW>(lParam);
        auto* pData = reinterpret_cast<SettingsData*>(pPsp->lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(pData));

        // 表示モード
        CheckDlgButton(hwnd,
            pData->viewMode == ViewMode::VerticalScroll
                ? IDC_RADIO_VSCROLL : IDC_RADIO_SINGLE,
            BST_CHECKED);

        // スケール (1枚表示)
        CheckDlgButton(hwnd,
            pData->singleScaleMode == SingleScaleMode::FitWindowShrink
                ? IDC_RADIO_SCALE_FIT_WIN_SHR : IDC_RADIO_SCALE_FIT_WINDOW,
            BST_CHECKED);

        // スケール (縦スクロール)
        CheckDlgButton(hwnd,
            pData->vScrollScaleMode == VScrollScaleMode::FitWidth
                ? IDC_RADIO_SCALE_FIT_WIDTH : IDC_RADIO_SCALE_FIT_WID_SHR,
            BST_CHECKED);

        // 背景
        CheckDlgButton(hwnd,
            pData->bgType == 1
                ? IDC_RADIO_BG_CHECKER : IDC_RADIO_BG_SOLID,
            BST_CHECKED);

        SetColorBtnLabel(hwnd, IDC_BTN_BGCOLOR,   pData->bgColorRgb);
        SetColorBtnLabel(hwnd, IDC_BTN_CHECKER_A, pData->checkerColorA);
        SetColorBtnLabel(hwnd, IDC_BTN_CHECKER_B, pData->checkerColorB);

        // 画像間スペース Spin
        HWND hSpin = GetDlgItem(hwnd, IDC_SPIN_GAP);
        SendMessageW(hSpin, UDM_SETRANGE32, 0, 100);
        SetDlgItemInt(hwnd, IDC_EDIT_GAP, static_cast<UINT>(pData->gapPx), FALSE);
        return TRUE;
    }
    case WM_COMMAND:
    {
        auto* pData = reinterpret_cast<SettingsData*>(
            GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!pData) return FALSE;
        switch (LOWORD(wParam))
        {
        case IDC_BTN_BGCOLOR:
            PickColor(hwnd, IDC_BTN_BGCOLOR, pData->bgColorRgb);
            break;
        case IDC_BTN_CHECKER_A:
            PickColor(hwnd, IDC_BTN_CHECKER_A, pData->checkerColorA);
            break;
        case IDC_BTN_CHECKER_B:
            PickColor(hwnd, IDC_BTN_CHECKER_B, pData->checkerColorB);
            break;
        }
        return TRUE;
    }
    case WM_NOTIFY:
    {
        auto* pHdr  = reinterpret_cast<LPNMHDR>(lParam);
        if (pHdr->code == PSN_APPLY)
        {
            auto* pData = reinterpret_cast<SettingsData*>(
                GetWindowLongPtrW(hwnd, DWLP_USER));
            if (pData)
            {
                pData->viewMode =
                    IsDlgButtonChecked(hwnd, IDC_RADIO_VSCROLL)
                        ? ViewMode::VerticalScroll : ViewMode::SingleImage;
                pData->singleScaleMode =
                    IsDlgButtonChecked(hwnd, IDC_RADIO_SCALE_FIT_WIN_SHR)
                        ? SingleScaleMode::FitWindowShrink
                        : SingleScaleMode::FitWindow;
                pData->vScrollScaleMode =
                    IsDlgButtonChecked(hwnd, IDC_RADIO_SCALE_FIT_WIDTH)
                        ? VScrollScaleMode::FitWidth
                        : VScrollScaleMode::FitWidthShrink;
                pData->bgType =
                    IsDlgButtonChecked(hwnd, IDC_RADIO_BG_CHECKER) ? 1 : 0;
                pData->gapPx =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_GAP, nullptr, FALSE));
            }
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// ─────────────────────────────────────────────────────────────────────────────
// Page 2: IDD_SETTINGS_CONTROLS
// ─────────────────────────────────────────────────────────────────────────────

static INT_PTR CALLBACK ControlsPageProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        auto* pPsp  = reinterpret_cast<LPPROPSHEETPAGEW>(lParam);
        auto* pData = reinterpret_cast<SettingsData*>(pPsp->lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(pData));

        // ホイールスクロール量
        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_WHEEL_PX),
            UDM_SETRANGE32, 1, 5000);
        SetDlgItemInt(hwnd, IDC_EDIT_WHEEL_PX,
            static_cast<UINT>(pData->wheelScrollPx), FALSE);

        // ページスクロール %
        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_PAGE_PCT),
            UDM_SETRANGE32, 1, 100);
        SetDlgItemInt(hwnd, IDC_EDIT_PAGE_PCT,
            static_cast<UINT>(pData->keyPageScrollPct), FALSE);

        // キーバインド表示
        SetDlgItemTextW(hwnd, IDC_EDIT_KEY_NEXT,
            FormatVirtualKey(pData->keyNext).c_str());
        SetDlgItemTextW(hwnd, IDC_EDIT_KEY_PREV,
            FormatVirtualKey(pData->keyPrev).c_str());
        SetDlgItemTextW(hwnd, IDC_EDIT_KEY_TOGGLE,
            FormatVirtualKey(pData->keyToggleView).c_str());

        return TRUE;
    }
    case WM_COMMAND:
    {
        auto* pData = reinterpret_cast<SettingsData*>(
            GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!pData) return FALSE;
        switch (LOWORD(wParam))
        {
        case IDC_BTN_KEY_NEXT:
            if (CaptureKey(hwnd, pData->keyNext))
                SetDlgItemTextW(hwnd, IDC_EDIT_KEY_NEXT,
                    FormatVirtualKey(pData->keyNext).c_str());
            break;
        case IDC_BTN_KEY_PREV:
            if (CaptureKey(hwnd, pData->keyPrev))
                SetDlgItemTextW(hwnd, IDC_EDIT_KEY_PREV,
                    FormatVirtualKey(pData->keyPrev).c_str());
            break;
        case IDC_BTN_KEY_TOGGLE:
            if (CaptureKey(hwnd, pData->keyToggleView))
                SetDlgItemTextW(hwnd, IDC_EDIT_KEY_TOGGLE,
                    FormatVirtualKey(pData->keyToggleView).c_str());
            break;
        }
        return TRUE;
    }
    case WM_NOTIFY:
    {
        auto* pHdr = reinterpret_cast<LPNMHDR>(lParam);
        if (pHdr->code == PSN_APPLY)
        {
            auto* pData = reinterpret_cast<SettingsData*>(
                GetWindowLongPtrW(hwnd, DWLP_USER));
            if (pData)
            {
                BOOL ok = FALSE;
                const int wheel =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_WHEEL_PX, &ok, FALSE));
                if (ok && wheel >= 1) pData->wheelScrollPx = wheel;

                const int pct =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_PAGE_PCT, &ok, FALSE));
                if (ok && pct >= 1 && pct <= 100) pData->keyPageScrollPct = pct;
                // keyNext/keyPrev/keyToggleView are updated live via CaptureKey
            }
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// ─────────────────────────────────────────────────────────────────────────────
// Page 3: IDD_SETTINGS_PERF
// ─────────────────────────────────────────────────────────────────────────────

static INT_PTR CALLBACK PerfPageProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        auto* pPsp  = reinterpret_cast<LPPROPSHEETPAGEW>(lParam);
        auto* pData = reinterpret_cast<SettingsData*>(pPsp->lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(pData));

        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_PREFETCH),
            UDM_SETRANGE32, 0, 50);
        SetDlgItemInt(hwnd, IDC_EDIT_PREFETCH,
            static_cast<UINT>(pData->prefetchCount), FALSE);

        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_THREADS),
            UDM_SETRANGE32, 0, 64);
        SetDlgItemInt(hwnd, IDC_EDIT_THREADS,
            static_cast<UINT>(pData->threadCount), FALSE);

        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_CACHE_MB),
            UDM_SETRANGE32, 64, 16384);
        SetDlgItemInt(hwnd, IDC_EDIT_CACHE_MB,
            static_cast<UINT>(pData->cacheLimitMB), FALSE);

        return TRUE;
    }
    case WM_NOTIFY:
    {
        auto* pHdr = reinterpret_cast<LPNMHDR>(lParam);
        if (pHdr->code == PSN_APPLY)
        {
            auto* pData = reinterpret_cast<SettingsData*>(
                GetWindowLongPtrW(hwnd, DWLP_USER));
            if (pData)
            {
                BOOL ok = FALSE;
                const int pf =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_PREFETCH, &ok, FALSE));
                if (ok && pf >= 0) pData->prefetchCount = pf;

                const int th =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_THREADS, &ok, FALSE));
                if (ok && th >= 0) pData->threadCount = th;

                const int mb =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_CACHE_MB, &ok, FALSE));
                if (ok && mb >= 1) pData->cacheLimitMB = mb;
            }
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// ─────────────────────────────────────────────────────────────────────────────
// Page 4: IDD_SETTINGS_FOLDER
// ─────────────────────────────────────────────────────────────────────────────

static INT_PTR CALLBACK FolderPageProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        auto* pPsp  = reinterpret_cast<LPPROPSHEETPAGEW>(lParam);
        auto* pData = reinterpret_cast<SettingsData*>(pPsp->lParam);
        SetWindowLongPtrW(hwnd, DWLP_USER, reinterpret_cast<LONG_PTR>(pData));

        SendMessageW(GetDlgItem(hwnd, IDC_SPIN_SUBFOLDER),
            UDM_SETRANGE32, 0, 10);
        SetDlgItemInt(hwnd, IDC_EDIT_SUBFOLDER,
            static_cast<UINT>(pData->subfolderDepth), FALSE);

        // Sort combo
        HWND hCombo = GetDlgItem(hwnd, IDC_COMBO_SORT);
        SendMessageW(hCombo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"ファイル名 昇順"));
        SendMessageW(hCombo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"ファイル名 降順"));
        SendMessageW(hCombo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"作成日時 昇順"));
        SendMessageW(hCombo, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"作成日時 降順"));

        int sel = 0;
        switch (pData->defaultSort) {
        case SortMode::NameDesc: sel = 1; break;
        case SortMode::DateAsc:  sel = 2; break;
        case SortMode::DateDesc: sel = 3; break;
        default: sel = 0; break;
        }
        SendMessageW(hCombo, CB_SETCURSEL, static_cast<WPARAM>(sel), 0);

        return TRUE;
    }
    case WM_NOTIFY:
    {
        auto* pHdr = reinterpret_cast<LPNMHDR>(lParam);
        if (pHdr->code == PSN_APPLY)
        {
            auto* pData = reinterpret_cast<SettingsData*>(
                GetWindowLongPtrW(hwnd, DWLP_USER));
            if (pData)
            {
                BOOL ok = FALSE;
                const int depth =
                    static_cast<int>(GetDlgItemInt(hwnd, IDC_EDIT_SUBFOLDER, &ok, FALSE));
                if (ok && depth >= 0 && depth <= 10)
                    pData->subfolderDepth = depth;

                const int sel = static_cast<int>(
                    SendMessageW(GetDlgItem(hwnd, IDC_COMBO_SORT),
                        CB_GETCURSEL, 0, 0));
                switch (sel) {
                case 1: pData->defaultSort = SortMode::NameDesc; break;
                case 2: pData->defaultSort = SortMode::DateAsc;  break;
                case 3: pData->defaultSort = SortMode::DateDesc; break;
                default: pData->defaultSort = SortMode::NameAsc; break;
                }
            }
            SetWindowLongPtrW(hwnd, DWLP_MSGRESULT, PSNRET_NOERROR);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// ─────────────────────────────────────────────────────────────────────────────
// ShowSettingsPropertySheet
// ─────────────────────────────────────────────────────────────────────────────

bool ShowSettingsPropertySheet(HWND hwndParent, HINSTANCE hInst,
                               SettingsData& data)
{
    PROPSHEETPAGEW pages[4] = {};

    auto initPage = [&](PROPSHEETPAGEW& psp, UINT dlgId, DLGPROC proc)
    {
        psp.dwSize      = sizeof(PROPSHEETPAGEW);
        psp.dwFlags     = PSP_DEFAULT;
        psp.hInstance   = hInst;
        psp.pszTemplate = MAKEINTRESOURCEW(dlgId);
        psp.pfnDlgProc  = proc;
        psp.lParam      = reinterpret_cast<LPARAM>(&data);
    };

    initPage(pages[0], IDD_SETTINGS_VIEW,     ViewPageProc);
    initPage(pages[1], IDD_SETTINGS_CONTROLS, ControlsPageProc);
    initPage(pages[2], IDD_SETTINGS_PERF,     PerfPageProc);
    initPage(pages[3], IDD_SETTINGS_FOLDER,   FolderPageProc);

    // Override page titles
    pages[0].dwFlags |= PSP_USETITLE; pages[0].pszTitle = L"表示";
    pages[1].dwFlags |= PSP_USETITLE; pages[1].pszTitle = L"操作";
    pages[2].dwFlags |= PSP_USETITLE; pages[2].pszTitle = L"パフォーマンス";
    pages[3].dwFlags |= PSP_USETITLE; pages[3].pszTitle = L"フォルダ";

    PROPSHEETHEADERW psh = {};
    psh.dwSize      = sizeof(PROPSHEETHEADERW);
    psh.dwFlags     = PSH_PROPSHEETPAGE | PSH_NOAPPLYNOW;
    psh.hwndParent  = hwndParent;
    psh.hInstance   = hInst;
    psh.pszCaption  = L"設定";
    psh.nPages      = 4;
    psh.ppsp        = pages;

    const INT_PTR result = PropertySheetW(&psh);
    return result > 0;   // >0 = OK pressed; 0 or -1 = Cancel / error
}
