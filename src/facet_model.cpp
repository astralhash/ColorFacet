#include "pch.h"
#include "facet_model.h"
#include <shlwapi.h>

namespace colorfacet {

namespace {

bool is_simple_multivalue_pattern(const std::string& pat, std::string& field_out) {
    // Matches "%<field>%"
    if (pat.size() > 4 && pat[0] == '%' && pat[1] == '<' &&
        pat[pat.size() - 2] == '>' && pat[pat.size() - 1] == '%') {
        field_out = pat.substr(2, pat.size() - 4);
        for (char c : field_out) {
            if (c == '%' || c == '<' || c == '>' || c == '$' || c == '[') return false;
        }
        return !field_out.empty();
    }
    return false;
}

int parse_year_from_info(const file_info& info) {
    const char* date = info.meta_get("DATE", 0);
    if (!date) date = info.meta_get("YEAR", 0);
    if (!date) return 0;
    int y = 0;
    while (*date && (*date < '0' || *date > '9')) ++date;
    for (int i = 0; i < 4 && *date >= '0' && *date <= '9'; ++i, ++date) {
        y = y * 10 + (*date - '0');
    }
    return y;
}

std::string to_lower_ascii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

std::wstring format_stats(size_t count, double duration) {
    wchar_t buf[64];
    std::wstring dur = format_duration(duration);
    swprintf_s(buf, L"%zu (%s)", count, dur.c_str());
    return buf;
}

} // namespace

void filter_tracks_by_query(
    const metadb_handle_list& all_tracks,
    const std::string& query_utf8,
    metadb_handle_list& out_tracks)
{
    out_tracks.remove_all();
    if (query_utf8.empty()) {
        out_tracks = all_tracks;
        return;
    }

    const size_t n = all_tracks.get_count();
    if (n == 0) return;

    try {
        auto sfm = search_filter_manager_v2::get();
        auto filter = sfm->create_ex(query_utf8.c_str(), nullptr, search_filter_manager_v2::KFlagSuppressNotify);
        if (filter.is_valid()) {
            std::vector<bool> results(n, false);
            // Note: std::vector<bool> has no .data(), use uint8_t / raw bool array
            std::unique_ptr<bool[]> mask(new bool[n]);
            filter->test_multi(all_tracks, mask.get());
            for (size_t i = 0; i < n; ++i) {
                if (mask[i]) {
                    out_tracks.add_item(all_tracks[i]);
                }
            }
            return;
        }
    } catch (...) {
        // Fallback while user is typing an incomplete query expression
    }

    std::string needle = to_lower_ascii(query_utf8);
    auto meta_db = metadb_v2::get();
    for (size_t i = 0; i < n; ++i) {
        const auto& handle = all_tracks[i];
        metadb_info_container::ptr info_ref;
        if (handle->get_info_ref(info_ref) && info_ref.is_valid()) {
            const file_info& fi = info_ref->info();
            auto check = [&](const char* field) -> bool {
                const char* v = fi.meta_get(field, 0);
                if (!v) return false;
                return to_lower_ascii(v).find(needle) != std::string::npos;
            };
            if (check("ARTIST") || check("ALBUM ARTIST") || check("ALBUM") ||
                check("TITLE") || check("GENRE") || check("DATE")) {
                out_tracks.add_item(handle);
            }
        }
    }
}

std::vector<FacetGroup> build_pane_groups(
    const metadb_handle_list& input_tracks,
    const PaneConfig& cfg)
{
    std::vector<FacetGroup> result;
    const size_t n = input_tracks.get_count();

    titleformat_object::ptr tf_main;
    titleformat_object::ptr tf_sub;
    titleformat_object::ptr tf_group;
    auto compiler = titleformat_compiler::get();
    std::string mv_field;
    const bool is_mv = is_simple_multivalue_pattern(cfg.pattern, mv_field);
    if (!is_mv) {
        compiler->compile_safe(tf_main, cfg.pattern.c_str());
    }
    if (!cfg.subtitle_pattern.empty()) {
        compiler->compile_safe(tf_sub, cfg.subtitle_pattern.c_str());
    }
    if (cfg.group_style != GroupStyle::None && !cfg.group_pattern.empty()) {
        compiler->compile_safe(tf_group, cfg.group_pattern.c_str());
    }

    // Group map: lowercased UTF-8 key -> index in groups vector
    std::unordered_map<std::string, size_t> key_to_idx;
    key_to_idx.reserve(std::min<size_t>(n, 4096));
    std::vector<FacetGroup> groups;

    pfc::string8 formatted;
    pfc::string8 sub_formatted;
    pfc::string8 grp_formatted;
    double grand_duration = 0.0;

    auto add_to_group = [&](const std::string& display_utf8,
                            const metadb_handle_ptr& handle,
                            double length,
                            int year) {
        std::string key = to_lower_ascii(display_utf8);
        auto it = key_to_idx.find(key);
        if (it == key_to_idx.end()) {
            size_t idx = groups.size();
            key_to_idx.emplace(std::move(key), idx);
            FacetGroup g;
            g.name = utf8_to_wide(display_utf8);
            g.art_key = handle->get_path();
            {
                const char* rp = handle->get_path();
                if (rp && strncmp(rp, "file://", 7) == 0) rp += 7;
                g.sort_path = rp ? utf8_to_wide(rp) : std::wstring();
            }
            g.year = year;
            if (tf_sub.is_valid()) {
                sub_formatted.reset();
                handle->format_title(nullptr, sub_formatted, tf_sub, nullptr);
                g.subtitle = utf8_to_wide(sub_formatted.c_str(), sub_formatted.get_length());
            }
            if (tf_group.is_valid()) {
                grp_formatted.reset();
                handle->format_title(nullptr, grp_formatted, tf_group, nullptr);
                if (grp_formatted.is_empty()) {
                    g.group_key = L"?";
                } else {
                    g.group_key = utf8_to_wide(grp_formatted.c_str(), grp_formatted.get_length());
                }
            }
            g.total_duration = (length > 0.0 ? length : 0.0);
            g.tracks.add_item(handle);
            groups.push_back(std::move(g));
        } else {
            FacetGroup& g = groups[it->second];
            g.tracks.add_item(handle);
            if (length > 0.0) g.total_duration += length;
            if (g.year == 0 && year != 0) g.year = year;
        }
    };

    for (size_t i = 0; i < n; ++i) {
        const auto& handle = input_tracks[i];
        double length = handle->get_length();
        if (length > 0.0) grand_duration += length;

        int year = 0;
        metadb_info_container::ptr info_ref;
        const bool has_info = handle->get_info_ref(info_ref) && info_ref.is_valid();
        if (has_info) {
            year = parse_year_from_info(info_ref->info());
        }

        if (is_mv) {
            bool added_any = false;
            if (has_info) {
                const file_info& fi = info_ref->info();
                t_size field_idx = fi.meta_find(mv_field.c_str());
                // Fallback for "album artist" -> "artist" just like foobar2000 %album artist%
                if (field_idx == ~t_size(0) && _stricmp(mv_field.c_str(), "album artist") == 0) {
                    field_idx = fi.meta_find("artist");
                }
                if (field_idx != ~t_size(0)) {
                    const t_size val_count = fi.meta_enum_value_count(field_idx);
                    for (t_size v = 0; v < val_count; ++v) {
                        const char* val = fi.meta_enum_value(field_idx, v);
                        if (val && *val) {
                            add_to_group(val, handle, length, year);
                            added_any = true;
                        }
                    }
                }
            }
            if (!added_any) {
                add_to_group("?", handle, length, year);
            }
        } else {
            formatted.reset();
            if (tf_main.is_valid()) {
                handle->format_title(nullptr, formatted, tf_main, nullptr);
            }
            if (formatted.is_empty()) {
                add_to_group("?", handle, length, year);
            } else {
                add_to_group(std::string(formatted.c_str(), formatted.get_length()), handle, length, year);
            }
        }
    }

    // Format stats text
    for (auto& g : groups) {
        g.stats_text = format_stats(g.tracks.get_count(), g.total_duration);
    }

    // Sort groups
    std::sort(groups.begin(), groups.end(), [&](const FacetGroup& a, const FacetGroup& b) {
        int cmp = 0;
        switch (cfg.sort_by) {
            case SortBy::TrackCount:
                if (a.tracks.get_count() != b.tracks.get_count())
                    cmp = (a.tracks.get_count() < b.tracks.get_count()) ? -1 : 1;
                break;
            case SortBy::Duration:
                if (a.total_duration != b.total_duration)
                    cmp = (a.total_duration < b.total_duration) ? -1 : 1;
                break;
            case SortBy::Year:
                if (a.year != b.year)
                    cmp = (a.year < b.year) ? -1 : 1;
                break;
            case SortBy::Path:
                cmp = StrCmpLogicalW(a.sort_path.c_str(), b.sort_path.c_str());
                break;
            case SortBy::Name:
            default:
                break;
        }
        if (cmp == 0) {
            cmp = StrCmpLogicalW(a.name.c_str(), b.name.c_str());
        }
        return cfg.sort_descending ? (cmp > 0) : (cmp < 0);
    });

    const bool include_all = cfg.show_all_item && groups.size() > 1;
    result.reserve(groups.size() + (include_all ? 1 : 0));
    if (include_all) {
        FacetGroup all_row;
        wchar_t label[128];
        swprintf_s(label, L"All (%zu)", groups.size());
        all_row.name = label;
        all_row.subtitle = format_duration(grand_duration);
        all_row.stats_text = format_stats(n, grand_duration);
        all_row.tracks = input_tracks;
        all_row.total_duration = grand_duration;
        all_row.is_all_row = true;
        result.push_back(std::move(all_row));
    }

    for (auto& g : groups) {
        result.push_back(std::move(g));
    }
    return result;
}

void collect_selected_tracks(
    const std::vector<FacetGroup>& groups,
    const std::vector<bool>& selected,
    metadb_handle_list& out_tracks)
{
    out_tracks.remove_all();
    bool any_selected = false;
    bool all_row_selected = false;

    for (size_t i = 0; i < groups.size() && i < selected.size(); ++i) {
        if (selected[i]) {
            any_selected = true;
            if (groups[i].is_all_row) {
                all_row_selected = true;
                out_tracks = groups[i].tracks;
                return;
            }
        }
    }

    if (!any_selected) {
        // Nothing explicitly selected -> pass through all tracks
        if (!groups.empty() && groups[0].is_all_row) {
            out_tracks = groups[0].tracks;
            return;
        }
        std::unordered_set<const metadb_handle*> seen;
        for (const auto& g : groups) {
            for (size_t j = 0; j < g.tracks.get_count(); ++j) {
                const auto& h = g.tracks[j];
                if (seen.insert(h.get_ptr()).second) {
                    out_tracks.add_item(h);
                }
            }
        }
        return;
    }

    std::unordered_set<const metadb_handle*> seen;
    for (size_t i = 0; i < groups.size() && i < selected.size(); ++i) {
        if (!selected[i]) continue;
        const auto& tracks = groups[i].tracks;
        for (size_t j = 0; j < tracks.get_count(); ++j) {
            const auto& h = tracks[j];
            if (seen.insert(h.get_ptr()).second) {
                out_tracks.add_item(h);
            }
        }
    }
}

} // namespace colorfacet
