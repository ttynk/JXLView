#include "pch.h"
#include "ImageDecoder.h"

// libwebp
#include <webp/decode.h>

// libjxl
#include <jxl/decode.h>
#include <jxl/thread_parallel_runner.h>

//=============================================================================
// 内部ヘルパー: ファイル全体をバッファに読み込む
//=============================================================================
static HRESULT ReadFileToBuffer(const std::wstring& path,
                                std::vector<uint8_t>& out)
{
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING,
                               FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE)
        return HRESULT_FROM_WIN32(GetLastError());

    LARGE_INTEGER sz = {};
    bool ok = !!GetFileSizeEx(hFile, &sz);
    if (!ok || sz.QuadPart > 512LL * 1024 * 1024)   // 512 MB 上限
    {
        CloseHandle(hFile);
        return ok ? E_OUTOFMEMORY : E_FAIL;
    }

    out.resize(static_cast<size_t>(sz.QuadPart));
    DWORD read = 0;
    ok = !!ReadFile(hFile, out.data(), static_cast<DWORD>(out.size()), &read, nullptr);
    CloseHandle(hFile);
    return (ok && read == static_cast<DWORD>(out.size())) ? S_OK : E_FAIL;
}

//=============================================================================
// 内部ヘルパー: IWICBitmapSource を GUID_WICPixelFormat32bppPBGRA に変換する
//=============================================================================
static HRESULT ConvertToPBGRA(IWICImagingFactory* pWIC,
                               IWICBitmapSource*   pSrc,
                               IWICBitmapSource**  ppOut)
{
    *ppOut = nullptr;

    WICPixelFormatGUID srcFmt = {};
    HRESULT hr = pSrc->GetPixelFormat(&srcFmt);
    if (FAILED(hr)) return hr;

    if (srcFmt == GUID_WICPixelFormat32bppPBGRA)
    {
        pSrc->AddRef();
        *ppOut = pSrc;
        return S_OK;
    }

    IWICFormatConverter* pConv = nullptr;
    hr = pWIC->CreateFormatConverter(&pConv);
    if (SUCCEEDED(hr))
        hr = pConv->Initialize(pSrc,
                               GUID_WICPixelFormat32bppPBGRA,
                               WICBitmapDitherTypeNone,
                               nullptr, 0.0f,
                               WICBitmapPaletteTypeMedianCut);
    if (SUCCEEDED(hr)) { *ppOut = pConv; pConv = nullptr; }
    SafeRelease(pConv);
    return hr;
}

//=============================================================================
// DecoderFactory
//=============================================================================
void DecoderFactory::Register(std::unique_ptr<IImageDecoder> decoder)
{
    m_decoders.push_back(std::move(decoder));
}

IImageDecoder* DecoderFactory::FindDecoder(const std::wstring& path) const
{
    const wchar_t* ext = PathFindExtensionW(path.c_str());
    for (const auto& d : m_decoders)
        if (d->CanDecode(ext))
            return d.get();
    return nullptr;
}

//=============================================================================
// WicImageDecoder
//=============================================================================
bool WicImageDecoder::CanDecode(const wchar_t* ext) const
{
    // WebP と JXL は専用デコーダが担当するためここでは除外しない
    // (登録順により専用デコーダが優先される)
    static const wchar_t* kExts[] = {
        L".jpg", L".jpeg", L".png", L".bmp",
        L".gif", L".tif", L".tiff", L".ico"
    };
    for (const wchar_t* e : kExts)
        if (_wcsicmp(ext, e) == 0) return true;
    return false;
}

HRESULT WicImageDecoder::Decode(const std::wstring& path,
                                IWICImagingFactory* pWIC,
                                UINT64              maxPixels,
                                IWICBitmapSource**  ppSource)
{
    *ppSource = nullptr;

    IWICBitmapDecoder*     pDecoder = nullptr;
    IWICBitmapFrameDecode* pFrame   = nullptr;

    HRESULT hr = pWIC->CreateDecoderFromFilename(
        path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, &pDecoder);

    if (SUCCEEDED(hr))
        hr = pDecoder->GetFrame(0, &pFrame);

    // MaxPixels チェック
    if (SUCCEEDED(hr) && maxPixels > 0)
    {
        UINT w = 0, h = 0;
        if (SUCCEEDED(pFrame->GetSize(&w, &h)) &&
            static_cast<UINT64>(w) * h > maxPixels)
        {
            hr = E_IMAGE_TOO_LARGE;
        }
    }

    if (SUCCEEDED(hr))
        hr = ConvertToPBGRA(pWIC, pFrame, ppSource);

    SafeRelease(pFrame);
    SafeRelease(pDecoder);
    return hr;
}

//=============================================================================
// WebpImageDecoder
//=============================================================================
bool WebpImageDecoder::CanDecode(const wchar_t* ext) const
{
    return _wcsicmp(ext, L".webp") == 0;
}

HRESULT WebpImageDecoder::Decode(const std::wstring& path,
                                 IWICImagingFactory* pWIC,
                                 UINT64              maxPixels,
                                 IWICBitmapSource**  ppSource)
{
    *ppSource = nullptr;

    std::vector<uint8_t> fileBuf;
    HRESULT hr = ReadFileToBuffer(path, fileBuf);
    if (FAILED(hr)) return hr;

    // デコード前に解像度だけ取得して MaxPixels チェック
    int w = 0, h = 0;
    if (!WebPGetInfo(fileBuf.data(), fileBuf.size(), &w, &h) || w <= 0 || h <= 0)
        return E_FAIL;

    if (maxPixels > 0 && static_cast<UINT64>(w) * h > maxPixels)
        return E_IMAGE_TOO_LARGE;

    // RGBA デコード
    uint8_t* rgba = WebPDecodeRGBA(fileBuf.data(), fileBuf.size(), &w, &h);
    if (!rgba) return E_FAIL;

    // IWICBitmap 生成 (RGBA チャネル順)
    IWICBitmap* pBmp = nullptr;
    hr = pWIC->CreateBitmapFromMemory(
        static_cast<UINT>(w),
        static_cast<UINT>(h),
        GUID_WICPixelFormat32bppRGBA,
        static_cast<UINT>(w * 4),               // stride
        static_cast<UINT>(w * 4 * h),           // バッファサイズ
        rgba,
        &pBmp);
    WebPFree(rgba);

    if (FAILED(hr)) return hr;

    hr = ConvertToPBGRA(pWIC, pBmp, ppSource);
    SafeRelease(pBmp);
    return hr;
}

//=============================================================================
// JxlImageDecoder
//=============================================================================
bool JxlImageDecoder::CanDecode(const wchar_t* ext) const
{
    return _wcsicmp(ext, L".jxl") == 0;
}

HRESULT JxlImageDecoder::Decode(const std::wstring& path,
                                IWICImagingFactory* pWIC,
                                UINT64              maxPixels,
                                IWICBitmapSource**  ppSource)
{
    *ppSource = nullptr;

    std::vector<uint8_t> fileBuf;
    HRESULT hr = ReadFileToBuffer(path, fileBuf);
    if (FAILED(hr)) return hr;

    ::JxlDecoder* dec = JxlDecoderCreate(nullptr);
    if (!dec) return E_OUTOFMEMORY;

    JxlPixelFormat    fmt   = { 4, JXL_TYPE_UINT8, JXL_NATIVE_ENDIAN, 0 };
    JxlBasicInfo      info  = {};
    std::vector<uint8_t> pixels;
    hr = E_FAIL;

    if (JxlDecoderSubscribeEvents(dec,
            JXL_DEC_BASIC_INFO | JXL_DEC_FULL_IMAGE) == JXL_DEC_SUCCESS
        && JxlDecoderSetInput(dec, fileBuf.data(), fileBuf.size())
               == JXL_DEC_SUCCESS)
    {
        JxlDecoderCloseInput(dec);
        bool keepGoing = true;
        while (keepGoing)
        {
            JxlDecoderStatus s = JxlDecoderProcessInput(dec);
            if (s == JXL_DEC_BASIC_INFO)
            {
                if (JxlDecoderGetBasicInfo(dec, &info) != JXL_DEC_SUCCESS)
                {
                    keepGoing = false;
                }
                else if (maxPixels > 0 &&
                         static_cast<UINT64>(info.xsize) * info.ysize > maxPixels)
                {
                    hr = E_IMAGE_TOO_LARGE;
                    keepGoing = false;
                }
            }
            else if (s == JXL_DEC_NEED_IMAGE_OUT_BUFFER)
            {
                size_t bufSz = 0;
                if (JxlDecoderImageOutBufferSize(dec, &fmt, &bufSz) != JXL_DEC_SUCCESS)
                    keepGoing = false;
                else
                {
                    pixels.resize(bufSz);
                    if (JxlDecoderSetImageOutBuffer(dec, &fmt,
                            pixels.data(), bufSz) != JXL_DEC_SUCCESS)
                        keepGoing = false;
                }
            }
            else if (s == JXL_DEC_FULL_IMAGE)
            {
                hr = S_OK;
                keepGoing = false;
            }
            else if (s == JXL_DEC_SUCCESS)
            {
                if (!pixels.empty()) hr = S_OK;
                keepGoing = false;
            }
            else if (s == JXL_DEC_ERROR || s == JXL_DEC_NEED_MORE_INPUT)
            {
                keepGoing = false;
            }
        }
    }

    JxlDecoderDestroy(dec);

    if (FAILED(hr)) return hr;
    if (pixels.empty() || info.xsize == 0 || info.ysize == 0) return E_FAIL;

    IWICBitmap* pBmp = nullptr;
    hr = pWIC->CreateBitmapFromMemory(
        info.xsize, info.ysize,
        GUID_WICPixelFormat32bppRGBA,
        info.xsize * 4,
        static_cast<UINT>(pixels.size()),
        pixels.data(), &pBmp);

    if (SUCCEEDED(hr))
    {
        hr = ConvertToPBGRA(pWIC, pBmp, ppSource);
        SafeRelease(pBmp);
    }
    return hr;
}