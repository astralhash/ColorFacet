#include "pch.h"
#include "pane_view.h"

namespace colorfacet {

namespace {
constexpr wchar_t kPaneClassName[] = L"ColorFacetPaneViewWnd";
constexpr size_t kMaxGpuBitmaps = 256;
constexpr float kHeaderHeight = 24.0f;
}

PaneView::PaneView(size_t pane_index, PaneConfig* config, PaneCallbacks callbacks)
    : m_pane_index(pane_index), m_config(config), m_callbacks(std::move(callbacks)) {}

PaneView::~PaneView() {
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
    invalidate();
}

void PaneView::set_groups(std::vector<FacetGroup>&& groups, bool preserve_selection) {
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
    m_anchor_idx = -1;
    m_focus_idx = -1;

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
    std::fill(m_selected.begin(), m_selected.end(), false);
    m_anchor_idx = -1;
    m_focus_idx = -1;
    invalidate();
}

void PaneView::on_layout_changed() {
    LayoutMetrics lm = compute_layout();
    float max_scroll = std::max(0.0f, lm.total_h - lm.content_h);
    m_scroll_y = std::clamp(m_scroll_y, 0.0f, max_scroll);
    update_scrollbar();
    invalidate();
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
            update_scrollbar();
            invalidate();
            return 0;
        }
        case WM_LBUTTONDOWN:
            on_lbutton_down(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), wp);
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
            if (m_hover_idx != -1) {
                m_hover_idx = -1;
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
                if (m->message == WM_KEYDOWN && m->wParam == VK_RETURN) {
                    code |= DLGC_WANTALLKEYS;
                }
            }
            return code;
        }
        case WM_KEYDOWN:
            on_key_down(wp);
            return 0;
        case WM_CHAR:
            on_char(static_cast<wchar_t>(wp));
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
}

PaneView::LayoutMetrics PaneView::compute_layout() const {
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
    const int fixed_cols = (m_config->fixed_columns >= 2 && m_config->fixed_columns <= 5) ? m_config->fixed_columns : 0;
    const int count = static_cast<int>(m_groups.size());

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
            } else {
                float min_cw = fixed_thumb + 18.0f;
                lm.cols = std::max(1, static_cast<int>(std::floor(avail / min_cw)));
                lm.cell_w = avail / lm.cols;
                lm.thumb = fixed_thumb;
            }
            bool has_sub = !m_config->subtitle_pattern.empty();
            lm.cell_h = lm.thumb + (has_sub ? 44.0f : 28.0f);
            lm.pad_x = 4.0f;
            break;
        }
        case ViewMode::ArtRightLabels: {
            float avail = std::max(40.0f, lm.content_w - 8.0f);
            if (fixed_cols > 0) {
                lm.cols = fixed_cols;
                lm.cell_w = avail / lm.cols;
                lm.thumb = std::clamp(lm.cell_w * 0.38f, 36.0f, 220.0f);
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

    lm.rows = (count + lm.cols - 1) / lm.cols;
    lm.total_h = lm.rows * lm.cell_h + 6.0f;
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
    int row = index / lm.cols;
    float top = row * lm.cell_h;
    float bottom = top + lm.cell_h;
    if (top < m_scroll_y) {
        scroll_to(top);
    } else if (bottom > m_scroll_y + lm.content_h) {
        scroll_to(bottom - lm.content_h);
    }
}

bool PaneView::hit_test_header(float y_dip) const {
    return y_dip >= 0.0f && y_dip < kHeaderHeight;
}

int PaneView::hit_test_item(float x_dip, float y_dip) const {
    if (y_dip < kHeaderHeight || m_groups.empty()) return -1;
    LayoutMetrics lm = compute_layout();
    float rel_y = (y_dip - lm.header_h) + m_scroll_y;
    if (rel_y < 0.0f) return -1;
    int row = static_cast<int>(rel_y / lm.cell_h);
    int col = static_cast<int>((x_dip - lm.pad_x) / lm.cell_w);
    col = std::clamp(col, 0, lm.cols - 1);
    int idx = row * lm.cols + col;
    if (idx < 0 || idx >= static_cast<int>(m_groups.size())) return -1;
    return idx;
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
        int first_row = std::max(0, static_cast<int>(std::floor(m_scroll_y / lm.cell_h)));
        int last_row = std::min(lm.rows - 1, static_cast<int>(std::ceil((m_scroll_y + lm.content_h) / lm.cell_h)));
        int count = static_cast<int>(m_groups.size());

        for (int r = first_row; r <= last_row; ++r) {
            float y = lm.header_h + r * lm.cell_h - m_scroll_y;
            for (int c = 0; c < lm.cols; ++c) {
                int idx = r * lm.cols + c;
                if (idx >= count) break;
                float x = lm.pad_x + c * lm.cell_w;
                D2D1_RECT_F cell_rc = D2D1::RectF(x, y, x + lm.cell_w, y + lm.cell_h);
                bool sel = (idx < static_cast<int>(m_selected.size()) && m_selected[idx]);
                bool hov = (idx == m_hover_idx);

                switch (m_config->view_mode) {
                    case ViewMode::Text:
                        draw_text_item(idx, cell_rc, sel, hov);
                        break;
                    case ViewMode::ArtBottomLabels:
                        draw_art_bottom_item(idx, cell_rc, lm.thumb, sel, hov);
                        break;
                    case ViewMode::ArtRightLabels:
                        draw_art_right_item(idx, cell_rc, lm.thumb, sel, hov);
                        break;
                    case ViewMode::ArtNoLabels:
                        draw_art_nolabel_item(idx, cell_rc, lm.thumb, sel, hov);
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

    // Title + sort arrow
    std::wstring title = utf8_to_wide(m_config->title);
    title += m_config->sort_descending ? L" \u25BE" : L" \u25B4";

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
    if (m_font_center) {
        m_brush->SetColor(fg);
        D2D1_RECT_F nrc = D2D1::RectF(card.left + 4.0f, label_top, card.right - 4.0f, label_top + 17.0f);
        m_rt->DrawTextW(g.name.c_str(), static_cast<UINT32>(g.name.size()), m_font_center.Get(), nrc, m_brush.Get());
    }

    if (!g.subtitle.empty() && m_font_center_small) {
        D2D1_COLOR_F sfg = fg;
        sfg.a = selected ? 0.85f : 0.65f;
        m_brush->SetColor(sfg);
        D2D1_RECT_F src = D2D1::RectF(card.left + 4.0f, label_top + 16.0f, card.right - 4.0f, card.bottom - 2.0f);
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
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();

    if (hit_test_header(yd)) {
        if (m_config) {
            m_config->sort_descending = !m_config->sort_descending;
            if (m_callbacks.on_config_changed) m_callbacks.on_config_changed(m_pane_index);
        }
        return;
    }

    int idx = hit_test_item(xd, yd);
    if (idx < 0) {
        if (has_explicit_selection()) {
            clear_selection();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
        }
        return;
    }

    bool ctrl = (keys & MK_CONTROL) != 0;
    bool shift = (keys & MK_SHIFT) != 0;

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

    ensure_visible(idx);
    invalidate();
    if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
}

void PaneView::on_lbutton_dblclk(int x, int y) {
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();
    if (hit_test_header(yd)) return;
    int idx = hit_test_item(xd, yd);
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
        }
        if (m_callbacks.on_double_click) m_callbacks.on_double_click(m_pane_index);
    }
}

void PaneView::on_mbutton_down(int x, int y) {
    SetFocus(m_hwnd);
    float xd = x / dpi_scale();
    float yd = y / dpi_scale();
    int idx = hit_test_item(xd, yd);
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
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

    int idx = hit_test_item(xd, yd);
    if (idx >= 0) {
        if (!m_selected[idx]) {
            std::fill(m_selected.begin(), m_selected.end(), false);
            m_selected[idx] = true;
            m_anchor_idx = m_focus_idx = idx;
            invalidate();
            if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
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
    if (!m_tracking_mouse) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, m_hwnd, 0 };
        TrackMouseEvent(&tme);
        m_tracking_mouse = true;
    }
    int idx = hit_test_item(x / dpi_scale(), y / dpi_scale());
    if (idx != m_hover_idx) {
        m_hover_idx = idx;
        invalidate();
    }
}

void PaneView::on_mouse_wheel(short delta, WPARAM keys) {
    if ((keys & MK_CONTROL) && m_config && m_config->view_mode != ViewMode::Text) {
        // Ctrl + Mouse Wheel: zoom album art thumbnails (switches out of fixed-columns mode smoothly)
        LayoutMetrics old_lm = compute_layout();
        int cur_sz = (m_config->fixed_columns > 0) ? static_cast<int>(std::round(old_lm.thumb)) : m_config->thumb_size;
        int step = (delta > 0) ? 16 : -16;
        int next = std::clamp(cur_sz + step, 48, 320);
        if (next != m_config->thumb_size || m_config->fixed_columns != 0) {
            float ratio = (old_lm.total_h > 0.0f) ? (m_scroll_y / old_lm.total_h) : 0.0f;
            m_config->fixed_columns = 0;
            m_config->thumb_size = next;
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
    if (m_groups.empty()) return;
    LayoutMetrics lm = compute_layout();
    int count = static_cast<int>(m_groups.size());
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (ctrl && vk == 'A') {
        std::fill(m_selected.begin(), m_selected.end(), true);
        invalidate();
        if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
        return;
    }

    if (vk == VK_RETURN) {
        if (m_callbacks.on_double_click) m_callbacks.on_double_click(m_pane_index);
        return;
    }

    int cur = (m_focus_idx >= 0 && m_focus_idx < count) ? m_focus_idx : 0;
    int next = cur;
    int page_items = std::max(1, static_cast<int>(lm.content_h / lm.cell_h)) * lm.cols;

    switch (vk) {
        case VK_UP:
            next = (lm.cols > 1) ? ((cur >= lm.cols) ? (cur - lm.cols) : cur) : std::max(0, cur - 1);
            break;
        case VK_DOWN:
            next = (lm.cols > 1) ? ((cur + lm.cols < count) ? (cur + lm.cols) : count - 1) : std::min(count - 1, cur + 1);
            break;
        case VK_LEFT:
            if (lm.cols <= 1) return;
            next = std::max(0, cur - 1);
            break;
        case VK_RIGHT:
            if (lm.cols <= 1) return;
            next = std::min(count - 1, cur + 1);
            break;
        case VK_HOME:  next = 0; break;
        case VK_END:   next = count - 1; break;
        case VK_PRIOR: next = std::max(0, cur - page_items); break;
        case VK_NEXT:  next = std::min(count - 1, cur + page_items); break;
        default: return;
    }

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
    ensure_visible(next);
    invalidate();
    if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
}

void PaneView::on_char(wchar_t ch) {
    if (ch < 32 || m_groups.empty()) return;
    ULONGLONG now = GetTickCount64();
    if (now - m_typeahead_tick > 900) {
        m_typeahead.clear();
    }
    m_typeahead_tick = now;
    m_typeahead.push_back(towlower(ch));

    int start = (m_groups[0].is_all_row && m_groups.size() > 1) ? 1 : 0;
    for (int i = start; i < static_cast<int>(m_groups.size()); ++i) {
        const std::wstring& name = m_groups[i].name;
        if (name.size() >= m_typeahead.size()) {
            bool match = true;
            for (size_t k = 0; k < m_typeahead.size(); ++k) {
                if (towlower(name[k]) != m_typeahead[k]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                std::fill(m_selected.begin(), m_selected.end(), false);
                m_selected[i] = true;
                m_anchor_idx = m_focus_idx = i;
                ensure_visible(i);
                invalidate();
                if (m_callbacks.on_selection_changed) m_callbacks.on_selection_changed(m_pane_index);
                break;
            }
        }
    }
}

} // namespace colorfacet
