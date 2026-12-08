#pragma once
#include "pch.h"
#include "facet_config.h"

namespace colorfacet {

struct FacetGroup {
    std::wstring name;
    std::wstring subtitle;
    std::wstring stats_text;
    std::wstring sort_path;
    std::wstring group_key;
    std::string art_key;
    metadb_handle_list tracks;
    double total_duration = 0.0;
    int year = 0;
    bool is_all_row = false;
};

// Filter library tracks using foobar2000 search_filter_manager_v2 (with substring fallback).
void filter_tracks_by_query(
    const metadb_handle_list& all_tracks,
    const std::string& query_utf8,
    metadb_handle_list& out_tracks);

// Group input tracks into sorted FacetGroups according to PaneConfig.
std::vector<FacetGroup> build_pane_groups(
    const metadb_handle_list& input_tracks,
    const PaneConfig& cfg);

// Merge tracks from selected groups (deduplicated, preserving order).
void collect_selected_tracks(
    const std::vector<FacetGroup>& groups,
    const std::vector<bool>& selected,
    metadb_handle_list& out_tracks);

} // namespace colorfacet
