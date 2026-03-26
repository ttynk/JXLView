#include "pch.h"
#include "ImageCache.h"

//=============================================================================
// Construction / Destruction
//=============================================================================

ImageCache::ImageCache()  = default;
ImageCache::~ImageCache() { Clear(); }

//=============================================================================
// NormalizePath  –  Windows のパスを小文字に正規化（大文字小文字を無視）
//=============================================================================

std::wstring ImageCache::NormalizePath(const std::wstring& path)
{
    std::wstring lower = path;
    for (auto& c : lower)
        c = towlower(c);
    return lower;
}

//=============================================================================
// SetMaxBytes
//=============================================================================

void ImageCache::SetMaxBytes(size_t maxBytes)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    m_maxBytes = maxBytes;
    Evict();
}

//=============================================================================
// Get  –  キャッシュ検索（MRU に昇格、AddRef 済み）
//=============================================================================

ID2D1Bitmap* ImageCache::Get(const std::wstring& path)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    auto key = NormalizePath(path);
    auto it  = m_map.find(key);
    if (it == m_map.end())
        return nullptr;

    // MRU に昇格
    m_lruList.splice(m_lruList.begin(), m_lruList, it->second);
    it->second->pBitmap->AddRef();
    return it->second->pBitmap;
}

//=============================================================================
// Put  –  ビットマップ登録（キャッシュ側で AddRef）
//=============================================================================

void ImageCache::Put(const std::wstring& path, ID2D1Bitmap* pBitmap)
{
    if (!pBitmap) return;

    std::lock_guard<std::mutex> lk(m_mutex);
    auto key = NormalizePath(path);

    // 既存エントリがあれば先に削除
    auto it = m_map.find(key);
    if (it != m_map.end())
    {
        m_totalBytes -= it->second->sizeBytes;
        SafeRelease(it->second->pBitmap);
        m_lruList.erase(it->second);
        m_map.erase(it);
    }

    // サイズ推定: width * height * 4 (BGRA)
    const D2D1_SIZE_U px = pBitmap->GetPixelSize();
    const size_t sz = static_cast<size_t>(px.width) * px.height * 4;

    Node node;
    node.key       = key;
    node.pBitmap   = pBitmap;
    node.pBitmap->AddRef();
    node.sizeBytes = sz;

    m_lruList.push_front(std::move(node));
    m_map[key] = m_lruList.begin();
    m_totalBytes += sz;

    Evict();
}

//=============================================================================
// Remove
//=============================================================================

void ImageCache::Remove(const std::wstring& path)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    auto key = NormalizePath(path);
    auto it  = m_map.find(key);
    if (it == m_map.end()) return;

    m_totalBytes -= it->second->sizeBytes;
    SafeRelease(it->second->pBitmap);
    m_lruList.erase(it->second);
    m_map.erase(it);
}

//=============================================================================
// Contains  –  存在チェック（LRU 昇格なし）
//=============================================================================

bool ImageCache::Contains(const std::wstring& path) const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_map.count(NormalizePath(path)) > 0;
}

//=============================================================================
// Clear  –  全エントリ解放
//=============================================================================

void ImageCache::Clear()
{
    std::lock_guard<std::mutex> lk(m_mutex);
    for (auto& node : m_lruList)
        SafeRelease(node.pBitmap);
    m_lruList.clear();
    m_map.clear();
    m_totalBytes = 0;
}

//=============================================================================
// Evict  –  上限を超えた分を LRU 順に解放（m_mutex 保持下で呼ぶ）
//=============================================================================

void ImageCache::Evict()
{
    while (m_totalBytes > m_maxBytes && !m_lruList.empty())
    {
        auto& back = m_lruList.back();
        m_totalBytes -= back.sizeBytes;
        m_map.erase(back.key);
        SafeRelease(back.pBitmap);
        m_lruList.pop_back();
    }
}
