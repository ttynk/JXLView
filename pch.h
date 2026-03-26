#pragma once

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include <windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <wincodec.h>
#include <shlwapi.h>

#include <string>
#include <cmath>
#include <cstdio>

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
