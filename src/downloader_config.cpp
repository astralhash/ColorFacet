#include "pch.h"
#include "downloader_config.h"

namespace colorfacet {

namespace {

// Downloader cfg_var GUIDs (kept identical for backwards compatibility)
constexpr GUID g_cfg_auto_album       = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x01 } };
constexpr GUID g_cfg_auto_artist      = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x02 } };
constexpr GUID g_cfg_auto_save        = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x03 } };
constexpr GUID g_cfg_min_certainty    = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x04 } };
constexpr GUID g_cfg_src_itunes       = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x05 } };
constexpr GUID g_cfg_src_mb           = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x06 } };
constexpr GUID g_cfg_src_dz_album     = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x07 } };
constexpr GUID g_cfg_src_dz_artist    = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x08 } };
constexpr GUID g_cfg_src_tadb_artist  = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x09 } };
constexpr GUID g_cfg_album_filename   = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x0a } };
constexpr GUID g_cfg_artist_filename  = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x0b } };
constexpr GUID g_cfg_artist_parent    = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x0c } };
constexpr GUID g_cfg_overwrite        = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x0d } };
constexpr GUID g_cfg_prompt_below     = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x0e } };

cfg_bool   cfg_auto_download_album(g_cfg_auto_album, false);
cfg_bool   cfg_auto_download_artist(g_cfg_auto_artist, false);
cfg_bool   cfg_auto_save_to_folder(g_cfg_auto_save, true);
cfg_int    cfg_min_certainty_percent(g_cfg_min_certainty, 80);

cfg_bool   cfg_src_itunes(g_cfg_src_itunes, true);
cfg_bool   cfg_src_musicbrainz(g_cfg_src_mb, true);
cfg_bool   cfg_src_deezer_album(g_cfg_src_dz_album, true);
cfg_bool   cfg_src_deezer_artist(g_cfg_src_dz_artist, true);
cfg_bool   cfg_src_theaudiodb_artist(g_cfg_src_tadb_artist, true);

cfg_string cfg_album_filename(g_cfg_album_filename, "folder.jpg");
cfg_string cfg_artist_filename(g_cfg_artist_filename, "artist.jpg");
cfg_bool   cfg_save_artist_to_parent(g_cfg_artist_parent, true);
cfg_bool   cfg_overwrite_existing(g_cfg_overwrite, false);
cfg_bool   cfg_prompt_below_threshold(g_cfg_prompt_below, false);

std::mutex g_settings_mutex;
bool g_dl_cache_init = false;
DownloaderSettings g_dl_cache;

DownloaderSettings read_dl_from_cfg() {
    DownloaderSettings s;
    s.auto_download_album = cfg_auto_download_album.get();
    s.auto_download_artist = cfg_auto_download_artist.get();
    s.auto_save_to_folder = cfg_auto_save_to_folder.get();
    s.min_certainty_percent = std::clamp<int>(static_cast<int>(cfg_min_certainty_percent.get()), 50, 100);
    s.prompt_below_threshold = cfg_prompt_below_threshold.get();
    s.src_itunes = cfg_src_itunes.get();
    s.src_musicbrainz = cfg_src_musicbrainz.get();
    s.src_deezer_album = cfg_src_deezer_album.get();
    s.src_deezer_artist = cfg_src_deezer_artist.get();
    s.src_theaudiodb_artist = cfg_src_theaudiodb_artist.get();
    s.album_filename = cfg_album_filename.get().c_str();
    if (s.album_filename.empty()) s.album_filename = "folder.jpg";
    s.artist_filename = cfg_artist_filename.get().c_str();
    if (s.artist_filename.empty()) s.artist_filename = "artist.jpg";
    s.save_artist_to_parent = cfg_save_artist_to_parent.get();
    s.overwrite_existing = cfg_overwrite_existing.get();
    return s;
}

} // namespace

DownloaderSettings get_default_downloader_settings() {
    return DownloaderSettings{};
}

DownloaderSettings get_downloader_settings() {
    std::lock_guard<std::mutex> lock(g_settings_mutex);
    if (!g_dl_cache_init) {
        g_dl_cache = read_dl_from_cfg();
        g_dl_cache_init = true;
    }
    return g_dl_cache;
}

void set_downloader_settings(const DownloaderSettings& s) {
    cfg_auto_download_album = s.auto_download_album;
    cfg_auto_download_artist = s.auto_download_artist;
    cfg_auto_save_to_folder = s.auto_save_to_folder;
    cfg_min_certainty_percent = std::clamp(s.min_certainty_percent, 50, 100);
    cfg_prompt_below_threshold = s.prompt_below_threshold;

    cfg_src_itunes = s.src_itunes;
    cfg_src_musicbrainz = s.src_musicbrainz;
    cfg_src_deezer_album = s.src_deezer_album;
    cfg_src_deezer_artist = s.src_deezer_artist;
    cfg_src_theaudiodb_artist = s.src_theaudiodb_artist;

    cfg_album_filename = s.album_filename.empty() ? "folder.jpg" : s.album_filename.c_str();
    cfg_artist_filename = s.artist_filename.empty() ? "artist.jpg" : s.artist_filename.c_str();
    cfg_save_artist_to_parent = s.save_artist_to_parent;
    cfg_overwrite_existing = s.overwrite_existing;

    std::lock_guard<std::mutex> lock(g_settings_mutex);
    g_dl_cache = read_dl_from_cfg();
    g_dl_cache_init = true;
}

} // namespace colorfacet
