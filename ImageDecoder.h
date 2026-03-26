#pragma once
#include "pch.h"

// Custom HRESULT: image pixel count exceeds configured MaxPixels limit
#define E_IMAGE_TOO_LARGE  MAKE_HRESULT(SEVERITY_ERROR, FACILITY_ITF, 0x0201)

//=============================================================================
// IImageDecoder  –  デコーダ抽象化インターフェース (Phase 4)
//=============================================================================
class IImageDecoder
{
public:
    virtual ~IImageDecoder() = default;

    // ext: PathFindExtensionW が返す小文字の拡張子 (例: L".webp")
    virtual bool CanDecode(const wchar_t* ext) const = 0;

    // ファイルをデコードし GUID_WICPixelFormat32bppPBGRA の IWICBitmapSource を返す。
    // w * h > maxPixels の場合は E_IMAGE_TOO_LARGE を返す (maxPixels == 0 は無制限)。
    virtual HRESULT Decode(const std::wstring&  path,
                           IWICImagingFactory*  pWIC,
                           UINT64               maxPixels,
                           IWICBitmapSource**   ppSource) = 0;
};

//=============================================================================
// DecoderFactory  –  登録されたデコーダを管理する
//=============================================================================
class DecoderFactory
{
public:
    void           Register(std::unique_ptr<IImageDecoder> decoder);
    // 拡張子に合うデコーダを返す。見つからなければ nullptr。
    IImageDecoder* FindDecoder(const std::wstring& path) const;

private:
    std::vector<std::unique_ptr<IImageDecoder>> m_decoders;
};

//=============================================================================
// WicImageDecoder  –  JPEG / PNG / BMP / GIF (先頭フレーム) / TIFF など
//=============================================================================
class WicImageDecoder : public IImageDecoder
{
public:
    bool    CanDecode(const wchar_t* ext) const override;
    HRESULT Decode(const std::wstring& path,
                   IWICImagingFactory* pWIC,
                   UINT64              maxPixels,
                   IWICBitmapSource**  ppSource) override;
};

//=============================================================================
// WebpImageDecoder  –  libwebp を使用した WebP デコーダ
//=============================================================================
class WebpImageDecoder : public IImageDecoder
{
public:
    bool    CanDecode(const wchar_t* ext) const override;
    HRESULT Decode(const std::wstring& path,
                   IWICImagingFactory* pWIC,
                   UINT64              maxPixels,
                   IWICBitmapSource**  ppSource) override;
};

//=============================================================================
// JxlImageDecoder  –  libjxl を使用した JPEG XL デコーダ (先頭フレーム)
//=============================================================================
class JxlImageDecoder : public IImageDecoder
{
public:
    bool    CanDecode(const wchar_t* ext) const override;
    HRESULT Decode(const std::wstring& path,
                   IWICImagingFactory* pWIC,
                   UINT64              maxPixels,
                   IWICBitmapSource**  ppSource) override;
};
