#pragma once
#include "pch.h"

namespace colorfacet {

enum class ArtType : uint32_t {
    FrontCover = 0,
    Artist = 1,
    BackCover = 2,
    Disc = 3,
    Icon = 4,
};

inline GUID art_type_to_guid(ArtType t) {
    switch (t) {
        case ArtType::Artist:    return album_art_ids::artist;
        case ArtType::BackCover: return album_art_ids::cover_back;
        case ArtType::Disc:      return album_art_ids::disc;
        case ArtType::Icon:      return album_art_ids::icon;
        case ArtType::FrontCover:
        default:                 return album_art_ids::cover_front;
    }
}

constexpr UINT WM_APP_DOWNLOAD_PROGRESS = WM_APP + 102;

// ABI-safe POD structs for cross-component communication between
// foo_colorfacet.dll and foo_colorfacet_art.dll via foobar2000 services.
struct ArtworkDownloadItem {
    const char* art_key = nullptr;
    metadb_handle_ptr track;
    ArtType art_type = ArtType::FrontCover;
    bool manual = false;
    bool skip_if_present = false;
    HWND notify_hwnd = nullptr;
};

struct ArtworkDownloadProgress {
    bool active = false;
    bool scanning = false;
    size_t total = 0;
    size_t completed = 0;
    size_t found = 0;
    size_t saved = 0;
    size_t failed = 0;
    uint64_t generation = 0;
};

// Optional service implemented by foo_colorfacet_art.dll.
// foo_colorfacet.dll queries this via artwork_downloader_api::tryGet() and
// gracefully disables downloader integration when foo_colorfacet_art.dll is absent.
class NOVTABLE artwork_downloader_api : public service_base {
    FB2K_MAKE_SERVICE_INTERFACE_ENTRYPOINT(artwork_downloader_api);
public:
    static ptr tryGet() {
        ptr out;
        service_enum_t<artwork_downloader_api> e;
        e.next(out);
        return out;
    }

    virtual bool is_auto_download_enabled(ArtType art_type) = 0;
    virtual void get_art_filenames(pfc::string_base& album_filename_out, pfc::string_base& artist_filename_out) = 0;
    virtual void enqueue_download(const ArtworkDownloadItem& item) = 0;
    virtual void enqueue_batch(const ArtworkDownloadItem* items, size_t count) = 0;
    virtual void cancel_all() = 0;
    virtual void show_downloader_window() = 0;
    virtual void register_progress_listener(HWND hwnd) = 0;
    virtual void unregister_progress_listener(HWND hwnd) = 0;
    virtual void get_progress(ArtworkDownloadProgress& out, pfc::string_base& current_item_out) = 0;
};

// {6E8F2C41-3A9B-4D17-9E52-8B1A7C4F0D23}
inline const GUID artwork_downloader_api::class_guid = {
    0x6e8f2c41, 0x3a9b, 0x4d17, { 0x9e, 0x52, 0x8b, 0x1a, 0x7c, 0x4f, 0x0d, 0x23 }
};

// Optional callback service implemented by foo_colorfacet.dll (ArtCache).
// foo_colorfacet_art.dll enumerates all registered sinks when artwork is downloaded
// so UI components can live-refresh thumbnails without any direct DLL dependency.
class NOVTABLE artwork_cache_sink : public service_base {
    FB2K_MAKE_SERVICE_INTERFACE_ENTRYPOINT(artwork_cache_sink);
public:
    virtual void on_artwork_downloaded(
        const char* art_key,
        ArtType art_type,
        const uint8_t* image_bytes,
        size_t image_size,
        const char* saved_dir_prefix,
        HWND notify_hwnd) = 0;
};

// {6E8F2C41-3A9B-4D17-9E52-8B1A7C4F0D24}
inline const GUID artwork_cache_sink::class_guid = {
    0x6e8f2c41, 0x3a9b, 0x4d17, { 0x9e, 0x52, 0x8b, 0x1a, 0x7c, 0x4f, 0x0d, 0x24 }
};

} // namespace colorfacet
