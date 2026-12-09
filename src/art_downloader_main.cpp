#include "pch.h"
#include "art_downloader.h"
#include "art_downloader_service.h"
#include "downloader_config.h"

DECLARE_COMPONENT_VERSION(
    "ColorFacet Artwork Downloader",
    "1.0.0",
    "Standalone album cover and artist picture downloader for foobar2000.\n"
    "Downloads missing artwork from iTunes, Deezer, MusicBrainz / Cover Art Archive, and TheAudioDB,\n"
    "with certainty scoring, manual match picker, and optional automatic integration with ColorFacet."
);

VALIDATE_COMPONENT_FILENAME("foo_colorfacet_art.dll");

namespace colorfacet {

namespace {
    ComPtr<ID2D1Factory> g_d2d_factory;
    ComPtr<IDWriteFactory> g_dwrite_factory;

    // {5A4B2E10-9F83-4C61-B2A7-3D1E8C90F411}
    constexpr GUID guid_ctx_group_art_dl = {
        0x5a4b2e10, 0x9f83, 0x4c61, { 0xb2, 0xa7, 0x3d, 0x1e, 0x8c, 0x90, 0xf4, 0x11 }
    };
    // {5A4B2E10-9F83-4C61-B2A7-3D1E8C90F412}
    constexpr GUID guid_ctx_cmd_dl_album = {
        0x5a4b2e10, 0x9f83, 0x4c61, { 0xb2, 0xa7, 0x3d, 0x1e, 0x8c, 0x90, 0xf4, 0x12 }
    };
    // {5A4B2E10-9F83-4C61-B2A7-3D1E8C90F413}
    constexpr GUID guid_ctx_cmd_dl_artist = {
        0x5a4b2e10, 0x9f83, 0x4c61, { 0xb2, 0xa7, 0x3d, 0x1e, 0x8c, 0x90, 0xf4, 0x13 }
    };

    std::string to_lower_ascii(std::string s) {
        for (char& c : s) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return s;
    }

    void enqueue_tracks_for_art(metadb_handle_list_cref tracks, ArtType art_type) {
        if (tracks.get_count() == 0) return;

        titleformat_object::ptr tf;
        auto compiler = titleformat_compiler::get();
        if (art_type == ArtType::Artist) {
            compiler->compile_safe(tf, "$if2(%album artist%,%artist%)");
        } else {
            compiler->compile_safe(tf, "$if2(%album artist%,%artist%)|%album%");
        }

        std::unordered_set<std::string> seen;
        std::vector<DownloadRequest> batch;
        pfc::string8 formatted;
        for (t_size i = 0; i < tracks.get_count(); ++i) {
            metadb_handle_ptr h = tracks[i];
            if (!h.is_valid()) continue;
            formatted.reset();
            if (tf.is_valid()) {
                h->format_title(nullptr, formatted, tf, nullptr);
            }
            std::string key = to_lower_ascii(formatted.c_str());
            if (key.empty() || key == "|") {
                const char* p = h->get_path();
                key = p ? p : "";
            }
            if (!seen.insert(key).second) continue;

            DownloadRequest req;
            req.art_key = h->get_path() ? h->get_path() : "";
            req.track = h;
            req.art_type = art_type;
            req.manual = true;
            req.skip_if_present = false;
            batch.push_back(std::move(req));
        }

        if (!batch.empty()) {
            ArtDownloader::get().enqueue_batch(std::move(batch));
            show_artwork_downloader_window();
        }
    }
}

ID2D1Factory* get_d2d_factory() {
    if (!g_d2d_factory) {
        D2D1_FACTORY_OPTIONS opts = {};
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opts,
            reinterpret_cast<void**>(g_d2d_factory.GetAddressOf()));
    }
    return g_d2d_factory.Get();
}

IDWriteFactory* get_dwrite_factory() {
    if (!g_dwrite_factory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(g_dwrite_factory.GetAddressOf()));
    }
    return g_dwrite_factory.Get();
}

class art_downloader_initquit : public initquit {
public:
    void on_init() override {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES };
        InitCommonControlsEx(&icc);
        ArtDownloader::get().start();
    }

    void on_quit() override {
        ArtDownloader::get().stop();
        g_dwrite_factory.Reset();
        g_d2d_factory.Reset();
    }
};

static initquit_factory_t<art_downloader_initquit> g_art_downloader_initquit;

// --- Service bridge implementation for optional ColorFacet integration ---
class artwork_downloader_api_impl : public artwork_downloader_api {
public:
    bool is_auto_download_enabled(ArtType art_type) override {
        DownloaderSettings ds = get_downloader_settings();
        if (art_type == ArtType::FrontCover) return ds.auto_download_album;
        if (art_type == ArtType::Artist)     return ds.auto_download_artist;
        return false;
    }

    void get_art_filenames(pfc::string_base& album_filename_out, pfc::string_base& artist_filename_out) override {
        DownloaderSettings ds = get_downloader_settings();
        album_filename_out = ds.album_filename.empty() ? "folder.jpg" : ds.album_filename.c_str();
        artist_filename_out = ds.artist_filename.empty() ? "artist.jpg" : ds.artist_filename.c_str();
    }

    void enqueue_download(const ArtworkDownloadItem& item) override {
        DownloadRequest req;
        req.art_key = item.art_key ? item.art_key : "";
        req.track = item.track;
        req.art_type = item.art_type;
        req.manual = item.manual;
        req.skip_if_present = item.skip_if_present;
        req.notify_hwnd = item.notify_hwnd;
        ArtDownloader::get().enqueue(std::move(req));
    }

    void enqueue_batch(const ArtworkDownloadItem* items, size_t count) override {
        if (!items || count == 0) return;
        std::vector<DownloadRequest> batch;
        batch.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            DownloadRequest req;
            req.art_key = items[i].art_key ? items[i].art_key : "";
            req.track = items[i].track;
            req.art_type = items[i].art_type;
            req.manual = items[i].manual;
            req.skip_if_present = items[i].skip_if_present;
            req.notify_hwnd = items[i].notify_hwnd;
            batch.push_back(std::move(req));
        }
        ArtDownloader::get().enqueue_batch(std::move(batch));
    }

    void cancel_all() override {
        ArtDownloader::get().cancel_all();
    }

    void show_downloader_window() override {
        show_artwork_downloader_window();
    }

    void register_progress_listener(HWND hwnd) override {
        ArtDownloader::get().register_listener(hwnd);
    }

    void unregister_progress_listener(HWND hwnd) override {
        ArtDownloader::get().unregister_listener(hwnd);
    }

    void get_progress(ArtworkDownloadProgress& out, pfc::string_base& current_item_out) override {
        DownloadProgress p = ArtDownloader::get().get_progress();
        out.active = p.active;
        out.scanning = p.scanning;
        out.total = p.total;
        out.completed = p.completed;
        out.found = p.found;
        out.saved = p.saved;
        out.failed = p.failed;
        out.generation = p.generation;
        current_item_out = p.current_item.c_str();
    }
};

static service_factory_single_t<artwork_downloader_api_impl> g_artwork_downloader_api;

// --- Standalone track context menu (works anywhere in foobar2000, with or without ColorFacet) ---
static contextmenu_group_popup_factory g_ctx_group_art_dl(
    guid_ctx_group_art_dl, contextmenu_groups::root, "ColorFacet Artwork Downloader", 0);

class ArtDownloaderContextMenu : public contextmenu_item_simple {
public:
    enum {
        kCmdAlbumArt = 0,
        kCmdArtistArt,
        kCmdCount
    };

    GUID get_parent() override { return guid_ctx_group_art_dl; }
    unsigned get_num_items() override { return kCmdCount; }

    void get_item_name(unsigned p_index, pfc::string_base& p_out) override {
        switch (p_index) {
            case kCmdAlbumArt:  p_out = "Download Missing Album Art"; break;
            case kCmdArtistArt: p_out = "Download Missing Artist Art"; break;
            default: uBugCheck();
        }
    }

    bool get_item_description(unsigned p_index, pfc::string_base& p_out) override {
        switch (p_index) {
            case kCmdAlbumArt:
                p_out = "Searches online sources and downloads album cover art for the selected tracks.";
                return true;
            case kCmdArtistArt:
                p_out = "Searches online sources and downloads artist pictures for the selected tracks.";
                return true;
            default:
                return false;
        }
    }

    GUID get_item_guid(unsigned p_index) override {
        switch (p_index) {
            case kCmdAlbumArt:  return guid_ctx_cmd_dl_album;
            case kCmdArtistArt: return guid_ctx_cmd_dl_artist;
            default: uBugCheck();
        }
    }

    void context_command(unsigned p_index, metadb_handle_list_cref p_data, const GUID& /*p_caller*/) override {
        switch (p_index) {
            case kCmdAlbumArt:
                enqueue_tracks_for_art(p_data, ArtType::FrontCover);
                break;
            case kCmdArtistArt:
                enqueue_tracks_for_art(p_data, ArtType::Artist);
                break;
            default:
                uBugCheck();
        }
    }
};

static contextmenu_item_factory_t<ArtDownloaderContextMenu> g_art_downloader_ctx_menu;

} // namespace colorfacet
