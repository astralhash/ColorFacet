#include "pch.h"
#include "downloader_config.h"

namespace colorfacet {

namespace {

// Downloader cfg_var GUIDs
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

// General cfg_var GUIDs
constexpr GUID g_cfg_columns          = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x20 } };
constexpr GUID g_cfg_dbl_action       = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x21 } };
constexpr GUID g_cfg_mid_action       = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x22 } };
constexpr GUID g_cfg_send_sel         = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x23 } };
constexpr GUID g_cfg_start_play       = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x24 } };
constexpr GUID g_cfg_sel_playlist     = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x27 } };
constexpr GUID g_cfg_queue_playlist   = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x28 } };

// Search cfg_var GUIDs
constexpr GUID g_cfg_search_enter_action = { 0x1a7e2c11, 0x4b90, 0x41a2, { 0x81, 0x10, 0x5c, 0x2a, 0x9e, 0x3b, 0x70, 0x30 } };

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

cfg_string cfg_columns(g_cfg_columns, "");
cfg_int    cfg_dbl_action(g_cfg_dbl_action, static_cast<int>(DoubleClickAction::SendAndPlay));
cfg_int    cfg_mid_action(g_cfg_mid_action, static_cast<int>(MiddleClickAction::AddToQueue));
cfg_bool   cfg_send_sel(g_cfg_send_sel, true);
cfg_bool   cfg_start_play(g_cfg_start_play, true);
cfg_string cfg_sel_playlist(g_cfg_sel_playlist, "ColorFacet Selection");
cfg_string cfg_queue_playlist(g_cfg_queue_playlist, "ColorFacet Playback");

cfg_int    cfg_search_enter_action(g_cfg_search_enter_action, static_cast<int>(SearchEnterAction::PlayImmediately));

std::mutex g_settings_mutex;
bool g_dl_cache_init = false;
DownloaderSettings g_dl_cache;
bool g_gen_cache_init = false;
GeneralSettings g_gen_cache;
bool g_search_cache_init = false;
SearchSettings g_search_cache;

std::string serialize_columns(const std::vector<GlobalColumnDef>& cols) {
    // Format: one line per column: name \t pattern \t subtitle \t art_type
    std::string out;
    for (const auto& c : cols) {
        out += c.name;
        out.push_back('\t');
        out += c.pattern;
        out.push_back('\t');
        out += c.subtitle_pattern;
        out.push_back('\t');
        out += std::to_string(static_cast<int>(c.default_art));
        out.push_back('\n');
    }
    return out;
}

std::vector<GlobalColumnDef> deserialize_columns(const std::string& raw) {
    std::vector<GlobalColumnDef> cols;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t nl = raw.find('\n', pos);
        if (nl == std::string::npos) nl = raw.size();
        std::string line = raw.substr(pos, nl - pos);
        pos = nl + 1;
        if (line.empty()) continue;

        GlobalColumnDef c;
        size_t t1 = line.find('\t');
        if (t1 == std::string::npos) continue;
        c.name = line.substr(0, t1);
        size_t t2 = line.find('\t', t1 + 1);
        if (t2 == std::string::npos) {
            c.pattern = line.substr(t1 + 1);
        } else {
            c.pattern = line.substr(t1 + 1, t2 - t1 - 1);
            size_t t3 = line.find('\t', t2 + 1);
            if (t3 == std::string::npos) {
                c.subtitle_pattern = line.substr(t2 + 1);
            } else {
                c.subtitle_pattern = line.substr(t2 + 1, t3 - t2 - 1);
                int at = atoi(line.substr(t3 + 1).c_str());
                c.default_art = static_cast<ArtType>(std::clamp(at, 0, 4));
            }
        }
        if (!c.name.empty() && !c.pattern.empty()) {
            cols.push_back(std::move(c));
        }
    }
    return cols;
}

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

GeneralSettings read_gen_from_cfg() {
    GeneralSettings s = get_default_general_settings();
    std::string raw_cols = cfg_columns.get().c_str();
    if (!raw_cols.empty()) {
        auto parsed = deserialize_columns(raw_cols);
        if (!parsed.empty()) s.columns = std::move(parsed);
    }
    s.double_click_action = static_cast<DoubleClickAction>(std::clamp<int>(static_cast<int>(cfg_dbl_action.get()), 0, 5));
    s.middle_click_action = static_cast<MiddleClickAction>(std::clamp<int>(static_cast<int>(cfg_mid_action.get()), 0, 5));
    s.send_selection_to_playlist = cfg_send_sel.get();
    s.start_playback_on_send = cfg_start_play.get();
    s.selection_playlist_name = cfg_sel_playlist.get().c_str();
    if (s.selection_playlist_name.empty()) s.selection_playlist_name = "ColorFacet Selection";
    s.queue_playlist_name = cfg_queue_playlist.get().c_str();
    if (s.queue_playlist_name.empty()) s.queue_playlist_name = "ColorFacet Playback";
    return s;
}

SearchSettings read_search_from_cfg() {
    SearchSettings s;
    int act = std::clamp<int>(static_cast<int>(cfg_search_enter_action.get()), 0, 1);
    s.enter_action = static_cast<SearchEnterAction>(act);
    return s;
}

} // namespace

GeneralSettings get_default_general_settings() {
    GeneralSettings s;
    s.columns = {
        { "Genre",          "%<genre>%",                   "",                     ArtType::FrontCover },
        { "Album Artist",   "%<album artist>%",            "",                     ArtType::Artist },
        { "Artist",         "%<artist>%",                  "",                     ArtType::Artist },
        { "Date",           "$year(%date%)",               "",                     ArtType::FrontCover },
        { "Album",          "%album%",                     "%album artist%",       ArtType::FrontCover },
        { "Artist / Album", "[%album artist% - ]%album%",  "[%date%]",             ArtType::FrontCover },
        { "Track",          "[%tracknumber%. ]%title%",    "%album%",              ArtType::FrontCover },
        { "Title",          "%title%",                     "%artist%",             ArtType::FrontCover },
        { "Folder",         "$directory(%path%,1)",        "$directory(%path%,2)", ArtType::FrontCover },
        { "Filename",       "%filename%",                  "",                     ArtType::FrontCover },
    };
    s.double_click_action = DoubleClickAction::SendAndPlay;
    s.middle_click_action = MiddleClickAction::AddToQueue;
    s.send_selection_to_playlist = true;
    s.start_playback_on_send = true;
    s.selection_playlist_name = "ColorFacet Selection";
    s.queue_playlist_name = "ColorFacet Playback";
    return s;
}

GeneralSettings get_general_settings() {
    std::lock_guard<std::mutex> lock(g_settings_mutex);
    if (!g_gen_cache_init) {
        g_gen_cache = read_gen_from_cfg();
        g_gen_cache_init = true;
    }
    return g_gen_cache;
}

void set_general_settings(const GeneralSettings& s) {
    std::string ser = serialize_columns(s.columns);
    cfg_columns = ser.c_str();
    cfg_dbl_action = static_cast<int>(s.double_click_action);
    cfg_mid_action = static_cast<int>(s.middle_click_action);
    cfg_send_sel = s.send_selection_to_playlist;
    cfg_start_play = s.start_playback_on_send;
    cfg_sel_playlist = s.selection_playlist_name.empty() ? "ColorFacet Selection" : s.selection_playlist_name.c_str();
    cfg_queue_playlist = s.queue_playlist_name.empty() ? "ColorFacet Playback" : s.queue_playlist_name.c_str();

    std::lock_guard<std::mutex> lock(g_settings_mutex);
    g_gen_cache = read_gen_from_cfg();
    g_gen_cache_init = true;
}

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

SearchSettings get_default_search_settings() {
    return SearchSettings{};
}

SearchSettings get_search_settings() {
    std::lock_guard<std::mutex> lock(g_settings_mutex);
    if (!g_search_cache_init) {
        g_search_cache = read_search_from_cfg();
        g_search_cache_init = true;
    }
    return g_search_cache;
}

void set_search_settings(const SearchSettings& s) {
    cfg_search_enter_action = std::clamp<int>(static_cast<int>(s.enter_action), 0, 1);

    std::lock_guard<std::mutex> lock(g_settings_mutex);
    g_search_cache = read_search_from_cfg();
    g_search_cache_init = true;
}

} // namespace colorfacet
