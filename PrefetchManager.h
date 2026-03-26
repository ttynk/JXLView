#pragma once
#include "pch.h"
#include "ImageDecoder.h"

//=============================================================================
// バックグラウンドデコード結果 (Phase 6)
//=============================================================================
struct DecodeResult
{
    std::wstring         path;
    std::vector<uint8_t> pixels;    // PBGRA pre-multiplied
    UINT                 width   = 0;
    UINT                 height  = 0;
    UINT                 stride  = 0;
    bool                 success = false;
};

//=============================================================================
// プリフェッチスレッドプール (Phase 6)
//
// バックグラウンドスレッドで画像をデコードし、PostMessage で UI に通知する。
// ワーカーは生ピクセルバッファまでデコードし、ID2D1Bitmap の生成は UI スレッドが担う。
//=============================================================================
class PrefetchManager
{
public:
    PrefetchManager();
    ~PrefetchManager();

    // ワーカースレッドを起動。UI スレッドから呼ぶ。
    void Start(int threadCount, HWND hwnd, UINT notifyMsg,
               DecoderFactory* pDecoders, UINT64 maxPixels);

    // 全ワーカーを停止しキューをクリア。
    void Stop();

    // プリフェッチ対象を更新。paths[0] が最高優先度。
    // 既存タスクは破棄される。
    void UpdatePrefetch(const std::vector<std::wstring>& paths);

    // 完了した結果をひとつ取り出す (UI スレッドから呼ぶ)。
    bool PopResult(DecodeResult& out);

private:
    void WorkerThread();

    struct Task
    {
        std::wstring path;
        int          priority   = 0;   // 小さいほど優先度高
        int          generation = 0;

        bool operator>(const Task& o) const { return priority > o.priority; }
    };

    HWND            m_hwnd       = nullptr;
    UINT            m_notifyMsg  = 0;
    DecoderFactory* m_pDecoders  = nullptr;
    UINT64          m_maxPixels  = 0;

    std::vector<std::thread>   m_workers;
    std::atomic<bool>          m_stop{false};
    std::atomic<int>           m_generation{0};

    mutable std::mutex         m_taskMutex;
    std::condition_variable    m_taskCV;
    std::priority_queue<Task, std::vector<Task>, std::greater<Task>> m_taskQueue;

    std::mutex                 m_resultMutex;
    std::queue<DecodeResult>   m_resultQueue;
};
