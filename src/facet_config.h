#pragma once
#include "pch.h"

namespace colorfacet {

enum class ViewMode : uint32_t {
    Text = 0,
    ArtBottomLabels = 1,
    ArtRightLabels = 2,
    ArtNoLabels = 3,
};

enum class ArtType : uint32_t {
    FrontCover = 0,
    Artist = 1,
    BackCover = 2,
    Disc = 3,
    Icon = 4,
};

enum class SortBy : uint32_t {
    Name = 0,
    TrackCount = 1,
    Duration = 2,
    Year = 3,
    Path = 4,
};

enum class GroupStyle : uint32_t {
    None = 0,
    Sections = 1,
    Stacks = 2,
};

struct GroupPreset {
    const char* name;
    const char* pattern;
    GroupStyle default_style;
};

inline const std::vector<GroupPreset>& get_group_presets() {
    static const std::vector<GroupPreset> presets = {
        { "Album Artist",       "%album artist%",                                      GroupStyle::Stacks },
        { "Artist",             "%artist%",                                            GroupStyle::Stacks },
        { "Decade",             "$if2($mul($div($year(%date%),10),10)s,Unknown)",      GroupStyle::Sections },
        { "Year",               "$if2($year(%date%),Unknown)",                         GroupStyle::Sections },
        { "Genre",              "%genre%",                                             GroupStyle::Sections },
        { "First Letter (A-Z)", "$upper($left($swapprefix(%album%),1))",               GroupStyle::Sections },
        { "Folder",             "$directory(%path%,2)",                                GroupStyle::Stacks },
    };
    return presets;
}

enum class SelectionAction : uint32_t {
    SendToLibraryPlaylist = 0,
    None = 1,
};

enum class DoubleClickAction : uint32_t {
    SendAndPlay = 0,               // Send to "ColorFacet Playback" (& Play)
    SendToCurrentPlaylist = 1,
    AddToCurrentPlaylist = 2,
    SendToNewPlaylistAndPlay = 3,
    AddToLibraryQueue = 4,         // Add to "ColorFacet Playback"
    SendToLibrarySelection = 5,    // Send to "ColorFacet Selection" (& Play)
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

struct ColumnPreset {
    const char* name;
    const char* pattern;
    const char* subtitle_pattern;
    ArtType default_art;
};

inline const std::vector<ColumnPreset>& get_column_presets() {
    static const std::vector<ColumnPreset> presets = {
        { "Genre",         "%<genre>%",                    "",                        ArtType::FrontCover },
        { "Artist",        "%<artist>%",                   "",                        ArtType::Artist },
        { "Album Artist",  "%<album artist>%",             "",                        ArtType::Artist },
        { "Album",         "%album%",                      "%album artist%",          ArtType::FrontCover },
        { "Artist / Album","[%album artist% - ]%album%",   "[%date%]",                ArtType::FrontCover },
        { "Date",          "$year(%date%)",                "",                        ArtType::FrontCover },
        { "Folder",        "$directory(%path%,1)",         "$directory(%path%,2)",    ArtType::FrontCover },
    };
    return presets;
}

struct PaneConfig {
    std::string title = "Album";
    std::string pattern = "%album%";
    std::string subtitle_pattern = "%album artist%";
    ViewMode view_mode = ViewMode::Text;
    ArtType art_type = ArtType::FrontCover;
    int thumb_size = 128; // DIPs (48..320)
    int fixed_columns = 0; // 0 = fixed px (thumb_size), 2..5 = keep N items per row fitting width
    SortBy sort_by = SortBy::Name;
    bool sort_descending = false;
    bool show_all_item = true;
    bool show_stats_column = true;
    float weight = 1.0f; // Relative horizontal width weight
    std::string group_pattern; // Optional titleformat pattern for grouping (empty = ungrouped)
    GroupStyle group_style = GroupStyle::None;
    bool group_sort_descending = false;
};

struct ElementConfig {
    static constexpr uint32_t kVersion = 3;

    std::vector<PaneConfig> panes;
    bool show_search_bar = true;
    SelectionAction selection_action = SelectionAction::SendToLibraryPlaylist;
    DoubleClickAction double_click_action = DoubleClickAction::SendAndPlay;
    std::string target_playlist_name = "ColorFacet Selection";

    static ElementConfig make_default() {
        ElementConfig cfg;

        PaneConfig p1;
        p1.title = "Genre";
        p1.pattern = "%<genre>%";
        p1.subtitle_pattern = "";
        p1.view_mode = ViewMode::Text;
        p1.art_type = ArtType::FrontCover;
        p1.weight = 0.75f;

        PaneConfig p2;
        p2.title = "Artist";
        p2.pattern = "%<album artist>%";
        p2.subtitle_pattern = "";
        p2.view_mode = ViewMode::Text;
        p2.art_type = ArtType::Artist;
        p2.weight = 1.0f;

        PaneConfig p3;
        p3.title = "Album";
        p3.pattern = "%album%";
        p3.subtitle_pattern = "%album artist%";
        p3.view_mode = ViewMode::ArtBottomLabels;
        p3.art_type = ArtType::FrontCover;
        p3.thumb_size = 128;
        p3.weight = 1.8f;

        cfg.panes = { p1, p2, p3 };
        return cfg;
    }

    ui_element_config::ptr serialize(const GUID& elem_guid) const {
        ui_element_config_builder out;
        out << kVersion;
        out << static_cast<uint32_t>(show_search_bar ? 1 : 0);
        out << static_cast<uint32_t>(selection_action);
        out << static_cast<uint32_t>(double_click_action);
        out << pfc::string8(target_playlist_name.c_str());
        out << static_cast<uint32_t>(panes.size());
        for (const auto& p : panes) {
            out << pfc::string8(p.title.c_str());
            out << pfc::string8(p.pattern.c_str());
            out << pfc::string8(p.subtitle_pattern.c_str());
            out << static_cast<uint32_t>(p.view_mode);
            out << static_cast<uint32_t>(p.art_type);
            out << static_cast<int32_t>(p.thumb_size);
            out << static_cast<int32_t>(p.fixed_columns);
            out << static_cast<uint32_t>(p.sort_by);
            out << static_cast<uint32_t>(p.sort_descending ? 1 : 0);
            out << static_cast<uint32_t>(p.show_all_item ? 1 : 0);
            out << static_cast<uint32_t>(p.show_stats_column ? 1 : 0);
            out << p.weight;
            out << pfc::string8(p.group_pattern.c_str());
            out << static_cast<uint32_t>(p.group_style);
            out << static_cast<uint32_t>(p.group_sort_descending ? 1 : 0);
        }
        return out.finish(elem_guid);
    }

    static ElementConfig deserialize(ui_element_config::ptr data) {
        if (!data.is_valid() || data->get_data_size() == 0) {
            return make_default();
        }
        try {
            ui_element_config_parser in(data);
            uint32_t version = 0;
            in >> version;
            if (version < 1 || version > kVersion) {
                return make_default();
            }
            ElementConfig cfg;
            uint32_t search_bar = 1, sel_act = 0, dbl_act = 0, pane_count = 0;
            pfc::string8 pl_name;
            in >> search_bar >> sel_act >> dbl_act >> pl_name >> pane_count;
            cfg.show_search_bar = (search_bar != 0);
            cfg.selection_action = static_cast<SelectionAction>(sel_act);
            cfg.double_click_action = static_cast<DoubleClickAction>(dbl_act);
            cfg.target_playlist_name = pl_name.c_str();
            if (pane_count == 0 || pane_count > 12) {
                return make_default();
            }
            cfg.panes.reserve(pane_count);
            for (uint32_t i = 0; i < pane_count; ++i) {
                PaneConfig p;
                pfc::string8 title, pat, sub;
                uint32_t vm = 0, at = 0, sb = 0, desc = 0, all = 1, stats = 1;
                int32_t ts = 128;
                int32_t fc = 0;
                float w = 1.0f;
                if (version >= 2) {
                    in >> title >> pat >> sub >> vm >> at >> ts >> fc >> sb >> desc >> all >> stats >> w;
                } else {
                    in >> title >> pat >> sub >> vm >> at >> ts >> sb >> desc >> all >> stats >> w;
                }
                p.title = title.c_str();
                p.pattern = pat.c_str();
                p.subtitle_pattern = sub.c_str();
                p.view_mode = static_cast<ViewMode>(std::min<uint32_t>(vm, 3));
                p.art_type = static_cast<ArtType>(std::min<uint32_t>(at, 4));
                p.thumb_size = std::clamp<int>(ts, 48, 320);
                p.fixed_columns = (fc >= 2 && fc <= 5) ? fc : 0;
                p.sort_by = static_cast<SortBy>(std::min<uint32_t>(sb, 4));
                p.sort_descending = (desc != 0);
                p.show_all_item = (all != 0);
                p.show_stats_column = (stats != 0);
                p.weight = std::clamp(w, 0.1f, 10.0f);
                if (version >= 3) {
                    pfc::string8 gpat;
                    uint32_t gstyle = 0, gdesc = 0;
                    in >> gpat >> gstyle >> gdesc;
                    p.group_pattern = gpat.c_str();
                    p.group_style = static_cast<GroupStyle>(std::min<uint32_t>(gstyle, 2));
                    p.group_sort_descending = (gdesc != 0);
                    if (p.group_pattern.empty()) {
                        p.group_style = GroupStyle::None;
                    }
                }
                cfg.panes.push_back(std::move(p));
            }
            return cfg;
        } catch (...) {
            return make_default();
        }
    }
};

} // namespace colorfacet
