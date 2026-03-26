#pragma once
#include "pch.h"

//=============================================================================
// LRU 画像キャッシュ (Phase 6)
//
// スレッドセーフ。Get() は AddRef 済みポインタを返す（呼び出し側で Release 必要）。
// Put() はキャッシュ側で AddRef する。上限超過時は LRU 順に自動解放。
//=============================================================================
class ImageCache
{
public:
    ImageCache();
    ~ImageCache();

    void   SetMaxBytes(size_t maxBytes);

    // キャッシュ検索。ヒット時は AddRef 済みビットマップを返す。
    // LRU の先頭に昇格する。ミス時は nullptr。
    ID2D1Bitmap* Get(const std::wstring& path);

    // ビットマップを登録 / 更新。キャッシュ側で AddRef する。
    void Put(const std::wstring& path, ID2D1Bitmap* pBitmap);

    // 特定エントリを削除。
    void Remove(const std::wstring& path);

    // パスがキャッシュに存在するか（LRU 昇格なし）。
    bool Contains(const std::wstring& path) const;

    // 全エントリを解放。
    void Clear();

private:
    struct Node
    {
        std::wstring  key;                 // 正規化済み（小文字）パス
        ID2D1Bitmap*  pBitmap   = nullptr;
        size_t        sizeBytes = 0;
    };

    static std::wstring NormalizePath(const std::wstring& path);
    void Evict();   // m_mutex 保持下で呼ぶ

    std::list<Node> m_lruList;   // front = MRU, back = LRU
    std::unordered_map<std::wstring,
                       std::list<Node>::iterator> m_map;

    size_t         m_totalBytes = 0;
    size_t         m_maxBytes   = 512ULL * 1024 * 1024;
    mutable std::mutex m_mutex;
};
