#include "pch.h"
#include "PrefetchManager.h"

//=============================================================================
// Construction / Destruction
//=============================================================================

PrefetchManager::PrefetchManager()  = default;
PrefetchManager::~PrefetchManager() { Stop(); }

//=============================================================================
// Start  –  ワーカースレッドプールを起動
//=============================================================================

void PrefetchManager::Start(int threadCount, HWND hwnd, UINT notifyMsg,
                            DecoderFactory* pDecoders, UINT64 maxPixels)
{
    Stop();   // 既存ワーカーがあれば先に停止

    m_hwnd       = hwnd;
    m_notifyMsg  = notifyMsg;
    m_pDecoders  = pDecoders;
    m_maxPixels  = maxPixels;
    m_stop.store(false);

    for (int i = 0; i < threadCount; ++i)
        m_workers.emplace_back(&PrefetchManager::WorkerThread, this);
}

//=============================================================================
// Stop  –  全ワーカーを停止しキューをクリア
//=============================================================================

void PrefetchManager::Stop()
{
    m_stop.store(true);
    m_taskCV.notify_all();

    for (auto& t : m_workers)
    {
        if (t.joinable())
            t.join();
    }
    m_workers.clear();

    // タスクキュークリア
    {
        std::lock_guard<std::mutex> lk(m_taskMutex);
        decltype(m_taskQueue) empty;
        m_taskQueue.swap(empty);
    }

    // 結果キュークリア
    {
        std::lock_guard<std::mutex> lk(m_resultMutex);
        while (!m_resultQueue.empty())
            m_resultQueue.pop();
    }

    m_stop.store(false);
}

//=============================================================================
// UpdatePrefetch  –  タスクキューを差し替え
//=============================================================================

void PrefetchManager::UpdatePrefetch(const std::vector<std::wstring>& paths)
{
    std::lock_guard<std::mutex> lk(m_taskMutex);

    // 既存タスクをすべて破棄
    decltype(m_taskQueue) empty;
    m_taskQueue.swap(empty);

    // 世代番号を進める（古いタスク処理中のワーカーが結果を破棄できる）
    const int gen = m_generation.fetch_add(1) + 1;

    for (int i = 0; i < static_cast<int>(paths.size()); ++i)
    {
        Task t;
        t.path       = paths[i];
        t.priority   = i;
        t.generation = gen;
        m_taskQueue.push(std::move(t));
    }

    m_taskCV.notify_all();
}

//=============================================================================
// PopResult  –  完了結果をひとつ取り出す
//=============================================================================

bool PrefetchManager::PopResult(DecodeResult& out)
{
    std::lock_guard<std::mutex> lk(m_resultMutex);
    if (m_resultQueue.empty())
        return false;
    out = std::move(m_resultQueue.front());
    m_resultQueue.pop();
    return true;
}

//=============================================================================
// WorkerThread  –  バックグラウンドデコードワーカー
//=============================================================================

void PrefetchManager::WorkerThread()
{
    // スレッドごとに COM 初期化 & WIC ファクトリ生成
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hrInit))
        return;

    IWICImagingFactory* pWIC = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                     CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&pWIC));

    while (!m_stop.load())
    {
        Task task;
        {
            std::unique_lock<std::mutex> lk(m_taskMutex);
            m_taskCV.wait(lk, [this] {
                return m_stop.load() || !m_taskQueue.empty();
            });
            if (m_stop.load())
                break;
            task = m_taskQueue.top();
            m_taskQueue.pop();
        }

        // 世代が古いタスクはスキップ
        if (task.generation != m_generation.load())
            continue;

        // デコード
        DecodeResult result;
        result.path = task.path;

        if (pWIC && m_pDecoders)
        {
            IImageDecoder* pDec = m_pDecoders->FindDecoder(task.path);
            if (pDec)
            {
                IWICBitmapSource* pSource = nullptr;
                HRESULT hr = pDec->Decode(task.path, pWIC, m_maxPixels, &pSource);
                if (SUCCEEDED(hr) && pSource)
                {
                    UINT w = 0, h = 0;
                    pSource->GetSize(&w, &h);
                    if (w > 0 && h > 0)
                    {
                        result.width  = w;
                        result.height = h;
                        result.stride = w * 4;
                        result.pixels.resize(
                            static_cast<size_t>(result.stride) * h);

                        WICRect rc = { 0, 0,
                                       static_cast<INT>(w),
                                       static_cast<INT>(h) };
                        hr = pSource->CopyPixels(
                            &rc, result.stride,
                            static_cast<UINT>(result.pixels.size()),
                            result.pixels.data());
                        result.success = SUCCEEDED(hr);
                    }
                }
                SafeRelease(pSource);
            }
        }

        // 結果キューに追加 → UI スレッドに通知
        {
            std::lock_guard<std::mutex> lk(m_resultMutex);
            m_resultQueue.push(std::move(result));
        }
        if (m_hwnd)
            PostMessageW(m_hwnd, m_notifyMsg, 0, 0);
    }

    SafeRelease(pWIC);
    CoUninitialize();
}
