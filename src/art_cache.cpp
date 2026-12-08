#include "pch.h"
#include "art_cache.h"

namespace colorfacet {

ArtCache& ArtCache::get() {
    static ArtCache instance;
    return instance;
}

uint32_t ArtCache::bucket_size(int requested_px) {
    if (requested_px <= 96)  return 96;
    if (requested_px <= 160) return 160;
    if (requested_px <= 256) return 256;
    return 384;
}

void ArtCache::start() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_running) return;
    m_running = true;
    m_abort.reset();
    const unsigned num_threads = 2;
    m_workers.reserve(num_threads);
    for (unsigned i = 0; i < num_threads; ++i) {
        m_workers.emplace_back([this]() { worker_loop(); });
    }
}

void ArtCache::stop() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_running) return;
        m_running = false;
        m_abort.abort();
        m_queue.clear();
    }
    m_cv.notify_all();
    for (auto& t : m_workers) {
        if (t.joinable()) t.join();
    }
    m_workers.clear();
    clear();
}

void ArtCache::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_lru.clear();
    m_map.clear();
    m_queue.clear();
    m_in_flight.clear();
}

std::shared_ptr<const DecodedImage> ArtCache::get_or_request(
    const std::string& art_key,
    const metadb_handle_ptr& sample_track,
    ArtType art_type,
    uint32_t target_px,
    HWND notify_hwnd)
{
    if (art_key.empty() || !sample_track.is_valid()) return nullptr;

    CacheKey key{ art_key, art_type, bucket_size(static_cast<int>(target_px)) };

    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_map.find(key);
    if (it != m_map.end()) {
        // Move to front (MRU)
        m_lru.splice(m_lru.begin(), m_lru, it->second);
        return it->second->second;
    }

    if (!m_running) return nullptr;

    if (m_in_flight.find(key) == m_in_flight.end()) {
        m_in_flight.insert(key);
        m_queue.push_front(Job{ std::move(key), sample_track, notify_hwnd });
        while (m_queue.size() > kMaxPendingJobs) {
            m_in_flight.erase(m_queue.back().key);
            m_queue.pop_back();
        }
        m_cv.notify_one();
    }
    return nullptr;
}

void ArtCache::worker_loop() {
    HRESULT hr_co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf()));

    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this]() { return !m_running || !m_queue.empty(); });
            if (!m_running) break;
            job = std::move(m_queue.front());
            m_queue.pop_front();
        }

        auto decoded = decode_track_art(wic.Get(), job.track, job.key.art_type, job.key.bucket_px);

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_in_flight.erase(job.key);
            if (!m_running) break;

            auto existing = m_map.find(job.key);
            if (existing != m_map.end()) {
                m_lru.erase(existing->second);
                m_map.erase(existing);
            }
            m_lru.emplace_front(job.key, decoded);
            m_map[job.key] = m_lru.begin();

            while (m_lru.size() > kMaxCacheEntries) {
                m_map.erase(m_lru.back().first);
                m_lru.pop_back();
            }
        }

        if (job.notify_hwnd && IsWindow(job.notify_hwnd)) {
            PostMessageW(job.notify_hwnd, WM_APP_ART_READY, 0, 0);
        }
    }

    wic.Reset();
    if (SUCCEEDED(hr_co)) {
        CoUninitialize();
    }
}

std::shared_ptr<const DecodedImage> ArtCache::decode_track_art(
    IWICImagingFactory* wic,
    const metadb_handle_ptr& track,
    ArtType art_type,
    uint32_t max_px)
{
    auto empty_img = []() {
        auto img = std::make_shared<DecodedImage>();
        img->no_art = true;
        return img;
    };

    if (!wic || !track.is_valid()) return empty_img();

    album_art_data_ptr art_data;
    try {
        auto mgr = album_art_manager_v2::get();
        GUID art_guid = art_type_to_guid(art_type);
        metadb_handle_list items;
        items.add_item(track);
        pfc::list_single_ref_t<GUID> ids(art_guid);

        auto ext = mgr->open(items, ids, m_abort);
        if (ext.is_valid()) {
            ext->query(art_guid, art_data, m_abort);
        }
    } catch (...) {
        return empty_img();
    }

    if (!art_data.is_valid() || art_data->get_size() == 0) {
        return empty_img();
    }

    ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(stream.GetAddressOf()))) return empty_img();
    if (FAILED(stream->InitializeFromMemory(
            static_cast<WICInProcPointer>(const_cast<void*>(art_data->get_ptr())),
            static_cast<DWORD>(art_data->get_size())))) {
        return empty_img();
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()))) {
        return empty_img();
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return empty_img();

    UINT src_w = 0, src_h = 0;
    if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0) {
        return empty_img();
    }

    UINT dst_w = src_w;
    UINT dst_h = src_h;
    if (src_w > max_px || src_h > max_px) {
        double scale = std::min(static_cast<double>(max_px) / src_w,
                                static_cast<double>(max_px) / src_h);
        dst_w = std::max<UINT>(1, static_cast<UINT>(std::round(src_w * scale)));
        dst_h = std::max<UINT>(1, static_cast<UINT>(std::round(src_h * scale)));
    }

    ComPtr<IWICBitmapSource> source = frame;
    if (dst_w != src_w || dst_h != src_h) {
        ComPtr<IWICBitmapScaler> scaler;
        if (SUCCEEDED(wic->CreateBitmapScaler(scaler.GetAddressOf())) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), dst_w, dst_h, WICBitmapInterpolationModeFant))) {
            source = scaler;
        } else {
            dst_w = src_w;
            dst_h = src_h;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf()))) return empty_img();
    if (FAILED(converter->Initialize(
            source.Get(),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return empty_img();
    }

    auto result = std::make_shared<DecodedImage>();
    result->width = dst_w;
    result->height = dst_h;
    result->pixels.resize(static_cast<size_t>(dst_w) * dst_h * 4);
    const UINT stride = dst_w * 4;
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(result->pixels.size()), result->pixels.data()))) {
        return empty_img();
    }
    return result;
}

} // namespace colorfacet
