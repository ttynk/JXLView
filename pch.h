#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wincodec.h>
#include <shlwapi.h>
#include <shellapi.h>       // DragAcceptFiles, WM_DROPFILES
#include <shlobj.h>         // IFileOpenDialog
#include <windowsx.h>       // GET_X_LPARAM / GET_Y_LPARAM
#include <commctrl.h>       // TrackBar (Common Controls)
#include <dwmapi.h>         // DwmExtendFrameIntoClientArea
#pragma comment(lib, "dwmapi.lib")

#include <string>
#include <vector>
#include <list>
#include <unordered_map>
#include <queue>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <memory>

// COM pointer release helper
template<class T>
inline void SafeRelease(T*& p)
{
    if (p != nullptr)
    {
        p->Release();
        p = nullptr;
    }
}
