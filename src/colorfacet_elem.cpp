#include "pch.h"
#include "colorfacet_elem.h"
#include "colorfacet_config.h"

namespace colorfacet {

namespace {
constexpr wchar_t kElemClassName[] = L"ColorFacetHostWnd";
constexpr wchar_t kDialogClassName[] = L"ColorFacetPatternDlg";

std::vector<ColorFacetElement*>& active_instances() {
    static std::vector<ColorFacetElement*> list;
    return list;
}

// Simple modal dialog for editing a custom titleformat pattern without .rc dependency
struct PatternDialogState {
    std::wstring title;
    std::wstring pattern;
    std::wstring subtitle;
    bool accepted = false;
    bool done = false;
    bool is_dark = false;
    HWND edit_title = nullptr;
    HWND edit_pattern = nullptr;
    HWND edit_subtitle = nullptr;
    HFONT ui_font = nullptr;
    HFONT mono_font = nullptr;
    HBRUSH bg_brush = nullptr;
    HBRUSH edit_brush = nullptr;
    COLORREF bg_color = RGB(240, 240, 240);
    COLORREF edit_bg_color = RGB(255, 255, 255);
    COLORREF text_color = RGB(0, 0, 0);
};

LRESULT CALLBACK pattern_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<PatternDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_ERASEBKGND: {
            if (st && st->bg_brush) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                RECT rc;
                GetClientRect(hwnd, &rc);
                FillRect(hdc, &rc, st->bg_brush);
                return 1;
            }
            break;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            if (st && st->bg_brush) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, st->text_color);
                SetBkColor(hdc, st->bg_color);
                return reinterpret_cast<LRESULT>(st->bg_brush);
            }
            break;
        }
        case WM_CTLCOLOREDIT: {
            if (st && st->edit_brush) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, st->text_color);
                SetBkColor(hdc, st->edit_bg_color);
                return reinterpret_cast<LRESULT>(st->edit_brush);
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == IDOK && st) {
                auto get_text = [](HWND h) -> std::wstring {
                    int len = GetWindowTextLengthW(h);
                    std::wstring s(len, L'\0');
                    if (len > 0) GetWindowTextW(h, s.data(), len + 1);
                    return s;
                };
                st->title = get_text(st->edit_title);
                st->pattern = get_text(st->edit_pattern);
                st->subtitle = get_text(st->edit_subtitle);
                st->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            } else if (id == IDCANCEL && st) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

ColorFacetElement::ColorFacetElement(ui_element_config::ptr cfg, ui_element_instance_callback_ptr callback)
    : message_filter_impl_base(WM_KEYDOWN, WM_CHAR)
    , m_callback(callback)
    , m_config(ElementConfig::deserialize(cfg))
{
    active_instances().push_back(this);
}

ColorFacetElement::~ColorFacetElement() {
    auto& list = active_instances();
    list.erase(std::remove(list.begin(), list.end(), this), list.end());

    m_panes.clear();
    if (m_hwnd && IsWindow(m_hwnd)) {
        DestroyWindow(m_hwnd);
    }
    m_hwnd = nullptr;
    if (m_bg_brush) DeleteObject(m_bg_brush);
    if (m_edit_bg_brush) DeleteObject(m_edit_bg_brush);
}

ATOM ColorFacetElement::register_window_class() {
    static ATOM atom = 0;
    if (atom == 0) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = &ColorFacetElement::wnd_proc;
        wc.hInstance = core_api::get_my_instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kElemClassName;
        atom = RegisterClassExW(&wc);
    }
    return atom;
}

bool ColorFacetElement::create_window(HWND parent) {
    register_window_class();
    m_hwnd = CreateWindowExW(
        0,
        kElemClassName,
        L"ColorFacet",
        WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        0, 0, 400, 300,
        parent,
        nullptr,
        core_api::get_my_instance(),
        this);
    if (!m_hwnd) return false;

    m_dpi = static_cast<float>(GetDpiForWindow(m_hwnd));
    if (m_dpi < 96.0f) m_dpi = 96.0f;

    m_search_edit = CreateWindowExW(
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"",
        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | WS_TABSTOP,
        0, 0, 100, 22,
        m_hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSearchEdit)),
        core_api::get_my_instance(),
        nullptr);
    SendMessageW(m_search_edit, EM_SETCUEBANNER, TRUE,
        reinterpret_cast<LPARAM>(L"Filter library..."));
    SetWindowSubclass(m_search_edit, &ColorFacetElement::search_edit_subclass_proc, 1, reinterpret_cast<DWORD_PTR>(this));

    m_clear_btn = CreateWindowExW(
        0,
        L"BUTTON",
        L"\u00D7",
        WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
        0, 0, 22, 22,
        m_hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdClearBtn)),
        core_api::get_my_instance(),
        nullptr);

    m_dl_details_btn = CreateWindowExW(
        0,
        L"BUTTON",
        L"Details...",
        WS_CHILD | BS_PUSHBUTTON,
        0, 0, 64, 20,
        m_hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdDlDetailsBtn)),
        core_api::get_my_instance(),
        nullptr);

    m_dl_stop_btn = CreateWindowExW(
        0,
        L"BUTTON",
        L"Stop",
        WS_CHILD | BS_PUSHBUTTON,
        0, 0, 48, 20,
        m_hwnd,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdDlStopBtn)),
        core_api::get_my_instance(),
        nullptr);

    if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
        dl->register_progress_listener(m_hwnd);
    }
    update_theme();
    rebuild_panes();
    reload_library();
    layout_children();
    on_download_progress();
    return true;
}

void ColorFacetElement::set_configuration(ui_element_config::ptr data) {
    m_config = ElementConfig::deserialize(data);
    rebuild_panes();
    layout_children();
    cascade_from_pane(0, false);
}

ui_element_config::ptr ColorFacetElement::get_configuration() {
    return m_config.serialize(guid_colorfacet_elem);
}

void ColorFacetElement::notify(const GUID& p_what, t_size /*p_param1*/, const void* /*p_param2*/, t_size /*p_param2size*/) {
    if (p_what == ui_element_notify_colors_changed || p_what == ui_element_notify_font_changed) {
        update_theme();
        InvalidateRect(m_hwnd, nullptr, TRUE);
    }
}

bool ColorFacetElement::bump() {
    if (m_callback.is_valid() && m_callback->request_activation(this)) {
        if (m_search_edit && m_config.show_search_bar) {
            SetFocus(m_search_edit);
        } else if (!m_panes.empty()) {
            SetFocus(m_panes[0]->hwnd());
        }
        return true;
    }
    return false;
}

void ColorFacetElement::on_items_added(metadb_handle_list_cref) { schedule_library_refresh(); }
void ColorFacetElement::on_items_removed(metadb_handle_list_cref) { schedule_library_refresh(); }
void ColorFacetElement::on_items_modified_v2(metadb_handle_list_cref, metadb_io_callback_v2_data&) {
    if (!library_callback::is_modified_from_hook()) {
        schedule_library_refresh();
    }
}
void ColorFacetElement::on_library_initialized() { schedule_library_refresh(); }

void ColorFacetElement::schedule_library_refresh() {
    if (m_hwnd && IsWindow(m_hwnd)) {
        SetTimer(m_hwnd, kTimerLibraryRefresh, 250, nullptr);
    }
}

bool ColorFacetElement::focus_search_bar(bool activate_host) {
    if (!m_search_edit || !m_hwnd || !IsWindow(m_hwnd)) return false;
    if (activate_host && m_callback.is_valid()) {
        m_callback->request_activation(this);
    }
    if (!m_config.show_search_bar) {
        m_config.show_search_bar = true;
        layout_children();
    }
    SetFocus(m_search_edit);
    int len = GetWindowTextLengthW(m_search_edit);
    SendMessageW(m_search_edit, EM_SETSEL, len, len);
    return true;
}

bool ColorFacetElement::pretranslate_message(MSG* p_msg) {
    if (!m_hwnd || !p_msg) return false;
    if (!IsWindowVisible(m_hwnd) || !IsWindowEnabled(m_hwnd)) return false;

    if (p_msg->message == WM_KEYDOWN) {
        if (p_msg->wParam == VK_F3 &&
            (GetKeyState(VK_CONTROL) & 0x8000) == 0 &&
            (GetKeyState(VK_MENU) & 0x8000) == 0 &&
            (GetKeyState(VK_SHIFT) & 0x8000) == 0) {
            if (p_msg->hwnd == m_hwnd || IsChild(m_hwnd, p_msg->hwnd)) {
                focus_search_bar(false);
                return true;
            }
        }
        return false;
    }

    if (p_msg->message == WM_CHAR) {
        if (p_msg->hwnd != m_search_edit && (p_msg->hwnd == m_hwnd || IsChild(m_hwnd, p_msg->hwnd))) {
            wchar_t ch = static_cast<wchar_t>(p_msg->wParam);
            if (should_start_filter_on_char(ch)) {
                begin_filter_with_char(ch, p_msg->lParam);
                return true;
            }
        }
    }
    return false;
}

LRESULT CALLBACK ColorFacetElement::search_edit_subclass_proc(
    HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR uIdSubclass, DWORD_PTR dwRefData)
{
    auto* self = reinterpret_cast<ColorFacetElement*>(dwRefData);
    switch (msg) {
        case WM_GETDLGCODE: {
            LRESULT code = DefSubclassProc(hwnd, msg, wp, lp);
            if (lp) {
                const auto* m = reinterpret_cast<const MSG*>(lp);
                if (m->message == WM_KEYDOWN && (m->wParam == VK_ESCAPE || m->wParam == VK_RETURN || m->wParam == VK_DOWN)) {
                    code |= DLGC_WANTALLKEYS;
                }
            }
            return code;
        }
        case WM_KEYDOWN: {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (wp == VK_ESCAPE && self) {
                self->clear_search_filter(true);
                return 0;
            }
            if (wp == VK_DOWN && !ctrl && (GetKeyState(VK_MENU) & 0x8000) == 0 && self) {
                self->sync_search_filter_from_edit(false);
                self->focus_active_pane_for_nav();
                return 0;
            }
            if (wp == VK_RETURN && self) {
                self->sync_search_filter_from_edit(false);
                SearchSettings ss = get_search_settings();
                if (ss.enter_action == SearchEnterAction::PlayImmediately) {
                    if (!self->m_panes.empty() && self->m_filtered_tracks.get_count() > 0) {
                        self->on_pane_double_click(self->m_panes.size() - 1);
                        size_t target = std::min(self->m_active_pane, self->m_panes.size() - 1);
                        SetFocus(self->m_panes[target]->hwnd());
                    }
                } else {
                    if (!self->m_panes.empty()) {
                        size_t target = std::min(self->m_active_pane, self->m_panes.size() - 1);
                        SetFocus(self->m_panes[target]->hwnd());
                    }
                }
                return 0;
            }
            if (ctrl && wp == 'A') {
                SendMessageW(hwnd, EM_SETSEL, 0, -1);
                return 0;
            }
            break;
        }
        case WM_CHAR:
            if (wp == VK_ESCAPE || wp == VK_RETURN || wp == 1 /* Ctrl+A */) {
                return 0;
            }
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, &ColorFacetElement::search_edit_subclass_proc, uIdSubclass);
            break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void ColorFacetElement::clear_search_filter(bool refocus_pane) {
    bool had_text = !m_search_query.empty() || (m_search_edit && GetWindowTextLengthW(m_search_edit) > 0);
    if (had_text) {
        KillTimer(m_hwnd, kTimerSearch);
        if (m_search_edit) {
            m_suppress_search_change = true;
            SetWindowTextW(m_search_edit, L"");
            m_suppress_search_change = false;
        }
        m_search_query.clear();
        apply_search_filter(true);
    }
    if (refocus_pane && !m_panes.empty()) {
        size_t target = std::min(m_active_pane, m_panes.size() - 1);
        SetFocus(m_panes[target]->hwnd());
    }
}

void ColorFacetElement::focus_active_pane_for_nav() {
    if (m_panes.empty()) return;
    size_t target = std::min(m_active_pane, m_panes.size() - 1);
    SetFocus(m_panes[target]->hwnd());
    m_panes[target]->focus_first_item_if_unfocused();
}

bool ColorFacetElement::should_start_filter_on_char(wchar_t ch) const {
    if (!m_search_edit) return false;
    if (ch < 32 || ch == 127) return false;
    if (ch == L' ' && GetFocus() != m_search_edit) return false;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    if (ctrl && !alt) return false;
    return true;
}

void ColorFacetElement::begin_filter_with_char(wchar_t ch, LPARAM lparam) {
    if (!m_search_edit) return;
    bool already_focused = (GetFocus() == m_search_edit);
    if (!m_config.show_search_bar) {
        m_config.show_search_bar = true;
        layout_children();
    }
    if (!already_focused) {
        SetFocus(m_search_edit);
        SendMessageW(m_search_edit, EM_SETSEL, 0, -1);
    }
    SendMessageW(m_search_edit, WM_CHAR, static_cast<WPARAM>(ch), lparam ? lparam : 1);
}

void ColorFacetElement::sync_search_filter_from_edit(bool force) {
    KillTimer(m_hwnd, kTimerSearch);
    int len = m_search_edit ? GetWindowTextLengthW(m_search_edit) : 0;
    std::wstring wq(len, L'\0');
    if (len > 0) GetWindowTextW(m_search_edit, wq.data(), len + 1);
    std::string next_query = wide_to_utf8(wq);
    if (!force && next_query == m_search_query) return;
    m_search_query = std::move(next_query);
    apply_search_filter(true);
}

LRESULT CALLBACK ColorFacetElement::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    ColorFacetElement* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<ColorFacetElement*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->m_hwnd = hwnd;
    } else {
        self = reinterpret_cast<ColorFacetElement*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->handle_message(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT ColorFacetElement::handle_message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            layout_children();
            return 0;
        case WM_DPICHANGED_AFTERPARENT:
            m_dpi = static_cast<float>(GetDpiForWindow(m_hwnd));
            if (m_dpi < 96.0f) m_dpi = 96.0f;
            layout_children();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(m_hwnd, &ps);
            RECT rc;
            GetClientRect(m_hwnd, &rc);
            if (m_bg_brush) FillRect(hdc, &rc, m_bg_brush);

            // Draw splitter dividers
            COLORREF div_col = m_theme.is_dark ? RGB(60, 60, 60) : RGB(210, 210, 210);
            HBRUSH div_br = CreateSolidBrush(div_col);
            for (const auto& sr : m_splitter_rects) {
                RECT line = { (sr.left + sr.right) / 2, sr.top, (sr.left + sr.right) / 2 + 1, sr.bottom };
                FillRect(hdc, &line, div_br);
            }
            DeleteObject(div_br);

            // Draw subtle status text on the right side of search bar
            if (m_config.show_search_bar && !m_status_text.empty()) {
                int bar_h = static_cast<int>(28.0f * m_dpi / 96.0f);
                RECT src = { rc.right - static_cast<int>(170.0f * m_dpi / 96.0f), 0, rc.right - 8, bar_h };
                if (src.left > 160) {
                    SetBkMode(hdc, TRANSPARENT);
                    SetTextColor(hdc, m_theme.is_dark ? RGB(170, 170, 170) : RGB(100, 100, 100));
                    HFONT old_f = m_theme.font ? static_cast<HFONT>(SelectObject(hdc, m_theme.font)) : nullptr;
                    DrawTextW(hdc, m_status_text.c_str(), -1, &src, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    if (old_f) SelectObject(hdc, old_f);
                }
            }

            // Draw bottom artwork download progress status bar
            if (m_show_dl_bar) {
                float scale = m_dpi / 96.0f;
                int dl_h = static_cast<int>(26.0f * scale);
                RECT bar = { 0, rc.bottom - dl_h, rc.right, rc.bottom };
                COLORREF bar_bg = m_theme.is_dark ? RGB(38, 38, 38) : RGB(242, 242, 242);
                HBRUSH bbr = CreateSolidBrush(bar_bg);
                FillRect(hdc, &bar, bbr);
                DeleteObject(bbr);

                // Top border
                RECT top_line = { bar.left, bar.top, bar.right, bar.top + 1 };
                HBRUSH lbr = CreateSolidBrush(div_col);
                FillRect(hdc, &top_line, lbr);
                DeleteObject(lbr);

                // Progress fill strip
                int btns_w = static_cast<int>(126.0f * scale);
                int prog_area_w = std::max<int>(1, static_cast<int>(bar.right - bar.left) - btns_w);
                if (m_dl_progress.total > 0) {
                    double frac = std::clamp(
                        static_cast<double>(m_dl_progress.completed) / static_cast<double>(m_dl_progress.total),
                        0.0, 1.0);
                    int fill_w = static_cast<int>(std::round(prog_area_w * frac));
                    if (fill_w > 0) {
                        RECT frc = { bar.left, bar.top + 1, bar.left + fill_w, bar.bottom };
                        COLORREF sel = m_theme.selection;
                        COLORREF fill_col = RGB(
                            (GetRValue(bar_bg) * 3 + GetRValue(sel)) / 4,
                            (GetGValue(bar_bg) * 3 + GetGValue(sel)) / 4,
                            (GetBValue(bar_bg) * 3 + GetBValue(sel)) / 4);
                        HBRUSH fbr = CreateSolidBrush(fill_col);
                        FillRect(hdc, &frc, fbr);
                        DeleteObject(fbr);
                    }
                }

                // Status text
                std::wstring txt;
                if (m_dl_progress.active) {
                    wchar_t buf[160];
                    swprintf_s(buf, L"Downloading artwork: %zu / %zu (%zu saved) \u2014 ",
                        m_dl_progress.completed, m_dl_progress.total, m_dl_progress.saved);
                    txt = buf + utf8_to_wide(m_dl_current_item);
                } else if (m_dl_current_item == "Cancelled") {
                    wchar_t buf[160];
                    swprintf_s(buf, L"Artwork download cancelled (%zu / %zu, %zu saved)",
                        m_dl_progress.completed, m_dl_progress.total, m_dl_progress.saved);
                    txt = buf;
                } else {
                    wchar_t buf[160];
                    swprintf_s(buf, L"Artwork download finished: %zu found, %zu saved, %zu not found",
                        m_dl_progress.found, m_dl_progress.saved, m_dl_progress.failed);
                    txt = buf;
                }

                RECT trc = { bar.left + static_cast<int>(8.0f * scale), bar.top + 1,
                             std::max(bar.left + 8, bar.right - btns_w - static_cast<int>(6.0f * scale)), bar.bottom };
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, m_theme.text);
                HFONT old_f = m_theme.font ? static_cast<HFONT>(SelectObject(hdc, m_theme.font)) : nullptr;
                DrawTextW(hdc, txt.c_str(), -1, &trc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                if (old_f) SelectObject(hdc, old_f);
            }
            EndPaint(m_hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, m_theme.text);
            COLORREF edit_bg = m_theme.is_dark ? RGB(42, 42, 42) : m_theme.bg;
            SetBkColor(hdc, edit_bg);
            return reinterpret_cast<LRESULT>(m_edit_bg_brush ? m_edit_bg_brush : m_bg_brush);
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == kIdSearchEdit && code == EN_CHANGE) {
                if (m_suppress_search_change) return 0;
                MSG peek = {};
                if (PeekMessageW(&peek, m_search_edit, WM_CHAR, WM_CHAR, PM_NOREMOVE)) {
                    SetTimer(m_hwnd, kTimerSearch, 16, nullptr);
                } else {
                    sync_search_filter_from_edit(false);
                }
                return 0;
            }
            if (id == kIdClearBtn && code == BN_CLICKED) {
                clear_search_filter(false);
                if (m_search_edit) SetFocus(m_search_edit);
                return 0;
            }
            if (id == kIdDlStopBtn && code == BN_CLICKED) {
                if (m_dl_progress.active) {
                    if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                        dl->cancel_all();
                    }
                } else {
                    KillTimer(m_hwnd, kTimerHideDlBar);
                    m_show_dl_bar = false;
                    layout_children();
                }
                return 0;
            }
            if (id == kIdDlDetailsBtn && code == BN_CLICKED) {
                if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                    dl->show_downloader_window();
                }
                return 0;
            }
            break;
        }
        case WM_CHAR: {
            wchar_t ch = static_cast<wchar_t>(wp);
            if (should_start_filter_on_char(ch)) {
                begin_filter_with_char(ch, lp);
                return 0;
            }
            break;
        }
        case WM_APP_DOWNLOAD_PROGRESS:
            on_download_progress();
            return 0;
        case WM_TIMER: {
            if (wp == kTimerSearch) {
                sync_search_filter_from_edit(false);
                return 0;
            }
            if (wp == kTimerLibraryRefresh) {
                KillTimer(m_hwnd, kTimerLibraryRefresh);
                reload_library();
                return 0;
            }
            if (wp == kTimerHideDlBar) {
                KillTimer(m_hwnd, kTimerHideDlBar);
                if (!m_dl_progress.active) {
                    m_show_dl_bar = false;
                    layout_children();
                }
                return 0;
            }
            break;
        }
        case WM_SETCURSOR: {
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt;
                GetCursorPos(&pt);
                ScreenToClient(m_hwnd, &pt);
                if (hit_test_splitter(pt.x, pt.y) >= 0) {
                    SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
                    return TRUE;
                }
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp);
            int y = GET_Y_LPARAM(lp);
            int sp = hit_test_splitter(x, y);
            if (sp >= 0 && sp + 1 < static_cast<int>(m_config.panes.size())) {
                m_drag_splitter = sp;
                m_drag_start_x = x;
                m_drag_start_left_w = m_config.panes[sp].weight;
                m_drag_start_right_w = m_config.panes[sp + 1].weight;
                SetCapture(m_hwnd);
                return 0;
            }
            break;
        }
        case WM_MOUSEMOVE: {
            if (m_drag_splitter >= 0 && m_drag_splitter + 1 < static_cast<int>(m_config.panes.size())) {
                RECT rc;
                GetClientRect(m_hwnd, &rc);
                float total_px = static_cast<float>(std::max<LONG>(1, rc.right - rc.left));
                float total_weight = 0.0f;
                for (const auto& p : m_config.panes) total_weight += p.weight;
                float dx = static_cast<float>(GET_X_LPARAM(lp) - m_drag_start_x);
                float dw = (dx / total_px) * total_weight;

                float pair_sum = m_drag_start_left_w + m_drag_start_right_w;
                float min_w = std::min(0.15f * total_weight, pair_sum * 0.25f);
                float new_left = std::clamp(m_drag_start_left_w + dw, min_w, pair_sum - min_w);
                m_config.panes[m_drag_splitter].weight = new_left;
                m_config.panes[m_drag_splitter + 1].weight = pair_sum - new_left;
                layout_children();
                return 0;
            }
            break;
        }
        case WM_LBUTTONUP: {
            if (m_drag_splitter >= 0) {
                m_drag_splitter = -1;
                ReleaseCapture();
                return 0;
            }
            break;
        }
        case WM_DESTROY:
            if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                dl->unregister_progress_listener(m_hwnd);
            }
            KillTimer(m_hwnd, kTimerSearch);
            KillTimer(m_hwnd, kTimerLibraryRefresh);
            KillTimer(m_hwnd, kTimerHideDlBar);
            m_selection_holder.release();
            m_panes.clear();
            return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}

void ColorFacetElement::update_theme() {
    if (m_callback.is_valid()) {
        m_theme.bg = m_callback->query_std_color(ui_color_background);
        m_theme.text = m_callback->query_std_color(ui_color_text);
        m_theme.selection = m_callback->query_std_color(ui_color_selection);
        m_theme.highlight = m_callback->query_std_color(ui_color_highlight);
        m_theme.is_dark = m_callback->is_dark_mode();
        m_theme.font = static_cast<HFONT>(m_callback->query_font_ex(ui_font_lists));
        if (!m_theme.font) {
            m_theme.font = static_cast<HFONT>(m_callback->query_font_ex(ui_font_default));
        }
    }

    if (m_bg_brush) DeleteObject(m_bg_brush);
    if (m_edit_bg_brush) DeleteObject(m_edit_bg_brush);
    m_bg_brush = CreateSolidBrush(m_theme.bg);
    m_edit_bg_brush = CreateSolidBrush(m_theme.is_dark ? RGB(42, 42, 42) : m_theme.bg);

    if (m_search_edit) {
        if (m_theme.font) SendMessageW(m_search_edit, WM_SETFONT, reinterpret_cast<WPARAM>(m_theme.font), TRUE);
        SetWindowTheme(m_search_edit, m_theme.is_dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
        InvalidateRect(m_search_edit, nullptr, TRUE);
    }
    if (m_clear_btn) {
        if (m_theme.font) SendMessageW(m_clear_btn, WM_SETFONT, reinterpret_cast<WPARAM>(m_theme.font), TRUE);
        SetWindowTheme(m_clear_btn, m_theme.is_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
        InvalidateRect(m_clear_btn, nullptr, TRUE);
    }
    for (HWND b : { m_dl_stop_btn, m_dl_details_btn }) {
        if (b) {
            if (m_theme.font) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(m_theme.font), TRUE);
            SetWindowTheme(b, m_theme.is_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
            InvalidateRect(b, nullptr, TRUE);
        }
    }

    for (auto& pane : m_panes) {
        pane->set_theme(m_theme);
    }
}

void ColorFacetElement::rebuild_panes() {
    m_panes.clear();
    if (m_config.panes.empty()) {
        m_config = ElementConfig::make_default();
    }

    for (size_t i = 0; i < m_config.panes.size(); ++i) {
        PaneCallbacks cbs;
        cbs.on_selection_changed   = [this](size_t idx, bool suppress_playlist_send) { on_pane_selection_changed(idx, suppress_playlist_send); };
        cbs.on_double_click        = [this](size_t idx) { on_pane_double_click(idx); };
        cbs.on_middle_click        = [this](size_t idx) { on_pane_middle_click(idx); };
        cbs.on_item_context_menu   = [this](size_t idx, POINT pt) { on_pane_item_context_menu(idx, pt); };
        cbs.on_header_context_menu = [this](size_t idx, POINT pt) { on_pane_header_context_menu(idx, pt); };
        cbs.on_config_changed      = [this](size_t idx) { on_pane_config_changed(idx); };
        cbs.on_focus               = [this](size_t idx) { on_pane_focus(idx); };
        cbs.on_clear_search        = [this]() { clear_search_filter(false); };
        cbs.on_type_to_filter      = [this](wchar_t ch, LPARAM lp) { begin_filter_with_char(ch, lp); };

        auto pane = std::make_unique<PaneView>(i, &m_config.panes[i], std::move(cbs));
        pane->create(m_hwnd);
        pane->set_theme(m_theme);
        m_panes.push_back(std::move(pane));
    }
}

void ColorFacetElement::layout_children() {
    if (!m_hwnd) return;
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    float scale = m_dpi / 96.0f;

    int top_y = 0;
    if (m_config.show_search_bar) {
        int bar_h = static_cast<int>(28.0f * scale);
        int pad = static_cast<int>(3.0f * scale);
        int btn_w = static_cast<int>(22.0f * scale);
        int status_w = (w > static_cast<int>(340.0f * scale)) ? static_cast<int>(175.0f * scale) : 0;
        int edit_w = std::max(40, w - pad * 3 - btn_w - status_w);

        if (m_search_edit) {
            ShowWindow(m_search_edit, SW_SHOW);
            MoveWindow(m_search_edit, pad, pad, edit_w, bar_h - pad * 2, TRUE);
        }
        if (m_clear_btn) {
            ShowWindow(m_clear_btn, SW_SHOW);
            MoveWindow(m_clear_btn, pad + edit_w + pad, pad, btn_w, bar_h - pad * 2, TRUE);
        }
        top_y = bar_h;
    } else {
        if (m_search_edit) ShowWindow(m_search_edit, SW_HIDE);
        if (m_clear_btn) ShowWindow(m_clear_btn, SW_HIDE);
    }

    int bottom_h = 0;
    if (m_show_dl_bar) {
        bottom_h = static_cast<int>(26.0f * scale);
        int pad = static_cast<int>(3.0f * scale);
        int stop_w = static_cast<int>(48.0f * scale);
        int det_w = static_cast<int>(66.0f * scale);
        int by = h - bottom_h + pad;
        int bh = std::max(14, bottom_h - pad * 2);
        if (m_dl_stop_btn) {
            ShowWindow(m_dl_stop_btn, SW_SHOW);
            MoveWindow(m_dl_stop_btn, w - pad - stop_w, by, stop_w, bh, TRUE);
        }
        if (m_dl_details_btn) {
            ShowWindow(m_dl_details_btn, SW_SHOW);
            MoveWindow(m_dl_details_btn, w - pad * 2 - stop_w - det_w, by, det_w, bh, TRUE);
        }
    } else {
        if (m_dl_stop_btn) ShowWindow(m_dl_stop_btn, SW_HIDE);
        if (m_dl_details_btn) ShowWindow(m_dl_details_btn, SW_HIDE);
    }

    int pane_h = std::max(1, h - top_y - bottom_h);
    size_t count = m_panes.size();
    m_splitter_rects.clear();
    if (count == 0) return;

    int sp_w = std::max(4, static_cast<int>(5.0f * scale));
    int total_sp = static_cast<int>(count - 1) * sp_w;
    int avail_w = std::max(1, w - total_sp);

    float total_weight = 0.0f;
    for (const auto& pc : m_config.panes) total_weight += pc.weight;
    if (total_weight <= 0.0f) total_weight = static_cast<float>(count);

    int x = 0;
    for (size_t i = 0; i < count; ++i) {
        int pw = (i + 1 == count)
            ? std::max(1, w - x)
            : std::max(1, static_cast<int>(std::round(avail_w * (m_config.panes[i].weight / total_weight))));
        MoveWindow(m_panes[i]->hwnd(), x, top_y, pw, pane_h, TRUE);
        x += pw;
        if (i + 1 < count) {
            m_splitter_rects.push_back(RECT{ x, top_y, x + sp_w, top_y + pane_h });
            x += sp_w;
        }
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

int ColorFacetElement::hit_test_splitter(int x_px, int y_px) const {
    POINT pt = { x_px, y_px };
    for (size_t i = 0; i < m_splitter_rects.size(); ++i) {
        if (PtInRect(&m_splitter_rects[i], pt)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void ColorFacetElement::reload_library() {
    m_all_library_tracks.remove_all();
    try {
        library_manager::get()->get_all_items(m_all_library_tracks);
        if (m_all_library_tracks.get_count() > 1) {
            titleformat_object::ptr sort_tf;
            titleformat_compiler::get()->compile_safe(
                sort_tf,
                "%album artist% | %date% | %album% | $num(%discnumber%,4) | $num(%tracknumber%,5) | %title% | %path_sort%");
            if (sort_tf.is_valid()) {
                metadb_handle_list_helper::sort_by_format_v2(
                    m_all_library_tracks, sort_tf, nullptr, 1, fb2k::noAbort);
            }
        }
    } catch (...) {}
    apply_search_filter(true);
}

void ColorFacetElement::apply_search_filter(bool preserve_selection) {
    filter_tracks_by_query(m_all_library_tracks, m_search_query, m_filtered_tracks);
    cascade_from_pane(0, preserve_selection);
}

void ColorFacetElement::cascade_from_pane(size_t start_pane, bool preserve_selection) {
    if (m_panes.empty()) return;

    metadb_handle_list current = m_filtered_tracks;
    for (size_t i = 0; i < start_pane && i < m_panes.size(); ++i) {
        if (m_panes[i]->has_explicit_selection()) {
            metadb_handle_list next;
            m_panes[i]->get_selected_tracks(next);
            current = std::move(next);
        }
    }

    for (size_t i = start_pane; i < m_panes.size(); ++i) {
        auto groups = build_pane_groups(current, m_config.panes[i]);
        m_panes[i]->set_groups(std::move(groups), preserve_selection);
        if (m_panes[i]->has_explicit_selection()) {
            metadb_handle_list next;
            m_panes[i]->get_selected_tracks(next);
            current = std::move(next);
        }
    }

    // Update status label
    double dur = 0.0;
    for (size_t i = 0; i < current.get_count(); ++i) {
        double l = current[i]->get_length();
        if (l > 0.0) dur += l;
    }
    wchar_t buf[96];
    swprintf_s(buf, L"%zu tracks (%s)", current.get_count(), format_duration(dur).c_str());
    m_status_text = buf;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void ColorFacetElement::on_download_progress() {
    auto dl = artwork_downloader_api::tryGet();
    if (!dl.is_valid()) return;
    size_t prev_found = m_dl_progress.found;
    pfc::string8 cur_item;
    dl->get_progress(m_dl_progress, cur_item);
    m_dl_current_item = cur_item.c_str();
    bool was_shown = m_show_dl_bar;

    if (m_dl_progress.found != prev_found) {
        for (auto& pane : m_panes) {
            pane->invalidate();
        }
    }

    if (m_dl_progress.active) {
        KillTimer(m_hwnd, kTimerHideDlBar);
        m_show_dl_bar = true;
        if (m_dl_stop_btn) SetWindowTextW(m_dl_stop_btn, L"Stop");
    } else if (m_dl_progress.total > 0 && was_shown) {
        if (m_dl_stop_btn) SetWindowTextW(m_dl_stop_btn, L"\u00D7");
        SetTimer(m_hwnd, kTimerHideDlBar, 5000, nullptr);
    }

    if (m_show_dl_bar != was_shown) {
        layout_children();
    } else if (m_show_dl_bar && m_hwnd) {
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        int dl_h = static_cast<int>(26.0f * m_dpi / 96.0f);
        RECT bar = { 0, rc.bottom - dl_h, rc.right, rc.bottom };
        InvalidateRect(m_hwnd, &bar, FALSE);
    }
}

void ColorFacetElement::on_pane_selection_changed(size_t pane_idx, bool suppress_playlist_send) {
    m_active_pane = pane_idx;
    if (pane_idx + 1 < m_panes.size()) {
        cascade_from_pane(pane_idx + 1, false);
    }

    metadb_handle_list selected;
    m_panes[pane_idx]->get_selected_tracks(selected);

    // Update status text
    double dur = 0.0;
    for (size_t i = 0; i < selected.get_count(); ++i) {
        double l = selected[i]->get_length();
        if (l > 0.0) dur += l;
    }
    wchar_t buf[96];
    swprintf_s(buf, L"%zu tracks (%s)", selected.get_count(), format_duration(dur).c_str());
    m_status_text = buf;
    InvalidateRect(m_hwnd, nullptr, FALSE);

    if (!suppress_playlist_send) {
        update_ui_selection(selected);

        GeneralSettings gs = get_general_settings();
        if (gs.send_selection_to_playlist && m_config.selection_action == SelectionAction::SendToLibraryPlaylist) {
            const char* sel_pl = gs.selection_playlist_name.empty() ? "ColorFacet Selection" : gs.selection_playlist_name.c_str();
            HWND prev_focus = GetFocus();
            send_tracks_to_playlist(selected, sel_pl, true, true, false);
            if (prev_focus && IsWindow(prev_focus) && GetFocus() != prev_focus) {
                SetFocus(prev_focus);
            }
        }
    }
}

void ColorFacetElement::on_pane_double_click(size_t pane_idx) {
    metadb_handle_list selected;
    m_panes[pane_idx]->get_selected_tracks(selected);
    if (selected.get_count() == 0) return;

    GeneralSettings gs = get_general_settings();
    DoubleClickAction act = gs.double_click_action;
    bool play = gs.start_playback_on_send;
    const char* sel_pl = gs.selection_playlist_name.empty() ? "ColorFacet Selection" : gs.selection_playlist_name.c_str();
    const char* queue_pl = gs.queue_playlist_name.empty() ? "ColorFacet Playback" : gs.queue_playlist_name.c_str();

    switch (act) {
        case DoubleClickAction::SendAndPlay:
            send_tracks_to_playlist(selected, queue_pl, true, true, play);
            break;
        case DoubleClickAction::AddToLibraryQueue:
            send_tracks_to_playlist(selected, queue_pl, false, false, false);
            break;
        case DoubleClickAction::SendToLibrarySelection:
            send_tracks_to_playlist(selected, sel_pl, true, true, play);
            break;
        case DoubleClickAction::SendToCurrentPlaylist:
            send_tracks_to_active_playlist(selected, true, play);
            break;
        case DoubleClickAction::AddToCurrentPlaylist:
            send_tracks_to_active_playlist(selected, false, false);
            break;
        case DoubleClickAction::SendToNewPlaylistAndPlay: {
            std::string pl_name = m_config.panes[pane_idx].title;
            const auto& groups = m_panes[pane_idx]->groups();
            const auto& sel = m_panes[pane_idx]->selection();
            for (size_t i = 0; i < groups.size() && i < sel.size(); ++i) {
                if (sel[i] && !groups[i].is_all_row) {
                    pl_name = wide_to_utf8(groups[i].name);
                    break;
                }
            }
            auto pm = playlist_manager::get();
            t_size idx = pm->create_playlist_autoname(pm->get_playlist_count());
            if (!pl_name.empty()) {
                pm->playlist_rename(idx, pl_name.c_str(), pl_name.size());
            }
            pm->playlist_add_items(idx, selected, pfc::bit_array_false());
            pm->set_active_playlist(idx);
            if (play) pm->playlist_execute_default_action(idx, 0);
            break;
        }
    }
}

void ColorFacetElement::on_pane_middle_click(size_t pane_idx) {
    metadb_handle_list selected;
    m_panes[pane_idx]->get_selected_tracks(selected);
    if (selected.get_count() == 0) return;
    GeneralSettings gs = get_general_settings();
    const char* queue_pl = gs.queue_playlist_name.empty() ? "ColorFacet Playback" : gs.queue_playlist_name.c_str();
    switch (gs.middle_click_action) {
        case MiddleClickAction::AddToQueue:
            add_tracks_to_queue(selected);
            break;
        case MiddleClickAction::AddToCurrentPlaylist:
            send_tracks_to_active_playlist(selected, false, false);
            break;
        case MiddleClickAction::SendToCurrentPlaylist:
            send_tracks_to_active_playlist(selected, true, gs.start_playback_on_send);
            break;
        case MiddleClickAction::AddToLibraryQueue:
            send_tracks_to_playlist(selected, queue_pl, false, false, false);
            break;
        case MiddleClickAction::SendToLibraryQueue:
            send_tracks_to_playlist(selected, queue_pl, true, true, gs.start_playback_on_send);
            break;
        case MiddleClickAction::None:
            break;
    }
}

void ColorFacetElement::on_pane_focus(size_t pane_idx) {
    m_active_pane = pane_idx;
    if (!m_selection_holder.is_valid()) {
        m_selection_holder = ui_selection_manager::get()->acquire();
    }
    metadb_handle_list selected;
    m_panes[pane_idx]->get_selected_tracks(selected);
    update_ui_selection(selected);
}

void ColorFacetElement::on_pane_config_changed(size_t pane_idx) {
    cascade_from_pane(pane_idx, true);
}

void ColorFacetElement::update_ui_selection(const metadb_handle_list& tracks) {
    if (!m_selection_holder.is_valid()) {
        m_selection_holder = ui_selection_manager::get()->acquire();
    }
    if (m_selection_holder.is_valid()) {
        m_selection_holder->set_selection_ex(tracks, contextmenu_item::caller_media_library_viewer);
    }
}

void ColorFacetElement::send_tracks_to_playlist(
    const metadb_handle_list& tracks, const char* playlist_name, bool replace, bool activate, bool play)
{
    if (!playlist_name || !*playlist_name) return;
    auto pm = playlist_manager::get();
    t_size idx = pm->find_or_create_playlist_unlocked(playlist_name, strlen(playlist_name));
    if (idx == ~t_size(0)) return;
    if (replace) {
        pm->playlist_clear(idx);
    }
    t_size first_new = pm->playlist_get_item_count(idx);
    if (tracks.get_count() > 0) {
        pm->playlist_add_items(idx, tracks, pfc::bit_array_false());
    }
    if (activate) {
        pm->set_active_playlist(idx);
    }
    if (play && tracks.get_count() > 0) {
        pm->playlist_execute_default_action(idx, replace ? 0 : first_new);
    }
}

void ColorFacetElement::send_tracks_to_active_playlist(const metadb_handle_list& tracks, bool replace, bool play) {
    auto pm = playlist_manager::get();
    t_size idx = pm->get_active_playlist();
    if (idx == ~t_size(0)) {
        idx = pm->create_playlist_autoname(pm->get_playlist_count());
        pm->set_active_playlist(idx);
    }
    if (replace) {
        pm->playlist_clear(idx);
    }
    t_size first_new = pm->playlist_get_item_count(idx);
    if (tracks.get_count() > 0) {
        pm->playlist_add_items(idx, tracks, pfc::bit_array_false());
        if (play) {
            pm->playlist_execute_default_action(idx, replace ? 0 : first_new);
        }
    }
}

void ColorFacetElement::add_tracks_to_queue(const metadb_handle_list& tracks) {
    auto pm = playlist_manager::get();
    for (size_t i = 0; i < tracks.get_count(); ++i) {
        pm->queue_add_item(tracks[i]);
    }
}

void ColorFacetElement::on_pane_item_context_menu(size_t pane_idx, POINT screen_pt) {
    metadb_handle_list selected;
    m_panes[pane_idx]->get_selected_tracks(selected);
    if (selected.get_count() == 0) return;

    enum {
        kCmdPlay = 1,
        kCmdAddLibraryQueue,
        kCmdSendCurrent,
        kCmdAddCurrent,
        kCmdSendNew,
        kCmdQueue,
        kCmdDownloadArt,
        kCmdCtxBase = 100,
        kCmdCtxMax = 10000
    };

    GeneralSettings gs = get_general_settings();
    const char* queue_pl = gs.queue_playlist_name.empty() ? "ColorFacet Playback" : gs.queue_playlist_name.c_str();
    std::wstring wqueue = utf8_to_wide(queue_pl);
    std::wstring play_label = L"Play (Send to \"" + wqueue + L"\")";
    std::wstring add_queue_label = L"Add to \"" + wqueue + L"\"";

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdPlay, play_label.c_str());
    AppendMenuW(menu, MF_STRING, kCmdAddLibraryQueue, add_queue_label.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSendCurrent, L"Send to Current Playlist");
    AppendMenuW(menu, MF_STRING, kCmdAddCurrent, L"Add to Current Playlist");
    AppendMenuW(menu, MF_STRING, kCmdSendNew, L"Send to New Playlist");
    AppendMenuW(menu, MF_STRING, kCmdQueue, L"Add to Playback Queue");
    if (artwork_downloader_api::tryGet().is_valid()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdDownloadArt, L"Download Missing Artwork");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    auto cm = contextmenu_manager::g_create();
    cm->init_context(selected, contextmenu_manager::flag_show_shortcuts);
    if (cm->get_root()) {
        cm->win32_build_menu(menu, kCmdCtxBase, kCmdCtxMax);
    }

    int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_pt.x, screen_pt.y, m_hwnd, nullptr);
    DestroyMenu(menu);

    if (cmd == kCmdPlay) {
        send_tracks_to_playlist(selected, queue_pl, true, true, true);
    } else if (cmd == kCmdAddLibraryQueue) {
        send_tracks_to_playlist(selected, queue_pl, false, false, false);
    } else if (cmd == kCmdSendCurrent) {
        send_tracks_to_active_playlist(selected, true, false);
    } else if (cmd == kCmdAddCurrent) {
        send_tracks_to_active_playlist(selected, false, false);
    } else if (cmd == kCmdSendNew) {
        auto pm = playlist_manager::get();
        t_size idx = pm->create_playlist_autoname(pm->get_playlist_count());
        const auto& groups = m_panes[pane_idx]->groups();
        const auto& sel = m_panes[pane_idx]->selection();
        for (size_t i = 0; i < groups.size() && i < sel.size(); ++i) {
            if (sel[i] && !groups[i].is_all_row) {
                std::string n = wide_to_utf8(groups[i].name);
                if (!n.empty()) pm->playlist_rename(idx, n.c_str(), n.size());
                break;
            }
        }
        pm->playlist_add_items(idx, selected, pfc::bit_array_false());
        pm->set_active_playlist(idx);
    } else if (cmd == kCmdQueue) {
        add_tracks_to_queue(selected);
    } else if (cmd == kCmdDownloadArt) {
        if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
            const auto& groups = m_panes[pane_idx]->groups();
            const auto& sel = m_panes[pane_idx]->selection();
            ArtType at = m_config.panes[pane_idx].art_type;
            if (at != ArtType::FrontCover && at != ArtType::Artist) at = ArtType::FrontCover;
            for (size_t i = 0; i < groups.size() && i < sel.size(); ++i) {
                if (!sel[i] || groups[i].is_all_row || groups[i].tracks.get_count() == 0) continue;
                ArtworkDownloadItem dreq;
                dreq.art_key = groups[i].art_key.c_str();
                dreq.track = groups[i].tracks[0];
                dreq.art_type = at;
                dreq.manual = true;
                dreq.notify_hwnd = m_panes[pane_idx]->hwnd();
                dl->enqueue_download(dreq);
            }
        }
    } else if (cmd >= kCmdCtxBase && cmd < kCmdCtxMax) {
        cm->execute_by_id(static_cast<unsigned>(cmd - kCmdCtxBase));
    }
}

void ColorFacetElement::on_pane_header_context_menu(size_t pane_idx, POINT screen_pt) {
    if (pane_idx >= m_config.panes.size()) return;
    PaneConfig& pc = m_config.panes[pane_idx];
    GeneralSettings gs = get_general_settings();
    const auto& presets = gs.columns;
    const auto& group_presets = get_group_presets();

    enum {
        kPresetBase = 100,
        kGroupPresetBase = 150,
        kCustomPattern = 200,
        kGroupNone = 201,
        kGroupCustom = 202,
        kGroupStyleSections = 203,
        kGroupStyleStacks = 204,
        kGroupSortDesc = 205,
        kGroupExpandAll = 206,
        kGroupCollapseAll = 207,
        kViewText = 210,
        kViewArtBottom,
        kViewArtRight,
        kViewArtNone,
        kArtFront = 220,
        kArtArtist,
        kArtBack,
        kArtDisc,
        kArtIcon,
        kThumb64 = 230,
        kThumb96,
        kThumb128,
        kThumb160,
        kThumb200,
        kThumb256,
        kFitCols2,
        kFitCols3,
        kFitCols4,
        kFitCols5,
        kSortName = 240,
        kSortTracks,
        kSortDuration,
        kSortYear,
        kSortPath,
        kSortDesc,
        kToggleAllRow = 250,
        kToggleStats,
        kAddPaneRight,
        kRemovePane,
        kToggleSearchBar,
        kSelSendPlaylist = 260,
        kSelNone,
        kDblSendPlay = 270,
        kDblAddLibQueue,
        kDblSendLibSel,
        kDblSendCurrent,
        kDblAddCurrent,
        kDblSendNewPlay,
        kDownloadPaneArt = 280,
        kOpenDownloaderWnd,
        kOpenPreferences,
    };

    HMENU menu = CreatePopupMenu();

    // Column / Pattern submenu
    HMENU col_menu = CreatePopupMenu();
    for (size_t i = 0; i < presets.size(); ++i) {
        UINT flags = MF_STRING | (pc.pattern == presets[i].pattern ? MF_CHECKED : 0);
        AppendMenuW(col_menu, flags, kPresetBase + i, utf8_to_wide(presets[i].name).c_str());
    }
    AppendMenuW(col_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(col_menu, MF_STRING, kCustomPattern, L"Custom Pattern...");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(col_menu), L"Column");

    // Display Mode submenu
    HMENU disp_menu = CreatePopupMenu();
    AppendMenuW(disp_menu, MF_STRING | (pc.view_mode == ViewMode::Text ? MF_CHECKED : 0), kViewText, L"Text (List)");
    AppendMenuW(disp_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(disp_menu, MF_STRING | (pc.view_mode == ViewMode::ArtBottomLabels ? MF_CHECKED : 0), kViewArtBottom, L"Album Art (Bottom Labels)");
    AppendMenuW(disp_menu, MF_STRING | (pc.view_mode == ViewMode::ArtRightLabels ? MF_CHECKED : 0), kViewArtRight, L"Album Art (Right Labels)");
    AppendMenuW(disp_menu, MF_STRING | (pc.view_mode == ViewMode::ArtNoLabels ? MF_CHECKED : 0), kViewArtNone, L"Album Art (No Labels)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(disp_menu), L"Display");

    // Album Art Type submenu
    HMENU art_menu = CreatePopupMenu();
    AppendMenuW(art_menu, MF_STRING | (pc.art_type == ArtType::FrontCover ? MF_CHECKED : 0), kArtFront, L"Front Cover");
    AppendMenuW(art_menu, MF_STRING | (pc.art_type == ArtType::Artist ? MF_CHECKED : 0), kArtArtist, L"Artist");
    AppendMenuW(art_menu, MF_STRING | (pc.art_type == ArtType::BackCover ? MF_CHECKED : 0), kArtBack, L"Back Cover");
    AppendMenuW(art_menu, MF_STRING | (pc.art_type == ArtType::Disc ? MF_CHECKED : 0), kArtDisc, L"Disc");
    AppendMenuW(art_menu, MF_STRING | (pc.art_type == ArtType::Icon ? MF_CHECKED : 0), kArtIcon, L"Icon");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(art_menu), L"Album Art Source");

    // Thumbnail Size submenu
    HMENU sz_menu = CreatePopupMenu();
    AppendMenuW(sz_menu, MF_STRING | (pc.fixed_columns == 2 ? MF_CHECKED : 0), kFitCols2, L"Auto-fit 2 per Row");
    AppendMenuW(sz_menu, MF_STRING | (pc.fixed_columns == 3 ? MF_CHECKED : 0), kFitCols3, L"Auto-fit 3 per Row");
    AppendMenuW(sz_menu, MF_STRING | (pc.fixed_columns == 4 ? MF_CHECKED : 0), kFitCols4, L"Auto-fit 4 per Row");
    AppendMenuW(sz_menu, MF_STRING | (pc.fixed_columns == 5 ? MF_CHECKED : 0), kFitCols5, L"Auto-fit 5 per Row");
    AppendMenuW(sz_menu, MF_SEPARATOR, 0, nullptr);
    const bool is_px = (pc.fixed_columns == 0);
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size <= 72 ? MF_CHECKED : 0), kThumb64, L"Small (64 px)");
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size > 72 && pc.thumb_size <= 112 ? MF_CHECKED : 0), kThumb96, L"Medium (96 px)");
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size > 112 && pc.thumb_size <= 144 ? MF_CHECKED : 0), kThumb128, L"Standard (128 px)");
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size > 144 && pc.thumb_size <= 180 ? MF_CHECKED : 0), kThumb160, L"Large (160 px)");
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size > 180 && pc.thumb_size <= 228 ? MF_CHECKED : 0), kThumb200, L"Extra Large (200 px)");
    AppendMenuW(sz_menu, MF_STRING | (is_px && pc.thumb_size > 228 ? MF_CHECKED : 0), kThumb256, L"Huge (256 px)");
    AppendMenuW(sz_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sz_menu, MF_STRING | MF_GRAYED, 0, L"Tip: Ctrl + Mouse Wheel to zoom");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sz_menu), L"Thumbnail Size");

    // Sort submenu
    HMENU sort_menu = CreatePopupMenu();
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_by == SortBy::Name ? MF_CHECKED : 0), kSortName, L"Name");
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_by == SortBy::TrackCount ? MF_CHECKED : 0), kSortTracks, L"Track Count");
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_by == SortBy::Duration ? MF_CHECKED : 0), kSortDuration, L"Duration");
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_by == SortBy::Year ? MF_CHECKED : 0), kSortYear, L"Year");
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_by == SortBy::Path ? MF_CHECKED : 0), kSortPath, L"Path");
    AppendMenuW(sort_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sort_menu, MF_STRING | (pc.sort_descending ? MF_CHECKED : 0), kSortDesc, L"Descending");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sort_menu), L"Sort By");

    // Group By submenu
    const bool grp_active = (pc.group_style != GroupStyle::None && !pc.group_pattern.empty());
    HMENU grp_menu = CreatePopupMenu();
    AppendMenuW(grp_menu, MF_STRING | (!grp_active ? MF_CHECKED : 0), kGroupNone, L"None");
    AppendMenuW(grp_menu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < group_presets.size(); ++i) {
        UINT flags = MF_STRING | (grp_active && pc.group_pattern == group_presets[i].pattern ? MF_CHECKED : 0);
        AppendMenuW(grp_menu, flags, kGroupPresetBase + i, utf8_to_wide(group_presets[i].name).c_str());
    }
    AppendMenuW(grp_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(grp_menu, MF_STRING, kGroupCustom, L"Custom Group Pattern...");
    AppendMenuW(grp_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(grp_menu, MF_STRING | (grp_active ? 0 : MF_GRAYED) | (grp_active && pc.group_style == GroupStyle::Sections ? MF_CHECKED : 0),
        kGroupStyleSections, L"Style: Sections (Headers)");
    AppendMenuW(grp_menu, MF_STRING | (grp_active ? 0 : MF_GRAYED) | (grp_active && pc.group_style == GroupStyle::Stacks ? MF_CHECKED : 0),
        kGroupStyleStacks, L"Style: Cover Stacks (Unfold)");
    AppendMenuW(grp_menu, MF_STRING | (grp_active ? 0 : MF_GRAYED) | (pc.group_sort_descending ? MF_CHECKED : 0),
        kGroupSortDesc, L"Sort Groups Descending");
    AppendMenuW(grp_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(grp_menu, MF_STRING | (grp_active ? 0 : MF_GRAYED), kGroupExpandAll, L"Expand All");
    AppendMenuW(grp_menu, MF_STRING | (grp_active ? 0 : MF_GRAYED), kGroupCollapseAll, L"Collapse All");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(grp_menu), L"Group By");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (pc.show_all_item ? MF_CHECKED : 0), kToggleAllRow, L"Show \"All\" Summary Item");
    AppendMenuW(menu, MF_STRING | (pc.show_stats_column ? MF_CHECKED : 0), kToggleStats, L"Show Track Count / Duration");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (m_config.panes.size() >= 8 ? MF_GRAYED : 0), kAddPaneRight, L"Add Pane to Right");
    AppendMenuW(menu, MF_STRING | (m_config.panes.size() <= 1 ? MF_GRAYED : 0), kRemovePane, L"Remove This Pane");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (m_config.show_search_bar ? MF_CHECKED : 0), kToggleSearchBar, L"Show Filter Bar");

    std::wstring wsel_pl = utf8_to_wide(gs.selection_playlist_name.empty() ? "ColorFacet Selection" : gs.selection_playlist_name);
    std::wstring wqueue_pl = utf8_to_wide(gs.queue_playlist_name.empty() ? "ColorFacet Playback" : gs.queue_playlist_name);

    HMENU sel_menu = CreatePopupMenu();
    std::wstring sel_pl_label = L"Send to \"" + wsel_pl + L"\" Playlist";
    AppendMenuW(sel_menu, MF_STRING | (m_config.selection_action == SelectionAction::SendToLibraryPlaylist ? MF_CHECKED : 0),
        kSelSendPlaylist, sel_pl_label.c_str());
    AppendMenuW(sel_menu, MF_STRING | (m_config.selection_action == SelectionAction::None ? MF_CHECKED : 0),
        kSelNone, L"None (Selection Only)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sel_menu), L"Selection Action");

    HMENU dbl_menu = CreatePopupMenu();
    std::wstring dbl_send_queue_label = L"Send to \"" + wqueue_pl + L"\" && Play";
    std::wstring dbl_add_queue_label = L"Add to \"" + wqueue_pl + L"\"";
    std::wstring dbl_send_sel_label = L"Send to \"" + wsel_pl + L"\" && Play";
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::SendAndPlay ? MF_CHECKED : 0),
        kDblSendPlay, dbl_send_queue_label.c_str());
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::AddToLibraryQueue ? MF_CHECKED : 0),
        kDblAddLibQueue, dbl_add_queue_label.c_str());
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::SendToLibrarySelection ? MF_CHECKED : 0),
        kDblSendLibSel, dbl_send_sel_label.c_str());
    AppendMenuW(dbl_menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::SendToCurrentPlaylist ? MF_CHECKED : 0),
        kDblSendCurrent, L"Send to Current Playlist && Play");
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::AddToCurrentPlaylist ? MF_CHECKED : 0),
        kDblAddCurrent, L"Add to Current Playlist");
    AppendMenuW(dbl_menu, MF_STRING | (gs.double_click_action == DoubleClickAction::SendToNewPlaylistAndPlay ? MF_CHECKED : 0),
        kDblSendNewPlay, L"Send to New Playlist && Play");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(dbl_menu), L"Double-Click Action");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (artwork_downloader_api::tryGet().is_valid()) {
        AppendMenuW(menu, MF_STRING, kDownloadPaneArt, L"Download Missing Artwork for This Pane");
        AppendMenuW(menu, MF_STRING, kOpenDownloaderWnd, L"Artwork Downloader Window...");
    }
    AppendMenuW(menu, MF_STRING, kOpenPreferences, L"ColorFacet Preferences...");

    int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screen_pt.x, screen_pt.y, m_hwnd, nullptr);
    DestroyMenu(menu);

    if (cmd == 0) return;

    if (cmd >= kPresetBase && cmd < kPresetBase + static_cast<int>(presets.size())) {
        const auto& pr = presets[cmd - kPresetBase];
        pc.title = pr.name;
        pc.pattern = pr.pattern;
        pc.subtitle_pattern = pr.subtitle_pattern;
        pc.art_type = pr.default_art;
        cascade_from_pane(pane_idx, false);
        return;
    }

    if (cmd >= kGroupPresetBase && cmd < kGroupPresetBase + static_cast<int>(group_presets.size())) {
        const auto& gp = group_presets[cmd - kGroupPresetBase];
        pc.group_pattern = gp.pattern;
        if (pc.group_style == GroupStyle::None) {
            pc.group_style = gp.default_style;
        }
        cascade_from_pane(pane_idx, true);
        return;
    }

    switch (cmd) {
        case kCustomPattern:
            if (show_custom_pattern_dialog(pc)) {
                cascade_from_pane(pane_idx, false);
            }
            break;
        case kGroupNone:
            pc.group_style = GroupStyle::None;
            pc.group_pattern.clear();
            cascade_from_pane(pane_idx, true);
            return;
        case kGroupCustom:
            if (show_custom_group_dialog(pc)) {
                cascade_from_pane(pane_idx, true);
            }
            return;
        case kGroupStyleSections:
            if (!pc.group_pattern.empty()) {
                pc.group_style = GroupStyle::Sections;
                m_panes[pane_idx]->rebuild_grouping();
            }
            return;
        case kGroupStyleStacks:
            if (!pc.group_pattern.empty()) {
                pc.group_style = GroupStyle::Stacks;
                m_panes[pane_idx]->rebuild_grouping();
            }
            return;
        case kGroupSortDesc:
            pc.group_sort_descending = !pc.group_sort_descending;
            m_panes[pane_idx]->rebuild_grouping();
            return;
        case kGroupExpandAll:
            m_panes[pane_idx]->expand_all_groups();
            return;
        case kGroupCollapseAll:
            m_panes[pane_idx]->collapse_all_groups();
            return;
        case kViewText:       pc.view_mode = ViewMode::Text;            m_panes[pane_idx]->invalidate(); break;
        case kViewArtBottom:  pc.view_mode = ViewMode::ArtBottomLabels; m_panes[pane_idx]->invalidate(); break;
        case kViewArtRight:   pc.view_mode = ViewMode::ArtRightLabels;  m_panes[pane_idx]->invalidate(); break;
        case kViewArtNone:    pc.view_mode = ViewMode::ArtNoLabels;     m_panes[pane_idx]->invalidate(); break;
        case kArtFront:       pc.art_type = ArtType::FrontCover; m_panes[pane_idx]->invalidate(); break;
        case kArtArtist:      pc.art_type = ArtType::Artist;     m_panes[pane_idx]->invalidate(); break;
        case kArtBack:        pc.art_type = ArtType::BackCover;  m_panes[pane_idx]->invalidate(); break;
        case kArtDisc:        pc.art_type = ArtType::Disc;       m_panes[pane_idx]->invalidate(); break;
        case kArtIcon:        pc.art_type = ArtType::Icon;       m_panes[pane_idx]->invalidate(); break;
        case kFitCols2:       pc.fixed_columns = 2; m_panes[pane_idx]->invalidate(); break;
        case kFitCols3:       pc.fixed_columns = 3; m_panes[pane_idx]->invalidate(); break;
        case kFitCols4:       pc.fixed_columns = 4; m_panes[pane_idx]->invalidate(); break;
        case kFitCols5:       pc.fixed_columns = 5; m_panes[pane_idx]->invalidate(); break;
        case kThumb64:        pc.fixed_columns = 0; pc.thumb_size = 64;  m_panes[pane_idx]->invalidate(); break;
        case kThumb96:        pc.fixed_columns = 0; pc.thumb_size = 96;  m_panes[pane_idx]->invalidate(); break;
        case kThumb128:       pc.fixed_columns = 0; pc.thumb_size = 128; m_panes[pane_idx]->invalidate(); break;
        case kThumb160:       pc.fixed_columns = 0; pc.thumb_size = 160; m_panes[pane_idx]->invalidate(); break;
        case kThumb200:       pc.fixed_columns = 0; pc.thumb_size = 200; m_panes[pane_idx]->invalidate(); break;
        case kThumb256:       pc.fixed_columns = 0; pc.thumb_size = 256; m_panes[pane_idx]->invalidate(); break;
        case kSortName:       pc.sort_by = SortBy::Name;       cascade_from_pane(pane_idx, true); break;
        case kSortTracks:     pc.sort_by = SortBy::TrackCount; cascade_from_pane(pane_idx, true); break;
        case kSortDuration:   pc.sort_by = SortBy::Duration;   cascade_from_pane(pane_idx, true); break;
        case kSortYear:       pc.sort_by = SortBy::Year;       cascade_from_pane(pane_idx, true); break;
        case kSortPath:       pc.sort_by = SortBy::Path;       cascade_from_pane(pane_idx, true); break;
        case kSortDesc:       pc.sort_descending = !pc.sort_descending; cascade_from_pane(pane_idx, true); break;
        case kToggleAllRow:   pc.show_all_item = !pc.show_all_item; cascade_from_pane(pane_idx, true); break;
        case kToggleStats:    pc.show_stats_column = !pc.show_stats_column; m_panes[pane_idx]->invalidate(); break;
        case kAddPaneRight: {
            if (m_config.panes.size() < 8) {
                PaneConfig np;
                np.title = "Album";
                np.pattern = "%album%";
                np.subtitle_pattern = "%album artist%";
                np.view_mode = ViewMode::ArtBottomLabels;
                np.thumb_size = 128;
                m_config.panes.insert(m_config.panes.begin() + static_cast<ptrdiff_t>(pane_idx + 1), np);
                rebuild_panes();
                layout_children();
                cascade_from_pane(0, false);
            }
            break;
        }
        case kRemovePane: {
            if (m_config.panes.size() > 1) {
                m_config.panes.erase(m_config.panes.begin() + static_cast<ptrdiff_t>(pane_idx));
                rebuild_panes();
                layout_children();
                cascade_from_pane(0, false);
            }
            break;
        }
        case kToggleSearchBar:
            m_config.show_search_bar = !m_config.show_search_bar;
            layout_children();
            break;
        case kSelSendPlaylist: m_config.selection_action = SelectionAction::SendToLibraryPlaylist; break;
        case kSelNone:         m_config.selection_action = SelectionAction::None; break;
        case kDblSendPlay:     m_config.double_click_action = gs.double_click_action = DoubleClickAction::SendAndPlay; set_general_settings(gs); break;
        case kDblAddLibQueue:  m_config.double_click_action = gs.double_click_action = DoubleClickAction::AddToLibraryQueue; set_general_settings(gs); break;
        case kDblSendLibSel:   m_config.double_click_action = gs.double_click_action = DoubleClickAction::SendToLibrarySelection; set_general_settings(gs); break;
        case kDblSendCurrent:  m_config.double_click_action = gs.double_click_action = DoubleClickAction::SendToCurrentPlaylist; set_general_settings(gs); break;
        case kDblAddCurrent:   m_config.double_click_action = gs.double_click_action = DoubleClickAction::AddToCurrentPlaylist; set_general_settings(gs); break;
        case kDblSendNewPlay:  m_config.double_click_action = gs.double_click_action = DoubleClickAction::SendToNewPlaylistAndPlay; set_general_settings(gs); break;
        case kDownloadPaneArt: {
            if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                const auto& groups = m_panes[pane_idx]->groups();
                ArtType at = pc.art_type;
                if (at != ArtType::FrontCover && at != ArtType::Artist) at = ArtType::FrontCover;
                std::vector<ArtworkDownloadItem> batch;
                batch.reserve(groups.size());
                for (const auto& g : groups) {
                    if (g.is_all_row || g.tracks.get_count() == 0) continue;
                    ArtworkDownloadItem dreq;
                    dreq.art_key = g.art_key.c_str();
                    dreq.track = g.tracks[0];
                    dreq.art_type = at;
                    dreq.manual = true;
                    dreq.skip_if_present = true;
                    dreq.notify_hwnd = m_panes[pane_idx]->hwnd();
                    batch.push_back(std::move(dreq));
                }
                if (!batch.empty()) {
                    dl->enqueue_batch(batch.data(), batch.size());
                }
            }
            break;
        }
        case kOpenDownloaderWnd:
            if (auto dl = artwork_downloader_api::tryGet(); dl.is_valid()) {
                dl->show_downloader_window();
            }
            break;
        case kOpenPreferences:
            ui_control::get()->show_preferences(guid_colorfacet_prefs);
            break;
    }
    if (pane_idx < m_panes.size()) {
        // Trigger layout/scrollbar refresh after view mode or thumb size change
        m_panes[pane_idx]->on_layout_changed();
    }
}

bool ColorFacetElement::show_custom_pattern_dialog(PaneConfig& cfg) {
    static ATOM dlg_atom = 0;
    if (!dlg_atom) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &pattern_dlg_proc;
        wc.hInstance = core_api::get_my_instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kDialogClassName;
        dlg_atom = RegisterClassExW(&wc);
    }

    HWND owner = GetAncestor(m_hwnd, GA_ROOT);
    UINT dpi = GetDpiForWindow(owner ? owner : m_hwnd);
    if (dpi < 96) dpi = 96;
    auto S = [dpi](int dips) -> int { return MulDiv(dips, static_cast<int>(dpi), 96); };

    PatternDialogState st;
    st.title = utf8_to_wide(cfg.title);
    st.pattern = utf8_to_wide(cfg.pattern);
    st.subtitle = utf8_to_wide(cfg.subtitle_pattern);
    st.is_dark = m_theme.is_dark;
    if (st.is_dark) {
        st.bg_color = RGB(32, 32, 32);
        st.edit_bg_color = RGB(48, 48, 48);
        st.text_color = RGB(240, 240, 240);
    } else {
        st.bg_color = GetSysColor(COLOR_BTNFACE);
        st.edit_bg_color = GetSysColor(COLOR_WINDOW);
        st.text_color = GetSysColor(COLOR_WINDOWTEXT);
    }
    st.bg_brush = CreateSolidBrush(st.bg_color);
    st.edit_brush = CreateSolidBrush(st.edit_bg_color);

    // Create crisp DPI-scaled fonts (10pt Segoe UI for labels/buttons, 10pt Consolas for patterns)
    st.ui_font = CreateFontW(
        -MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    st.mono_font = CreateFontW(
        -MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    const DWORD ex_style = WS_EX_DLGMODALFRAME;
    const int client_w = S(560);
    const int client_h = S(286);

    RECT wr = { 0, 0, client_w, client_h };
    AdjustWindowRectExForDpi(&wr, style, FALSE, ex_style, dpi);
    int win_w = wr.right - wr.left;
    int win_h = wr.bottom - wr.top;

    RECT orc = {};
    GetWindowRect(owner ? owner : m_hwnd, &orc);
    int x = (orc.left + orc.right - win_w) / 2;
    int y = (orc.top + orc.bottom - win_h) / 2;

    // Keep dialog within monitor work area
    HMONITOR mon = MonitorFromWindow(owner ? owner : m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) {
        x = std::clamp<int>(x, mi.rcWork.left, std::max<int>(mi.rcWork.left, mi.rcWork.right - win_w));
        y = std::clamp<int>(y, mi.rcWork.top, std::max<int>(mi.rcWork.top, mi.rcWork.bottom - win_h));
    }

    HWND dlg = CreateWindowExW(
        ex_style,
        kDialogClassName,
        L"Custom Column Pattern",
        style,
        x, y, win_w, win_h,
        owner,
        nullptr,
        core_api::get_my_instance(),
        &st);

    if (!dlg) {
        if (st.ui_font) DeleteObject(st.ui_font);
        if (st.mono_font) DeleteObject(st.mono_font);
        if (st.bg_brush) DeleteObject(st.bg_brush);
        if (st.edit_brush) DeleteObject(st.edit_brush);
        return false;
    }

    if (st.is_dark) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(dlg, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    }

    auto make_ctrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD cstyle, DWORD cex,
                         int cx, int cy, int cw, int ch, int id, HFONT font) {
        HWND hw = CreateWindowExW(cex, cls, txt, WS_CHILD | WS_VISIBLE | cstyle,
            S(cx), S(cy), S(cw), S(ch), dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), core_api::get_my_instance(), nullptr);
        SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        return hw;
    };

    const int margin = 20;
    const int field_w = 560 - margin * 2;
    const int lbl_h = 20;
    const int edit_h = 28;
    int cy = 18;

    make_ctrl(L"STATIC", L"Column Title:", 0, 0, margin, cy, field_w, lbl_h, 0, st.ui_font);
    cy += lbl_h + 4;
    st.edit_title = make_ctrl(L"EDIT", st.title.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        margin, cy, field_w, edit_h, 101, st.ui_font);
    cy += edit_h + 16;

    make_ctrl(L"STATIC", L"Grouping Pattern (Titleformat, e.g. %<artist>%, %album%, $directory(%path%,1)):",
        0, 0, margin, cy, field_w, lbl_h, 0, st.ui_font);
    cy += lbl_h + 4;
    st.edit_pattern = make_ctrl(L"EDIT", st.pattern.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        margin, cy, field_w, edit_h, 102, st.mono_font ? st.mono_font : st.ui_font);
    cy += edit_h + 16;

    make_ctrl(L"STATIC", L"Subtitle Pattern (optional, shown below/beside title in Album Art views):",
        0, 0, margin, cy, field_w, lbl_h, 0, st.ui_font);
    cy += lbl_h + 4;
    st.edit_subtitle = make_ctrl(L"EDIT", st.subtitle.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        margin, cy, field_w, edit_h, 103, st.mono_font ? st.mono_font : st.ui_font);
    cy += edit_h + 22;

    const int btn_w = 96;
    const int btn_h = 30;
    HWND btn_ok = make_ctrl(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0,
        560 - margin - btn_w * 2 - 10, cy, btn_w, btn_h, IDOK, st.ui_font);
    HWND btn_cancel = make_ctrl(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0,
        560 - margin - btn_w, cy, btn_w, btn_h, IDCANCEL, st.ui_font);

    // Subtle horizontal inner padding in edit boxes & dark mode theme
    LPARAM edit_pad = MAKELPARAM(S(6), S(6));
    for (HWND ed : { st.edit_title, st.edit_pattern, st.edit_subtitle }) {
        SendMessageW(ed, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, edit_pad);
        if (st.is_dark) SetWindowTheme(ed, L"DarkMode_CFD", nullptr);
    }
    if (st.is_dark) {
        SetWindowTheme(btn_ok, L"DarkMode_Explorer", nullptr);
        SetWindowTheme(btn_cancel, L"DarkMode_Explorer", nullptr);
    }

    if (owner) EnableWindow(owner, FALSE);
    SetFocus(st.edit_pattern);
    SendMessageW(st.edit_pattern, EM_SETSEL, 0, -1);

    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }

    if (st.ui_font) DeleteObject(st.ui_font);
    if (st.mono_font) DeleteObject(st.mono_font);
    if (st.bg_brush) DeleteObject(st.bg_brush);
    if (st.edit_brush) DeleteObject(st.edit_brush);

    if (st.accepted && !st.pattern.empty()) {
        cfg.title = st.title.empty() ? wide_to_utf8(st.pattern) : wide_to_utf8(st.title);
        cfg.pattern = wide_to_utf8(st.pattern);
        cfg.subtitle_pattern = wide_to_utf8(st.subtitle);
        return true;
    }
    return false;
}

bool ColorFacetElement::show_custom_group_dialog(PaneConfig& cfg) {
    static ATOM dlg_atom = 0;
    if (!dlg_atom) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &pattern_dlg_proc;
        wc.hInstance = core_api::get_my_instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kDialogClassName;
        dlg_atom = RegisterClassExW(&wc);
    }

    HWND owner = GetAncestor(m_hwnd, GA_ROOT);
    UINT dpi = GetDpiForWindow(owner ? owner : m_hwnd);
    if (dpi < 96) dpi = 96;
    auto S = [dpi](int dips) -> int { return MulDiv(dips, static_cast<int>(dpi), 96); };

    PatternDialogState st;
    st.pattern = utf8_to_wide(cfg.group_pattern.empty() ? "%album artist%" : cfg.group_pattern);
    st.is_dark = m_theme.is_dark;
    if (st.is_dark) {
        st.bg_color = RGB(32, 32, 32);
        st.edit_bg_color = RGB(48, 48, 48);
        st.text_color = RGB(240, 240, 240);
    } else {
        st.bg_color = GetSysColor(COLOR_BTNFACE);
        st.edit_bg_color = GetSysColor(COLOR_WINDOW);
        st.text_color = GetSysColor(COLOR_WINDOWTEXT);
    }
    st.bg_brush = CreateSolidBrush(st.bg_color);
    st.edit_brush = CreateSolidBrush(st.edit_bg_color);

    st.ui_font = CreateFontW(
        -MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    st.mono_font = CreateFontW(
        -MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    const DWORD ex_style = WS_EX_DLGMODALFRAME;
    const int client_w = S(540);
    const int client_h = S(156);

    RECT wr = { 0, 0, client_w, client_h };
    AdjustWindowRectExForDpi(&wr, style, FALSE, ex_style, dpi);
    int win_w = wr.right - wr.left;
    int win_h = wr.bottom - wr.top;

    RECT orc = {};
    GetWindowRect(owner ? owner : m_hwnd, &orc);
    int x = (orc.left + orc.right - win_w) / 2;
    int y = (orc.top + orc.bottom - win_h) / 2;

    HMONITOR mon = MonitorFromWindow(owner ? owner : m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(mon, &mi)) {
        x = std::clamp<int>(x, mi.rcWork.left, std::max<int>(mi.rcWork.left, mi.rcWork.right - win_w));
        y = std::clamp<int>(y, mi.rcWork.top, std::max<int>(mi.rcWork.top, mi.rcWork.bottom - win_h));
    }

    HWND dlg = CreateWindowExW(
        ex_style, kDialogClassName, L"Custom Group By Pattern", style,
        x, y, win_w, win_h, owner, nullptr, core_api::get_my_instance(), &st);

    if (!dlg) {
        if (st.ui_font) DeleteObject(st.ui_font);
        if (st.mono_font) DeleteObject(st.mono_font);
        if (st.bg_brush) DeleteObject(st.bg_brush);
        if (st.edit_brush) DeleteObject(st.edit_brush);
        return false;
    }

    if (st.is_dark) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(dlg, 20, &dark, sizeof(dark));
    }

    auto make_ctrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD cstyle, DWORD cex,
                         int cx, int cy, int cw, int ch, int id, HFONT font) {
        HWND hw = CreateWindowExW(cex, cls, txt, WS_CHILD | WS_VISIBLE | cstyle,
            S(cx), S(cy), S(cw), S(ch), dlg,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), core_api::get_my_instance(), nullptr);
        SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        return hw;
    };

    const int margin = 20;
    const int field_w = 540 - margin * 2;
    int cy = 18;
    make_ctrl(L"STATIC", L"Group By Pattern (e.g. %album artist%, $mul($div($year(%date%),10),10)s, %genre%):",
        0, 0, margin, cy, field_w, 20, 0, st.ui_font);
    cy += 26;
    st.edit_pattern = make_ctrl(L"EDIT", st.pattern.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
        margin, cy, field_w, 28, 102, st.mono_font ? st.mono_font : st.ui_font);
    cy += 52;

    const int btn_w = 96;
    const int btn_h = 30;
    HWND btn_ok = make_ctrl(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0,
        540 - margin - btn_w * 2 - 10, cy, btn_w, btn_h, IDOK, st.ui_font);
    HWND btn_cancel = make_ctrl(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0,
        540 - margin - btn_w, cy, btn_w, btn_h, IDCANCEL, st.ui_font);

    LPARAM edit_pad = MAKELPARAM(S(6), S(6));
    SendMessageW(st.edit_pattern, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, edit_pad);
    if (st.is_dark) {
        SetWindowTheme(st.edit_pattern, L"DarkMode_CFD", nullptr);
        SetWindowTheme(btn_ok, L"DarkMode_Explorer", nullptr);
        SetWindowTheme(btn_cancel, L"DarkMode_Explorer", nullptr);
    }

    if (owner) EnableWindow(owner, FALSE);
    SetFocus(st.edit_pattern);
    SendMessageW(st.edit_pattern, EM_SETSEL, 0, -1);

    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }

    if (st.ui_font) DeleteObject(st.ui_font);
    if (st.mono_font) DeleteObject(st.mono_font);
    if (st.bg_brush) DeleteObject(st.bg_brush);
    if (st.edit_brush) DeleteObject(st.edit_brush);

    if (st.accepted) {
        std::string pat = wide_to_utf8(st.pattern);
        if (pat.empty()) {
            cfg.group_pattern.clear();
            cfg.group_style = GroupStyle::None;
        } else {
            cfg.group_pattern = std::move(pat);
            if (cfg.group_style == GroupStyle::None) {
                cfg.group_style = GroupStyle::Sections;
            }
        }
        return true;
    }
    return false;
}

// --- ui_element_v2 factory registration ---
class ColorFacetUIElement : public ui_element_v2 {
public:
    GUID get_guid() override { return guid_colorfacet_elem; }
    GUID get_subclass() override { return ui_element_subclass_media_library_viewers; }
    void get_name(pfc::string_base& p_out) override { p_out = "ColorFacet"; }

    ui_element_instance_ptr instantiate(fb2k::hwnd_t p_parent, ui_element_config::ptr cfg, ui_element_instance_callback_ptr p_callback) override {
        service_ptr_t<ColorFacetElement> inst = new service_impl_t<ColorFacetElement>(cfg, p_callback);
        inst->create_window(static_cast<HWND>(p_parent));
        return inst;
    }

    ui_element_config::ptr get_default_configuration() override {
        return ElementConfig::make_default().serialize(guid_colorfacet_elem);
    }

    ui_element_children_enumerator_ptr enumerate_children(ui_element_config::ptr) override {
        return nullptr;
    }

    bool get_description(pfc::string_base& p_out) override {
        p_out = "Multi-pane media library browser (Facets / ReFacets) with album art thumbnail views and Ctrl+Wheel zoom.";
        return true;
    }

    t_uint32 get_flags() override {
        return KFlagSupportsBump | KFlagHavePopupCommand;
    }

    bool bump() override {
        for (auto* inst : active_instances()) {
            if (inst->bump()) return true;
        }
        return false;
    }

    bool get_popup_specs(ui_size& defSize, pfc::string_base& title) override {
        defSize.cx = 920;
        defSize.cy = 560;
        title = "ColorFacet";
        return true;
    }
};

static service_factory_single_t<ColorFacetUIElement> g_colorfacet_ui_element;

// --- library_viewer registration (so it shows up in Media Library preferences & menu) ---
// {C7A93E12-4F81-4A05-8E2D-91B4C6D2F018}
static constexpr GUID guid_colorfacet_library_viewer = {
    0xc7a93e12, 0x4f81, 0x4a05, { 0x8e, 0x2d, 0x91, 0xb4, 0xc6, 0xd2, 0xf0, 0x18 }
};

class ColorFacetLibraryViewer : public library_viewer {
public:
    GUID get_preferences_page() override { return guid_colorfacet_prefs; }
    bool have_activate() override { return true; }
    void activate() override {
        for (auto* inst : active_instances()) {
            if (inst->bump()) return;
        }
        try {
            ui_element_common_methods_v2::get()->spawn_host_simple(
                core_api::get_main_window(), guid_colorfacet_elem, false);
        } catch (...) {}
    }
    GUID get_guid() override { return guid_colorfacet_library_viewer; }
    const char* get_name() override { return "ColorFacet"; }
};

static library_viewer_factory_t<ColorFacetLibraryViewer> g_colorfacet_library_viewer;

// --- Default-hidden main menu command so users can bind a custom shortcut in foobar2000 ---
// {7C3E4A19-2B6F-4D82-A5E1-9F4C0B82D631}
static constexpr GUID guid_cmd_focus_filter = {
    0x7c3e4a19, 0x2b6f, 0x4d82, { 0xa5, 0xe1, 0x9f, 0x4c, 0x0b, 0x82, 0xd6, 0x31 }
};

class ColorFacetSearchMainMenu : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 1; }
    GUID get_command(t_uint32) override { return guid_cmd_focus_filter; }
    void get_name(t_uint32, pfc::string_base& p_out) override {
        p_out = "ColorFacet: Focus Filter Bar";
    }
    bool get_description(t_uint32, pfc::string_base& p_out) override {
        p_out = "Focuses the ColorFacet filter bar without clearing the current filter.";
        return true;
    }
    GUID get_parent() override { return mainmenu_groups::library; }
    bool get_display(t_uint32 p_index, pfc::string_base& p_text, t_uint32& p_flags) override {
        get_name(p_index, p_text);
        p_flags = flag_defaulthidden;
        return true;
    }
    void execute(t_uint32, service_ptr_t<service_base>) override {
        HWND focused = GetFocus();
        for (auto* inst : active_instances()) {
            HWND h = inst->get_wnd();
            if (h && focused && (focused == h || IsChild(h, focused))) {
                if (inst->focus_search_bar(false)) return;
            }
        }
        for (auto* inst : active_instances()) {
            HWND h = inst->get_wnd();
            if (h && IsWindowVisible(h)) {
                if (inst->focus_search_bar(true)) return;
            }
        }
        for (auto* inst : active_instances()) {
            if (inst->focus_search_bar(true)) return;
        }
    }
};

static mainmenu_commands_factory_t<ColorFacetSearchMainMenu> g_colorfacet_search_mainmenu;

} // namespace colorfacet
