#pragma once
#include "pch.h"
#include "facet_config.h"
#include "downloader_config.h"

namespace colorfacet {

constexpr UINT WM_APP_DOWNLOAD_PROGRESS = WM_APP + 102;

struct DownloadRequest {
    std::string art_key;         // Representative track path (cache key)
    metadb_handle_ptr track;     // Sample track for metadata + folder path
    ArtType art_type = ArtType::FrontCover;
    bool manual = false;         // Manual user request vs automatic background download
    bool skip_if_present = false;// Check album_art_manager_v2 first and skip if already present
    HWND notify_hwnd = nullptr;
};

struct DownloadProgress {
    bool active = false;
    bool scanning = false;
    size_t total = 0;
    size_t completed = 0;
    size_t found = 0;
    size_t saved = 0;
    size_t failed = 0;
    std::string current_item;
    uint64_t generation = 0;
};

struct DownloadLogEntry {
    std::string item;
    std::string status;
    std::string detail;
};

struct ReviewCandidate {
    std::string source_name;
    std::string matched_artist;
    std::string matched_album;
    int certainty = 0;
    std::vector<uint8_t> image_bytes;
};

struct PendingMatchReview {
    std::string label;
    std::string art_key;
    std::string artist;
    metadb_handle_ptr track;
    ArtType art_type = ArtType::FrontCover;
    HWND notify_hwnd = nullptr;
    std::vector<ReviewCandidate> candidates;
};

// Opens or refreshes the manual match picker window (must be called on main thread).
void notify_match_picker_available();

class ArtDownloader {
public:
    static ArtDownloader& get();

    void start();
    void stop();

    // Enqueue a single missing artwork download job.
    void enqueue(DownloadRequest req);

    // Enqueue a batch of jobs (resets batch counters if idle).
    void enqueue_batch(std::vector<DownloadRequest>&& reqs);

    // Scan entire Media Library (main thread collects handles, worker checks & downloads missing art).
    void start_library_scan(bool download_albums, bool download_artists);

    // Cancel all queued downloads (worker remains running for future jobs).
    void cancel_all();

    // Clear session negative-lookup memory.
    void clear_attempted();

    // Progress & log inspection (thread-safe).
    DownloadProgress get_progress();
    void get_logs_since(size_t start_index, std::vector<DownloadLogEntry>& out);
    void clear_logs();

    // Register HWNDs to receive WM_APP_DOWNLOAD_PROGRESS on updates.
    void register_listener(HWND hwnd);
    void unregister_listener(HWND hwnd);

    // Manual review queue (when prompt_below_threshold is enabled).
    bool pop_pending_review(PendingMatchReview& out);
    size_t pending_review_count();
    void clear_pending_reviews();
    void apply_manual_selection(const PendingMatchReview& review, size_t candidate_idx);

private:
    ArtDownloader() = default;
    ~ArtDownloader() { stop(); }

    struct Candidate {
        std::string image_url;
        std::string source_name;
        std::string matched_artist;
        std::string matched_album;
        int certainty = 0; // 0..100
    };

    void worker_loop();
    void process_request(const DownloadRequest& req);
    void notify_listeners_locked();
    void append_log(const std::string& item, const std::string& status, const std::string& detail);

    bool http_get(const std::string& url, std::vector<uint8_t>& out_data);
    void search_itunes_album(const std::string& artist, const std::string& album, int year, std::vector<Candidate>& out);
    void search_deezer_album(const std::string& artist, const std::string& album, std::vector<Candidate>& out);
    void search_musicbrainz_album(const std::string& artist, const std::string& album, int year, std::vector<Candidate>& out);
    void search_deezer_artist(const std::string& artist, std::vector<Candidate>& out);
    void search_theaudiodb_artist(const std::string& artist, std::vector<Candidate>& out);

    std::wstring resolve_target_art_path(
        const metadb_handle_ptr& track,
        const std::string& artist,
        ArtType art_type,
        const DownloaderSettings& settings);

    bool save_image_to_folder(
        const metadb_handle_ptr& track,
        const std::string& artist,
        ArtType art_type,
        const std::vector<uint8_t>& img_bytes,
        const DownloaderSettings& settings,
        std::wstring& saved_path_out,
        std::string& error_out);

    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_running = false;
    std::atomic<bool> m_cancel_requested{ false };
    std::vector<std::thread> m_workers;
    size_t m_active_workers = 0;
    std::deque<DownloadRequest> m_queue;
    std::unordered_set<std::string> m_attempted;
    abort_callback_impl m_abort;

    // Per-source rate-limit gates so parallel workers stay fast without hitting 429/503
    std::mutex m_mb_mutex;
    std::chrono::steady_clock::time_point m_last_mb_req{};
    std::mutex m_itunes_mutex;
    std::chrono::steady_clock::time_point m_last_itunes_req{};

    DownloadProgress m_progress;
    std::vector<DownloadLogEntry> m_logs;
    std::vector<HWND> m_listeners;
    std::deque<PendingMatchReview> m_pending_reviews;
};

} // namespace colorfacet
