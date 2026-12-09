#pragma once
#include "pch.h"
#include "facet_config.h"

namespace colorfacet {

// Preferences -> Media Library -> ColorFacet (General)
// {9B2F4A10-7C83-4D51-A6E2-1F3C9D4B8207}
static constexpr GUID guid_colorfacet_prefs = {
    0x9b2f4a10, 0x7c83, 0x4d51, { 0xa6, 0xe2, 0x1f, 0x3c, 0x9d, 0x4b, 0x82, 0x07 }
};

// Preferences -> Media Library -> ColorFacet -> Search
// {9B2F4A10-7C83-4D51-A6E2-1F3C9D4B8209}
static constexpr GUID guid_colorfacet_search_prefs = {
    0x9b2f4a10, 0x7c83, 0x4d51, { 0xa6, 0xe2, 0x1f, 0x3c, 0x9d, 0x4b, 0x82, 0x09 }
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

enum class SearchEnterAction : uint32_t {
    PlayImmediately = 0, // Single Enter plays filtered result immediately
    FocusPaneFirst = 1,  // Double Enter: 1st Enter focuses active pane, 2nd Enter plays
};

struct SearchSettings {
    SearchEnterAction enter_action = SearchEnterAction::PlayImmediately;
};

// Thread-safe snapshots
GeneralSettings get_general_settings();
void set_general_settings(const GeneralSettings& s);
GeneralSettings get_default_general_settings();

SearchSettings get_search_settings();
void set_search_settings(const SearchSettings& s);
SearchSettings get_default_search_settings();

} // namespace colorfacet
