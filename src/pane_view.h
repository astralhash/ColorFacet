#pragma once
#include "pch.h"
#include "facet_config.h"
#include "facet_model.h"
#include "art_cache.h"

namespace colorfacet {

struct ThemeColors {
    COLORREF bg = RGB(255, 255, 255);
    COLORREF text = RGB(0, 0, 0);
    COLORREF selection = RGB(0, 120, 215);
    COLORREF highlight = RGB(0, 102, 204);
    bool is_dark = false;
    HFONT font = nullptr;
};

struct PaneCallbacks {
    std::function<void(size_t pane_idx)> on_selection_changed;
    std::function<void(size_t pane_idx)> on_double_click;
    std::function<void(size_t pane_idx)> on_middle_click;
    std::function<void(size_t pane_idx, POINT screen_pt)> on_item_context_menu;
    std::function<void(size_t pane_idx, POINT screen_pt)> on_header_context_menu;
    std::function<void(size_t pane_idx)> on_config_changed;
    std::function<void(size_t pane_idx)> on_focus;
};

class PaneView {
public:
    PaneView(size_t pane_index, PaneConfig* config, PaneCallbacks callbacks);
    ~PaneView();

    PaneView(const PaneView&) = delete;
    PaneView& operator=(const PaneView&) = delete;

    bool create(HWND parent);
    void destroy();
    HWND hwnd() const { return m_hwnd; }

    void set_pane_index(size_t idx) { m_pane_index = idx; }
    void set_config_ptr(PaneConfig* cfg) { m_config = cfg; }
    void set_theme(const ThemeColors& theme);

    // Replace groups, optionally preserving previous selection by group name.
    void set_groups(std::vector<FacetGroup>&& groups, bool preserve_selection = true);
    const std::vector<FacetGroup>& groups() const { return m_groups; }
    const std::vector<bool>& selection() const { return m_selected; }

    void get_selected_tracks(metadb_handle_list& out) const;
    bool has_explicit_selection() const;
    void clear_selection();
    void on_layout_changed();
    void invalidate();

private:
    static ATOM register_window_class();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp);

    void create_device_resources();
    void discard_device_resources();
    void rebuild_text_formats();

    struct LayoutMetrics {
        float header_h = 24.0f;
        float content_w = 0.0f;
        float content_h = 0.0f;
        int cols = 1;
        float cell_w = 100.0f;
        float cell_h = 24.0f;
        float thumb = 128.0f;
        float pad_x = 0.0f;
        int rows = 0;
        float total_h = 0.0f;
    };

    LayoutMetrics compute_layout() const;
    void update_scrollbar();
    void scroll_to(float new_y);
    void ensure_visible(int index);
    int hit_test_item(float x_dip, float y_dip) const;
    bool hit_test_header(float y_dip) const;

    void on_paint();
    void draw_header(const LayoutMetrics& lm);
    void draw_text_item(int idx, const D2D1_RECT_F& rc, bool selected, bool hovered);
    void draw_art_bottom_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered);
    void draw_art_right_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered);
    void draw_art_nolabel_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered);
    void draw_thumbnail(int idx, const D2D1_RECT_F& box);
    void draw_placeholder_art(const D2D1_RECT_F& box, bool is_all_row);
    ID2D1Bitmap* get_or_upload_bitmap(const std::shared_ptr<const DecodedImage>& img);

    void on_lbutton_down(int x, int y, WPARAM keys);
    void on_lbutton_dblclk(int x, int y);
    void on_mbutton_down(int x, int y);
    void on_rbutton_up(int x, int y);
    void on_mouse_move(int x, int y);
    void on_mouse_wheel(short delta, WPARAM keys);
    void on_vscroll(WPARAM wp);
    void on_key_down(WPARAM vk);
    void on_char(wchar_t ch);

    float dpi_scale() const { return m_dpi / 96.0f; }

    size_t m_pane_index = 0;
    PaneConfig* m_config = nullptr;
    PaneCallbacks m_callbacks;

    HWND m_hwnd = nullptr;
    float m_dpi = 96.0f;
    ThemeColors m_theme;

    std::vector<FacetGroup> m_groups;
    std::vector<bool> m_selected;
    int m_anchor_idx = -1;
    int m_focus_idx = -1;
    int m_hover_idx = -1;
    bool m_tracking_mouse = false;
    float m_scroll_y = 0.0f;

    static constexpr UINT_PTR kTimerArtRepaint = 10;
    bool m_art_repaint_scheduled = false;

    // Type-ahead search buffer
    std::wstring m_typeahead;
    ULONGLONG m_typeahead_tick = 0;

    // Direct2D / DirectWrite resources
    ComPtr<ID2D1HwndRenderTarget> m_rt;
    ComPtr<ID2D1SolidColorBrush> m_brush;
    ComPtr<IDWriteTextFormat> m_font_normal;
    ComPtr<IDWriteTextFormat> m_font_bold;
    ComPtr<IDWriteTextFormat> m_font_small;
    ComPtr<IDWriteTextFormat> m_font_header;
    ComPtr<IDWriteTextFormat> m_font_center;
    ComPtr<IDWriteTextFormat> m_font_center_small;
    ComPtr<IDWriteTextFormat> m_font_right;

    // GPU bitmap cache tied to current render target
    struct GpuBitmapEntry {
        std::shared_ptr<const DecodedImage> ref;
        ComPtr<ID2D1Bitmap> bitmap;
        uint64_t last_used = 0;
    };
    std::unordered_map<const DecodedImage*, GpuBitmapEntry> m_gpu_bitmaps;
    uint64_t m_frame_counter = 0;
};

} // namespace colorfacet
