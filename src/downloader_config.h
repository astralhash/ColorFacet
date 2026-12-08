#pragma once
#include "pch.h"
#include "facet_config.h"

namespace colorfacet {

// Preferences → Media Library → ColorFacet (General)
// {9B2F4A10-7C83-4D51-A6E2-1F3C9D4B8207}
static constexpr GUID guid_colorfacet_prefs = {
    0x9b2f4a10, 0x7c83, 0x4d51, { 0xa6, 0xe2, 0x1f, 0x3c, 0x9d, 0x4b, 0x82, 0x07 }
};

// Preferences → Media Library → ColorFacet → Artwork Downloader
// {9B2F4A10-7C83-4D51-A6E2-1F3C9D4B8208}
static constexpr GUID guid_colorfacet_downloader_prefs = {
    0x9b2f4a10, 0x7c83, 0x4d51, { 0xa6, 0xe2, 0x1f, 0x3c, 0x9d, 0x4b, 0x82, 0x08 }
};

enum class MiddleClickAction : uint32_t {
    AddToQueue = 0,
    AddToCurrentPlaylist = 1,
    SendToCurrentPlaylist = 2,
    None = 3,
    AddToLibraryQueue = 4,
    SendToLibraryQueue = 5,
};

struct GlobalColumnDef {
    std::string name;
    std::string pattern;
    std::string subtitle_pattern;
    ArtType default_art = ArtType::FrontCover;
};

struct GeneralSettings {
    std::vector<GlobalColumnDef> columns;
    DoubleClickAction double_click_action = DoubleClickAction::SendAndPlay;
    MiddleClickAction middle_click_action = MiddleClickAction::AddToQueue;
    bool send_selection_to_playlist = true;
    bool start_playback_on_send = true;
    std::string selection_playlist_name = "ColorFacet Selection";
    std::string queue_playlist_name = "ColorFacet Playback";
};

struct DownloaderSettings {
    bool auto_download_album = false;
    bool auto_download_artist = false;
    bool auto_save_to_folder = true;
    int min_certainty_percent = 80; // 50..100
    bool prompt_below_threshold = false;

    bool src_itunes = true;
    bool src_musicbrainz = true;
    bool src_deezer_album = true;
    bool src_deezer_artist = true;
    bool src_theaudiodb_artist = true;

    std::string album_filename = "folder.jpg";
    std::string artist_filename = "artist.jpg";
    bool save_artist_to_parent = true;
    bool overwrite_existing = false;
};

// Thread-safe snapshots
GeneralSettings get_general_settings();
void set_general_settings(const GeneralSettings& s);
GeneralSettings get_default_general_settings();

DownloaderSettings get_downloader_settings();
void set_downloader_settings(const DownloaderSettings& s);
DownloaderSettings get_default_downloader_settings();

// Helper to open the dedicated Artwork Downloader window
void show_artwork_downloader_window();

} // namespace colorfacet
