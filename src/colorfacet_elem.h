#pragma once
#include "pch.h"
#include "facet_config.h"
#include "facet_model.h"
#include "pane_view.h"
#include "art_downloader_service.h"

namespace colorfacet {

// {8E4C7A21-5B93-4F62-9A14-3D8E6C2F51B0}
static constexpr GUID guid_colorfacet_elem = {
    0x8e4c7a21, 0x5b93, 0x4f62, { 0x9a, 0x14, 0x3d, 0x8e, 0x6c, 0x2f, 0x51, 0xb0 }
};

class ColorFacetElement : public ui_element_instance, private library_callback_v2_dynamic_impl_base, private message_filter_impl_base {
public:
    ColorFacetElement(ui_element_config::ptr cfg, ui_element_instance_callback_ptr callback);
    ~ColorFacetElement();

    bool create_window(HWND parent);

    // ui_element_instance
    fb2k::hwnd_t get_wnd() override { return m_hwnd; }
    void set_configuration(ui_element_config::ptr data) override;
    ui_element_config::ptr get_configuration() override;
    GUID get_guid() override { return guid_colorfacet_elem; }
    GUID get_subclass() override { return ui_element_subclass_media_library_viewers; }
    void notify(const GUID& p_what, t_size p_param1, const void* p_param2, t_size p_param2size) override;

    bool bump();
    bool focus_search_bar(bool activate_host = false);

private:
    // library_callback_v2_dynamic_impl_base
    void on_items_added(metadb_handle_list_cref items) override;
    void on_items_removed(metadb_handle_list_cref items) override;
    void on_items_modified_v2(metadb_handle_list_cref items, metadb_io_callback_v2_data& data) override;
    void on_library_initialized() override;

    // message_filter_impl_base
    bool pretranslate_message(MSG* p_msg) override;

    static ATOM register_window_class();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK search_edit_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    void clear_search_filter(bool refocus_pane);
    void focus_active_pane_for_nav();
    bool should_start_filter_on_char(wchar_t ch) const;
    void begin_filter_with_char(wchar_t ch, LPARAM lparam);
    void sync_search_filter_from_edit(bool force = false);

    void rebuild_panes();
    void layout_children();
    void update_theme();
    void reload_library();
    void apply_search_filter(bool preserve_selection);
    void cascade_from_pane(size_t start_pane, bool preserve_selection);
    void schedule_library_refresh();

    void on_pane_selection_changed(size_t pane_idx, bool suppress_playlist_send = false);
    void on_pane_double_click(size_t pane_idx);
    void on_pane_middle_click(size_t pane_idx);
    void on_pane_item_context_menu(size_t pane_idx, POINT screen_pt);
    void on_pane_header_context_menu(size_t pane_idx, POINT screen_pt);
    void on_pane_config_changed(size_t pane_idx);
    void on_pane_focus(size_t pane_idx);

    void send_tracks_to_playlist(const metadb_handle_list& tracks, const char* playlist_name, bool replace, bool activate, bool play);
    void send_tracks_to_active_playlist(const metadb_handle_list& tracks, bool replace, bool play);
    void add_tracks_to_queue(const metadb_handle_list& tracks);
    void update_ui_selection(const metadb_handle_list& tracks);

    int hit_test_splitter(int x_px, int y_px) const;
    bool show_custom_pattern_dialog(PaneConfig& cfg);
    bool show_custom_group_dialog(PaneConfig& cfg);

    static constexpr UINT_PTR kTimerSearch = 1;
    static constexpr UINT_PTR kTimerLibraryRefresh = 2;
    static constexpr UINT_PTR kTimerHideDlBar = 3;
    static constexpr int kIdSearchEdit = 1001;
    static constexpr int kIdClearBtn = 1002;
    static constexpr int kIdDlStopBtn = 1003;
    static constexpr int kIdDlDetailsBtn = 1004;

    void on_download_progress();

    ui_element_instance_callback_ptr m_callback;
    ElementConfig m_config;
    ThemeColors m_theme;

    HWND m_hwnd = nullptr;
    HWND m_search_edit = nullptr;
    HWND m_clear_btn = nullptr;
    HWND m_dl_stop_btn = nullptr;
    HWND m_dl_details_btn = nullptr;
    HBRUSH m_bg_brush = nullptr;
    HBRUSH m_edit_bg_brush = nullptr;
    float m_dpi = 96.0f;

    bool m_show_dl_bar = false;
    ArtworkDownloadProgress m_dl_progress;
    std::string m_dl_current_item;

    std::vector<std::unique_ptr<PaneView>> m_panes;
    std::vector<RECT> m_splitter_rects;
    int m_drag_splitter = -1;
    int m_drag_start_x = 0;
    float m_drag_start_left_w = 1.0f;
    float m_drag_start_right_w = 1.0f;

    metadb_handle_list m_all_library_tracks;
    metadb_handle_list m_filtered_tracks;
    std::string m_search_query;
    bool m_suppress_search_change = false;
    std::wstring m_status_text;
    size_t m_active_pane = 0;

    ui_selection_holder::ptr m_selection_holder;
};

} // namespace colorfacet
