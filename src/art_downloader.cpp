#include "pch.h"
#include "art_downloader.h"
#include "art_downloader_service.h"
#include <shlwapi.h>

namespace colorfacet {

namespace {

std::string url_encode(const std::string& s) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

// Normalize text for robust similarity comparison
std::string normalize_match_text(const std::string& in) {
    std::string s;
    s.reserve(in.size());
    bool in_paren = false;
    bool in_bracket = false;
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == '(') { in_paren = true; continue; }
        if (c == ')') { in_paren = false; continue; }
        if (c == '[') { in_bracket = true; continue; }
        if (c == ']') { in_bracket = false; continue; }
        if (in_paren || in_bracket) continue;
        if (c >= 'A' && c <= 'Z') {
            s.push_back(static_cast<char>(c - 'A' + 'a'));
        } else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) {
            s.push_back(static_cast<char>(c));
        } else {
            if (!s.empty() && s.back() != ' ') s.push_back(' ');
        }
    }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    if (s.rfind("the ", 0) == 0 && s.size() > 4) {
        s = s.substr(4);
    }
    if (s.empty()) {
        // Fallback if entire string was inside parentheses
        for (unsigned char c : in) {
            if (c >= 'A' && c <= 'Z') s.push_back(static_cast<char>(c - 'A' + 'a'));
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) s.push_back(static_cast<char>(c));
            else if (!s.empty() && s.back() != ' ') s.push_back(' ');
        }
        while (!s.empty() && s.back() == ' ') s.pop_back();
    }
    return s;
}

size_t levenshtein(const std::string& a, const std::string& b) {
    if (a.empty()) return b.size();
    if (b.empty()) return a.size();
    const size_t n = b.size();
    std::vector<size_t> prev(n + 1), curr(n + 1);
    for (size_t j = 0; j <= n; ++j) prev[j] = j;
    for (size_t i = 0; i < a.size(); ++i) {
        curr[0] = i + 1;
        for (size_t j = 0; j < n; ++j) {
            size_t cost = (a[i] == b[j]) ? 0 : 1;
            curr[j + 1] = std::min({ prev[j + 1] + 1, curr[j] + 1, prev[j] + cost });
        }
        std::swap(prev, curr);
    }
    return prev[n];
}

double string_similarity(const std::string& raw_a, const std::string& raw_b) {
    std::string a = normalize_match_text(raw_a);
    std::string b = normalize_match_text(raw_b);
    if (a.empty() || b.empty()) return 0.0;
    if (a == b) return 1.0;

    size_t max_len = std::max(a.size(), b.size());
    size_t dist = levenshtein(a, b);
    double edit_sim = 1.0 - (static_cast<double>(dist) / static_cast<double>(max_len));

    // Prefix/containment boost when one is a clean substring (e.g. deluxe subtitle)
    if (a.find(b) != std::string::npos || b.find(a) != std::string::npos) {
        double ratio = static_cast<double>(std::min(a.size(), b.size())) / static_cast<double>(max_len);
        edit_sim = std::max(edit_sim, 0.72 + 0.25 * ratio);
    }
    return std::clamp(edit_sim, 0.0, 1.0);
}

int compute_album_certainty(
    const std::string& want_artist,
    const std::string& want_album,
    int want_year,
    const std::string& got_artist,
    const std::string& got_album,
    int got_year)
{
    double a_sim = string_similarity(want_artist, got_artist);
    double b_sim = string_similarity(want_album, got_album);
    double score = (0.45 * a_sim + 0.55 * b_sim) * 100.0;

    // Guardrail: never allow high certainty if artist or album is completely different
    if (a_sim < 0.45) score = std::min(score, 55.0);
    if (b_sim < 0.45) score = std::min(score, 55.0);

    if (want_year > 1900 && got_year > 1900) {
        int diff = std::abs(want_year - got_year);
        if (diff == 0) score += 4.0;
        else if (diff <= 1) score += 1.0;
        else if (diff >= 5) score -= 8.0;
    }
    return std::clamp(static_cast<int>(std::round(score)), 0, 100);
}

// Lightweight JSON string extractor for simple API objects (handles escaped quotes & \/ & \uXXXX)
std::string json_unescape(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            char n = raw[++i];
            switch (n) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                    if (i + 4 < raw.size()) {
                        unsigned code = 0;
                        if (sscanf_s(raw.c_str() + i + 1, "%4x", &code) == 1) {
                            if (code < 0x80) {
                                out.push_back(static_cast<char>(code));
                            } else if (code < 0x800) {
                                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            } else {
                                out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                            }
                        }
                        i += 4;
                    }
                    break;
                default: out.push_back(n); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

bool extract_json_string(const std::string& json, const char* key, size_t start_pos, size_t end_pos, std::string& out) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle, start_pos);
    if (pos == std::string::npos || pos >= end_pos) return false;
    pos += needle.size();
    while (pos < end_pos && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= end_pos || json[pos] != ':') return false;
    ++pos;
    while (pos < end_pos && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= end_pos || json[pos] != '"') return false;
    ++pos;
    size_t val_start = pos;
    while (pos < end_pos) {
        if (json[pos] == '\\') { pos += 2; continue; }
        if (json[pos] == '"') {
            out = json_unescape(json.substr(val_start, pos - val_start));
            return true;
        }
        ++pos;
    }
    return false;
}

// Split a JSON array of objects (e.g. "results":[{...},{...}]) into brace-balanced spans
std::vector<std::pair<size_t, size_t>> extract_json_array_objects(const std::string& json, const char* array_key) {
    std::vector<std::pair<size_t, size_t>> spans;
    std::string needle = std::string("\"") + array_key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return spans;
    pos = json.find('[', pos + needle.size());
    if (pos == std::string::npos) return spans;

    int depth = 0;
    bool in_str = false;
    size_t obj_start = std::string::npos;
    for (size_t i = pos + 1; i < json.size(); ++i) {
        char c = json[i];
        if (in_str) {
            if (c == '\\') { ++i; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') {
            if (depth == 0) obj_start = i;
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0 && obj_start != std::string::npos) {
                spans.emplace_back(obj_start, i + 1);
                obj_start = std::string::npos;
            }
        } else if (c == ']' && depth == 0) {
            break;
        }
    }
    return spans;
}

bool is_valid_image_bytes(const std::vector<uint8_t>& b) {
    if (b.size() < 512) return false;
    // JPEG: FF D8 FF
    if (b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF) return true;
    // PNG: 89 50 4E 47
    if (b[0] == 0x89 && b[1] == 0x50 && b[2] == 0x4E && b[3] == 0x47) return true;
    // WebP: RIFF....WEBP
    if (b.size() >= 12 && b[0] == 'R' && b[1] == 'I' && b[2] == 'F' && b[3] == 'F' &&
        b[8] == 'W' && b[9] == 'E' && b[10] == 'B' && b[11] == 'P') return true;
    return false;
}

int parse_year_str(const std::string& s) {
    for (size_t i = 0; i + 4 <= s.size(); ++i) {
        if (s[i] >= '1' && s[i] <= '2' &&
            s[i + 1] >= '0' && s[i + 1] <= '9' &&
            s[i + 2] >= '0' && s[i + 2] <= '9' &&
            s[i + 3] >= '0' && s[i + 3] <= '9') {
            return (s[i] - '0') * 1000 + (s[i + 1] - '0') * 100 + (s[i + 2] - '0') * 10 + (s[i + 3] - '0');
        }
    }
    return 0;
}

std::wstring track_to_local_folder(const metadb_handle_ptr& track) {
    if (!track.is_valid()) return {};
    const char* raw = track->get_path();
    if (!raw) return {};
    std::string p(raw);
    if (p.rfind("file://", 0) == 0) {
        p = p.substr(7);
    } else if (p.find("://") != std::string::npos) {
        // Archive or remote stream — cannot write directly to folder
        return {};
    }
    std::wstring wp = utf8_to_wide(p);
    for (wchar_t& c : wp) {
        if (c == L'/') c = L'\\';
    }
    size_t slash = wp.find_last_of(L'\\');
    if (slash == std::wstring::npos) return {};
    return wp.substr(0, slash);
}

std::wstring to_win32_path(const std::wstring& path) {
    if (path.size() < 240 || path.rfind(L"\\\\?\\", 0) == 0) return path;
    if (path.rfind(L"\\\\", 0) == 0) {
        return L"\\\\?\\UNC\\" + path.substr(2);
    }
    return L"\\\\?\\" + path;
}

bool file_exists_win32(const std::wstring& path) {
    if (path.empty()) return false;
    std::wstring wp = to_win32_path(path);
    DWORD attr = GetFileAttributesW(wp.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring sanitize_filename(const std::wstring& name) {
    std::wstring out;
    for (wchar_t c : name) {
        if (c == L'\\' || c == L'/' || c == L':' || c == L'*' ||
            c == L'?' || c == L'"' || c == L'<' || c == L'>' || c == L'|') {
            out.push_back(L'_');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

ArtDownloader& ArtDownloader::get() {
    static ArtDownloader instance;
    return instance;
}

void ArtDownloader::start() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_running) return;
    m_running = true;
    m_abort.reset();
    constexpr size_t kNumWorkers = 4;
    m_workers.reserve(kNumWorkers);
    for (size_t i = 0; i < kNumWorkers; ++i) {
        m_workers.emplace_back([this]() { worker_loop(); });
    }
}

void ArtDownloader::stop() {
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
}

void ArtDownloader::clear_attempted() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_attempted.clear();
}

void ArtDownloader::register_listener(HWND hwnd) {
    if (!hwnd) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (std::find(m_listeners.begin(), m_listeners.end(), hwnd) == m_listeners.end()) {
        m_listeners.push_back(hwnd);
    }
}

void ArtDownloader::unregister_listener(HWND hwnd) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_listeners.erase(std::remove(m_listeners.begin(), m_listeners.end(), hwnd), m_listeners.end());
}

void ArtDownloader::notify_listeners_locked() {
    ++m_progress.generation;
    for (HWND h : m_listeners) {
        if (h && IsWindow(h)) {
            PostMessageW(h, WM_APP_DOWNLOAD_PROGRESS, 0, 0);
        }
    }
}

DownloadProgress ArtDownloader::get_progress() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_progress;
}

void ArtDownloader::get_logs_since(size_t start_index, std::vector<DownloadLogEntry>& out) {
    out.clear();
    std::lock_guard<std::mutex> lock(m_mutex);
    if (start_index < m_logs.size()) {
        out.assign(m_logs.begin() + static_cast<ptrdiff_t>(start_index), m_logs.end());
    }
}

void ArtDownloader::clear_logs() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_logs.clear();
    notify_listeners_locked();
}

void ArtDownloader::append_log(const std::string& item, const std::string& status, const std::string& detail) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_logs.size() >= 2000) {
        m_logs.erase(m_logs.begin(), m_logs.begin() + 500);
    }
    m_logs.push_back(DownloadLogEntry{ item, status, detail });
    notify_listeners_locked();
}

void ArtDownloader::cancel_all() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_cancel_requested = true;
    m_queue.clear();
    m_progress.active = false;
    m_progress.scanning = false;
    m_progress.current_item = "Cancelled";
    notify_listeners_locked();
}

bool ArtDownloader::pop_pending_review(PendingMatchReview& out) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_pending_reviews.empty()) return false;
    out = std::move(m_pending_reviews.front());
    m_pending_reviews.pop_front();
    return true;
}

size_t ArtDownloader::pending_review_count() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_pending_reviews.size();
}

void ArtDownloader::clear_pending_reviews() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_pending_reviews.clear();
}

void ArtDownloader::apply_manual_selection(const PendingMatchReview& review, size_t candidate_idx) {
    if (candidate_idx >= review.candidates.size()) return;
    const auto& cand = review.candidates[candidate_idx];
    DownloaderSettings settings = get_downloader_settings();

    bool saved = false;
    std::wstring saved_path;
    std::string save_err;
    if (settings.auto_save_to_folder) {
        saved = save_image_to_folder(
            review.track, review.artist, review.art_type, cand.image_bytes, settings, saved_path, save_err);
    }

    std::string dir_prefix;
    if (saved && !saved_path.empty()) {
        size_t slash = saved_path.find_last_of(L'\\');
        if (slash != std::wstring::npos) {
            dir_prefix = "file://" + wide_to_utf8(saved_path.substr(0, slash + 1));
        }
    }
    for (auto sink : service_enum_t<artwork_cache_sink>()) {
        sink->on_artwork_downloaded(
            review.art_key.c_str(),
            review.art_type,
            cand.image_bytes.data(),
            cand.image_bytes.size(),
            dir_prefix.empty() ? nullptr : dir_prefix.c_str(),
            review.notify_hwnd);
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_progress.found;
        if (saved) ++m_progress.saved;
        notify_listeners_locked();
    }

    std::string status = "Manual: " + cand.source_name + " (" + std::to_string(cand.certainty) + "%)";
    std::string detail = saved ? ("Saved: " + wide_to_utf8(saved_path))
                               : (settings.auto_save_to_folder ? ("Displayed only (" + save_err + ")") : "Displayed only (auto-save disabled)");
    append_log(review.label, status, detail);
    console::print(("ColorFacet: " + review.label + " [" + status + "] " + detail).c_str());
}

void ArtDownloader::enqueue(DownloadRequest req) {
    if (!req.track.is_valid()) return;
    if (req.art_type != ArtType::FrontCover && req.art_type != ArtType::Artist) return;

    std::string dedup = std::to_string(static_cast<int>(req.art_type)) + "|" + req.art_key;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_running) return;
    if (!req.manual && m_attempted.count(dedup)) return;
    m_attempted.insert(dedup);

    if (!m_progress.active) {
        m_progress = DownloadProgress{};
        m_progress.active = true;
    }
    m_cancel_requested = false;

    if (req.manual) {
        m_queue.push_front(std::move(req));
        ++m_progress.total;
    } else {
        if (m_queue.size() >= 100) return;
        m_queue.push_back(std::move(req));
        ++m_progress.total;
    }
    notify_listeners_locked();
    m_cv.notify_all();
}

void ArtDownloader::enqueue_batch(std::vector<DownloadRequest>&& reqs) {
    if (reqs.empty()) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_running) return;

    if (!m_progress.active) {
        m_progress = DownloadProgress{};
        m_progress.active = true;
    }
    m_cancel_requested = false;

    for (auto& req : reqs) {
        if (!req.track.is_valid()) continue;
        if (req.art_type != ArtType::FrontCover && req.art_type != ArtType::Artist) continue;
        m_queue.push_back(std::move(req));
        ++m_progress.total;
    }
    notify_listeners_locked();
    m_cv.notify_all();
}

void ArtDownloader::start_library_scan(bool download_albums, bool download_artists) {
    if (!download_albums && !download_artists) return;

    // Must collect library handles on main thread
    metadb_handle_list all_tracks;
    try {
        library_manager::get()->get_all_items(all_tracks);
    } catch (...) {
        return;
    }

    std::vector<DownloadRequest> batch;
    std::unordered_set<std::string> seen_albums;
    std::unordered_set<std::string> seen_artists;

    const size_t n = all_tracks.get_count();
    for (size_t i = 0; i < n; ++i) {
        const auto& h = all_tracks[i];
        metadb_info_container::ptr info_ref;
        if (!h->get_info_ref(info_ref) || !info_ref.is_valid()) continue;
        const file_info& fi = info_ref->info();

        const char* aa = fi.meta_get("ALBUM ARTIST", 0);
        if (!aa || !*aa) aa = fi.meta_get("ARTIST", 0);
        if (!aa || !*aa) continue;
        std::string artist_norm = normalize_match_text(aa);
        if (artist_norm.empty()) continue;

        if (download_albums) {
            const char* al = fi.meta_get("ALBUM", 0);
            if (al && *al) {
                // Deduplicate by local folder + normalized album so distinct editions/folders are never dropped
                std::wstring folder = track_to_local_folder(h);
                std::string album_key = folder.empty()
                    ? (artist_norm + "|" + normalize_match_text(al))
                    : (wide_to_utf8(folder) + "|" + normalize_match_text(al));
                if (seen_albums.insert(album_key).second) {
                    DownloadRequest r;
                    r.art_key = h->get_path();
                    r.track = h;
                    r.art_type = ArtType::FrontCover;
                    r.manual = true;
                    r.skip_if_present = true;
                    batch.push_back(std::move(r));
                }
            }
        }
        if (download_artists) {
            if (seen_artists.insert(artist_norm).second) {
                DownloadRequest r;
                r.art_key = h->get_path();
                r.track = h;
                r.art_type = ArtType::Artist;
                r.manual = true;
                r.skip_if_present = true;
                batch.push_back(std::move(r));
            }
        }
    }

    enqueue_batch(std::move(batch));
}

void ArtDownloader::worker_loop() {
    while (true) {
        DownloadRequest req;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this]() { return !m_running || !m_queue.empty(); });
            if (!m_running) break;
            req = std::move(m_queue.front());
            m_queue.pop_front();
            ++m_active_workers;
        }

        if (!m_cancel_requested) {
            try {
                process_request(req);
            } catch (...) {}
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_active_workers > 0) --m_active_workers;
            if (!m_cancel_requested) {
                ++m_progress.completed;
            }
            if (m_queue.empty() && m_active_workers == 0) {
                m_progress.active = false;
                m_progress.scanning = false;
            }
            notify_listeners_locked();
        }
    }
}

bool ArtDownloader::http_get(const std::string& url, std::vector<uint8_t>& out_data) {
    out_data.clear();
    try {
        auto client = http_client::get();
        auto req = client->create_request("GET");
        req->add_header("User-Agent", "ColorFacet/1.0 (foobar2000 component)");
        req->add_header("Accept", "*/*");
        auto file = req->run(url.c_str(), m_abort);
        if (!file.is_valid()) return false;

        uint8_t buf[16384];
        constexpr size_t kMaxBytes = 12 * 1024 * 1024; // 12 MB safety cap
        while (!m_abort.is_aborting()) {
            t_size got = file->read(buf, sizeof(buf), m_abort);
            if (got == 0) break;
            if (out_data.size() + got > kMaxBytes) return false;
            out_data.insert(out_data.end(), buf, buf + got);
        }
        return !out_data.empty();
    } catch (...) {
        return false;
    }
}

void ArtDownloader::search_itunes_album(const std::string& artist, const std::string& album, int year, std::vector<Candidate>& out) {
    // Gentle pacing for iTunes Search API to prevent HTTP 403/429 throttling under parallel load
    {
        std::lock_guard<std::mutex> it_lock(m_itunes_mutex);
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_last_itunes_req);
        if (m_last_itunes_req.time_since_epoch().count() != 0 && elapsed < std::chrono::milliseconds(350)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(350) - elapsed);
        }
        m_last_itunes_req = std::chrono::steady_clock::now();
    }
    if (m_cancel_requested || m_abort.is_aborting()) return;

    std::string term = artist + " " + album;
    std::string url = "https://itunes.apple.com/search?term=" + url_encode(term) + "&media=music&entity=album&limit=8";
    std::vector<uint8_t> raw;
    if (!http_get(url, raw)) return;
    std::string json(reinterpret_cast<const char*>(raw.data()), raw.size());

    for (auto [s, e] : extract_json_array_objects(json, "results")) {
        std::string a, al, art, rel;
        if (!extract_json_string(json, "artistName", s, e, a)) continue;
        if (!extract_json_string(json, "collectionName", s, e, al)) continue;
        if (!extract_json_string(json, "artworkUrl100", s, e, art)) continue;
        extract_json_string(json, "releaseDate", s, e, rel);

        // Upgrade iTunes thumbnail URL to high-res 600x600
        size_t pos = art.find("100x100");
        if (pos != std::string::npos) {
            art.replace(pos, 7, "600x600");
        }

        Candidate c;
        c.image_url = std::move(art);
        c.source_name = "iTunes";
        c.matched_artist = a;
        c.matched_album = al;
        c.certainty = compute_album_certainty(artist, album, year, a, al, parse_year_str(rel));
        out.push_back(std::move(c));
    }
}

void ArtDownloader::search_deezer_album(const std::string& artist, const std::string& album, std::vector<Candidate>& out) {
    std::string q = "artist:\"" + artist + "\" album:\"" + album + "\"";
    std::string url = "https://api.deezer.com/search/album?q=" + url_encode(q) + "&limit=8";
    std::vector<uint8_t> raw;
    if (!http_get(url, raw)) return;
    std::string json(reinterpret_cast<const char*>(raw.data()), raw.size());

    for (auto [s, e] : extract_json_array_objects(json, "data")) {
        std::string al, a, art;
        if (!extract_json_string(json, "title", s, e, al)) continue;
        if (!extract_json_string(json, "cover_xl", s, e, art) || art.empty()) {
            if (!extract_json_string(json, "cover_big", s, e, art)) continue;
        }
        // Nested "artist":{"name":"..."}
        size_t apos = json.find("\"artist\"", s);
        if (apos != std::string::npos && apos < e) {
            extract_json_string(json, "name", apos, e, a);
        }

        Candidate c;
        c.image_url = std::move(art);
        c.source_name = "Deezer";
        c.matched_artist = a;
        c.matched_album = al;
        c.certainty = compute_album_certainty(artist, album, 0, a, al, 0);
        out.push_back(std::move(c));
    }
}

void ArtDownloader::search_musicbrainz_album(const std::string& artist, const std::string& album, int year, std::vector<Candidate>& out) {
    // MusicBrainz enforces ~1 req/sec per IP; serialize only MB queries while other sources run in parallel
    {
        std::lock_guard<std::mutex> mb_lock(m_mb_mutex);
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - m_last_mb_req);
        if (m_last_mb_req.time_since_epoch().count() != 0 && elapsed < std::chrono::milliseconds(1050)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1050) - elapsed);
        }
        m_last_mb_req = std::chrono::steady_clock::now();
    }
    if (m_cancel_requested || m_abort.is_aborting()) return;

    std::string q = "artist:\"" + artist + "\" AND releasegroup:\"" + album + "\"";
    std::string url = "https://musicbrainz.org/ws/2/release-group/?query=" + url_encode(q) + "&fmt=json&limit=5";
    std::vector<uint8_t> raw;
    if (!http_get(url, raw)) return;
    std::string json(reinterpret_cast<const char*>(raw.data()), raw.size());

    for (auto [s, e] : extract_json_array_objects(json, "release-groups")) {
        std::string mbid, al, a, rel;
        if (!extract_json_string(json, "id", s, e, mbid) || mbid.empty()) continue;
        if (!extract_json_string(json, "title", s, e, al)) continue;
        extract_json_string(json, "first-release-date", s, e, rel);
        size_t ac_pos = json.find("\"artist-credit\"", s);
        if (ac_pos != std::string::npos && ac_pos < e) {
            extract_json_string(json, "name", ac_pos, e, a);
        }

        Candidate c;
        c.image_url = "https://coverartarchive.org/release-group/" + mbid + "/front-500";
        c.source_name = "MusicBrainz";
        c.matched_artist = a;
        c.matched_album = al;
        c.certainty = compute_album_certainty(artist, album, year, a, al, parse_year_str(rel));
        out.push_back(std::move(c));
    }
}

void ArtDownloader::search_deezer_artist(const std::string& artist, std::vector<Candidate>& out) {
    std::string url = "https://api.deezer.com/search/artist?q=" + url_encode(artist) + "&limit=8";
    std::vector<uint8_t> raw;
    if (!http_get(url, raw)) return;
    std::string json(reinterpret_cast<const char*>(raw.data()), raw.size());

    for (auto [s, e] : extract_json_array_objects(json, "data")) {
        std::string a, pic;
        if (!extract_json_string(json, "name", s, e, a)) continue;
        if (!extract_json_string(json, "picture_xl", s, e, pic) || pic.empty()) {
            if (!extract_json_string(json, "picture_big", s, e, pic)) continue;
        }
        // Skip Deezer's generic empty silhouette placeholder if detected
        if (pic.find("/images/artist//") != std::string::npos) continue;

        Candidate c;
        c.image_url = std::move(pic);
        c.source_name = "Deezer";
        c.matched_artist = a;
        c.certainty = static_cast<int>(std::round(string_similarity(artist, a) * 100.0));
        out.push_back(std::move(c));
    }
}

void ArtDownloader::search_theaudiodb_artist(const std::string& artist, std::vector<Candidate>& out) {
    std::string url = "https://www.theaudiodb.com/api/v1/json/2/search.php?s=" + url_encode(artist);
    std::vector<uint8_t> raw;
    if (!http_get(url, raw)) return;
    std::string json(reinterpret_cast<const char*>(raw.data()), raw.size());

    for (auto [s, e] : extract_json_array_objects(json, "artists")) {
        std::string a, pic;
        if (!extract_json_string(json, "strArtist", s, e, a)) continue;
        if (!extract_json_string(json, "strArtistThumb", s, e, pic) || pic.empty()) continue;

        Candidate c;
        c.image_url = std::move(pic);
        c.source_name = "TheAudioDB";
        c.matched_artist = a;
        c.certainty = static_cast<int>(std::round(string_similarity(artist, a) * 100.0));
        out.push_back(std::move(c));
    }
}

std::wstring ArtDownloader::resolve_target_art_path(
    const metadb_handle_ptr& track,
    const std::string& artist,
    ArtType art_type,
    const DownloaderSettings& settings)
{
    std::wstring folder = track_to_local_folder(track);
    if (folder.empty()) return {};

    std::string fn_pattern = (art_type == ArtType::Artist) ? settings.artist_filename : settings.album_filename;
    if (fn_pattern.empty()) {
        fn_pattern = (art_type == ArtType::Artist) ? "artist.jpg" : "folder.jpg";
    }

    // Support titleformat tokens (e.g. %artist%.jpg or %album%.jpg) if user puts % or $ in filename
    if (fn_pattern.find('%') != std::string::npos || fn_pattern.find('$') != std::string::npos) {
        try {
            titleformat_object::ptr tf;
            titleformat_compiler::get()->compile_safe(tf, fn_pattern.c_str());
            if (tf.is_valid()) {
                pfc::string8 formatted;
                track->format_title(nullptr, formatted, tf, nullptr);
                if (!formatted.is_empty()) fn_pattern = formatted.c_str();
            }
        } catch (...) {}
    }

    std::wstring filename = sanitize_filename(utf8_to_wide(fn_pattern));
    if (filename.empty()) {
        filename = (art_type == ArtType::Artist) ? L"artist.jpg" : L"folder.jpg";
    }

    // For Artist art: optionally save to parent folder if parent folder name matches the artist
    if (art_type == ArtType::Artist && settings.save_artist_to_parent) {
        size_t pslash = folder.find_last_of(L'\\');
        if (pslash != std::wstring::npos && pslash > 2) {
            std::wstring parent_dir = folder.substr(0, pslash);
            size_t gpslash = parent_dir.find_last_of(L'\\');
            std::wstring parent_name = (gpslash != std::wstring::npos) ? parent_dir.substr(gpslash + 1) : parent_dir;
            if (string_similarity(artist, wide_to_utf8(parent_name)) >= 0.80) {
                folder = parent_dir;
            }
        }
    }

    return folder + L"\\" + filename;
}

bool ArtDownloader::save_image_to_folder(
    const metadb_handle_ptr& track,
    const std::string& artist,
    ArtType art_type,
    const std::vector<uint8_t>& img_bytes,
    const DownloaderSettings& settings,
    std::wstring& saved_path_out,
    std::string& error_out)
{
    std::wstring full_path = resolve_target_art_path(track, artist, art_type, settings);
    if (full_path.empty()) {
        error_out = "Non-local track (archive or stream)";
        return false;
    }

    std::wstring win_path = to_win32_path(full_path);
    DWORD disp = settings.overwrite_existing ? CREATE_ALWAYS : CREATE_NEW;
    HANDLE h = CreateFileW(win_path.c_str(), GENERIC_WRITE, 0, nullptr, disp, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD err = GetLastError();
        if (err == ERROR_FILE_EXISTS || err == ERROR_ALREADY_EXISTS) {
            error_out = "File already exists: " + wide_to_utf8(full_path);
        } else if (err == ERROR_ACCESS_DENIED) {
            error_out = "Access denied (read-only folder): " + wide_to_utf8(full_path);
        } else {
            error_out = "Write failed (Win32 error " + std::to_string(err) + "): " + wide_to_utf8(full_path);
        }
        return false;
    }
    DWORD written = 0;
    BOOL ok = WriteFile(h, img_bytes.data(), static_cast<DWORD>(img_bytes.size()), &written, nullptr);
    DWORD write_err = ok ? 0 : GetLastError();
    CloseHandle(h);
    if (!ok || written != img_bytes.size()) {
        DeleteFileW(win_path.c_str());
        error_out = "Write incomplete (Win32 error " + std::to_string(write_err) + "): " + wide_to_utf8(full_path);
        return false;
    }
    saved_path_out = full_path;
    return true;
}

void ArtDownloader::process_request(const DownloadRequest& req) {
    if (m_cancel_requested || m_abort.is_aborting()) return;

    DownloaderSettings settings = get_downloader_settings();

    // Extract metadata from track first so we can check both fb2k art manager AND target file on disk
    std::string artist, album;
    int year = 0;
    metadb_info_container::ptr info_ref;
    if (req.track->get_info_ref(info_ref) && info_ref.is_valid()) {
        const file_info& fi = info_ref->info();
        const char* aa = fi.meta_get("ALBUM ARTIST", 0);
        if (!aa || !*aa) aa = fi.meta_get("ARTIST", 0);
        if (aa) artist = aa;
        const char* al = fi.meta_get("ALBUM", 0);
        if (al) album = al;
        const char* dt = fi.meta_get("DATE", 0);
        if (dt) year = parse_year_str(dt);
    }

    if (artist.empty()) return;
    if (req.art_type == ArtType::FrontCover && album.empty()) return;

    // Optionally skip if artwork already exists locally (either via foobar2000 OR target file on disk!)
    if (req.skip_if_present) {
        if (!settings.overwrite_existing) {
            std::wstring target = resolve_target_art_path(req.track, artist, req.art_type, settings);
            if (file_exists_win32(target)) {
                return; // Target artwork file already exists on disk!
            }
        }
        try {
            auto mgr = album_art_manager_v2::get();
            GUID art_guid = art_type_to_guid(req.art_type);
            metadb_handle_list items;
            items.add_item(req.track);
            pfc::list_single_ref_t<GUID> ids(art_guid);
            auto ext = mgr->open(items, ids, m_abort);
            if (ext.is_valid()) {
                album_art_data_ptr existing;
                if (ext->query(art_guid, existing, m_abort) && existing.is_valid() && existing->get_size() > 0) {
                    return; // Already has artwork in foobar2000!
                }
            }
        } catch (...) {}
    }

    std::string label = (req.art_type == ArtType::Artist)
        ? ("[Artist] " + artist)
        : (artist + " - " + album);

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_progress.current_item = label;
        notify_listeners_locked();
    }

    std::vector<Candidate> candidates;
    if (req.art_type == ArtType::FrontCover) {
        if (settings.src_itunes)      search_itunes_album(artist, album, year, candidates);
        if (settings.src_deezer_album) search_deezer_album(artist, album, candidates);
        bool have_great = false;
        for (const auto& c : candidates) if (c.certainty >= 92) { have_great = true; break; }
        if (settings.src_musicbrainz && !have_great && !m_cancel_requested) {
            search_musicbrainz_album(artist, album, year, candidates);
        }
    } else if (req.art_type == ArtType::Artist) {
        if (settings.src_deezer_artist)     search_deezer_artist(artist, candidates);
        if (settings.src_theaudiodb_artist && !m_cancel_requested) search_theaudiodb_artist(artist, candidates);
    }

    if (m_cancel_requested) return;

    if (candidates.empty()) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_progress.failed;
        }
        append_log(label, "Not found", "No matching artwork returned by enabled sources");
        return;
    }

    std::sort(candidates.begin(), candidates.end(),
        [](const Candidate& a, const Candidate& b) { return a.certainty > b.certainty; });

    const int auto_threshold = settings.min_certainty_percent;

    // 1. Try candidates that meet or exceed the configured certainty threshold automatically
    for (const auto& cand : candidates) {
        if (m_abort.is_aborting() || m_cancel_requested) return;
        if (cand.certainty < auto_threshold) break;

        std::vector<uint8_t> img_bytes;
        if (!http_get(cand.image_url, img_bytes)) continue;
        if (!is_valid_image_bytes(img_bytes)) continue;

        bool saved = false;
        std::wstring saved_path;
        std::string save_err;
        if (settings.auto_save_to_folder) {
            saved = save_image_to_folder(req.track, artist, req.art_type, img_bytes, settings, saved_path, save_err);
        }

        std::string dir_prefix;
        if (saved && !saved_path.empty()) {
            size_t slash = saved_path.find_last_of(L'\\');
            if (slash != std::wstring::npos) {
                dir_prefix = "file://" + wide_to_utf8(saved_path.substr(0, slash + 1));
            }
        }
        for (auto sink : service_enum_t<artwork_cache_sink>()) {
            sink->on_artwork_downloaded(
                req.art_key.c_str(),
                req.art_type,
                img_bytes.data(),
                img_bytes.size(),
                dir_prefix.empty() ? nullptr : dir_prefix.c_str(),
                req.notify_hwnd);
        }

        {
            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_progress.found;
            if (saved) ++m_progress.saved;
        }

        std::string status = cand.source_name + " (" + std::to_string(cand.certainty) + "%)";
        std::string detail;
        if (saved) {
            detail = "Saved: " + wide_to_utf8(saved_path);
        } else if (!settings.auto_save_to_folder) {
            detail = "Displayed only (auto-save disabled)";
        } else {
            detail = "Displayed only (" + save_err + ")";
        }
        append_log(label, status, detail);

        std::string msg = "ColorFacet: " + label + " [" + status + "] " + detail;
        console::print(msg.c_str());
        return;
    }

    // 2. Below threshold: if prompt_below_threshold is enabled, fetch top candidate previews for manual selection
    if (settings.prompt_below_threshold && !m_cancel_requested && !m_abort.is_aborting()) {
        PendingMatchReview review;
        review.label = label;
        review.art_key = req.art_key;
        review.artist = artist;
        review.track = req.track;
        review.art_type = req.art_type;
        review.notify_hwnd = req.notify_hwnd;

        for (const auto& cand : candidates) {
            if (m_cancel_requested || m_abort.is_aborting()) return;
            if (review.candidates.size() >= 6) break;
            std::vector<uint8_t> img_bytes;
            if (!http_get(cand.image_url, img_bytes)) continue;
            if (!is_valid_image_bytes(img_bytes)) continue;

            ReviewCandidate rc;
            rc.source_name = cand.source_name;
            rc.matched_artist = cand.matched_artist;
            rc.matched_album = cand.matched_album;
            rc.certainty = cand.certainty;
            rc.image_bytes = std::move(img_bytes);
            review.candidates.push_back(std::move(rc));
        }

        if (!review.candidates.empty()) {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_pending_reviews.size() < 200) {
                    m_pending_reviews.push_back(std::move(review));
                }
            }
            append_log(label, "Needs review",
                "Best match " + std::to_string(candidates.front().certainty) + "% (below " +
                std::to_string(auto_threshold) + "%) — queued for manual selection");
            fb2k::inMainThread([]() {
                notify_match_picker_available();
            });
            return;
        }
    }

    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_progress.failed;
    }
    std::string best = "Best match was " + std::to_string(candidates.front().certainty) + "% (below " + std::to_string(auto_threshold) + "% threshold)";
    append_log(label, "Skipped", best);
}

} // namespace colorfacet
