#include "pch.h"
#include "art_cache.h"
#include "art_downloader_service.h"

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

void ArtCache::invalidate_no_art_for_prefix(const std::string& path_prefix, ArtType art_type) {
    if (path_prefix.empty()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto it = m_lru.begin(); it != m_lru.end(); ) {
        if (it->first.art_type == art_type &&
            it->second && it->second->no_art &&
            it->first.path.size() >= path_prefix.size() &&
            _strnicmp(it->first.path.c_str(), path_prefix.c_str(), path_prefix.size()) == 0) {
            m_map.erase(it->first);
            it = m_lru.erase(it);
        } else {
            ++it;
        }
    }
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

        // If no local artwork was found and the optional Artwork Downloader component is installed
        // with auto-download enabled, enqueue a background download.
        if (decoded && decoded->no_art) {
            if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                if (dl->is_auto_download_enabled(job.key.art_type)) {
                    ArtworkDownloadItem dreq;
                    dreq.art_key = job.key.path.c_str();
                    dreq.track = job.track;
                    dreq.art_type = job.key.art_type;
                    dreq.manual = false;
                    dreq.notify_hwnd = job.notify_hwnd;
                    dl->enqueue_download(dreq);
                }
            }
        }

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
    } catch (const exception_aborted&) {
        return empty_img();
    } catch (...) {
        // album_art_manager_v2 throws exception_album_art_not_found when no art matches;
        // fall through to direct local-file fallback!
        art_data.release();
    }

    auto try_decode_bytes = [&](const void* ptr, size_t sz) -> std::shared_ptr<const DecodedImage> {
        if (!ptr || sz == 0) return nullptr;
        ComPtr<IWICStream> stream;
        if (FAILED(wic->CreateStream(stream.GetAddressOf()))) return nullptr;
        if (FAILED(stream->InitializeFromMemory(
                static_cast<WICInProcPointer>(const_cast<void*>(ptr)),
                static_cast<DWORD>(sz)))) {
            return nullptr;
        }
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(wic->CreateDecoderFromStream(
                stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()))) {
            return nullptr;
        }
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return nullptr;

        UINT src_w = 0, src_h = 0;
        if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0) {
            return nullptr;
        }

        UINT dst_w = src_w, dst_h = src_h;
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
        if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf()))) return nullptr;
        if (FAILED(converter->Initialize(
                source.Get(),
                GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone,
                nullptr,
                0.0,
                WICBitmapPaletteTypeCustom))) {
            return nullptr;
        }

        auto res = std::make_shared<DecodedImage>();
        res->width = dst_w;
        res->height = dst_h;
        res->pixels.resize(static_cast<size_t>(dst_w) * dst_h * 4);
        const UINT stride = dst_w * 4;
        if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(res->pixels.size()), res->pixels.data()))) {
            return nullptr;
        }
        return res;
    };

    if (art_data.is_valid() && art_data->get_size() > 0) {
        if (auto res = try_decode_bytes(art_data->get_ptr(), art_data->get_size())) {
            return res;
        }
    }

    // Direct local-file fallback for FrontCover & Artist (handles folder.jpg, cover.jpg,
    // artist.jpg, multi-disc parent folders ..\folder.jpg, parent artist folders ..\artist.jpg,
    // and long paths > 240 chars even if not matched by foobar2000's album_art_manager_v2).
    if (art_type == ArtType::FrontCover || art_type == ArtType::Artist) {
        const char* raw_path = track->get_path();
        if (raw_path && strncmp(raw_path, "file://", 7) == 0) {
            std::wstring wp = utf8_to_wide(raw_path + 7);
            for (wchar_t& c : wp) if (c == L'/') c = L'\\';
            size_t s1 = wp.find_last_of(L'\\');
            if (s1 != std::wstring::npos) {
                pfc::string8 cfg_album_fn = "folder.jpg";
                pfc::string8 cfg_artist_fn = "artist.jpg";
                if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                    dl->get_art_filenames(cfg_album_fn, cfg_artist_fn);
                }
                std::wstring dir = wp.substr(0, s1);
                std::wstring parent_dir;
                size_t s2 = dir.find_last_of(L'\\');
                if (s2 != std::wstring::npos && s2 > 2) {
                    parent_dir = dir.substr(0, s2);
                }

                std::vector<std::wstring> candidates;
                if (art_type == ArtType::FrontCover) {
                    std::wstring cfg_fn = utf8_to_wide(cfg_album_fn.is_empty() ? "folder.jpg" : cfg_album_fn.c_str());
                    candidates.push_back(dir + L"\\" + cfg_fn);
                    candidates.push_back(dir + L"\\folder.jpg");
                    candidates.push_back(dir + L"\\cover.jpg");
                    candidates.push_back(dir + L"\\front.jpg");
                    candidates.push_back(dir + L"\\folder.png");
                    candidates.push_back(dir + L"\\cover.png");
                    if (!parent_dir.empty()) {
                        candidates.push_back(parent_dir + L"\\" + cfg_fn);
                        candidates.push_back(parent_dir + L"\\folder.jpg");
                        candidates.push_back(parent_dir + L"\\cover.jpg");
                    }
                } else {
                    std::wstring cfg_fn = utf8_to_wide(cfg_artist_fn.is_empty() ? "artist.jpg" : cfg_artist_fn.c_str());
                    candidates.push_back(dir + L"\\" + cfg_fn);
                    candidates.push_back(dir + L"\\artist.jpg");
                    candidates.push_back(dir + L"\\artist.png");
                    if (!parent_dir.empty()) {
                        candidates.push_back(parent_dir + L"\\" + cfg_fn);
                        candidates.push_back(parent_dir + L"\\artist.jpg");
                        candidates.push_back(parent_dir + L"\\artist.png");
                    }
                }

                auto to_long = [](const std::wstring& p) -> std::wstring {
                    if (p.size() < 240 || p.rfind(L"\\\\?\\", 0) == 0) return p;
                    if (p.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + p.substr(2);
                    return L"\\\\?\\" + p;
                };

                for (const auto& cp : candidates) {
                    std::wstring lp = to_long(cp);
                    HANDLE h = CreateFileW(lp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (h != INVALID_HANDLE_VALUE) {
                        LARGE_INTEGER fsz = {};
                        std::vector<uint8_t> buf;
                        if (GetFileSizeEx(h, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart < 20 * 1024 * 1024) {
                            buf.resize(static_cast<size_t>(fsz.QuadPart));
                            DWORD got = 0;
                            if (!ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr) || got != buf.size()) {
                                buf.clear();
                            }
                        }
                        CloseHandle(h);
                        if (!buf.empty()) {
                            if (auto res = try_decode_bytes(buf.data(), buf.size())) {
                                return res;
                            }
                        }
                    }
                }
            }
        }
    }

    return empty_img();
}

void ArtCache::inject_downloaded_image(
    const std::string& art_key,
    ArtType art_type,
    const std::vector<uint8_t>& raw_bytes,
    HWND notify_hwnd)
{
    if (art_key.empty() || raw_bytes.empty()) return;

    HRESULT hr_co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> wic;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic.GetAddressOf()));

    auto decode_at = [&](uint32_t max_px) -> std::shared_ptr<const DecodedImage> {
        if (!wic) return nullptr;
        ComPtr<IWICStream> stream;
        if (FAILED(wic->CreateStream(stream.GetAddressOf()))) return nullptr;
        if (FAILED(stream->InitializeFromMemory(
                static_cast<WICInProcPointer>(const_cast<uint8_t*>(raw_bytes.data())),
                static_cast<DWORD>(raw_bytes.size())))) return nullptr;

        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(wic->CreateDecoderFromStream(
                stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf()))) return nullptr;

        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return nullptr;

        UINT src_w = 0, src_h = 0;
        if (FAILED(frame->GetSize(&src_w, &src_h)) || src_w == 0 || src_h == 0) return nullptr;

        UINT dst_w = src_w, dst_h = src_h;
        if (src_w > max_px || src_h > max_px) {
            double scale = std::min(static_cast<double>(max_px) / src_w, static_cast<double>(max_px) / src_h);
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
        if (FAILED(wic->CreateFormatConverter(converter.GetAddressOf()))) return nullptr;
        if (FAILED(converter->Initialize(
                source.Get(), GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return nullptr;

        auto res = std::make_shared<DecodedImage>();
        res->width = dst_w;
        res->height = dst_h;
        res->pixels.resize(static_cast<size_t>(dst_w) * dst_h * 4);
        if (FAILED(converter->CopyPixels(nullptr, dst_w * 4, static_cast<UINT>(res->pixels.size()), res->pixels.data()))) {
            return nullptr;
        }
        return res;
    };

    // Decode a crisp 256px copy and replace any cached no_art entries for all buckets of this key
    auto decoded = decode_at(256);
    if (decoded) {
        std::lock_guard<std::mutex> lock(m_mutex);
        for (uint32_t b : { 96u, 160u, 256u, 384u }) {
            CacheKey key{ art_key, art_type, b };
            auto it = m_map.find(key);
            if (it != m_map.end()) {
                m_lru.erase(it->second);
                m_map.erase(it);
            }
            m_lru.emplace_front(key, decoded);
            m_map[key] = m_lru.begin();
        }
        while (m_lru.size() > kMaxCacheEntries) {
            m_map.erase(m_lru.back().first);
            m_lru.pop_back();
        }
    }

    wic.Reset();
    if (SUCCEEDED(hr_co)) CoUninitialize();

    if (notify_hwnd && IsWindow(notify_hwnd)) {
        PostMessageW(notify_hwnd, WM_APP_ART_READY, 0, 0);
    }
}

namespace {

class artwork_cache_sink_impl : public artwork_cache_sink {
public:
    void on_artwork_downloaded(
        const char* art_key,
        ArtType art_type,
        const uint8_t* image_bytes,
        size_t image_size,
        const char* saved_dir_prefix,
        HWND notify_hwnd) override
    {
        if (art_key && *art_key && image_bytes && image_size > 0) {
            std::vector<uint8_t> bytes(image_bytes, image_bytes + image_size);
            ArtCache::get().inject_downloaded_image(art_key, art_type, bytes, notify_hwnd);
        }
        if (saved_dir_prefix && *saved_dir_prefix) {
            ArtCache::get().invalidate_no_art_for_prefix(saved_dir_prefix, art_type);
        }
    }
};

static service_factory_single_t<artwork_cache_sink_impl> g_artwork_cache_sink;

} // namespace

} // namespace colorfacet
