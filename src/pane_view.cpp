#include "pch.h"
#include "pane_view.h"
#include <ole2.h>
#include <shlwapi.h>

namespace colorfacet {

namespace {
constexpr wchar_t kPaneClassName[] = L"ColorFacetPaneViewWnd";
constexpr size_t kMaxGpuBitmaps = 256;
constexpr float kHeaderHeight = 24.0f;
constexpr float kSectionHeaderHeight = 28.0f;
constexpr float kUnfoldHeaderHeight = 30.0f;
constexpr float kTrayInsetX = 5.0f;

class SimpleDropSource final : public IDropSource {
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(++m_ref);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = static_cast<ULONG>(--m_ref);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState) override {
        if (fEscapePressed || (grfKeyState & MK_RBUTTON) != 0) {
            return DRAGDROP_S_CANCEL;
        }
        if ((grfKeyState & MK_LBUTTON) == 0) {
            return DRAGDROP_S_DROP;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD /*dwEffect*/) override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }

private:
    std::atomic<long> m_ref{1};
};

std::wstring to_lower_wide(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

bool is_unknown_label(const std::wstring& s) {
    if (s.empty() || s == L"?") return true;
    return _wcsicmp(s.c_str(), L"Unknown") == 0;
}
}

PaneView::PaneView(size_t pane_index, PaneConfig* config, PaneCallbacks callbacks)
    : m_pane_index(pane_index), m_config(config), m_callbacks(std::move(callbacks)) {}

PaneView::~PaneView() {
    *m_alive = false;
    destroy();
}

ATOM PaneView::register_window_class() {
    static ATOM atom = 0;
    if (atom == 0) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &PaneView::wnd_proc;
        wc.hInstance = core_api::get_my_instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kPaneClassName;
        atom = RegisterClassExW(&wc);
    }
    return atom;
}

bool PaneView::create(HWND parent) {
    register_window_class();
    m_hwnd = CreateWindowExW(
        0,
        kPaneClassName,
        L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | WS_VSCROLL | WS_TABSTOP,
        0, 0, 100, 100,
        parent,
        nullptr,
        core_api::get_my_instance(),
        this);
    if (!m_hwnd) return false;
    m_dpi = static_cast<float>(GetDpiForWindow(m_hwnd));
    if (m_dpi < 96.0f) m_dpi = 96.0f;
    rebuild_text_formats();
    return true;
}

void PaneView::destroy() {
    discard_device_resources();
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
}

void PaneView::set_theme(const ThemeColors& theme) {
    m_theme = theme;
    if (m_hwnd && IsWindow(m_hwnd)) {
        SetWindowTheme(m_hwnd, theme.is_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    }
    rebuild_text_formats();
    on_layout_changed();
}

void PaneView::set_groups(std::vector<FacetGroup>&& groups, bool preserve_selection) {
    cancel_pending_drag(false);
    std::unordered_set<std::wstring> prev_selected_names;
    bool prev_all_selected = false;
    if (preserve_selection) {
        for (size_t i = 0; i < m_groups.size() && i < m_selected.size(); ++i) {
            if (m_selected[i]) {
                if (m_groups[i].is_all_row) prev_all_selected = true;
                else prev_selected_names.insert(m_groups[i].name);
            }
        }
    }

    m_groups = std::move(groups);
    m_selected.assign(m_groups.size(), false);
    m_hover_idx = -1;
    m_hover_hit = {};
    m_anchor_idx = -1;
    m_focus_idx = -1;
    m_focus_row = -1;
    m_focus_col = -1;

    if (preserve_selection && (!prev_selected_names.empty() || prev_all_selected)) {
        for (size_t i = 0; i < m_groups.size(); ++i) {
            if (m_groups[i].is_all_row && prev_all_selected) {
                m_selected[i] = true;
                m_focus_idx = static_cast<int>(i);
            } else if (!m_groups[i].is_all_row && prev_selected_names.count(m_groups[i].name)) {
                m_selected[i] = true;
                if (m_focus_idx < 0) m_focus_idx = static_cast<int>(i);
            }
        }
        m_anchor_idx = m_focus_idx;
    }

    rebuild_sections();
    update_auto_expanded_stack();
    rebuild_visual_rows();

    // Clamp scroll
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    m_scroll_y = std::clamp(m_scroll_y, 0.0f, max_scroll);
    update_scrollbar();
    invalidate();
}

void PaneView::get_selected_tracks(metadb_handle_list& out) const {
    collect_selected_tracks(m_groups, m_selected, out);
}

bool PaneView::has_explicit_selection() const {
    for (size_t i = 0; i < m_selected.size(); ++i) {
        if (m_selected[i]) return true;
    }
    return false;
}

void PaneView::clear_selection() {
    cancel_pending_drag(false);
    std::fill(m_selected.begin(), m_selected.end(), false);
    m_anchor_idx = -1;
    m_focus_idx = -1;
    m_focus_row = -1;
    m_focus_col = -1;
    invalidate();
}

void PaneView::focus_first_item_if_unfocused() {
    if (m_groups.empty() || m_visual_rows.empty()) return;
    if (has_explicit_selection()) {
        if (m_focus_idx >= 0) ensure_visible(m_focus_idx);
        invalidate();
        return;
    }
    for (int r = 0; r < static_cast<int>(m_visual_rows.size()); ++r) {
        const auto& row = m_visual_rows[r];
        if (row.slots.empty()) continue;
        if (row.kind != VisualRowKind::Items &&
            row.kind != VisualRowKind::StackRow &&
            row.kind != VisualRowKind::UnfoldItems) {
            continue;
        }
        m_focus_row = r;
        m_focus_col = 0;
        if (row.kind == VisualRowKind::StackRow) {
            select_section(row.slots[0], false, false);
        } else {
            int idx = row.slots[0];
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
        }
        LayoutMetrics lm = compute_layout();
        if (row.y_top < m_scroll_y) {
            scroll_to(row.y_top);
        } else if (row.y_bottom > m_scroll_y + lm.content_h) {
            scroll_to(row.y_bottom - lm.content_h);
        }
        invalidate();
        if (m_callbacks.on_selection_changed) {
            m_callbacks.on_selection_changed(m_pane_index, false);
        }
        return;
    }
}

void PaneView::on_layout_changed() {
    rebuild_visual_rows();
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    m_scroll_y = std::clamp(m_scroll_y, 0.0f, max_scroll);
    update_scrollbar();
    invalidate();
}

void PaneView::rebuild_grouping() {
    rebuild_sections();
    update_auto_expanded_stack();
    rebuild_visual_rows();
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    m_scroll_y = std::clamp(m_scroll_y, 0.0f, max_scroll);
    update_scrollbar();
    invalidate();
}

void PaneView::expand_all_groups() {
    if (!is_grouping_active()) return;
    if (m_config->group_style == GroupStyle::Sections) {
        m_collapsed_sections.clear();
    } else if (m_config->group_style == GroupStyle::Stacks) {
        m_auto_expanded_stack.clear();
        for (const auto& s : m_sections) {
            if (!s.is_all_section && s.item_indices.size() > 1) {
                m_expanded_stacks.insert(s.key);
            }
        }
    }
    on_layout_changed();
}

void PaneView::collapse_all_groups() {
    if (!is_grouping_active()) return;
    if (m_config->group_style == GroupStyle::Sections) {
        for (const auto& s : m_sections) {
            if (!s.is_all_section) {
                m_collapsed_sections.insert(s.key);
            }
        }
    } else if (m_config->group_style == GroupStyle::Stacks) {
        m_expanded_stacks.clear();
    }
    on_layout_changed();
}

void PaneView::invalidate() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

LRESULT CALLBACK PaneView::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PaneView* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<PaneView*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<PaneView*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->handle_message(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PaneView::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            on_paint();
            return 0;
        case WM_SIZE: {
            RECT rc = {};
            GetClientRect(m_hwnd, &rc);
            UINT w = static_cast<UINT>(std::max<LONG>(0, rc.right - rc.left));
            UINT h = static_cast<UINT>(std::max<LONG>(0, rc.bottom - rc.top));
            if (m_rt && w > 0 && h > 0) {
                m_rt->Resize(D2D1::SizeU(w, h));
            }
            on_layout_changed();
            return 0;
        }
        case WM_DPICHANGED_AFTERPARENT: {
            m_dpi = static_cast<float>(GetDpiForWindow(m_hwnd));
            if (m_dpi < 96.0f) m_dpi = 96.0f;
            if (m_rt) m_rt->SetDpi(m_dpi, m_dpi);
            rebuild_text_formats();
            on_layout_changed();
            return 0;
        }
        case WM_LBUTTONDOWN:
            on_lbutton_down(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp);
            return 0;
        case WM_LBUTTONUP:
            on_lbutton_up(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            cancel_pending_drag(true);
            return 0;
        case WM_LBUTTONDBLCLK:
            on_lbutton_dblclk(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_MBUTTONDOWN:
            on_mbutton_down(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_RBUTTONUP:
            on_rbutton_up(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_MOUSEMOVE:
            on_mouse_move(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        case WM_MOUSELEAVE:
            m_tracking_mouse = false;
            if (m_hover_idx != -1 || m_hover_hit.kind != HitKind::None) {
                m_hover_idx = -1;
                m_hover_hit = {};
                invalidate();
            }
            return 0;
        case WM_MOUSEWHEEL:
            on_mouse_wheel(GET_WHEEL_DELTA_WPARAM(wp), GET_KEYSTATE_WPARAM(wp));
            return 0;
        case WM_VSCROLL:
            on_vscroll(wp);
            return 0;
        case WM_GETDLGCODE: {
            LRESULT code = DLGC_WANTARROWS | DLGC_WANTCHARS;
            if (lp) {
                const auto* m = reinterpret_cast<const MSG*>(lp);
                if (m->message == WM_KEYDOWN && (m->wParam == VK_RETURN || m->wParam == VK_ESCAPE)) {
                    code |= DLGC_WANTALLKEYS;
                }
            }
            return code;
        }
        case WM_KEYDOWN:
            on_key_down(wp);
            return 0;
        case WM_CHAR:
            on_char(static_cast<wchar_t>(wp), lp);
            return 0;
        case WM_SETFOCUS:
            if (m_callbacks.on_focus) m_callbacks.on_focus(m_pane_index);
            invalidate();
            return 0;
        case WM_KILLFOCUS:
            invalidate();
            return 0;
        case WM_APP_ART_READY:
            if (!m_art_repaint_scheduled) {
                m_art_repaint_scheduled = true;
                SetTimer(m_hwnd, kTimerArtRepaint, 32, nullptr);
            }
            return 0;
        case WM_TIMER:
            if (wp == kTimerArtRepaint) {
                KillTimer(m_hwnd, kTimerArtRepaint);
                m_art_repaint_scheduled = false;
                invalidate();
                return 0;
            }
            break;
        case WM_DESTROY:
            cancel_pending_drag(false);
            KillTimer(m_hwnd, kTimerArtRepaint);
            m_art_repaint_scheduled = false;
            discard_device_resources();
            return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}

void PaneView::create_device_resources() {
    if (m_rt) return;
    ID2D1Factory* factory = get_d2d_factory();
    if (!factory || !m_hwnd) return;

    RECT rc;
    GetClientRect(m_hwnd, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(
        std::max<LONG>(1, rc.right - rc.left),
        std::max<LONG>(1, rc.bottom - rc.top));

    D2D1_RENDER_TARGET_PROPERTIES rt_props = D2D1::RenderTargetProperties();
    rt_props.dpiX = m_dpi;
    rt_props.dpiY = m_dpi;

    HRESULT hr = factory->CreateHwndRenderTarget(
        rt_props,
        D2D1::HwndRenderTargetProperties(m_hwnd, sz),
        m_rt.GetAddressOf());
    if (SUCCEEDED(hr) && m_rt) {
        m_rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), m_brush.GetAddressOf());
        m_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
    }
}

void PaneView::discard_device_resources() {
    m_gpu_bitmaps.clear();
    m_brush.Reset();
    m_rt.Reset();
}

void PaneView::rebuild_text_formats() {
    IDWriteFactory* dw = get_dwrite_factory();
    if (!dw) return;

    std::wstring face = L"Segoe UI";
    float font_size = 12.0f;

    if (m_theme.font) {
        LOGFONTW lf = {};
        if (GetObjectW(m_theme.font, sizeof(lf), &lf) > 0) {
            if (lf.lfFaceName[0]) face = lf.lfFaceName;
            if (lf.lfHeight != 0) {
                float px = static_cast<float>(std::abs(lf.lfHeight));
                font_size = std::clamp(px / dpi_scale(), 9.0f, 20.0f);
            }
        }
    }

    auto make_fmt = [&](float sz, DWRITE_FONT_WEIGHT weight, DWRITE_TEXT_ALIGNMENT align,
                        DWRITE_PARAGRAPH_ALIGNMENT palign, bool wrap) -> ComPtr<IDWriteTextFormat> {
        ComPtr<IDWriteTextFormat> fmt;
        dw->CreateTextFormat(face.c_str(), nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, sz, L"", fmt.GetAddressOf());
        if (fmt) {
            fmt->SetTextAlignment(align);
            fmt->SetParagraphAlignment(palign);
            fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            ComPtr<IDWriteInlineObject> ellipsis;
            dw->CreateEllipsisTrimmingSign(fmt.Get(), ellipsis.GetAddressOf());
            fmt->SetTrimming(&trim, ellipsis.Get());
        }
        return fmt;
    };

    m_font_normal = make_fmt(font_size, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    m_font_bold   = make_fmt(font_size, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    m_font_small  = make_fmt(std::max(9.0f, font_size - 1.5f), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    m_font_header = make_fmt(std::max(10.0f, font_size - 0.5f), DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);
    m_font_center = make_fmt(font_size, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false);
    m_font_center_small = make_fmt(std::max(9.0f, font_size - 1.5f), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_NEAR, false);
    m_font_right  = make_fmt(std::max(9.0f, font_size - 1.0f), DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, false);

    auto measure_line_h = [&](IDWriteTextFormat* fmt, float fallback) -> float {
        if (!fmt) return fallback;
        ComPtr<IDWriteTextLayout> layout;
        if (SUCCEEDED(dw->CreateTextLayout(L"Ag", 2, fmt, 1000.0f, 100.0f, layout.GetAddressOf())) && layout) {
            DWRITE_TEXT_METRICS tm = {};
            if (SUCCEEDED(layout->GetMetrics(&tm)) && tm.height > 0.0f) {
                return std::ceil(tm.height);
            }
        }
        return fallback;
    };
    m_title_line_h = measure_line_h(m_font_center.Get(), 16.0f);
    m_sub_line_h   = measure_line_h(m_font_center_small.Get(), 14.0f);
}

bool PaneView::is_grouping_active() const {
    return m_config && m_config->group_style != GroupStyle::None && !m_config->group_pattern.empty();
}

bool PaneView::is_section_all_selected(int section_idx) const {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return false;
    const auto& items = m_sections[section_idx].item_indices;
    if (items.empty()) return false;
    for (int gi : items) {
        if (gi < 0 || gi >= static_cast<int>(m_selected.size()) || !m_selected[gi]) return false;
    }
    return true;
}

bool PaneView::is_section_any_selected(int section_idx) const {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return false;
    for (int gi : m_sections[section_idx].item_indices) {
        if (gi >= 0 && gi < static_cast<int>(m_selected.size()) && m_selected[gi]) return true;
    }
    return false;
}

void PaneView::select_section(int section_idx, bool ctrl, bool shift) {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return;
    const auto& items = m_sections[section_idx].item_indices;
    if (items.empty()) return;

    if (shift && m_anchor_idx >= 0 && m_anchor_idx < static_cast<int>(m_selected.size())) {
        if (!ctrl) std::fill(m_selected.begin(), m_selected.end(), false);
        int target = items.back();
        int a = std::min(m_anchor_idx, items.front());
        int b = std::max(m_anchor_idx, target);
        for (int i = a; i <= b; ++i) m_selected[i] = true;
        m_focus_idx = items.front();
    } else if (ctrl) {
        bool all_sel = is_section_all_selected(section_idx);
        for (int gi : items) {
            if (gi >= 0 && gi < static_cast<int>(m_selected.size())) m_selected[gi] = !all_sel;
        }
        m_anchor_idx = m_focus_idx = items.front();
    } else {
        std::fill(m_selected.begin(), m_selected.end(), false);
        for (int gi : items) {
            if (gi >= 0 && gi < static_cast<int>(m_selected.size())) m_selected[gi] = true;
        }
        m_anchor_idx = m_focus_idx = items.front();
    }
}

void PaneView::toggle_section_collapse(int section_idx) {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return;
    const auto& key = m_sections[section_idx].key;
    if (m_collapsed_sections.count(key)) {
        m_collapsed_sections.erase(key);
    } else {
        m_collapsed_sections.insert(key);
    }
    on_layout_changed();
}

void PaneView::toggle_stack_unfold(int section_idx) {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return;
    const auto& sec = m_sections[section_idx];
    if (sec.is_all_section || sec.item_indices.size() <= 1) return;
    bool expanding = false;
    if (m_expanded_stacks.count(sec.key)) {
        m_expanded_stacks.erase(sec.key);
    } else {
        // Auto-close any other unfolded stack so only one stack is unfolded at a time
        m_expanded_stacks.clear();
        m_expanded_stacks.insert(sec.key);
        m_auto_expanded_stack.clear();
        expanding = true;
    }
    rebuild_visual_rows();
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    m_scroll_y = std::clamp(m_scroll_y, 0.0f, max_scroll);
    if (expanding) {
        ensure_section_visible(section_idx);
    }
    update_scrollbar();
    invalidate();
}

void PaneView::rebuild_sections() {
    m_sections.clear();
    if (!is_grouping_active() || m_groups.empty()) return;

    std::unordered_map<std::wstring, size_t> key_to_idx;
    std::vector<DisplaySection> normal_sections;
    bool has_all = false;
    DisplaySection all_sec;

    for (size_t i = 0; i < m_groups.size(); ++i) {
        const FacetGroup& g = m_groups[i];
        if (g.is_all_row) {
            has_all = true;
            all_sec.key = L"__ALL__";
            all_sec.title = g.name;
            all_sec.subtitle = g.subtitle;
            all_sec.item_indices.push_back(static_cast<int>(i));
            all_sec.total_tracks = g.tracks.get_count();
            all_sec.total_duration = g.total_duration;
            all_sec.is_all_section = true;
            continue;
        }
        std::wstring title = g.group_key.empty() ? L"?" : g.group_key;
        std::wstring key = to_lower_wide(title);
        auto it = key_to_idx.find(key);
        if (it == key_to_idx.end()) {
            size_t sidx = normal_sections.size();
            key_to_idx.emplace(key, sidx);
            DisplaySection sec;
            sec.key = std::move(key);
            sec.title = std::move(title);
            sec.item_indices.push_back(static_cast<int>(i));
            sec.total_tracks = g.tracks.get_count();
            sec.total_duration = g.total_duration;
            normal_sections.push_back(std::move(sec));
        } else {
            DisplaySection& sec = normal_sections[it->second];
            sec.item_indices.push_back(static_cast<int>(i));
            sec.total_tracks += g.tracks.get_count();
            sec.total_duration += g.total_duration;
        }
    }

    const bool desc = m_config->group_sort_descending;
    std::sort(normal_sections.begin(), normal_sections.end(), [&](const DisplaySection& a, const DisplaySection& b) {
        bool au = is_unknown_label(a.title);
        bool bu = is_unknown_label(b.title);
        if (au != bu) return !au; // Keep "?" / "Unknown" at the end
        int cmp = StrCmpLogicalW(a.title.c_str(), b.title.c_str());
        return desc ? (cmp > 0) : (cmp < 0);
    });

    for (auto& sec : normal_sections) {
        wchar_t buf[96];
        std::wstring dur = format_duration(sec.total_duration);
        swprintf_s(buf, L"%zu %s \u2022 %s",
            sec.item_indices.size(),
            sec.item_indices.size() == 1 ? L"item" : L"items",
            dur.c_str());
        sec.subtitle = buf;
    }

    m_sections.reserve(normal_sections.size() + (has_all ? 1 : 0));
    if (has_all) {
        m_sections.push_back(std::move(all_sec));
    }
    for (auto& sec : normal_sections) {
        m_sections.push_back(std::move(sec));
    }
}

void PaneView::update_auto_expanded_stack() {
    std::wstring single_stack_key;
    if (is_grouping_active() && m_config->group_style == GroupStyle::Stacks) {
        const DisplaySection* only_normal = nullptr;
        size_t normal_count = 0;
        for (const auto& sec : m_sections) {
            if (sec.is_all_section) continue;
            ++normal_count;
            only_normal = &sec;
            if (normal_count > 1) break;
        }
        if (normal_count == 1 && only_normal && only_normal->item_indices.size() > 1) {
            single_stack_key = only_normal->key;
        }
    }

    if (!single_stack_key.empty()) {
        if (single_stack_key != m_auto_expanded_stack) {
            if (!m_auto_expanded_stack.empty()) {
                m_expanded_stacks.erase(m_auto_expanded_stack);
            }
            if (m_expanded_stacks.count(single_stack_key) == 0) {
                m_expanded_stacks.insert(single_stack_key);
                m_auto_expanded_stack = std::move(single_stack_key);
            } else {
                m_auto_expanded_stack.clear();
            }
        }
    } else if (!m_auto_expanded_stack.empty()) {
        m_expanded_stacks.erase(m_auto_expanded_stack);
        m_auto_expanded_stack.clear();
    }
}

PaneView::LayoutMetrics PaneView::compute_base_metrics() const {
    LayoutMetrics lm;
    lm.header_h = kHeaderHeight;
    if (!m_hwnd || !m_config) return lm;

    RECT rc;
    GetClientRect(m_hwnd, &rc);
    float w = (rc.right - rc.left) / dpi_scale();
    float h = (rc.bottom - rc.top) / dpi_scale();
    lm.content_w = std::max(1.0f, w);
    lm.content_h = std::max(1.0f, h - lm.header_h);

    const float fixed_thumb = static_cast<float>(std::clamp(m_config->thumb_size, 48, 320));
    const bool adaptive_size = (m_config->fixed_columns == -1);
    const int fixed_cols = (m_config->fixed_columns >= 2 && m_config->fixed_columns <= 5) ? m_config->fixed_columns : 0;

    auto pick_adaptive_cols = [](float avail, float target_thumb, float gutter) -> int {
        float ideal_cw = std::max(24.0f, target_thumb + gutter);
        int c_lo = std::max(1, static_cast<int>(std::floor(avail / ideal_cw)));
        int c_hi = c_lo + 1;
        float t_lo = std::max(36.0f, avail / c_lo - gutter);
        float t_hi = avail / c_hi - gutter;
        if (t_hi < 36.0f) return c_lo;
        float err_lo = std::abs(std::log(t_lo / target_thumb));
        float err_hi = std::abs(std::log(t_hi / target_thumb));
        return (err_hi <= err_lo) ? c_hi : c_lo;
    };

    switch (m_config->view_mode) {
        case ViewMode::Text:
            lm.cols = 1;
            lm.cell_w = lm.content_w;
            lm.cell_h = 22.0f;
            lm.thumb = fixed_thumb;
            lm.pad_x = 0.0f;
            break;
        case ViewMode::ArtBottomLabels: {
            float avail = std::max(40.0f, lm.content_w - 8.0f);
            if (fixed_cols > 0) {
                lm.cols = fixed_cols;
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w - 16.0f, 36.0f, 480.0f);
            } else if (adaptive_size) {
                lm.cols = pick_adaptive_cols(avail, fixed_thumb, 16.0f);
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w - 16.0f, 36.0f, 480.0f);
            } else {
                float min_cw = fixed_thumb + 18.0f;
                lm.cols = std::max(1, static_cast<int>(std::floor(avail / min_cw)));
                lm.cell_w = avail / lm.cols;
                lm.thumb = fixed_thumb;
            }
            bool has_sub = !m_config->subtitle_pattern.empty() ||
                           (m_config->group_style == GroupStyle::Stacks && !m_config->group_pattern.empty());
            const float title_step = art_bottom_title_step();
            const float text_h = has_sub ? (title_step + m_sub_line_h) : m_title_line_h;
            // 7.0f art top offset (3px card margin + 4px top pad) + thumb + 4.0f gap + text_h + 4.0f bottom pad + 3.0f bottom card margin
            lm.cell_h = lm.thumb + 7.0f + 4.0f + text_h + 4.0f + 3.0f;
            lm.pad_x = 4.0f;
            break;
        }
        case ViewMode::ArtRightLabels: {
            float avail = std::max(40.0f, lm.content_w - 8.0f);
            if (fixed_cols > 0) {
                lm.cols = fixed_cols;
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w * 0.38f, 36.0f, 220.0f);
            } else if (adaptive_size) {
                float ideal_cw = std::max(fixed_thumb + 150.0f, 210.0f);
                int c_lo = std::max(1, static_cast<int>(std::floor(avail / ideal_cw)));
                int c_hi = c_lo + 1;
                float cw_lo = avail / c_lo;
                float cw_hi = avail / c_hi;
                lm.cols = (cw_hi >= 170.0f && std::abs(std::log(cw_hi / ideal_cw)) <= std::abs(std::log(cw_lo / ideal_cw))) ? c_hi : c_lo;
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(fixed_thumb * (lm.cell_w / ideal_cw), 36.0f, 260.0f);
            } else {
                float min_cw = std::max(fixed_thumb + 150.0f, 210.0f);
                lm.cols = std::max(1, static_cast<int>(std::floor(avail / min_cw)));
                lm.cell_w = avail / lm.cols;
                lm.thumb = fixed_thumb;
            }
            lm.cell_h = std::max(lm.thumb + 14.0f, 56.0f);
            lm.pad_x = 4.0f;
            break;
        }
        case ViewMode::ArtNoLabels: {
            float avail = std::max(40.0f, lm.content_w - 8.0f);
            if (fixed_cols > 0) {
                lm.cols = fixed_cols;
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w - 10.0f, 36.0f, 480.0f);
            } else if (adaptive_size) {
                lm.cols = pick_adaptive_cols(avail, fixed_thumb, 10.0f);
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w - 10.0f, 36.0f, 480.0f);
            } else {
                float min_cw = fixed_thumb + 10.0f;
                lm.cols = std::max(1, static_cast<int>(std::floor(avail / min_cw)));
                lm.cell_w = avail / lm.cols;
                lm.thumb = fixed_thumb;
            }
            lm.cell_h = lm.thumb + 10.0f;
            lm.pad_x = 4.0f;
            break;
        }
    }
    return lm;
}

void PaneView::rebuild_visual_rows() {
    m_visual_rows.clear();
    m_total_h = 0.0f;
    if (!m_hwnd || !m_config || m_groups.empty()) return;

    LayoutMetrics lm = compute_base_metrics();
    const int cols = std::max(1, lm.cols);
    float cur_y = 0.0f;

    if (!is_grouping_active()) {
        const int count = static_cast<int>(m_groups.size());
        for (int i = 0; i < count; i += cols) {
            VisualRow row;
            row.kind = VisualRowKind::Items;
            row.y_top = cur_y;
            row.y_bottom = cur_y + lm.cell_h;
            for (int c = 0; c < cols && (i + c) < count; ++c) {
                row.slots.push_back(i + c);
            }
            cur_y = row.y_bottom;
            m_visual_rows.push_back(std::move(row));
        }
    } else if (m_config->group_style == GroupStyle::Sections) {
        for (size_t s = 0; s < m_sections.size(); ++s) {
            const auto& sec = m_sections[s];
            if (sec.is_all_section) {
                VisualRow row;
                row.kind = VisualRowKind::Items;
                row.y_top = cur_y;
                row.y_bottom = cur_y + lm.cell_h;
                row.section_idx = static_cast<int>(s);
                row.slots = sec.item_indices;
                cur_y = row.y_bottom + 4.0f;
                m_visual_rows.push_back(std::move(row));
                continue;
            }

            VisualRow hdr;
            hdr.kind = VisualRowKind::SectionHeader;
            hdr.y_top = cur_y;
            hdr.y_bottom = cur_y + kSectionHeaderHeight;
            hdr.section_idx = static_cast<int>(s);
            cur_y = hdr.y_bottom;
            m_visual_rows.push_back(std::move(hdr));

            if (!m_collapsed_sections.count(sec.key)) {
                const size_t n = sec.item_indices.size();
                for (size_t i = 0; i < n; i += static_cast<size_t>(cols)) {
                    VisualRow row;
                    row.kind = VisualRowKind::Items;
                    row.y_top = cur_y;
                    row.y_bottom = cur_y + lm.cell_h;
                    row.section_idx = static_cast<int>(s);
                    for (int c = 0; c < cols && (i + c) < n; ++c) {
                        row.slots.push_back(sec.item_indices[i + c]);
                    }
                    cur_y = row.y_bottom;
                    m_visual_rows.push_back(std::move(row));
                }
                cur_y += 6.0f;
            }
        }
    } else if (m_config->group_style == GroupStyle::Stacks) {
        const size_t nsec = m_sections.size();
        for (size_t i = 0; i < nsec; i += static_cast<size_t>(cols)) {
            VisualRow srow;
            srow.kind = VisualRowKind::StackRow;
            srow.y_top = cur_y;
            srow.y_bottom = cur_y + lm.cell_h;
            for (int c = 0; c < cols && (i + c) < nsec; ++c) {
                srow.slots.push_back(static_cast<int>(i + c));
            }
            cur_y = srow.y_bottom;
            std::vector<int> row_secs = srow.slots;
            m_visual_rows.push_back(std::move(srow));

            // Inline unfold drawers for any expanded multi-item stack in this row
            for (int col = 0; col < static_cast<int>(row_secs.size()); ++col) {
                int s = row_secs[col];
                const auto& sec = m_sections[s];
                if (sec.is_all_section || sec.item_indices.size() <= 1) continue;
                if (!m_expanded_stacks.count(sec.key)) continue;

                cur_y += 2.0f;
                VisualRow uhdr;
                uhdr.kind = VisualRowKind::UnfoldHeader;
                uhdr.y_top = cur_y;
                uhdr.y_bottom = cur_y + kUnfoldHeaderHeight;
                uhdr.section_idx = s;
                uhdr.pointer_col = col;
                cur_y = uhdr.y_bottom;
                m_visual_rows.push_back(std::move(uhdr));

                const size_t ni = sec.item_indices.size();
                for (size_t j = 0; j < ni; j += static_cast<size_t>(cols)) {
                    VisualRow urow;
                    urow.kind = VisualRowKind::UnfoldItems;
                    urow.y_top = cur_y;
                    urow.y_bottom = cur_y + lm.cell_h;
                    urow.section_idx = s;
                    for (int c = 0; c < cols && (j + c) < ni; ++c) {
                        urow.slots.push_back(sec.item_indices[j + c]);
                    }
                    bool is_last = (j + static_cast<size_t>(cols) >= ni);
                    if (is_last) {
                        urow.is_last_unfold = true;
                        urow.y_bottom += 6.0f;
                    }
                    cur_y = urow.y_bottom;
                    m_visual_rows.push_back(std::move(urow));
                }
                cur_y += 6.0f;
            }
        }
    }

    m_total_h = cur_y + 6.0f;
}

PaneView::LayoutMetrics PaneView::compute_layout() const {
    LayoutMetrics lm = compute_base_metrics();
    lm.rows = static_cast<int>(m_visual_rows.size());
    lm.total_h = m_total_h;
    return lm;
}

void PaneView::update_scrollbar() {
    if (!m_hwnd) return;
    LayoutMetrics lm = compute_layout();
    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, static_cast<int>(std::ceil(lm.total_h)) - 1);
    si.nPage = std::max(1, static_cast<int>(std::floor(lm.content_h)));
    si.nPos = static_cast<int>(std::round(m_scroll_y));
    SetScrollInfo(m_hwnd, SB_VERT, &si, TRUE);
}

void PaneView::scroll_to(float new_y) {
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    float clamped = std::clamp(new_y, 0.0f, max_scroll);
    if (std::abs(clamped - m_scroll_y) > 0.25f) {
        m_scroll_y = clamped;
        update_scrollbar();
        invalidate();
    }
}

void PaneView::ensure_visible(int index) {
    if (index < 0 || index >= static_cast<int>(m_groups.size())) return;
    LayoutMetrics lm = compute_layout();
    for (const auto& row : m_visual_rows) {
        if (row.kind == VisualRowKind::Items || row.kind == VisualRowKind::UnfoldItems) {
            for (int slot : row.slots) {
                if (slot == index) {
                    if (row.y_top < m_scroll_y) {
                        scroll_to(row.y_top);
                    } else if (row.y_bottom > m_scroll_y + lm.content_h) {
                        scroll_to(row.y_bottom - lm.content_h);
                    }
                    return;
                }
            }
        } else if (row.kind == VisualRowKind::StackRow) {
            for (int sidx : row.slots) {
                if (sidx >= 0 && sidx < static_cast<int>(m_sections.size())) {
                    for (int gi : m_sections[sidx].item_indices) {
                        if (gi == index) {
                            if (row.y_top < m_scroll_y) {
                                scroll_to(row.y_top);
                            } else if (row.y_bottom > m_scroll_y + lm.content_h) {
                                scroll_to(row.y_bottom - lm.content_h);
                            }
                            return;
                        }
                    }
                }
            }
        }
    }
}

void PaneView::ensure_section_visible(int section_idx) {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return;
    LayoutMetrics lm = compute_layout();
    float first_top = -1.0f;
    float last_bot = -1.0f;
    for (const auto& row : m_visual_rows) {
        if ((row.kind == VisualRowKind::UnfoldHeader || row.kind == VisualRowKind::UnfoldItems) &&
            row.section_idx == section_idx) {
            if (first_top < 0.0f) first_top = row.y_top;
            last_bot = row.y_bottom;
        }
    }
    if (first_top >= 0.0f) {
        if (last_bot - first_top <= lm.content_h) {
            if (last_bot > m_scroll_y + lm.content_h) {
                scroll_to(last_bot - lm.content_h);
            } else if (first_top < m_scroll_y) {
                scroll_to(first_top);
            }
        } else if (first_top > m_scroll_y + lm.content_h - 60.0f || first_top < m_scroll_y) {
            scroll_to(std::max(0.0f, first_top - 24.0f));
        }
    }
}

bool PaneView::hit_test_header(float y_dip) const {
    return y_dip >= 0.0f && y_dip < kHeaderHeight;
}

D2D1_RECT_F PaneView::compute_stack_badge_rect(const D2D1_RECT_F& cell_rc, float thumb) const {
    if (!m_config || m_config->view_mode == ViewMode::Text) {
        return D2D1::RectF(cell_rc.left + 4.0f, cell_rc.top, cell_rc.left + 26.0f, cell_rc.bottom);
    }
    D2D1_RECT_F art_box;
    if (m_config->view_mode == ViewMode::ArtBottomLabels) {
        float art_x = cell_rc.left + ((cell_rc.right - cell_rc.left) - thumb) * 0.5f;
        float art_y = cell_rc.top + 7.0f;
        art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);
    } else if (m_config->view_mode == ViewMode::ArtRightLabels) {
        float art_y = cell_rc.top + ((cell_rc.bottom - cell_rc.top) - thumb) * 0.5f;
        art_box = D2D1::RectF(cell_rc.left + 8.0f, art_y, cell_rc.left + 8.0f + thumb, art_y + thumb);
    } else {
        float art_x = cell_rc.left + ((cell_rc.right - cell_rc.left) - thumb) * 0.5f;
        float art_y = cell_rc.top + ((cell_rc.bottom - cell_rc.top) - thumb) * 0.5f;
        art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);
    }
    float step = std::clamp((art_box.right - art_box.left) * 0.055f, 4.0f, 8.0f);
    D2D1_RECT_F front = D2D1::RectF(art_box.left, art_box.top + 2.0f * step, art_box.right - 2.0f * step, art_box.bottom);
    float bw = std::min(44.0f, std::max(28.0f, (front.right - front.left) * 0.36f));
    float bh = 18.0f;
    return D2D1::RectF(front.right - bw - 4.0f, front.top + 4.0f, front.right - 4.0f, front.top + 4.0f + bh);
}

PaneView::HitResult PaneView::hit_test(float x_dip, float y_dip) const {
    HitResult hr;
    if (y_dip < kHeaderHeight || m_visual_rows.empty()) return hr;
    LayoutMetrics lm = compute_layout();
    float rel_y = (y_dip - lm.header_h) + m_scroll_y;
    if (rel_y < 0.0f) return hr;

    auto it = std::lower_bound(m_visual_rows.begin(), m_visual_rows.end(), rel_y,
        [](const VisualRow& r, float y) { return r.y_bottom <= y; });
    if (it == m_visual_rows.end() || rel_y < it->y_top) return hr;

    const VisualRow& row = *it;
    int ridx = static_cast<int>(it - m_visual_rows.begin());

    switch (row.kind) {
        case VisualRowKind::SectionHeader: {
            hr.row_idx = ridx;
            hr.section_idx = row.section_idx;
            hr.kind = (x_dip < 28.0f) ? HitKind::SectionChevron : HitKind::SectionHeader;
            return hr;
        }
        case VisualRowKind::UnfoldHeader: {
            float tray_right = lm.content_w - kTrayInsetX;
            hr.row_idx = ridx;
            hr.section_idx = row.section_idx;
            if (x_dip >= tray_right - 30.0f && x_dip <= tray_right) {
                hr.kind = HitKind::UnfoldClose;
            } else {
                hr.kind = HitKind::SectionHeader;
            }
            return hr;
        }
        case VisualRowKind::Items:
        case VisualRowKind::UnfoldItems: {
            float pad_x = lm.pad_x;
            float cell_w = lm.cell_w;
            if (row.kind == VisualRowKind::UnfoldItems) {
                float tray_w = std::max(40.0f, lm.content_w - 2.0f * kTrayInsetX - 8.0f);
                pad_x = kTrayInsetX + 4.0f;
                cell_w = tray_w / std::max(1, lm.cols);
            }
            if (x_dip < pad_x) return hr;
            int col = static_cast<int>((x_dip - pad_x) / cell_w);
            if (col < 0 || col >= static_cast<int>(row.slots.size())) return hr;
            hr.kind = HitKind::Item;
            hr.group_idx = row.slots[col];
            hr.section_idx = row.section_idx;
            hr.row_idx = ridx;
            hr.col_idx = col;
            return hr;
        }
        case VisualRowKind::StackRow: {
            if (x_dip < lm.pad_x) return hr;
            int col = static_cast<int>((x_dip - lm.pad_x) / lm.cell_w);
            if (col < 0 || col >= static_cast<int>(row.slots.size())) return hr;
            int sidx = row.slots[col];
            if (sidx < 0 || sidx >= static_cast<int>(m_sections.size())) return hr;
            const auto& sec = m_sections[sidx];
            hr.row_idx = ridx;
            hr.col_idx = col;
            hr.section_idx = sidx;
            if (sec.is_all_section || sec.item_indices.size() <= 1) {
                hr.kind = HitKind::Item;
                hr.group_idx = sec.item_indices.empty() ? -1 : sec.item_indices[0];
                return hr;
            }
            float cell_x = lm.pad_x + col * lm.cell_w;
            float cell_y = lm.header_h + row.y_top - m_scroll_y;
            D2D1_RECT_F cell_rc = D2D1::RectF(cell_x, cell_y, cell_x + lm.cell_w, cell_y + (row.y_bottom - row.y_top));
            D2D1_RECT_F badge_rc = compute_stack_badge_rect(cell_rc, lm.thumb);
            if (x_dip >= badge_rc.left - 2.0f && x_dip <= badge_rc.right + 2.0f &&
                y_dip >= badge_rc.top - 2.0f && y_dip <= badge_rc.bottom + 2.0f) {
                hr.kind = HitKind::StackBadge;
            } else {
                hr.kind = HitKind::StackTile;
            }
            return hr;
        }
    }
    return hr;
}

int PaneView::hit_test_item(float x_dip, float y_dip) const {
    HitResult hr = hit_test(x_dip, y_dip);
    return (hr.kind == HitKind::Item) ? hr.group_idx : -1;
}

ID2D1Bitmap* PaneView::get_or_upload_bitmap(const std::shared_ptr<const DecodedImage>& img) {
    if (!img || img->no_art || img->width == 0 || img->height == 0 || !m_rt) return nullptr;
    auto it = m_gpu_bitmaps.find(img.get());
    if (it != m_gpu_bitmaps.end()) {
        it->second.last_used = m_frame_counter;
        return it->second.bitmap.Get();
    }

    // Evict oldest if over GPU cache cap
    if (m_gpu_bitmaps.size() >= kMaxGpuBitmaps) {
        auto oldest = m_gpu_bitmaps.begin();
        for (auto iter = m_gpu_bitmaps.begin(); iter != m_gpu_bitmaps.end(); ++iter) {
            if (iter->second.last_used < oldest->second.last_used) {
                oldest = iter;
            }
        }
        m_gpu_bitmaps.erase(oldest);
    }

    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    ComPtr<ID2D1Bitmap> bmp;
    HRESULT hr = m_rt->CreateBitmap(
        D2D1::SizeU(img->width, img->height),
        img->pixels.data(),
        img->width * 4,
        &props,
        bmp.GetAddressOf());
    if (FAILED(hr) || !bmp) return nullptr;

    ID2D1Bitmap* raw = bmp.Get();
    m_gpu_bitmaps.emplace(img.get(), GpuBitmapEntry{ img, std::move(bmp), m_frame_counter });
    return raw;
}

void PaneView::on_paint() {
    PAINTSTRUCT ps;
    BeginPaint(m_hwnd, &ps);

    create_device_resources();
    if (!m_rt || !m_brush || !m_config) {
        EndPaint(m_hwnd, &ps);
        return;
    }

    ++m_frame_counter;
    m_rt->BeginDraw();

    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    m_rt->Clear(bg);

    LayoutMetrics lm = compute_layout();
    draw_header(lm);

    // Clip content area below header
    D2D1_RECT_F clip_rc = D2D1::RectF(0.0f, lm.header_h, lm.content_w, lm.header_h + lm.content_h);
    m_rt->PushAxisAlignedClip(clip_rc, D2D1_ANTIALIAS_MODE_ALIASED);

    if (m_groups.empty()) {
        D2D1_COLOR_F muted = colorref_to_d2d(m_theme.text, 0.5f);
        m_brush->SetColor(muted);
        if (m_font_center) {
            D2D1_RECT_F msg_rc = D2D1::RectF(12.0f, lm.header_h + 24.0f, lm.content_w - 12.0f, lm.header_h + 60.0f);
            m_rt->DrawTextW(L"No items", 8, m_font_center.Get(), msg_rc, m_brush.Get());
        }
    } else {
        auto it = std::lower_bound(m_visual_rows.begin(), m_visual_rows.end(), m_scroll_y,
            [](const VisualRow& r, float y) { return r.y_bottom <= y; });
        const float max_y = m_scroll_y + lm.content_h;

        auto draw_item_cell = [&](int idx, const D2D1_RECT_F& cell_rc, float thumb) {
            bool sel = (idx >= 0 && idx < static_cast<int>(m_selected.size()) && m_selected[idx]);
            bool hov = (m_hover_hit.kind == HitKind::Item && m_hover_hit.group_idx == idx);
            switch (m_config->view_mode) {
                case ViewMode::Text:
                    draw_text_item(idx, cell_rc, sel, hov);
                    break;
                case ViewMode::ArtBottomLabels:
                    draw_art_bottom_item(idx, cell_rc, thumb, sel, hov);
                    break;
                case ViewMode::ArtRightLabels:
                    draw_art_right_item(idx, cell_rc, thumb, sel, hov);
                    break;
                case ViewMode::ArtNoLabels:
                    draw_art_nolabel_item(idx, cell_rc, thumb, sel, hov);
                    break;
            }
        };

        for (; it != m_visual_rows.end() && it->y_top < max_y; ++it) {
            const VisualRow& row = *it;
            int ridx = static_cast<int>(it - m_visual_rows.begin());
            float y = lm.header_h + row.y_top - m_scroll_y;

            switch (row.kind) {
                case VisualRowKind::SectionHeader: {
                    bool hov = (m_hover_hit.row_idx == ridx &&
                                (m_hover_hit.kind == HitKind::SectionHeader || m_hover_hit.kind == HitKind::SectionChevron));
                    bool chev_hov = (m_hover_hit.row_idx == ridx && m_hover_hit.kind == HitKind::SectionChevron);
                    draw_section_header(row, lm, hov, chev_hov);
                    break;
                }
                case VisualRowKind::UnfoldHeader: {
                    bool close_hov = (m_hover_hit.row_idx == ridx && m_hover_hit.kind == HitKind::UnfoldClose);
                    draw_unfold_header(row, lm, close_hov);
                    break;
                }
                case VisualRowKind::Items: {
                    for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                        int idx = row.slots[c];
                        float x = lm.pad_x + c * lm.cell_w;
                        D2D1_RECT_F cell_rc = D2D1::RectF(x, y, x + lm.cell_w, y + lm.cell_h);
                        draw_item_cell(idx, cell_rc, lm.thumb);
                    }
                    break;
                }
                case VisualRowKind::UnfoldItems: {
                    draw_unfold_row_chrome(row, lm);
                    float tray_w = std::max(40.0f, lm.content_w - 2.0f * kTrayInsetX - 8.0f);
                    float pad_x = kTrayInsetX + 4.0f;
                    float cell_w = tray_w / std::max(1, lm.cols);
                    float thumb = std::min(lm.thumb, std::max(36.0f, cell_w - 14.0f));
                    for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                        int idx = row.slots[c];
                        float x = pad_x + c * cell_w;
                        D2D1_RECT_F cell_rc = D2D1::RectF(x, y, x + cell_w, y + lm.cell_h);
                        draw_item_cell(idx, cell_rc, thumb);
                    }
                    break;
                }
                case VisualRowKind::StackRow: {
                    for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                        int sidx = row.slots[c];
                        if (sidx < 0 || sidx >= static_cast<int>(m_sections.size())) continue;
                        float x = lm.pad_x + c * lm.cell_w;
                        D2D1_RECT_F cell_rc = D2D1::RectF(x, y, x + lm.cell_w, y + lm.cell_h);
                        const auto& sec = m_sections[sidx];
                        if (sec.is_all_section || sec.item_indices.size() <= 1) {
                            if (!sec.item_indices.empty()) {
                                draw_item_cell(sec.item_indices[0], cell_rc, lm.thumb);
                            }
                        } else {
                            bool hov = (m_hover_hit.row_idx == ridx && m_hover_hit.col_idx == c &&
                                        (m_hover_hit.kind == HitKind::StackTile || m_hover_hit.kind == HitKind::StackBadge));
                            bool badge_hov = (m_hover_hit.row_idx == ridx && m_hover_hit.col_idx == c &&
                                              m_hover_hit.kind == HitKind::StackBadge);
                            draw_stack_item(sidx, cell_rc, lm.thumb, hov, badge_hov);
                        }
                    }
                    break;
                }
            }
        }
    }

    m_rt->PopAxisAlignedClip();

    HRESULT hr = m_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        discard_device_resources();
    }

    EndPaint(m_hwnd, &ps);
}

void PaneView::draw_header(const LayoutMetrics& lm) {
    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F hdr_bg = m_theme.is_dark
        ? blend_color(bg, D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), 0.06f)
        : blend_color(bg, D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f), 0.05f);
    D2D1_COLOR_F border = blend_color(bg, text, 0.18f);

    D2D1_RECT_F hdr_rc = D2D1::RectF(0.0f, 0.0f, lm.content_w, lm.header_h);
    m_brush->SetColor(hdr_bg);
    m_rt->FillRectangle(hdr_rc, m_brush.Get());

    m_brush->SetColor(border);
    m_rt->DrawLine(D2D1::Point2F(0.0f, lm.header_h - 0.5f),
                   D2D1::Point2F(lm.content_w, lm.header_h - 0.5f), m_brush.Get(), 1.0f);

    // Title + sort arrow (+ subtle group indicator when active)
    std::wstring title = utf8_to_wide(m_config->title);
    title += m_config->sort_descending ? L" \u25BE" : L" \u25B4";
    if (is_grouping_active()) {
        title += (m_config->group_style == GroupStyle::Stacks) ? L"  [Stacks]" : L"  [Grouped]";
    }

    m_brush->SetColor(text);
    if (m_font_header) {
        D2D1_RECT_F trc = D2D1::RectF(8.0f, 0.0f, lm.content_w - 56.0f, lm.header_h);
        m_rt->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), m_font_header.Get(), trc, m_brush.Get());
    }

    // Right side subtle mode/count indicator
    if (m_font_right && lm.content_w > 90.0f) {
        size_t item_count = m_groups.size();
        if (item_count > 0 && m_groups[0].is_all_row) --item_count;
        wchar_t rbuf[32];
        if (m_config->view_mode == ViewMode::Text) {
            swprintf_s(rbuf, L"%zu", item_count);
        } else {
            swprintf_s(rbuf, L"%zu \u25A3", item_count);
        }
        m_brush->SetColor(colorref_to_d2d(m_theme.text, 0.55f));
        D2D1_RECT_F rrc = D2D1::RectF(lm.content_w - 64.0f, 0.0f, lm.content_w - 8.0f, lm.header_h);
        m_rt->DrawTextW(rbuf, static_cast<UINT32>(wcslen(rbuf)), m_font_right.Get(), rrc, m_brush.Get());
    }
}

void PaneView::draw_section_header(const VisualRow& row, const LayoutMetrics& lm, bool hovered, bool chevron_hovered) {
    if (row.section_idx < 0 || row.section_idx >= static_cast<int>(m_sections.size())) return;
    const DisplaySection& sec = m_sections[row.section_idx];
    const bool collapsed = m_collapsed_sections.count(sec.key) > 0;
    const bool all_sel = is_section_all_selected(row.section_idx);

    float y = lm.header_h + row.y_top - m_scroll_y;
    float h = row.y_bottom - row.y_top;
    D2D1_RECT_F rc = D2D1::RectF(0.0f, y, lm.content_w, y + h);

    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    if (all_sel) {
        m_brush->SetColor(blend_color(bg, sel_col, m_theme.is_dark ? 0.25f : 0.16f));
        m_rt->FillRectangle(rc, m_brush.Get());
    } else if (hovered) {
        m_brush->SetColor(blend_color(bg, text, 0.05f));
        m_rt->FillRectangle(rc, m_brush.Get());
    }

    // Chevron
    const wchar_t* chev = collapsed ? L"\u25B8" : L"\u25BE";
    m_brush->SetColor(chevron_hovered ? sel_col : colorref_to_d2d(m_theme.text, 0.72f));
    if (m_font_bold) {
        D2D1_RECT_F crc = D2D1::RectF(8.0f, y, 26.0f, y + h);
        m_rt->DrawTextW(chev, 1, m_font_bold.Get(), crc, m_brush.Get());
    }

    // Title + count
    wchar_t label[256];
    swprintf_s(label, L"%s  (%zu)", sec.title.c_str(), sec.item_indices.size());
    m_brush->SetColor(all_sel ? sel_col : text);
    if (m_font_bold) {
        D2D1_RECT_F trc = D2D1::RectF(26.0f, y, lm.content_w - 16.0f, y + h);
        m_rt->DrawTextW(label, static_cast<UINT32>(wcslen(label)), m_font_bold.Get(), trc, m_brush.Get());
    }

    // Subtle divider line at bottom of section header
    m_brush->SetColor(blend_color(bg, text, 0.14f));
    m_rt->DrawLine(
        D2D1::Point2F(8.0f, y + h - 0.5f),
        D2D1::Point2F(lm.content_w - 8.0f, y + h - 0.5f),
        m_brush.Get(), 1.0f);
}

void PaneView::draw_unfold_header(const VisualRow& row, const LayoutMetrics& lm, bool close_hovered) {
    if (row.section_idx < 0 || row.section_idx >= static_cast<int>(m_sections.size())) return;
    const DisplaySection& sec = m_sections[row.section_idx];

    float y = lm.header_h + row.y_top - m_scroll_y;
    float h = row.y_bottom - row.y_top;
    float tray_l = kTrayInsetX;
    float tray_r = lm.content_w - kTrayInsetX;
    float body_top = y + 6.0f;

    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);
    D2D1_COLOR_F tray_bg = blend_color(bg, text, m_theme.is_dark ? 0.06f : 0.045f);
    D2D1_COLOR_F tray_border = blend_color(bg, text, 0.20f);

    // Tray header body
    D2D1_RECT_F body_rc = D2D1::RectF(tray_l, body_top, tray_r, y + h);
    m_brush->SetColor(tray_bg);
    m_rt->FillRectangle(body_rc, m_brush.Get());

    // Pointer triangle connecting up to the unfolded stack tile
    float px = lm.pad_x + (row.pointer_col + 0.5f) * lm.cell_w;
    px = std::clamp(px, tray_l + 14.0f, std::max(tray_l + 14.0f, tray_r - 14.0f));
    const float pw = 7.0f;

    if (ID2D1Factory* factory = get_d2d_factory()) {
        ComPtr<ID2D1PathGeometry> tri;
        if (SUCCEEDED(factory->CreatePathGeometry(tri.GetAddressOf())) && tri) {
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(tri->Open(sink.GetAddressOf())) && sink) {
                sink->BeginFigure(D2D1::Point2F(px - pw, body_top + 0.5f), D2D1_FIGURE_BEGIN_FILLED);
                sink->AddLine(D2D1::Point2F(px, y + 0.5f));
                sink->AddLine(D2D1::Point2F(px + pw, body_top + 0.5f));
                sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                sink->Close();
                m_brush->SetColor(tray_bg);
                m_rt->FillGeometry(tri.Get(), m_brush.Get());
            }
        }
    }

    // Top border with notch for the pointer triangle, plus side borders
    m_brush->SetColor(tray_border);
    m_rt->DrawLine(D2D1::Point2F(tray_l, body_top), D2D1::Point2F(px - pw, body_top), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(px - pw, body_top), D2D1::Point2F(px, y + 0.5f), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(px, y + 0.5f), D2D1::Point2F(px + pw, body_top), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(px + pw, body_top), D2D1::Point2F(tray_r, body_top), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(tray_l + 0.5f, body_top), D2D1::Point2F(tray_l + 0.5f, y + h), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(tray_r - 0.5f, body_top), D2D1::Point2F(tray_r - 0.5f, y + h), m_brush.Get(), 1.0f);

    // Stack title + count
    wchar_t hdr_txt[256];
    swprintf_s(hdr_txt, L"%s  \u2014  %s", sec.title.c_str(), sec.subtitle.c_str());
    m_brush->SetColor(text);
    if (m_font_bold) {
        D2D1_RECT_F trc = D2D1::RectF(tray_l + 10.0f, body_top, tray_r - 32.0f, y + h);
        m_rt->DrawTextW(hdr_txt, static_cast<UINT32>(wcslen(hdr_txt)), m_font_bold.Get(), trc, m_brush.Get());
    }

    // Close '×' button on right
    D2D1_RECT_F close_rc = D2D1::RectF(tray_r - 26.0f, body_top + 2.0f, tray_r - 4.0f, y + h - 2.0f);
    if (close_hovered) {
        m_brush->SetColor(blend_color(tray_bg, sel_col, 0.35f));
        m_rt->FillRoundedRectangle(D2D1::RoundedRect(close_rc, 3.0f, 3.0f), m_brush.Get());
    }
    m_brush->SetColor(close_hovered ? text : colorref_to_d2d(m_theme.text, 0.65f));
    if (m_font_center) {
        D2D1_RECT_F xrc = D2D1::RectF(close_rc.left, close_rc.top + 1.0f, close_rc.right, close_rc.bottom);
        m_rt->DrawTextW(L"\u00D7", 1, m_font_center.Get(), xrc, m_brush.Get());
    }
}

void PaneView::draw_unfold_row_chrome(const VisualRow& row, const LayoutMetrics& lm) {
    float y = lm.header_h + row.y_top - m_scroll_y;
    float h = row.y_bottom - row.y_top;
    float tray_l = kTrayInsetX;
    float tray_r = lm.content_w - kTrayInsetX;

    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F tray_bg = blend_color(bg, text, m_theme.is_dark ? 0.06f : 0.045f);
    D2D1_COLOR_F tray_border = blend_color(bg, text, 0.20f);

    m_brush->SetColor(tray_bg);
    m_rt->FillRectangle(D2D1::RectF(tray_l, y, tray_r, y + h), m_brush.Get());

    m_brush->SetColor(tray_border);
    m_rt->DrawLine(D2D1::Point2F(tray_l + 0.5f, y), D2D1::Point2F(tray_l + 0.5f, y + h), m_brush.Get(), 1.0f);
    m_rt->DrawLine(D2D1::Point2F(tray_r - 0.5f, y), D2D1::Point2F(tray_r - 0.5f, y + h), m_brush.Get(), 1.0f);
    if (row.is_last_unfold) {
        m_rt->DrawLine(D2D1::Point2F(tray_l, y + h - 0.5f), D2D1::Point2F(tray_r, y + h - 0.5f), m_brush.Get(), 1.0f);
    }
}

void PaneView::draw_stack_item(int section_idx, const D2D1_RECT_F& rc, float thumb, bool hovered, bool badge_hovered) {
    if (section_idx < 0 || section_idx >= static_cast<int>(m_sections.size())) return;
    const DisplaySection& sec = m_sections[section_idx];
    const bool expanded = m_expanded_stacks.count(sec.key) > 0;
    const bool all_sel = is_section_all_selected(section_idx);
    const bool any_sel = !all_sel && is_section_any_selected(section_idx);

    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    if (m_config->view_mode == ViewMode::Text) {
        if (all_sel) {
            bool focused = (GetFocus() == m_hwnd);
            m_brush->SetColor(focused ? sel_col : blend_color(bg, sel_col, 0.55f));
            m_rt->FillRectangle(rc, m_brush.Get());
        } else if (any_sel) {
            m_brush->SetColor(blend_color(bg, sel_col, 0.22f));
            m_rt->FillRectangle(rc, m_brush.Get());
        } else if (hovered) {
            m_brush->SetColor(blend_color(bg, text, 0.07f));
            m_rt->FillRectangle(rc, m_brush.Get());
        }

        D2D1_COLOR_F fg = text;
        if (all_sel) {
            float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
            fg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
        }

        const wchar_t* chev = expanded ? L"\u25BE" : L"\u25B8";
        m_brush->SetColor(badge_hovered ? sel_col : fg);
        if (m_font_bold) {
            D2D1_RECT_F crc = D2D1::RectF(rc.left + 8.0f, rc.top, rc.left + 24.0f, rc.bottom);
            m_rt->DrawTextW(chev, 1, m_font_bold.Get(), crc, m_brush.Get());
        }

        float stats_w = (m_config->show_stats_column && (rc.right - rc.left) > 150.0f) ? 96.0f : 0.0f;
        wchar_t label[256];
        swprintf_s(label, L"%s (%zu)", sec.title.c_str(), sec.item_indices.size());
        m_brush->SetColor(fg);
        if (m_font_bold) {
            D2D1_RECT_F trc = D2D1::RectF(rc.left + 24.0f, rc.top, rc.right - 8.0f - stats_w, rc.bottom);
            m_rt->DrawTextW(label, static_cast<UINT32>(wcslen(label)), m_font_bold.Get(), trc, m_brush.Get());
        }
        if (stats_w > 0.0f && m_font_right) {
            wchar_t sbuf[64];
            std::wstring dur = format_duration(sec.total_duration);
            swprintf_s(sbuf, L"%zu (%s)", sec.total_tracks, dur.c_str());
            D2D1_COLOR_F sfg = fg;
            sfg.a = all_sel ? 0.85f : 0.55f;
            m_brush->SetColor(sfg);
            D2D1_RECT_F src = D2D1::RectF(rc.right - stats_w - 4.0f, rc.top, rc.right - 8.0f, rc.bottom);
            m_rt->DrawTextW(sbuf, static_cast<UINT32>(wcslen(sbuf)), m_font_right.Get(), src, m_brush.Get());
        }
        return;
    }

    D2D1_RECT_F card = D2D1::RectF(rc.left + 3.0f, rc.top + 3.0f, rc.right - 3.0f, rc.bottom - 3.0f);
    D2D1_ROUNDED_RECT rcard = D2D1::RoundedRect(card, 5.0f, 5.0f);

    if (m_config->view_mode != ViewMode::ArtNoLabels) {
        if (all_sel) {
            bool focused = (GetFocus() == m_hwnd);
            m_brush->SetColor(focused ? sel_col : blend_color(bg, sel_col, 0.55f));
            m_rt->FillRoundedRectangle(rcard, m_brush.Get());
        } else if (expanded) {
            m_brush->SetColor(blend_color(bg, text, m_theme.is_dark ? 0.09f : 0.07f));
            m_rt->FillRoundedRectangle(rcard, m_brush.Get());
            m_brush->SetColor(blend_color(bg, sel_col, 0.55f));
            m_rt->DrawRoundedRectangle(rcard, m_brush.Get(), 1.25f);
        } else if (any_sel) {
            m_brush->SetColor(blend_color(bg, sel_col, 0.20f));
            m_rt->FillRoundedRectangle(rcard, m_brush.Get());
        } else if (hovered) {
            m_brush->SetColor(blend_color(bg, text, 0.08f));
            m_rt->FillRoundedRectangle(rcard, m_brush.Get());
        }
    }

    D2D1_COLOR_F fg = text;
    if (all_sel && m_config->view_mode != ViewMode::ArtNoLabels) {
        float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
        fg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
    }

    if (m_config->view_mode == ViewMode::ArtBottomLabels) {
        float art_x = rc.left + ((rc.right - rc.left) - thumb) * 0.5f;
        float art_y = rc.top + 7.0f;
        D2D1_RECT_F art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);
        draw_stack_thumbnail(section_idx, art_box, expanded, badge_hovered);

        float label_top = art_box.bottom + 4.0f;
        float title_step = art_bottom_title_step();
        if (m_font_center) {
            m_brush->SetColor(fg);
            D2D1_RECT_F nrc = D2D1::RectF(card.left + 4.0f, label_top, card.right - 4.0f, label_top + m_title_line_h);
            m_rt->DrawTextW(sec.title.c_str(), static_cast<UINT32>(sec.title.size()), m_font_center.Get(), nrc, m_brush.Get());
        }
        if (m_font_center_small) {
            D2D1_COLOR_F sfg = fg;
            sfg.a = all_sel ? 0.85f : 0.65f;
            m_brush->SetColor(sfg);
            D2D1_RECT_F src = D2D1::RectF(card.left + 4.0f, label_top + title_step, card.right - 4.0f, label_top + title_step + m_sub_line_h);
            m_rt->DrawTextW(sec.subtitle.c_str(), static_cast<UINT32>(sec.subtitle.size()), m_font_center_small.Get(), src, m_brush.Get());
        }
    } else if (m_config->view_mode == ViewMode::ArtRightLabels) {
        float art_y = rc.top + ((rc.bottom - rc.top) - thumb) * 0.5f;
        D2D1_RECT_F art_box = D2D1::RectF(card.left + 5.0f, art_y, card.left + 5.0f + thumb, art_y + thumb);
        draw_stack_thumbnail(section_idx, art_box, expanded, badge_hovered);

        float tx = art_box.right + 10.0f;
        float ty = card.top + 8.0f;
        if (m_font_bold) {
            m_brush->SetColor(fg);
            D2D1_RECT_F nrc = D2D1::RectF(tx, ty, card.right - 6.0f, ty + 20.0f);
            m_rt->DrawTextW(sec.title.c_str(), static_cast<UINT32>(sec.title.size()), m_font_bold.Get(), nrc, m_brush.Get());
            ty += 20.0f;
        }
        if (m_font_small) {
            D2D1_COLOR_F sfg = fg;
            sfg.a = all_sel ? 0.85f : 0.70f;
            m_brush->SetColor(sfg);
            D2D1_RECT_F src = D2D1::RectF(tx, ty, card.right - 6.0f, ty + 18.0f);
            m_rt->DrawTextW(sec.subtitle.c_str(), static_cast<UINT32>(sec.subtitle.size()), m_font_small.Get(), src, m_brush.Get());
        }
    } else {
        // ArtNoLabels
        float art_x = rc.left + ((rc.right - rc.left) - thumb) * 0.5f;
        float art_y = rc.top + ((rc.bottom - rc.top) - thumb) * 0.5f;
        D2D1_RECT_F art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);
        if (all_sel || expanded) {
            D2D1_RECT_F frame = D2D1::RectF(art_box.left - 3.0f, art_box.top - 3.0f, art_box.right + 3.0f, art_box.bottom + 3.0f);
            m_brush->SetColor(all_sel ? sel_col : blend_color(bg, sel_col, 0.55f));
            m_rt->FillRoundedRectangle(D2D1::RoundedRect(frame, 4.0f, 4.0f), m_brush.Get());
        }
        draw_stack_thumbnail(section_idx, art_box, expanded, badge_hovered);

        if (hovered && m_font_center_small) {
            float step = std::clamp(thumb * 0.055f, 4.0f, 8.0f);
            D2D1_RECT_F bar = D2D1::RectF(art_box.left, art_box.bottom - 22.0f, art_box.right - 2.0f * step, art_box.bottom);
            m_brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.72f));
            m_rt->FillRectangle(bar, m_brush.Get());
            m_brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f));
            D2D1_RECT_F trc = D2D1::RectF(bar.left + 3.0f, bar.top + 3.0f, bar.right - 3.0f, bar.bottom - 2.0f);
            m_rt->DrawTextW(sec.title.c_str(), static_cast<UINT32>(sec.title.size()), m_font_center_small.Get(), trc, m_brush.Get());
        }
    }
}

void PaneView::draw_stack_thumbnail(int section_idx, const D2D1_RECT_F& box, bool expanded, bool badge_hovered) {
    const DisplaySection& sec = m_sections[section_idx];
    const size_t n = sec.item_indices.size();
    const float bw = box.right - box.left;
    const float step = std::clamp(bw * 0.055f, 4.0f, 8.0f);
    const uint32_t req_px = static_cast<uint32_t>(std::ceil(bw * dpi_scale()));

    D2D1_RECT_F front = D2D1::RectF(box.left, box.top + 2.0f * step, box.right - 2.0f * step, box.bottom);

    auto draw_card = [&](int group_idx, const D2D1_RECT_F& card_rc, float dim_alpha) {
        const FacetGroup& g = m_groups[group_idx];
        bool drew = false;
        if (g.tracks.get_count() > 0) {
            auto img = ArtCache::get().get_or_request(
                g.art_key, g.tracks[0], m_config->art_type, req_px, m_hwnd);
            if (img && !img->no_art) {
                if (ID2D1Bitmap* bmp = get_or_upload_bitmap(img)) {
                    m_rt->DrawBitmap(bmp, card_rc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                    drew = true;
                }
            }
        }
        if (!drew) {
            draw_placeholder_art(card_rc, false);
        }
        if (dim_alpha > 0.0f) {
            m_brush->SetColor(m_theme.is_dark
                ? D2D1::ColorF(0.0f, 0.0f, 0.0f, dim_alpha)
                : D2D1::ColorF(1.0f, 1.0f, 1.0f, dim_alpha * 0.65f));
            m_rt->FillRectangle(card_rc, m_brush.Get());
        }
        m_brush->SetColor(colorref_to_d2d(m_theme.text, 0.24f));
        m_rt->DrawRectangle(card_rc, m_brush.Get(), 1.0f);
    };

    // Draw back cards (up to 2) behind the front cover
    if (n >= 3) {
        D2D1_RECT_F back2 = D2D1::RectF(
            front.left + 2.0f * step, front.top - 2.0f * step,
            front.right + 2.0f * step, front.bottom - 2.0f * step);
        draw_card(sec.item_indices[2], back2, 0.36f);
    }
    if (n >= 2) {
        D2D1_RECT_F back1 = D2D1::RectF(
            front.left + step, front.top - step,
            front.right + step, front.bottom - step);
        draw_card(sec.item_indices[1], back1, 0.20f);
    }

    // Subtle drop shadow under front cover for depth
    D2D1_RECT_F shadow = D2D1::RectF(front.left + 2.0f, front.top - 1.5f, front.right + 2.5f, front.bottom + 1.5f);
    m_brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, m_theme.is_dark ? 0.45f : 0.22f));
    m_rt->FillRectangle(shadow, m_brush.Get());

    // Front cover
    if (n >= 1) {
        draw_card(sec.item_indices[0], front, 0.0f);
    }

    // Rounded count + unfold pill badge in top-right of front cover
    float pill_w = std::min(44.0f, std::max(28.0f, (front.right - front.left) * 0.36f));
    float pill_h = 18.0f;
    D2D1_RECT_F badge = D2D1::RectF(front.right - pill_w - 4.0f, front.top + 4.0f, front.right - 4.0f, front.top + 4.0f + pill_h);
    D2D1_ROUNDED_RECT rbadge = D2D1::RoundedRect(badge, 9.0f, 9.0f);

    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);
    if (expanded || badge_hovered) {
        m_brush->SetColor(sel_col);
    } else {
        m_brush->SetColor(D2D1::ColorF(0.08f, 0.08f, 0.08f, 0.78f));
    }
    m_rt->FillRoundedRectangle(rbadge, m_brush.Get());
    m_brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.28f));
    m_rt->DrawRoundedRectangle(rbadge, m_brush.Get(), 0.8f);

    wchar_t btxt[24];
    swprintf_s(btxt, L"%zu %s", n, expanded ? L"\u25B4" : L"\u25BE");
    D2D1_COLOR_F bfg = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f);
    if (expanded || badge_hovered) {
        float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
        bfg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.98f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.96f);
    }
    m_brush->SetColor(bfg);
    if (m_font_center_small) {
        D2D1_RECT_F trc = D2D1::RectF(badge.left + 2.0f, badge.top + 1.5f, badge.right - 2.0f, badge.bottom);
        m_rt->DrawTextW(btxt, static_cast<UINT32>(wcslen(btxt)), m_font_center_small.Get(), trc, m_brush.Get());
    }
}

void PaneView::draw_text_item(int idx, const D2D1_RECT_F& rc, bool selected, bool hovered) {
    const FacetGroup& g = m_groups[idx];
    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    if (selected) {
        bool focused = (GetFocus() == m_hwnd);
        m_brush->SetColor(focused ? sel_col : blend_color(bg, sel_col, 0.55f));
        m_rt->FillRectangle(rc, m_brush.Get());
    } else if (hovered) {
        m_brush->SetColor(blend_color(bg, text, 0.07f));
        m_rt->FillRectangle(rc, m_brush.Get());
    }

    // Determine readable text color on selection
    D2D1_COLOR_F fg = text;
    if (selected) {
        float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
        fg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
    }

    float stats_w = (m_config->show_stats_column && (rc.right - rc.left) > 150.0f) ? 88.0f : 0.0f;
    m_brush->SetColor(fg);
    IDWriteTextFormat* fmt = g.is_all_row ? m_font_bold.Get() : m_font_normal.Get();
    if (fmt) {
        D2D1_RECT_F trc = D2D1::RectF(rc.left + 8.0f, rc.top, rc.right - 8.0f - stats_w, rc.bottom);
        m_rt->DrawTextW(g.name.c_str(), static_cast<UINT32>(g.name.size()), fmt, trc, m_brush.Get());
    }

    if (stats_w > 0.0f && m_font_right) {
        D2D1_COLOR_F sfg = fg;
        sfg.a = selected ? 0.85f : 0.55f;
        m_brush->SetColor(sfg);
        D2D1_RECT_F src = D2D1::RectF(rc.right - stats_w - 4.0f, rc.top, rc.right - 8.0f, rc.bottom);
        m_rt->DrawTextW(g.stats_text.c_str(), static_cast<UINT32>(g.stats_text.size()), m_font_right.Get(), src, m_brush.Get());
    }
}

void PaneView::draw_art_bottom_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered) {
    const FacetGroup& g = m_groups[idx];
    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    D2D1_RECT_F card = D2D1::RectF(rc.left + 3.0f, rc.top + 3.0f, rc.right - 3.0f, rc.bottom - 3.0f);
    D2D1_ROUNDED_RECT rcard = D2D1::RoundedRect(card, 5.0f, 5.0f);

    if (selected) {
        bool focused = (GetFocus() == m_hwnd);
        m_brush->SetColor(focused ? sel_col : blend_color(bg, sel_col, 0.55f));
        m_rt->FillRoundedRectangle(rcard, m_brush.Get());
    } else if (hovered) {
        m_brush->SetColor(blend_color(bg, text, 0.08f));
        m_rt->FillRoundedRectangle(rcard, m_brush.Get());
    }

    float art_x = rc.left + ((rc.right - rc.left) - thumb) * 0.5f;
    float art_y = rc.top + 7.0f;
    D2D1_RECT_F art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);
    draw_thumbnail(idx, art_box);

    D2D1_COLOR_F fg = text;
    if (selected) {
        float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
        fg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
    }

    float label_top = art_box.bottom + 4.0f;
    float title_step = art_bottom_title_step();
    if (m_font_center) {
        m_brush->SetColor(fg);
        D2D1_RECT_F nrc = D2D1::RectF(card.left + 4.0f, label_top, card.right - 4.0f, label_top + m_title_line_h);
        m_rt->DrawTextW(g.name.c_str(), static_cast<UINT32>(g.name.size()), m_font_center.Get(), nrc, m_brush.Get());
    }

    if (!g.subtitle.empty() && m_font_center_small) {
        D2D1_COLOR_F sfg = fg;
        sfg.a = selected ? 0.85f : 0.65f;
        m_brush->SetColor(sfg);
        D2D1_RECT_F src = D2D1::RectF(card.left + 4.0f, label_top + title_step, card.right - 4.0f, label_top + title_step + m_sub_line_h);
        m_rt->DrawTextW(g.subtitle.c_str(), static_cast<UINT32>(g.subtitle.size()), m_font_center_small.Get(), src, m_brush.Get());
    }
}

void PaneView::draw_art_right_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered) {
    const FacetGroup& g = m_groups[idx];
    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    D2D1_RECT_F card = D2D1::RectF(rc.left + 3.0f, rc.top + 3.0f, rc.right - 3.0f, rc.bottom - 3.0f);
    D2D1_ROUNDED_RECT rcard = D2D1::RoundedRect(card, 5.0f, 5.0f);

    if (selected) {
        bool focused = (GetFocus() == m_hwnd);
        m_brush->SetColor(focused ? sel_col : blend_color(bg, sel_col, 0.55f));
        m_rt->FillRoundedRectangle(rcard, m_brush.Get());
    } else if (hovered) {
        m_brush->SetColor(blend_color(bg, text, 0.08f));
        m_rt->FillRoundedRectangle(rcard, m_brush.Get());
    }

    float art_y = rc.top + ((rc.bottom - rc.top) - thumb) * 0.5f;
    D2D1_RECT_F art_box = D2D1::RectF(card.left + 5.0f, art_y, card.left + 5.0f + thumb, art_y + thumb);
    draw_thumbnail(idx, art_box);

    D2D1_COLOR_F fg = text;
    if (selected) {
        float lum = 0.299f * sel_col.r + 0.587f * sel_col.g + 0.114f * sel_col.b;
        fg = (lum < 0.55f) ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f) : D2D1::ColorF(0.0f, 0.0f, 0.0f, 1.0f);
    }

    float tx = art_box.right + 10.0f;
    float ty = card.top + 8.0f;
    if (m_font_bold) {
        m_brush->SetColor(fg);
        D2D1_RECT_F nrc = D2D1::RectF(tx, ty, card.right - 6.0f, ty + 20.0f);
        m_rt->DrawTextW(g.name.c_str(), static_cast<UINT32>(g.name.size()), m_font_bold.Get(), nrc, m_brush.Get());
        ty += 20.0f;
    }
    if (!g.subtitle.empty() && m_font_small) {
        D2D1_COLOR_F sfg = fg;
        sfg.a = selected ? 0.85f : 0.70f;
        m_brush->SetColor(sfg);
        D2D1_RECT_F src = D2D1::RectF(tx, ty, card.right - 6.0f, ty + 18.0f);
        m_rt->DrawTextW(g.subtitle.c_str(), static_cast<UINT32>(g.subtitle.size()), m_font_small.Get(), src, m_brush.Get());
        ty += 18.0f;
    }
    if (m_font_small && ty + 14.0f <= card.bottom) {
        D2D1_COLOR_F stfg = fg;
        stfg.a = selected ? 0.75f : 0.55f;
        m_brush->SetColor(stfg);
        D2D1_RECT_F strc = D2D1::RectF(tx, ty, card.right - 6.0f, ty + 18.0f);
        m_rt->DrawTextW(g.stats_text.c_str(), static_cast<UINT32>(g.stats_text.size()), m_font_small.Get(), strc, m_brush.Get());
    }
}

void PaneView::draw_art_nolabel_item(int idx, const D2D1_RECT_F& rc, float thumb, bool selected, bool hovered) {
    const FacetGroup& g = m_groups[idx];
    D2D1_COLOR_F sel_col = colorref_to_d2d(m_theme.selection);

    float art_x = rc.left + ((rc.right - rc.left) - thumb) * 0.5f;
    float art_y = rc.top + ((rc.bottom - rc.top) - thumb) * 0.5f;
    D2D1_RECT_F art_box = D2D1::RectF(art_x, art_y, art_x + thumb, art_y + thumb);

    if (selected) {
        D2D1_RECT_F frame = D2D1::RectF(art_box.left - 3.0f, art_box.top - 3.0f, art_box.right + 3.0f, art_box.bottom + 3.0f);
        m_brush->SetColor(sel_col);
        m_rt->FillRoundedRectangle(D2D1::RoundedRect(frame, 4.0f, 4.0f), m_brush.Get());
    }

    draw_thumbnail(idx, art_box);

    // Subtle translucent caption pill on hover (or for the "All" row)
    if ((hovered || g.is_all_row) && m_font_center_small) {
        D2D1_RECT_F bar = D2D1::RectF(art_box.left, art_box.bottom - 22.0f, art_box.right, art_box.bottom);
        m_brush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.72f));
        m_rt->FillRectangle(bar, m_brush.Get());
        m_brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f));
        D2D1_RECT_F trc = D2D1::RectF(bar.left + 3.0f, bar.top + 3.0f, bar.right - 3.0f, bar.bottom - 2.0f);
        m_rt->DrawTextW(g.name.c_str(), static_cast<UINT32>(g.name.size()), m_font_center_small.Get(), trc, m_brush.Get());
    }
}

void PaneView::draw_thumbnail(int idx, const D2D1_RECT_F& box) {
    const FacetGroup& g = m_groups[idx];
    const uint32_t req_px = static_cast<uint32_t>(std::ceil((box.right - box.left) * dpi_scale()));

    if (g.is_all_row) {
        // Draw a deterministic 2x2 collage of the first 4 albums that have artwork.
        // Crucially, pending (nullptr) slots claim a slot so we never flood the cache
        // by scanning hundreds of albums on startup.
        int slot = 0;
        const int max_scan = std::min<int>(static_cast<int>(m_groups.size()), 17);
        float half_w = (box.right - box.left) * 0.5f;
        float half_h = (box.bottom - box.top) * 0.5f;
        draw_placeholder_art(box, true);
        for (int k = 1; k < max_scan && slot < 4; ++k) {
            if (m_groups[k].tracks.get_count() == 0) continue;
            auto img = ArtCache::get().get_or_request(
                m_groups[k].art_key, m_groups[k].tracks[0], m_config->art_type, req_px / 2, m_hwnd);
            if (!img) {
                // Pending decode: reserve this quadrant slot without scanning further
                ++slot;
                continue;
            }
            if (img->no_art) {
                // Confirmed no artwork: try next candidate
                continue;
            }
            if (ID2D1Bitmap* bmp = get_or_upload_bitmap(img)) {
                int qx = slot % 2;
                int qy = slot / 2;
                D2D1_RECT_F qrc = D2D1::RectF(
                    box.left + qx * half_w,
                    box.top + qy * half_h,
                    box.left + (qx + 1) * half_w,
                    box.top + (qy + 1) * half_h);
                m_rt->DrawBitmap(bmp, qrc, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                ++slot;
            }
        }
        D2D1_COLOR_F border = colorref_to_d2d(m_theme.text, 0.20f);
        m_brush->SetColor(border);
        m_rt->DrawRectangle(box, m_brush.Get(), 1.0f);
        return;
    }

    if (g.tracks.get_count() > 0) {
        auto img = ArtCache::get().get_or_request(
            g.art_key, g.tracks[0], m_config->art_type, req_px, m_hwnd);
        if (img && !img->no_art) {
            if (ID2D1Bitmap* bmp = get_or_upload_bitmap(img)) {
                // Preserve aspect ratio centered inside square box
                float bw = box.right - box.left;
                float bh = box.bottom - box.top;
                float iw = static_cast<float>(img->width);
                float ih = static_cast<float>(img->height);
                float scale = std::min(bw / iw, bh / ih);
                float dw = iw * scale;
                float dh = ih * scale;
                D2D1_RECT_F dst = D2D1::RectF(
                    box.left + (bw - dw) * 0.5f,
                    box.top + (bh - dh) * 0.5f,
                    box.left + (bw + dw) * 0.5f,
                    box.top + (bh + dh) * 0.5f);
                m_rt->DrawBitmap(bmp, dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                D2D1_COLOR_F border = colorref_to_d2d(m_theme.text, 0.16f);
                m_brush->SetColor(border);
                m_rt->DrawRectangle(dst, m_brush.Get(), 1.0f);
                return;
            }
        }
    }

    draw_placeholder_art(box, false);
}

void PaneView::draw_placeholder_art(const D2D1_RECT_F& box, bool is_all_row) {
    D2D1_COLOR_F bg = colorref_to_d2d(m_theme.bg);
    D2D1_COLOR_F text = colorref_to_d2d(m_theme.text);
    D2D1_COLOR_F fill = blend_color(bg, text, m_theme.is_dark ? 0.08f : 0.06f);
    D2D1_COLOR_F stroke = blend_color(bg, text, 0.20f);

    m_brush->SetColor(fill);
    m_rt->FillRectangle(box, m_brush.Get());
    m_brush->SetColor(stroke);
    m_rt->DrawRectangle(box, m_brush.Get(), 1.0f);

    // Draw a minimal crisp vinyl disc / grid glyph in center
    float cx = (box.left + box.right) * 0.5f;
    float cy = (box.top + box.bottom) * 0.5f;
    float r = (box.right - box.left) * 0.26f;

    m_brush->SetColor(blend_color(bg, text, 0.25f));
    if (is_all_row) {
        float s = r * 0.85f;
        float g = 2.0f;
        m_rt->FillRectangle(D2D1::RectF(cx - s, cy - s, cx - g, cy - g), m_brush.Get());
        m_rt->FillRectangle(D2D1::RectF(cx + g, cy - s, cx + s, cy - g), m_brush.Get());
        m_rt->FillRectangle(D2D1::RectF(cx - s, cy + g, cx - g, cy + s), m_brush.Get());
        m_rt->FillRectangle(D2D1::RectF(cx + g, cy + g, cx + s, cy + s), m_brush.Get());
    } else {
        m_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r, r), m_brush.Get(), 1.5f);
        m_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), r * 0.30f, r * 0.30f), m_brush.Get(), 1.2f);
    }
}

void PaneView::on_lbutton_down(int x, int y, WPARAM keys) {
    SetFocus(m_hwnd);
    cancel_pending_drag(false);
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();

    if (hit_test_header(yd)) {
        if (m_config) {
            m_config->sort_descending = !m_config->sort_descending;
            if (m_callbacks.on_config_changed) m_callbacks.on_config_changed(m_pane_index);
        }
        return;
    }

    HitResult hr = hit_test(xd, yd);
    if (hr.kind == HitKind::None) {
        if (has_explicit_selection()) {
            clear_selection();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        return;
    }

    if (hr.kind == HitKind::SectionChevron) {
        toggle_section_collapse(hr.section_idx);
        return;
    }

    if (hr.kind == HitKind::UnfoldClose) {
        toggle_stack_unfold(hr.section_idx);
        return;
    }

    if (hr.kind == HitKind::StackBadge) {
        if (m_config && m_config->view_mode == ViewMode::Text) {
            toggle_stack_unfold(hr.section_idx);
            return;
        }
        // In album art views, single-clicking anywhere on a stack only selects it (Space unfolds)
        hr.kind = HitKind::StackTile;
    }

    bool ctrl = (keys & MK_CONTROL) != 0;
    bool shift = (keys & MK_SHIFT) != 0;

    if (hr.kind == HitKind::SectionHeader || hr.kind == HitKind::StackTile) {
        if (hr.section_idx < 0 || hr.section_idx >= static_cast<int>(m_sections.size())) return;
        if (!ctrl && !shift && is_section_all_selected(hr.section_idx)) {
            if (hr.kind == HitKind::StackTile) {
                m_focus_row = hr.row_idx;
                m_focus_col = hr.col_idx;
            }
            m_drag_pending = true;
            m_drag_deferred_single = true;
            m_drag_deferred_notify = true;
            m_drag_hit = hr;
            m_drag_start_pt = { x, y };
            SetCapture(m_hwnd);
            return;
        }

        select_section(hr.section_idx, ctrl, shift);
        if (hr.kind == HitKind::StackTile) {
            m_focus_row = hr.row_idx;
            m_focus_col = hr.col_idx;
        }
        invalidate();
        if (is_section_any_selected(hr.section_idx)) {
            m_drag_pending = true;
            m_drag_deferred_single = false;
            m_drag_deferred_notify = true;
            m_drag_hit = hr;
            m_drag_start_pt = { x, y };
            SetCapture(m_hwnd);
        } else {
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        return;
    }

    int idx = hr.group_idx;
    if (idx < 0 || idx >= static_cast<int>(m_groups.size())) return;

    if (!ctrl && !shift && m_selected[idx]) {
        m_focus_row = hr.row_idx;
        m_focus_col = hr.col_idx;
        m_drag_pending = true;
        m_drag_deferred_single = true;
        m_drag_deferred_notify = true;
        m_drag_hit = hr;
        m_drag_start_pt = { x, y };
        SetCapture(m_hwnd);
        return;
    }

    if (shift && m_anchor_idx >= 0 && m_anchor_idx < static_cast<int>(m_selected.size())) {
        if (!ctrl) std::fill(m_selected.begin(), m_selected.end(), false);
        int a = std::min(m_anchor_idx, idx);
        int b = std::max(m_anchor_idx, idx);
        for (int i = a; i <= b; ++i) m_selected[i] = true;
        m_focus_idx = idx;
    } else if (ctrl) {
        m_selected[idx] = !m_selected[idx];
        m_anchor_idx = idx;
        m_focus_idx = idx;
    } else {
        std::fill(m_selected.begin(), m_selected.end(), false);
        m_selected[idx] = true;
        m_anchor_idx = idx;
        m_focus_idx = idx;
    }
    m_focus_row = hr.row_idx;
    m_focus_col = hr.col_idx;

    ensure_visible(idx);
    invalidate();
    if (m_selected[idx]) {
        m_drag_pending = true;
        m_drag_deferred_single = false;
        m_drag_deferred_notify = true;
        m_drag_hit = hr;
        m_drag_start_pt = { x, y };
        SetCapture(m_hwnd);
    } else {
        if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
    }
}

void PaneView::on_lbutton_up(int /*x*/, int /*y*/) {
    if (!m_drag_pending) return;

    bool deferred_single = m_drag_deferred_single;
    bool deferred_notify = m_drag_deferred_notify;
    HitResult hr = m_drag_hit;
    m_drag_pending = false;
    m_drag_deferred_single = false;
    m_drag_deferred_notify = false;
    if (m_hwnd && GetCapture() == m_hwnd) {
        ReleaseCapture();
    }

    if (deferred_single) {
        if (hr.kind == HitKind::SectionHeader || hr.kind == HitKind::StackTile) {
            if (hr.section_idx >= 0 && hr.section_idx < static_cast<int>(m_sections.size())) {
                select_section(hr.section_idx, false, false);
                invalidate();
            }
        } else if (hr.kind == HitKind::Item) {
            if (hr.group_idx >= 0 && hr.group_idx < static_cast<int>(m_groups.size())) {
                std::fill(m_selected.begin(), m_selected.end(), false);
                m_selected[hr.group_idx] = true;
                m_anchor_idx = m_focus_idx = hr.group_idx;
                ensure_visible(hr.group_idx);
                invalidate();
            }
        }
    }

    if (deferred_notify && m_callbacks.on_selection_changed) {
        m_callbacks.on_selection_changed(m_pane_index, false);
    }
}

void PaneView::cancel_pending_drag(bool sync_deferred_notify) {
    if (!m_drag_pending) return;

    bool notify = sync_deferred_notify && m_drag_deferred_notify && !m_drag_deferred_single;
    m_drag_pending = false;
    m_drag_deferred_single = false;
    m_drag_deferred_notify = false;
    if (m_hwnd && GetCapture() == m_hwnd) {
        ReleaseCapture();
    }
    if (notify && m_callbacks.on_selection_changed) {
        m_callbacks.on_selection_changed(m_pane_index, true);
    }
}

void PaneView::begin_ole_drag() {
    bool deferred_notify = m_drag_deferred_notify;
    bool deferred_single = m_drag_deferred_single;
    m_drag_pending = false;
    m_drag_deferred_single = false;
    m_drag_deferred_notify = false;
    if (m_hwnd && GetCapture() == m_hwnd) {
        ReleaseCapture();
    }
    if (m_dragging) return;

    metadb_handle_list tracks;
    get_selected_tracks(tracks);
    if (tracks.get_count() == 0) return;

    pfc::com_ptr_t<IDataObject> data_obj;
    try {
        data_obj = ole_interaction::get()->create_dataobject(tracks);
    } catch (...) {
        return;
    }
    if (data_obj.is_empty()) return;

    if (m_hover_idx != -1 || m_hover_hit.kind != HitKind::None) {
        m_hover_idx = -1;
        m_hover_hit = {};
        invalidate();
    }

    ComPtr<IDropSource> drop_source;
    drop_source.Attach(new SimpleDropSource());

    auto alive = m_alive;
    m_dragging = true;
    DWORD effect = DROPEFFECT_NONE;
    ::DoDragDrop(data_obj.get_ptr(), drop_source.Get(), DROPEFFECT_COPY, &effect);
    if (!*alive) return;
    m_dragging = false;

    if (deferred_notify && !deferred_single && m_callbacks.on_selection_changed) {
        m_callbacks.on_selection_changed(m_pane_index, true);
    }
}

void PaneView::on_lbutton_dblclk(int x, int y) {
    cancel_pending_drag(false);
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();
    if (hit_test_header(yd)) return;
    HitResult hr = hit_test(xd, yd);
    if (hr.kind == HitKind::SectionHeader || hr.kind == HitKind::SectionChevron) {
        if (m_config && m_config->group_style == GroupStyle::Sections) {
            toggle_section_collapse(hr.section_idx);
        } else if (m_config && m_config->group_style == GroupStyle::Stacks) {
            toggle_stack_unfold(hr.section_idx);
        }
        return;
    }
    if (hr.kind == HitKind::StackTile) {
        if (!is_section_all_selected(hr.section_idx)) {
            select_section(hr.section_idx, false, false);
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_double_click) m_callbacks.on_double_click(m_pane_index);
        return;
    }
    int idx = (hr.kind == HitKind::Item) ? hr.group_idx : -1;
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_double_click) m_callbacks.on_double_click(m_pane_index);
    }
}

void PaneView::on_mbutton_down(int x, int y) {
    SetFocus(m_hwnd);
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();
    HitResult hr = hit_test(xd, yd);
    if (hr.kind == HitKind::StackTile || hr.kind == HitKind::SectionHeader) {
        if (!is_section_all_selected(hr.section_idx)) {
            select_section(hr.section_idx, false, false);
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_middle_click) m_callbacks.on_middle_click(m_pane_index);
        return;
    }
    int idx = (hr.kind == HitKind::Item) ? hr.group_idx : -1;
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_middle_click) m_callbacks.on_middle_click(m_pane_index);
    }
}

void PaneView::on_rbutton_up(int x, int y) {
    SetFocus(m_hwnd);
    POINT pt = { x, y };
    ClientToScreen(m_hwnd, &pt);
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();

    if (hit_test_header(yd)) {
        if (m_callbacks.on_header_context_menu) {
            m_callbacks.on_header_context_menu(m_pane_index, pt);
        }
        return;
    }

    HitResult hr = hit_test(xd, yd);
    if (hr.kind == HitKind::StackTile || hr.kind == HitKind::StackBadge || hr.kind == HitKind::SectionHeader) {
        if (!is_section_all_selected(hr.section_idx)) {
            select_section(hr.section_idx, false, false);
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_item_context_menu) {
            m_callbacks.on_item_context_menu(m_pane_index, pt);
        }
        return;
    }

    int idx = (hr.kind == HitKind::Item) ? hr.group_idx : -1;
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        }
        if (m_callbacks.on_item_context_menu) {
            m_callbacks.on_item_context_menu(m_pane_index, pt);
        }
    } else {
        if (m_callbacks.on_header_context_menu) {
            m_callbacks.on_header_context_menu(m_pane_index, pt);
        }
    }
}

void PaneView::on_mouse_move(int x, int y) {
    if (m_drag_pending) {
        if ((GetKeyState(VK_LBUTTON) & 0x8000) == 0) {
            cancel_pending_drag(true);
            return;
        }
        int cx = std::max(4, GetSystemMetricsForDpi(SM_CXDRAG, static_cast<UINT>(m_dpi)));
        int cy = std::max(4, GetSystemMetricsForDpi(SM_CYDRAG, static_cast<UINT>(m_dpi)));
        if (std::abs(x - m_drag_start_pt.x) >= cx || std::abs(y - m_drag_start_pt.y) >= cy) {
            begin_ole_drag();
            return;
        }
    }
    if (!m_tracking_mouse) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hwnd, 0 };
        TrackMouseEvent(&tme);
        m_tracking_mouse = true;
    }
    HitResult hr = hit_test(x / dpi_scale(), y / dpi_scale());
    int idx = (hr.kind == HitKind::Item) ? hr.group_idx : -1;
    if (hr != m_hover_hit || idx != m_hover_idx) {
        m_hover_hit = hr;
        m_hover_idx = idx;
        invalidate();
    }
}

void PaneView::on_mouse_wheel(short delta, WPARAM keys) {
    if ((keys & MK_CONTROL) && m_config && m_config->view_mode != ViewMode::Text) {
        // Ctrl + Mouse Wheel: zoom album art thumbnails (preserves adaptive fill mode if active)
        LayoutMetrics old_lm = compute_layout();
        int cur_sz = (m_config->fixed_columns > 0) ? static_cast<int>(std::round(old_lm.thumb)) : m_config->thumb_size;
        int step = (delta > 0) ? 16 : -16;
        int next = std::clamp(cur_sz + step, 48, 320);
        int next_fc = (m_config->fixed_columns == -1) ? -1 : 0;
        if (next != m_config->thumb_size || m_config->fixed_columns != next_fc) {
            float ratio = (old_lm.total_h > 0.0f) ? (m_scroll_y / old_lm.total_h) : 0.0f;
            m_config->fixed_columns = next_fc;
            m_config->thumb_size = next;
            rebuild_visual_rows();
            LayoutMetrics new_lm = compute_layout();
            m_scroll_y = std::clamp(ratio * new_lm.total_h, 0.0f, std::max(0.0f, new_lm.total_h - new_lm.content_h));
            update_scrollbar();
            invalidate();
            if (m_callbacks.on_config_changed) m_callbacks.on_config_changed(m_pane_index);
        }
        return;
    }

    LayoutMetrics lm = compute_layout();
    float step = (m_config && m_config->view_mode == ViewMode::Text) ? (lm.cell_h * 3.0f) : (lm.cell_h * 0.6f);
    float ticks = static_cast<float>(delta) / WHEEL_DELTA;
    scroll_to(m_scroll_y - ticks * step);
}

void PaneView::on_vscroll(WPARAM wp) {
    LayoutMetrics lm = compute_layout();
    SCROLLINFO si = { sizeof(si), SIF_ALL };
    GetScrollInfo(m_hwnd, SB_VERT, &si);

    float pos = m_scroll_y;
    switch (LOWORD(wp)) {
        case SB_LINEUP:        pos -= lm.cell_h; break;
        case SB_LINEDOWN:      pos += lm.cell_h; break;
        case SB_PAGEUP:        pos -= lm.content_h; break;
        case SB_PAGEDOWN:      pos += lm.content_h; break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: pos = static_cast<float>(si.nTrackPos); break;
        case SB_TOP:           pos = 0.0f; break;
        case SB_BOTTOM:        pos = lm.total_h; break;
    }
    scroll_to(pos);
}

void PaneView::on_key_down(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    auto find_section_in_stack_rows = [&](int sidx, int& out_row, int& out_col) -> bool {
        for (int r = 0; r < static_cast<int>(m_visual_rows.size()); ++r) {
            const auto& row = m_visual_rows[r];
            if (row.kind != VisualRowKind::StackRow) continue;
            for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                if (row.slots[c] == sidx) {
                    out_row = r;
                    out_col = c;
                    return true;
                }
            }
        }
        return false;
    };

    if (vk == VK_ESCAPE) {
        if (!m_groups.empty() && !m_visual_rows.empty() &&
            is_grouping_active() && m_config->group_style == GroupStyle::Stacks && !m_expanded_stacks.empty()) {
            int parent_sec = -1;
            if (m_focus_row >= 0 && m_focus_row < static_cast<int>(m_visual_rows.size()) &&
                m_visual_rows[m_focus_row].kind == VisualRowKind::UnfoldItems) {
                parent_sec = m_visual_rows[m_focus_row].section_idx;
            }
            m_expanded_stacks.clear();
            on_layout_changed();
            if (parent_sec >= 0) {
                find_section_in_stack_rows(parent_sec, m_focus_row, m_focus_col);
            }
            return;
        }
        if (m_callbacks.on_clear_search) {
            m_callbacks.on_clear_search();
            return;
        }
    }

    if (m_groups.empty() || m_visual_rows.empty()) return;
    LayoutMetrics lm = compute_layout();

    if (ctrl && vk == 'A') {
        std::fill(m_selected.begin(), m_selected.end(), true);
        invalidate();
        if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
        return;
    }

    if (vk == VK_RETURN) {
        if (m_callbacks.on_double_click) m_callbacks.on_double_click(m_pane_index);
        return;
    }

    auto is_nav_row = [](const VisualRow& r) {
        return !r.slots.empty() &&
               (r.kind == VisualRowKind::Items ||
                r.kind == VisualRowKind::StackRow ||
                r.kind == VisualRowKind::UnfoldItems);
    };

    // Collect all navigable visual rows
    std::vector<int> nav_rows;
    nav_rows.reserve(m_visual_rows.size());
    for (int r = 0; r < static_cast<int>(m_visual_rows.size()); ++r) {
        if (is_nav_row(m_visual_rows[r])) nav_rows.push_back(r);
    }
    if (nav_rows.empty()) return;

    // Resolve current focus position in nav_rows
    int cur_nav = -1;
    int cur_col = 0;
    if (m_focus_row >= 0 && m_focus_row < static_cast<int>(m_visual_rows.size()) && is_nav_row(m_visual_rows[m_focus_row])) {
        auto it = std::find(nav_rows.begin(), nav_rows.end(), m_focus_row);
        if (it != nav_rows.end()) {
            cur_nav = static_cast<int>(it - nav_rows.begin());
            cur_col = std::clamp(m_focus_col, 0, static_cast<int>(m_visual_rows[m_focus_row].slots.size()) - 1);
        }
    }
    if (cur_nav < 0 && m_focus_idx >= 0) {
        for (int ni = 0; ni < static_cast<int>(nav_rows.size()) && cur_nav < 0; ++ni) {
            const auto& row = m_visual_rows[nav_rows[ni]];
            if (row.kind == VisualRowKind::StackRow) {
                for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                    int sidx = row.slots[c];
                    if (sidx >= 0 && sidx < static_cast<int>(m_sections.size())) {
                        for (int gi : m_sections[sidx].item_indices) {
                            if (gi == m_focus_idx) { cur_nav = ni; cur_col = c; break; }
                        }
                    }
                    if (cur_nav >= 0) break;
                }
            } else {
                for (int c = 0; c < static_cast<int>(row.slots.size()); ++c) {
                    if (row.slots[c] == m_focus_idx) { cur_nav = ni; cur_col = c; break; }
                }
            }
        }
    }
    if (cur_nav < 0) {
        cur_nav = 0;
        cur_col = 0;
    }

    if (vk == VK_SPACE && is_grouping_active()) {
        const auto& cur_row = m_visual_rows[nav_rows[cur_nav]];
        if (m_config->group_style == GroupStyle::Stacks) {
            int sidx = -1;
            if (cur_row.kind == VisualRowKind::StackRow) {
                sidx = cur_row.slots[cur_col];
            } else if (cur_row.kind == VisualRowKind::UnfoldItems) {
                sidx = cur_row.section_idx;
            }
            if (sidx >= 0 && sidx < static_cast<int>(m_sections.size()) &&
                !m_sections[sidx].is_all_section && m_sections[sidx].item_indices.size() > 1) {
                toggle_stack_unfold(sidx);
                find_section_in_stack_rows(sidx, m_focus_row, m_focus_col);
                return;
            }
        } else if (m_config->group_style == GroupStyle::Sections && cur_row.section_idx >= 0) {
            toggle_section_collapse(cur_row.section_idx);
            m_focus_row = -1;
            m_focus_col = -1;
            return;
        }
    }

    const int nav_count = static_cast<int>(nav_rows.size());
    int next_nav = cur_nav;
    int next_col = cur_col;
    int page_rows = std::max(1, static_cast<int>(lm.content_h / std::max(1.0f, lm.cell_h)));

    switch (vk) {
        case VK_UP:
            if (cur_nav > 0) {
                next_nav = cur_nav - 1;
                next_col = std::min(cur_col, static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1);
            }
            break;
        case VK_DOWN:
            if (cur_nav + 1 < nav_count) {
                next_nav = cur_nav + 1;
                next_col = std::min(cur_col, static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1);
            }
            break;
        case VK_LEFT:
            if (lm.cols <= 1) return;
            if (cur_col > 0) {
                next_col = cur_col - 1;
            } else if (cur_nav > 0) {
                next_nav = cur_nav - 1;
                next_col = static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1;
            }
            break;
        case VK_RIGHT: {
            if (lm.cols <= 1) return;
            int cur_slots = static_cast<int>(m_visual_rows[nav_rows[cur_nav]].slots.size());
            if (cur_col + 1 < cur_slots) {
                next_col = cur_col + 1;
            } else if (cur_nav + 1 < nav_count) {
                next_nav = cur_nav + 1;
                next_col = 0;
            }
            break;
        }
        case VK_HOME:
            next_nav = 0;
            next_col = 0;
            break;
        case VK_END:
            next_nav = nav_count - 1;
            next_col = static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1;
            break;
        case VK_PRIOR:
            next_nav = std::max(0, cur_nav - page_rows);
            next_col = std::min(cur_col, static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1);
            break;
        case VK_NEXT:
            next_nav = std::min(nav_count - 1, cur_nav + page_rows);
            next_col = std::min(cur_col, static_cast<int>(m_visual_rows[nav_rows[next_nav]].slots.size()) - 1);
            break;
        default:
            return;
    }

    int target_ridx = nav_rows[next_nav];
    const auto& target_row = m_visual_rows[target_ridx];
    m_focus_row = target_ridx;
    m_focus_col = next_col;

    if (target_row.kind == VisualRowKind::StackRow) {
        int sidx = target_row.slots[next_col];
        select_section(sidx, false, shift);
    } else {
        int next = target_row.slots[next_col];
        if (shift && m_anchor_idx >= 0) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            int a = std::min(m_anchor_idx, next);
            int b = std::max(m_anchor_idx, next);
            for (int i = a; i <= b; ++i) m_selected[i] = true;
        } else {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[next] = true;
            m_anchor_idx = next;
        }
        m_focus_idx = next;
    }

    if (target_row.y_top < m_scroll_y) {
        scroll_to(target_row.y_top);
    } else if (target_row.y_bottom > m_scroll_y + lm.content_h) {
        scroll_to(target_row.y_bottom - lm.content_h);
    }
    invalidate();
    if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index, false);
}

void PaneView::on_char(wchar_t ch, LPARAM lparam) {
    if (ch < 32 || ch == 127 || ch == L' ') return;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (ctrl && !alt) return;
    if (m_callbacks.on_type_to_filter) {
        m_callbacks.on_type_to_filter(ch, lparam);
    }
}

} // namespace colorfacet
