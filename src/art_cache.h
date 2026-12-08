#pragma once
#include "pch.h"
#include "facet_config.h"

namespace colorfacet {

constexpr UINT WM_APP_ART_READY = WM_APP + 101;

struct DecodedImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels; // 32bpp PBGRA, stride = width * 4
    bool no_art = false;         // true = checked and no artwork exists
};

class ArtCache {
public:
    static ArtCache& get();

    void start();
    void stop();

    // Bucket thumbnail size to avoid re-decoding on every tiny zoom step (e.g. 96, 160, 256, 384).
    static uint32_t bucket_size(int requested_px);

    // Non-blocking lookup. Returns shared_ptr if ready (check ->no_art), or nullptr if not yet cached.
    // If not cached, enqueues an async decode job and posts WM_APP_ART_READY to notify_hwnd when done.
    std::shared_ptr<const DecodedImage> get_or_request(
        const std::string& art_key,
        const metadb_handle_ptr& sample_track,
        ArtType art_type,
        uint32_t target_px,
        HWND notify_hwnd);

    // Inject freshly downloaded image bytes into cache and notify UI to repaint.
    void inject_downloaded_image(
        const std::string& art_key,
        ArtType art_type,
        const std::vector<uint8_t>& raw_bytes,
        HWND notify_hwnd);

    // Remove any cached no_art entries whose track path starts with folder_prefix (UTF-8, case-insensitive).
    void invalidate_no_art_for_prefix(const std::string& path_prefix, ArtType art_type);

    void clear();

private:
    ArtCache() = default;
    ~ArtCache() { stop(); }

    struct CacheKey {
        std::string path;
        ArtType art_type;
        uint32_t bucket_px;

        bool operator==(const CacheKey& o) const {
            return bucket_px == o.bucket_px && art_type == o.art_type && path == o.path;
        }
    };

    struct CacheKeyHash {
        size_t operator()(const CacheKey& k) const {
            size_t h = std::hash<std::string>{}(k.path);
            h ^= std::hash<uint32_t>{}(static_cast<uint32_t>(k.art_type)) + 0x9e3779b9 + (h << 6) + (h >> 2);
            h ^= std::hash<uint32_t>{}(k.bucket_px) + 0x9e3779b9 + (h << 6) + (h >> 2);
            return h;
        }
    };

    struct Job {
        CacheKey key;
        metadb_handle_ptr track;
        HWND notify_hwnd;
    };

    using LruList = std::list<std::pair<CacheKey, std::shared_ptr<const DecodedImage>>>;

    void worker_loop();
    std::shared_ptr<const DecodedImage> decode_track_art(
        IWICImagingFactory* wic,
        const metadb_handle_ptr& track,
        ArtType art_type,
        uint32_t max_px);

    static constexpr size_t kMaxCacheEntries = 600;
    static constexpr size_t kMaxPendingJobs = 128;

    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_running = false;
    std::vector<std::thread> m_workers;

    LruList m_lru;
    std::unordered_map<CacheKey, LruList::iterator, CacheKeyHash> m_map;
    std::deque<Job> m_queue; // LIFO push_front so most recently visible items load first!
    std::unordered_set<CacheKey, CacheKeyHash> m_in_flight;
    abort_callback_impl m_abort;
};

} // namespace colorfacet
