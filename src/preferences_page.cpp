#include "pch.h"
#include <foobar2000/SDK/coreDarkMode.h>
#include "downloader_config.h"
#include "art_downloader.h"
#include "colorfacet_elem.h"

namespace colorfacet {

namespace {

constexpr wchar_t kGenPrefsClassName[]    = L"ColorFacetGenPrefsPageWnd";
constexpr wchar_t kDlPrefsClassName[]     = L"ColorFacetDlPrefsPageWnd";
constexpr wchar_t kSearchPrefsClassName[] = L"ColorFacetSearchPrefsPageWnd";
constexpr wchar_t kColEditDlgClass[]      = L"ColorFacetColEditDlg";

// ============================================================================
// Modal dialog for Add/Edit Column in General Preferences
// ============================================================================
struct ColEditState {
    std::wstring name;
    std::wstring pattern;
    std::wstring subtitle;
    bool accepted = false;
    bool done = false;
    bool is_dark = false;
    HWND ed_name = nullptr;
    HWND ed_pat = nullptr;
    HWND ed_sub = nullptr;
    HBRUSH bg_br = nullptr;
    HBRUSH ed_br = nullptr;
    COLORREF bg_col = RGB(240, 240, 240);
    COLORREF ed_col = RGB(255, 255, 255);
    COLORREF txt_col = RGB(0, 0, 0);
};

LRESULT CALLBACK col_edit_dlg_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<ColEditState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_ERASEBKGND:
            if (st && st->bg_br) {
                RECT rc; GetClientRect(hwnd, &rc);
                FillRect(reinterpret_cast<HDC>(wp), &rc, st->bg_br);
                return 1;
            }
            break;
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if (st && st->bg_br) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, st->txt_col);
                SetBkColor(hdc, st->bg_col);
                return reinterpret_cast<LRESULT>(st->bg_br);
            }
            break;
        case WM_CTLCOLOREDIT:
            if (st && st->ed_br) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, st->txt_col);
                SetBkColor(hdc, st->ed_col);
                return reinterpret_cast<LRESULT>(st->ed_br);
            }
            break;
        case WM_COMMAND:
            if (LOWORD(wp) == IDOK && st) {
                auto rd = [](HWND h) {
                    int n = GetWindowTextLengthW(h);
                    std::wstring s(n, L'\0');
                    if (n > 0) GetWindowTextW(h, s.data(), n + 1);
                    return s;
                };
                st->name = rd(st->ed_name);
                st->pattern = rd(st->ed_pat);
                st->subtitle = rd(st->ed_sub);
                st->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            } else if (LOWORD(wp) == IDCANCEL && st) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            if (st) st->done = true;
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool show_column_edit_dialog(HWND parent, GlobalColumnDef& col, bool is_dark) {
    static ATOM atom = 0;
    if (!atom) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &col_edit_dlg_proc;
        wc.hInstance = core_api::get_my_instance();
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kColEditDlgClass;
        atom = RegisterClassExW(&wc);
    }

    HWND owner = GetAncestor(parent, GA_ROOT);
    UINT dpi = GetDpiForWindow(owner ? owner : parent);
    if (dpi < 96) dpi = 96;
    auto S = [dpi](int d) { return MulDiv(d, static_cast<int>(dpi), 96); };

    ColEditState st;
    st.name = utf8_to_wide(col.name);
    st.pattern = utf8_to_wide(col.pattern);
    st.subtitle = utf8_to_wide(col.subtitle_pattern);
    st.is_dark = is_dark;
    if (is_dark) {
        st.bg_col = RGB(32, 32, 32);
        st.ed_col = RGB(48, 48, 48);
        st.txt_col = RGB(240, 240, 240);
    } else {
        st.bg_col = GetSysColor(COLOR_BTNFACE);
        st.ed_col = GetSysColor(COLOR_WINDOW);
        st.txt_col = GetSysColor(COLOR_WINDOWTEXT);
    }
    st.bg_br = CreateSolidBrush(st.bg_col);
    st.ed_br = CreateSolidBrush(st.ed_col);

    HFONT ui_f = CreateFontW(-MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HFONT mono_f = CreateFontW(-MulDiv(10, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL,
        FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE;
    RECT wr = { 0, 0, S(500), S(268) };
    AdjustWindowRectExForDpi(&wr, style, FALSE, WS_EX_DLGMODALFRAME, dpi);
    RECT orc = {};
    GetWindowRect(owner ? owner : parent, &orc);
    int w = wr.right - wr.left, h = wr.bottom - wr.top;
    int x = (orc.left + orc.right - w) / 2;
    int y = (orc.top + orc.bottom - h) / 2;

    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, kColEditDlgClass, L"Edit Column", style,
        x, y, w, h, owner, nullptr, core_api::get_my_instance(), &st);
    if (!dlg) {
        DeleteObject(ui_f); DeleteObject(mono_f); DeleteObject(st.bg_br); DeleteObject(st.ed_br);
        return false;
    }
    if (is_dark) {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(dlg, 20, &dark, sizeof(dark));
    }

    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD cs, DWORD ex, int cx, int cy, int cw, int ch, int id, HFONT f) {
        HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | cs,
            S(cx), S(cy), S(cw), S(ch), dlg, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            core_api::get_my_instance(), nullptr);
        SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(f), FALSE);
        if (is_dark) SetWindowTheme(hw, wcscmp(cls, L"EDIT") == 0 ? L"DarkMode_CFD" : L"DarkMode_Explorer", nullptr);
        return hw;
    };

    mk(L"STATIC", L"Name:", 0, 0, 18, 16, 464, 20, 0, ui_f);
    st.ed_name = mk(L"EDIT", st.name.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 18, 38, 464, 26, 101, ui_f);
    mk(L"STATIC", L"Pattern (Titleformat):", 0, 0, 18, 76, 464, 20, 0, ui_f);
    st.ed_pat = mk(L"EDIT", st.pattern.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 18, 98, 464, 26, 102, mono_f);
    mk(L"STATIC", L"Subtitle Pattern (optional, for Album Art view):", 0, 0, 18, 136, 464, 20, 0, ui_f);
    st.ed_sub = mk(L"EDIT", st.subtitle.c_str(), ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, 18, 158, 464, 26, 103, mono_f);
    mk(L"BUTTON", L"OK", BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 290, 208, 90, 28, IDOK, ui_f);
    mk(L"BUTTON", L"Cancel", BS_PUSHBUTTON | WS_TABSTOP, 0, 390, 208, 90, 28, IDCANCEL, ui_f);

    if (owner) EnableWindow(owner, FALSE);
    SetFocus(st.ed_name);

    MSG msg;
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) { SendMessageW(dlg, WM_COMMAND, IDOK, 0); continue; }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) { SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0); continue; }
        if (!IsDialogMessageW(dlg, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }

    if (owner) { EnableWindow(owner, TRUE); SetForegroundWindow(owner); }
    DeleteObject(ui_f); DeleteObject(mono_f); DeleteObject(st.bg_br); DeleteObject(st.ed_br);

    if (st.accepted && !st.name.empty() && !st.pattern.empty()) {
        col.name = wide_to_utf8(st.name);
        col.pattern = wide_to_utf8(st.pattern);
        col.subtitle_pattern = wide_to_utf8(st.subtitle);
        return true;
    }
    return false;
}

// ============================================================================
// Page 1: Preferences -> Media Library -> ColorFacet (General, ReFacets-style)
// ============================================================================
enum GenCtrlId : int {
    kGenListCols = 2101,
    kGenBtnAdd,
    kGenBtnEdit,
    kGenBtnDelete,
    kGenComboDbl,
    kGenComboMid,
    kGenEditSelPl,
    kGenEditQueuePl,
    kGenChkSendSel,
    kGenChkStartPlay,
    kGenBtnOpenFacet,
};

bool general_equal(const GeneralSettings& a, const GeneralSettings& b) {
    if (a.double_click_action != b.double_click_action ||
        a.middle_click_action != b.middle_click_action ||
        a.send_selection_to_playlist != b.send_selection_to_playlist ||
        a.start_playback_on_send != b.start_playback_on_send ||
        a.selection_playlist_name != b.selection_playlist_name ||
        a.queue_playlist_name != b.queue_playlist_name ||
        a.columns.size() != b.columns.size()) return false;
    for (size_t i = 0; i < a.columns.size(); ++i) {
        if (a.columns[i].name != b.columns[i].name ||
            a.columns[i].pattern != b.columns[i].pattern ||
            a.columns[i].subtitle_pattern != b.columns[i].subtitle_pattern) return false;
    }
    return true;
}

class ColorFacetGeneralPrefsInstance : public preferences_page_instance {
public:
    ColorFacetGeneralPrefsInstance(HWND parent, preferences_page_callback::ptr cb)
        : m_callback(cb)
    {
        create_window(parent);
    }

    ~ColorFacetGeneralPrefsInstance() {
        if (m_hwnd && IsWindow(m_hwnd)) DestroyWindow(m_hwnd);
        if (m_font) DeleteObject(m_font);
        if (m_font_bold) DeleteObject(m_font_bold);
        if (m_bg_brush) DeleteObject(m_bg_brush);
        if (m_edit_brush) DeleteObject(m_edit_brush);
    }

    t_uint32 get_state() override {
        t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
        if (!general_equal(read_ui(), get_general_settings())) state |= preferences_state::changed;
        return state;
    }

    fb2k::hwnd_t get_wnd() override { return m_hwnd; }

    void apply() override {
        set_general_settings(read_ui());
        if (m_callback.is_valid()) m_callback->on_state_changed();
    }

    void reset() override {
        write_ui(get_default_general_settings());
        if (m_callback.is_valid()) m_callback->on_state_changed();
    }

private:
    static ATOM register_class() {
        static ATOM atom = 0;
        if (!atom) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &ColorFacetGeneralPrefsInstance::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kGenPrefsClassName;
            atom = RegisterClassExW(&wc);
        }
        return atom;
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ColorFacetGeneralPrefsInstance*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<ColorFacetGeneralPrefsInstance*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        if (self) return self->handle_message(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    int S(int d) const { return MulDiv(d, static_cast<int>(m_dpi), 96); }

    void create_window(HWND parent) {
        register_class();
        m_dpi = GetDpiForWindow(parent);
        if (m_dpi < 96) m_dpi = 96;

        m_bg_col = GetSysColor(COLOR_WINDOW);
        m_edit_bg_col = GetSysColor(COLOR_WINDOW);
        m_text_col = GetSysColor(COLOR_WINDOWTEXT);
        m_bg_brush = CreateSolidBrush(m_bg_col);
        m_edit_brush = CreateSolidBrush(m_edit_bg_col);

        m_font = CreateFontW(-MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        m_font_bold = CreateFontW(-MulDiv(10, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, kGenPrefsClassName, L"ColorFacet",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
            0, 0, S(500), S(460), parent, nullptr, core_api::get_my_instance(), this);
        if (!m_hwnd) return;

        auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD cs, DWORD ex,
                      int x, int y, int w, int h, int id, bool bold = false) -> HWND {
            HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | cs,
                S(x), S(y), S(w), S(h), m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                core_api::get_my_instance(), nullptr);
            SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? m_font_bold : m_font), FALSE);
            return hw;
        };

        const int x = 12;
        const int w = 470;
        int y = 8;

        // --- Columns section (like ReFacets) ---
        mk(L"STATIC", L"Columns", 0, 0, x, y + 3, 120, 20, 0, true);
        mk(L"BUTTON", L"Delete",  BS_PUSHBUTTON | WS_TABSTOP, 0, x + w - 216, y, 66, 24, kGenBtnDelete);
        mk(L"BUTTON", L"Edit",    BS_PUSHBUTTON | WS_TABSTOP, 0, x + w - 144, y, 64, 24, kGenBtnEdit);
        mk(L"BUTTON", L"Add new", BS_PUSHBUTTON | WS_TABSTOP, 0, x + w - 74,  y, 74, 24, kGenBtnAdd);
        y += 30;

        m_list_cols = mk(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER | WS_TABSTOP,
            0, x, y, w, 155, kGenListCols);
        ListView_SetExtendedListViewStyle(m_list_cols, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        if (!m_dark) {
            ListView_SetBkColor(m_list_cols, m_bg_col);
            ListView_SetTextBkColor(m_list_cols, m_bg_col);
            ListView_SetTextColor(m_list_cols, m_text_col);
        }
        {
            LVCOLUMNW c1 = {}; c1.mask = LVCF_TEXT | LVCF_WIDTH; c1.pszText = const_cast<LPWSTR>(L"Name");    c1.cx = S(155);
            LVCOLUMNW c2 = {}; c2.mask = LVCF_TEXT | LVCF_WIDTH; c2.pszText = const_cast<LPWSTR>(L"Pattern"); c2.cx = S(295);
            ListView_InsertColumn(m_list_cols, 0, &c1);
            ListView_InsertColumn(m_list_cols, 1, &c2);
        }
        y += 167;

        // --- Actions section ---
        mk(L"STATIC", L"Actions", 0, 0, x, y, w, 20, 0, true);
        y += 22;
        mk(L"STATIC", L"Double-click / Enter:", 0, 0, x + 4, y + 4, 130, 18, 0);
        m_combo_dbl = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, x + 140, y, 290, 180, kGenComboDbl);
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to ColorFacet Playback & Play (default)"));
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to Current Playlist"));
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Add to Current Playlist"));
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to New Playlist"));
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Add to ColorFacet Playback"));
        SendMessageW(m_combo_dbl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to ColorFacet Selection & Play"));
        y += 28;

        mk(L"STATIC", L"Middle button action:", 0, 0, x + 4, y + 4, 130, 18, 0);
        m_combo_mid = mk(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 0, x + 140, y, 290, 180, kGenComboMid);
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Add to Playback Queue (default)"));
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Add to Current Playlist"));
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to Current Playlist"));
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"None"));
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Add to ColorFacet Playback"));
        SendMessageW(m_combo_mid, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Send to ColorFacet Playback"));
        y += 33;

        // --- Playlist interaction ---
        mk(L"STATIC", L"Playlist interaction", 0, 0, x, y, w, 20, 0, true);
        y += 22;
        mk(L"STATIC", L"Selection playlist:", 0, 0, x + 4, y + 3, 130, 18, 0);
        m_edit_sel_pl = mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, x + 140, y, 290, 22, kGenEditSelPl);
        y += 26;
        mk(L"STATIC", L"Playback playlist:", 0, 0, x + 4, y + 3, 130, 18, 0);
        m_edit_queue_pl = mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE, x + 140, y, 290, 22, kGenEditQueuePl);
        y += 28;
        m_chk_send_sel = mk(L"BUTTON", L"Send selection to selection playlist",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 4, y, w - 8, 20, kGenChkSendSel);
        y += 22;
        m_chk_start_play = mk(L"BUTTON", L"Start playback when sending to playlist (double-click / Enter)",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 4, y, w - 8, 20, kGenChkStartPlay);
        y += 26;

        mk(L"BUTTON", L"Open ColorFacet", BS_PUSHBUTTON | WS_TABSTOP, 0, x + 4, y, 130, 26, kGenBtnOpenFacet);

        write_ui(get_general_settings());
        m_dark.AddDialogWithControls(m_hwnd);
    }

    void populate_columns_list() {
        ListView_DeleteAllItems(m_list_cols);
        for (size_t i = 0; i < m_columns.size(); ++i) {
            std::wstring wn = utf8_to_wide(m_columns[i].name);
            std::wstring wp = utf8_to_wide(m_columns[i].pattern);
            LVITEMW item = {};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = const_cast<LPWSTR>(wn.c_str());
            ListView_InsertItem(m_list_cols, &item);
            ListView_SetItemText(m_list_cols, static_cast<int>(i), 1, const_cast<LPWSTR>(wp.c_str()));
        }
    }

    void write_ui(const GeneralSettings& s) {
        m_populating = true;
        m_columns = s.columns;
        populate_columns_list();
        SendMessageW(m_combo_dbl, CB_SETCURSEL, static_cast<WPARAM>(s.double_click_action), 0);
        SendMessageW(m_combo_mid, CB_SETCURSEL, static_cast<WPARAM>(s.middle_click_action), 0);
        SendMessageW(m_chk_send_sel, BM_SETCHECK, s.send_selection_to_playlist ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(m_chk_start_play, BM_SETCHECK, s.start_playback_on_send ? BST_CHECKED : BST_UNCHECKED, 0);
        SetWindowTextW(m_edit_sel_pl, utf8_to_wide(s.selection_playlist_name).c_str());
        SetWindowTextW(m_edit_queue_pl, utf8_to_wide(s.queue_playlist_name).c_str());
        m_populating = false;
    }

    GeneralSettings read_ui() const {
        GeneralSettings s;
        s.columns = m_columns;
        int d = static_cast<int>(SendMessageW(m_combo_dbl, CB_GETCURSEL, 0, 0));
        int m = static_cast<int>(SendMessageW(m_combo_mid, CB_GETCURSEL, 0, 0));
        s.double_click_action = static_cast<DoubleClickAction>(std::clamp(d, 0, 5));
        s.middle_click_action = static_cast<MiddleClickAction>(std::clamp(m, 0, 5));
        s.send_selection_to_playlist = (SendMessageW(m_chk_send_sel, BM_GETCHECK, 0, 0) == BST_CHECKED);
        s.start_playback_on_send = (SendMessageW(m_chk_start_play, BM_GETCHECK, 0, 0) == BST_CHECKED);
        auto rd = [](HWND h) -> std::string {
            int n = GetWindowTextLengthW(h);
            if (n <= 0) return {};
            std::wstring ws(n, L'\0');
            GetWindowTextW(h, ws.data(), n + 1);
            return wide_to_utf8(ws);
        };
        s.selection_playlist_name = rd(m_edit_sel_pl);
        if (s.selection_playlist_name.empty()) s.selection_playlist_name = "ColorFacet Selection";
        s.queue_playlist_name = rd(m_edit_queue_pl);
        if (s.queue_playlist_name.empty()) s.queue_playlist_name = "ColorFacet Playback";
        return s;
    }

    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_ERASEBKGND: {
                RECT rc; GetClientRect(m_hwnd, &rc);
                HBRUSH br = reinterpret_cast<HBRUSH>(SendMessageW(m_hwnd, WM_CTLCOLORDLG, wp, reinterpret_cast<LPARAM>(m_hwnd)));
                FillRect(reinterpret_cast<HDC>(wp), &rc, br ? br : m_bg_brush);
                return 1;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, m_text_col);
                SetBkColor(hdc, m_bg_col);
                return reinterpret_cast<LRESULT>(m_bg_brush);
            }
            case WM_CTLCOLOREDIT: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, m_text_col);
                SetBkColor(hdc, m_edit_bg_col);
                return reinterpret_cast<LRESULT>(m_edit_brush);
            }
            case WM_NOTIFY: {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr && hdr->idFrom == kGenListCols && hdr->code == NM_DBLCLK) {
                    SendMessageW(m_hwnd, WM_COMMAND, MAKEWPARAM(kGenBtnEdit, BN_CLICKED), 0);
                    return 0;
                }
                break;
            }
            case WM_COMMAND: {
                if (m_populating) return 0;
                int id = LOWORD(wp);
                int code = HIWORD(wp);
                if (id == kGenBtnAdd && code == BN_CLICKED) {
                    GlobalColumnDef col;
                    col.name = "Custom";
                    col.pattern = "%album%";
                    if (show_column_edit_dialog(m_hwnd, col, static_cast<bool>(m_dark))) {
                        m_columns.push_back(std::move(col));
                        populate_columns_list();
                        if (m_callback.is_valid()) m_callback->on_state_changed();
                    }
                    return 0;
                }
                if (id == kGenBtnEdit && code == BN_CLICKED) {
                    int sel = ListView_GetNextItem(m_list_cols, -1, LVNI_SELECTED);
                    if (sel >= 0 && sel < static_cast<int>(m_columns.size())) {
                        if (show_column_edit_dialog(m_hwnd, m_columns[sel], static_cast<bool>(m_dark))) {
                            populate_columns_list();
                            if (m_callback.is_valid()) m_callback->on_state_changed();
                        }
                    }
                    return 0;
                }
                if (id == kGenBtnDelete && code == BN_CLICKED) {
                    int sel = ListView_GetNextItem(m_list_cols, -1, LVNI_SELECTED);
                    if (sel >= 0 && sel < static_cast<int>(m_columns.size()) && m_columns.size() > 1) {
                        m_columns.erase(m_columns.begin() + sel);
                        populate_columns_list();
                        if (m_callback.is_valid()) m_callback->on_state_changed();
                    }
                    return 0;
                }
                if (id == kGenBtnOpenFacet && code == BN_CLICKED) {
                    try {
                        ui_element_common_methods_v2::get()->spawn_host_simple(
                            core_api::get_main_window(), guid_colorfacet_elem, false);
                    } catch (...) {}
                    return 0;
                }
                if (code == BN_CLICKED || code == CBN_SELCHANGE || code == EN_CHANGE) {
                    if (m_callback.is_valid()) m_callback->on_state_changed();
                }
                return 0;
            }
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    preferences_page_callback::ptr m_callback;
    fb2k::CCoreDarkModeHooks m_dark;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    bool m_populating = false;
    COLORREF m_bg_col = RGB(255, 255, 255);
    COLORREF m_edit_bg_col = RGB(255, 255, 255);
    COLORREF m_text_col = RGB(0, 0, 0);
    HBRUSH m_bg_brush = nullptr;
    HBRUSH m_edit_brush = nullptr;
    HFONT m_font = nullptr;
    HFONT m_font_bold = nullptr;

    std::vector<GlobalColumnDef> m_columns;
    HWND m_list_cols = nullptr;
    HWND m_combo_dbl = nullptr;
    HWND m_combo_mid = nullptr;
    HWND m_edit_sel_pl = nullptr;
    HWND m_edit_queue_pl = nullptr;
    HWND m_chk_send_sel = nullptr;
    HWND m_chk_start_play = nullptr;
};

class ColorFacetGeneralPrefsPage : public preferences_page_v3 {
public:
    const char* get_name() override { return "ColorFacet"; }
    GUID get_guid() override { return guid_colorfacet_prefs; }
    GUID get_parent_guid() override { return preferences_page::guid_media_library; }

    preferences_page_instance::ptr instantiate(fb2k::hwnd_t parent, preferences_page_callback::ptr callback) override {
        return new service_impl_t<ColorFacetGeneralPrefsInstance>(static_cast<HWND>(parent), callback);
    }
};

static preferences_page_factory_t<ColorFacetGeneralPrefsPage> g_colorfacet_general_prefs_factory;

// ============================================================================
// Page 2: Preferences -> Media Library -> ColorFacet -> Artwork Downloader
// ============================================================================
enum PrefCtrlId : int {
    kIdAutoAlbum = 2001,
    kIdAutoArtist,
    kIdAutoSave,
    kIdCertSlider,
    kIdCertLabel,
    kIdSrcItunes,
    kIdSrcMusicBrainz,
    kIdSrcDeezerAlbum,
    kIdSrcDeezerArtist,
    kIdSrcAudioDBArtist,
    kIdAlbumFilename,
    kIdArtistFilename,
    kIdArtistParent,
    kIdOverwrite,
    kIdPromptBelow,
    kIdOpenDownloaderWnd,
};

std::wstring format_certainty_label(int pct) {
    const wchar_t* desc = L"Balanced";
    if (pct >= 95)      desc = L"Very Strict";
    else if (pct >= 85) desc = L"Strict";
    else if (pct >= 75) desc = L"High (recommended)";
    else if (pct >= 65) desc = L"Moderate";
    else                desc = L"Relaxed";

    wchar_t buf[128];
    swprintf_s(buf, L"Minimum auto-save certainty: %d%% \u2014 %s", pct, desc);
    return buf;
}

bool settings_equal(const DownloaderSettings& a, const DownloaderSettings& b) {
    return a.auto_download_album == b.auto_download_album &&
           a.auto_download_artist == b.auto_download_artist &&
           a.auto_save_to_folder == b.auto_save_to_folder &&
           a.min_certainty_percent == b.min_certainty_percent &&
           a.prompt_below_threshold == b.prompt_below_threshold &&
           a.src_itunes == b.src_itunes &&
           a.src_musicbrainz == b.src_musicbrainz &&
           a.src_deezer_album == b.src_deezer_album &&
           a.src_deezer_artist == b.src_deezer_artist &&
           a.src_theaudiodb_artist == b.src_theaudiodb_artist &&
           a.album_filename == b.album_filename &&
           a.artist_filename == b.artist_filename &&
           a.save_artist_to_parent == b.save_artist_to_parent &&
           a.overwrite_existing == b.overwrite_existing;
}

class ColorFacetDownloaderPrefsInstance : public preferences_page_instance {
public:
    ColorFacetDownloaderPrefsInstance(HWND parent, preferences_page_callback::ptr callback)
        : m_callback(callback)
    {
        create_window(parent);
    }

    ~ColorFacetDownloaderPrefsInstance() {
        if (m_hwnd && IsWindow(m_hwnd)) DestroyWindow(m_hwnd);
        if (m_font) DeleteObject(m_font);
        if (m_font_bold) DeleteObject(m_font_bold);
        if (m_bg_brush) DeleteObject(m_bg_brush);
        if (m_edit_brush) DeleteObject(m_edit_brush);
    }

    t_uint32 get_state() override {
        t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
        if (!settings_equal(read_ui(), get_downloader_settings())) state |= preferences_state::changed;
        return state;
    }

    fb2k::hwnd_t get_wnd() override { return m_hwnd; }

    void apply() override {
        set_downloader_settings(read_ui());
        ArtDownloader::get().clear_attempted();
        m_callback->on_state_changed();
    }

    void reset() override {
        write_ui(get_default_downloader_settings());
        m_callback->on_state_changed();
    }

private:
    static ATOM register_class() {
        static ATOM atom = 0;
        if (!atom) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &ColorFacetDownloaderPrefsInstance::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kDlPrefsClassName;
            atom = RegisterClassExW(&wc);
        }
        return atom;
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ColorFacetDownloaderPrefsInstance*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<ColorFacetDownloaderPrefsInstance*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        if (self) return self->handle_message(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_ERASEBKGND: {
                RECT rc; GetClientRect(m_hwnd, &rc);
                HBRUSH br = reinterpret_cast<HBRUSH>(SendMessageW(m_hwnd, WM_CTLCOLORDLG, wp, reinterpret_cast<LPARAM>(m_hwnd)));
                FillRect(reinterpret_cast<HDC>(wp), &rc, br ? br : m_bg_brush);
                return 1;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, m_text_col);
                SetBkColor(hdc, m_bg_col);
                return reinterpret_cast<LRESULT>(m_bg_brush);
            }
            case WM_CTLCOLOREDIT: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, m_text_col);
                SetBkColor(hdc, m_edit_bg_col);
                return reinterpret_cast<LRESULT>(m_edit_brush);
            }
            case WM_COMMAND: {
                if (!m_populating) {
                    int id = LOWORD(wp);
                    int code = HIWORD(wp);
                    if (id == kIdOpenDownloaderWnd && code == BN_CLICKED) {
                        show_artwork_downloader_window();
                        return 0;
                    }
                    if (code == BN_CLICKED || code == EN_CHANGE) {
                        update_enabled_states();
                        if (m_callback.is_valid()) m_callback->on_state_changed();
                    }
                }
                return 0;
            }
            case WM_HSCROLL: {
                if (!m_populating && reinterpret_cast<HWND>(lp) == m_slider_cert) {
                    int pos = static_cast<int>(SendMessageW(m_slider_cert, TBM_GETPOS, 0, 0));
                    SetWindowTextW(m_lbl_cert, format_certainty_label(pos).c_str());
                    if (m_callback.is_valid()) m_callback->on_state_changed();
                }
                return 0;
            }
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    void create_window(HWND parent) {
        register_class();
        m_dpi = GetDpiForWindow(parent);
        if (m_dpi < 96) m_dpi = 96;
        auto S = [this](int dips) -> int { return MulDiv(dips, static_cast<int>(m_dpi), 96); };

        m_bg_col = GetSysColor(COLOR_WINDOW);
        m_edit_bg_col = GetSysColor(COLOR_WINDOW);
        m_text_col = GetSysColor(COLOR_WINDOWTEXT);
        m_bg_brush = CreateSolidBrush(m_bg_col);
        m_edit_brush = CreateSolidBrush(m_edit_bg_col);

        m_font = CreateFontW(-MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        m_font_bold = CreateFontW(-MulDiv(10, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, kDlPrefsClassName, L"Artwork Downloader",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
            0, 0, S(500), S(460), parent, nullptr, core_api::get_my_instance(), this);
        if (!m_hwnd) return;

        auto make = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, DWORD ex,
                        int x, int y, int w, int h, int id, bool bold = false) -> HWND {
            HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | style,
                S(x), S(y), S(w), S(h), m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                core_api::get_my_instance(), nullptr);
            SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? m_font_bold : m_font), FALSE);
            return hw;
        };

        int y = 10;
        const int x = 14;
        const int w = 460;

        make(L"STATIC", L"Automatic Download", 0, 0, x, y, w, 20, 0, true);
        y += 24;
        m_chk_auto_album = make(L"BUTTON", L"Automatically download missing album covers",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w - 8, 20, kIdAutoAlbum);
        y += 22;
        m_chk_auto_artist = make(L"BUTTON", L"Automatically download missing artist pictures",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w - 8, 20, kIdAutoArtist);
        y += 22;
        m_chk_auto_save = make(L"BUTTON", L"Auto-save downloaded artwork to music folders",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w - 8, 20, kIdAutoSave);
        y += 26;

        m_lbl_cert = make(L"STATIC", L"Minimum auto-save certainty: 80% \u2014 High (recommended)",
            0, 0, x + 8, y, w - 8, 18, kIdCertLabel);
        y += 20;
        m_slider_cert = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, 0,
            x + 4, y, 320, 26, kIdCertSlider);
        SendMessageW(m_slider_cert, TBM_SETRANGE, TRUE, MAKELPARAM(50, 100));
        SendMessageW(m_slider_cert, TBM_SETTICFREQ, 5, 0);
        SendMessageW(m_slider_cert, TBM_SETPAGESIZE, 0, 5);
        y += 28;
        m_chk_prompt_below = make(L"BUTTON", L"When certainty is below threshold, show potential matches for manual selection",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w, 20, kIdPromptBelow);
        y += 28;

        make(L"STATIC", L"Artwork Sources", 0, 0, x, y, w, 20, 0, true);
        y += 24;
        make(L"STATIC", L"Album covers:", 0, 0, x + 8, y, 90, 18, 0);
        m_chk_itunes   = make(L"BUTTON", L"iTunes", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 104, y, 75, 20, kIdSrcItunes);
        m_chk_dz_album = make(L"BUTTON", L"Deezer", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 185, y, 75, 20, kIdSrcDeezerAlbum);
        m_chk_mb       = make(L"BUTTON", L"MusicBrainz / Cover Art Archive", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 265, y, 195, 20, kIdSrcMusicBrainz);
        y += 24;
        make(L"STATIC", L"Artist images:", 0, 0, x + 8, y, 90, 18, 0);
        m_chk_dz_artist   = make(L"BUTTON", L"Deezer", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 104, y, 75, 20, kIdSrcDeezerArtist);
        m_chk_tadb_artist = make(L"BUTTON", L"TheAudioDB", BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 185, y, 110, 20, kIdSrcAudioDBArtist);
        y += 32;

        make(L"STATIC", L"Filename & Folder Preferences", SS_NOPREFIX, 0, x, y, w, 20, 0, true);
        y += 24;
        make(L"STATIC", L"Album cover filename:", 0, 0, x + 8, y + 3, 145, 18, 0);
        m_edit_album_fn = make(L"EDIT", L"folder.jpg", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
            x + 158, y, 160, 24, kIdAlbumFilename);
        make(L"STATIC", L"(default: folder.jpg)", 0, 0, x + 326, y + 3, 140, 18, 0);
        y += 30;
        make(L"STATIC", L"Artist image filename:", 0, 0, x + 8, y + 3, 145, 18, 0);
        m_edit_artist_fn = make(L"EDIT", L"artist.jpg", ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
            x + 158, y, 160, 24, kIdArtistFilename);
        make(L"STATIC", L"(default: artist.jpg)", 0, 0, x + 326, y + 3, 140, 18, 0);
        y += 30;
        m_chk_artist_parent = make(L"BUTTON", L"Save artist image to parent folder when parent folder matches artist name",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w, 20, kIdArtistParent);
        y += 22;
        m_chk_overwrite = make(L"BUTTON", L"Overwrite existing artwork files on disk",
            BS_AUTOCHECKBOX | WS_TABSTOP, 0, x + 8, y, w, 20, kIdOverwrite);
        y += 30;

        make(L"BUTTON", L"Open Artwork Downloader Window...", BS_PUSHBUTTON | WS_TABSTOP,
            0, x + 8, y, 220, 26, kIdOpenDownloaderWnd);

        LPARAM pad = MAKELPARAM(S(5), S(5));
        SendMessageW(m_edit_album_fn, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, pad);
        SendMessageW(m_edit_artist_fn, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, pad);

        write_ui(get_downloader_settings());
        m_dark.AddDialogWithControls(m_hwnd);
    }

    void write_ui(const DownloaderSettings& s) {
        m_populating = true;
        auto set_chk = [](HWND h, bool v) { SendMessageW(h, BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0); };
        set_chk(m_chk_auto_album, s.auto_download_album);
        set_chk(m_chk_auto_artist, s.auto_download_artist);
        set_chk(m_chk_auto_save, s.auto_save_to_folder);
        SendMessageW(m_slider_cert, TBM_SETPOS, TRUE, s.min_certainty_percent);
        SetWindowTextW(m_lbl_cert, format_certainty_label(s.min_certainty_percent).c_str());
        set_chk(m_chk_prompt_below, s.prompt_below_threshold);

        set_chk(m_chk_itunes, s.src_itunes);
        set_chk(m_chk_dz_album, s.src_deezer_album);
        set_chk(m_chk_mb, s.src_musicbrainz);
        set_chk(m_chk_dz_artist, s.src_deezer_artist);
        set_chk(m_chk_tadb_artist, s.src_theaudiodb_artist);

        SetWindowTextW(m_edit_album_fn, utf8_to_wide(s.album_filename).c_str());
        SetWindowTextW(m_edit_artist_fn, utf8_to_wide(s.artist_filename).c_str());
        set_chk(m_chk_artist_parent, s.save_artist_to_parent);
        set_chk(m_chk_overwrite, s.overwrite_existing);
        update_enabled_states();
        m_populating = false;
    }

    DownloaderSettings read_ui() const {
        DownloaderSettings s;
        auto get_chk = [](HWND h) { return SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; };
        auto get_txt = [](HWND h) -> std::string {
            int len = GetWindowTextLengthW(h);
            std::wstring w(len, L'\0');
            if (len > 0) GetWindowTextW(h, w.data(), len + 1);
            return wide_to_utf8(w);
        };
        s.auto_download_album = get_chk(m_chk_auto_album);
        s.auto_download_artist = get_chk(m_chk_auto_artist);
        s.auto_save_to_folder = get_chk(m_chk_auto_save);
        s.min_certainty_percent = std::clamp<int>(
            static_cast<int>(SendMessageW(m_slider_cert, TBM_GETPOS, 0, 0)), 50, 100);
        s.prompt_below_threshold = get_chk(m_chk_prompt_below);

        s.src_itunes = get_chk(m_chk_itunes);
        s.src_deezer_album = get_chk(m_chk_dz_album);
        s.src_musicbrainz = get_chk(m_chk_mb);
        s.src_deezer_artist = get_chk(m_chk_dz_artist);
        s.src_theaudiodb_artist = get_chk(m_chk_tadb_artist);

        s.album_filename = get_txt(m_edit_album_fn);
        if (s.album_filename.empty()) s.album_filename = "folder.jpg";
        s.artist_filename = get_txt(m_edit_artist_fn);
        if (s.artist_filename.empty()) s.artist_filename = "artist.jpg";
        s.save_artist_to_parent = get_chk(m_chk_artist_parent);
        s.overwrite_existing = get_chk(m_chk_overwrite);
        return s;
    }

    void update_enabled_states() {
        bool save_on = (SendMessageW(m_chk_auto_save, BM_GETCHECK, 0, 0) == BST_CHECKED);
        EnableWindow(m_slider_cert, save_on);
        EnableWindow(m_edit_album_fn, save_on);
        EnableWindow(m_edit_artist_fn, save_on);
        EnableWindow(m_chk_artist_parent, save_on);
        EnableWindow(m_chk_overwrite, save_on);
    }

    preferences_page_callback::ptr m_callback;
    fb2k::CCoreDarkModeHooks m_dark;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    bool m_populating = false;
    HFONT m_font = nullptr;
    HFONT m_font_bold = nullptr;
    HBRUSH m_bg_brush = nullptr;
    HBRUSH m_edit_brush = nullptr;
    COLORREF m_bg_col = RGB(255, 255, 255);
    COLORREF m_edit_bg_col = RGB(255, 255, 255);
    COLORREF m_text_col = RGB(0, 0, 0);

    HWND m_chk_auto_album = nullptr;
    HWND m_chk_auto_artist = nullptr;
    HWND m_chk_auto_save = nullptr;
    HWND m_lbl_cert = nullptr;
    HWND m_slider_cert = nullptr;
    HWND m_chk_itunes = nullptr;
    HWND m_chk_dz_album = nullptr;
    HWND m_chk_mb = nullptr;
    HWND m_chk_dz_artist = nullptr;
    HWND m_chk_tadb_artist = nullptr;
    HWND m_edit_album_fn = nullptr;
    HWND m_edit_artist_fn = nullptr;
    HWND m_chk_artist_parent = nullptr;
    HWND m_chk_overwrite = nullptr;
    HWND m_chk_prompt_below = nullptr;
};

class ColorFacetDownloaderPrefsPage : public preferences_page_v3 {
public:
    const char* get_name() override { return "Artwork Downloader"; }
    GUID get_guid() override { return guid_colorfacet_downloader_prefs; }
    GUID get_parent_guid() override { return guid_colorfacet_prefs; }

    preferences_page_instance::ptr instantiate(fb2k::hwnd_t parent, preferences_page_callback::ptr callback) override {
        return new service_impl_t<ColorFacetDownloaderPrefsInstance>(static_cast<HWND>(parent), callback);
    }
};

static preferences_page_factory_t<ColorFacetDownloaderPrefsPage> g_colorfacet_dl_prefs_factory;

// ============================================================================
// Page 3: Preferences -> Media Library -> ColorFacet -> Search
// ============================================================================
enum SearchCtrlId : int {
    kSearchRadioPlayNow = 2201,
    kSearchRadioFocusPane,
};

bool search_settings_equal(const SearchSettings& a, const SearchSettings& b) {
    return a.enter_action == b.enter_action;
}

class ColorFacetSearchPrefsInstance : public preferences_page_instance {
public:
    ColorFacetSearchPrefsInstance(HWND parent, preferences_page_callback::ptr callback)
        : m_callback(callback)
    {
        create_window(parent);
    }

    ~ColorFacetSearchPrefsInstance() {
        if (m_hwnd && IsWindow(m_hwnd)) DestroyWindow(m_hwnd);
        if (m_font) DeleteObject(m_font);
        if (m_font_bold) DeleteObject(m_font_bold);
        if (m_bg_brush) DeleteObject(m_bg_brush);
    }

    t_uint32 get_state() override {
        t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
        if (!search_settings_equal(read_ui(), get_search_settings())) state |= preferences_state::changed;
        return state;
    }

    fb2k::hwnd_t get_wnd() override { return m_hwnd; }

    void apply() override {
        set_search_settings(read_ui());
        if (m_callback.is_valid()) m_callback->on_state_changed();
    }

    void reset() override {
        write_ui(get_default_search_settings());
        if (m_callback.is_valid()) m_callback->on_state_changed();
    }

private:
    static ATOM register_class() {
        static ATOM atom = 0;
        if (!atom) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &ColorFacetSearchPrefsInstance::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kSearchPrefsClassName;
            atom = RegisterClassExW(&wc);
        }
        return atom;
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ColorFacetSearchPrefsInstance*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<ColorFacetSearchPrefsInstance*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        if (self) return self->handle_message(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_ERASEBKGND: {
                RECT rc; GetClientRect(m_hwnd, &rc);
                HBRUSH br = reinterpret_cast<HBRUSH>(SendMessageW(m_hwnd, WM_CTLCOLORDLG, wp, reinterpret_cast<LPARAM>(m_hwnd)));
                FillRect(reinterpret_cast<HDC>(wp), &rc, br ? br : m_bg_brush);
                return 1;
            }
            case WM_CTLCOLORSTATIC:
            case WM_CTLCOLORBTN: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, m_text_col);
                SetBkColor(hdc, m_bg_col);
                return reinterpret_cast<LRESULT>(m_bg_brush);
            }
            case WM_COMMAND: {
                if (!m_populating && HIWORD(wp) == BN_CLICKED) {
                    if (m_callback.is_valid()) m_callback->on_state_changed();
                }
                return 0;
            }
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    void create_window(HWND parent) {
        register_class();
        m_dpi = GetDpiForWindow(parent);
        if (m_dpi < 96) m_dpi = 96;
        auto S = [this](int dips) -> int { return MulDiv(dips, static_cast<int>(m_dpi), 96); };

        m_bg_col = GetSysColor(COLOR_WINDOW);
        m_text_col = GetSysColor(COLOR_WINDOWTEXT);
        m_bg_brush = CreateSolidBrush(m_bg_col);

        m_font = CreateFontW(-MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        m_font_bold = CreateFontW(-MulDiv(10, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, kSearchPrefsClassName, L"Search",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
            0, 0, S(500), S(320), parent, nullptr, core_api::get_my_instance(), this);
        if (!m_hwnd) return;

        auto make = [&](const wchar_t* cls, const wchar_t* txt, DWORD style,
                        int x, int y, int w, int h, int id, bool bold = false) -> HWND {
            HWND hw = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                S(x), S(y), S(w), S(h), m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                core_api::get_my_instance(), nullptr);
            SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? m_font_bold : m_font), FALSE);
            return hw;
        };

        int y = 10;
        const int x = 14;
        const int w = 460;

        make(L"STATIC", L"Filter & Search Behavior", SS_NOPREFIX, x, y, w, 20, 0, true);
        y += 26;

        make(L"STATIC", L"Enter key in filter box:", SS_NOPREFIX, x + 8, y, w - 8, 18, 0);
        y += 22;

        m_radio_play_now = make(L"BUTTON", L"Play filtered result immediately (single Enter)",
            BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, x + 16, y, w - 16, 20, kSearchRadioPlayNow);
        y += 24;

        m_radio_focus_pane = make(L"BUTTON", L"Focus pane first, play on second Enter (double Enter)",
            BS_AUTORADIOBUTTON | WS_TABSTOP, x + 16, y, w - 16, 20, kSearchRadioFocusPane);
        y += 32;

        make(L"STATIC",
            L"Tip: Start typing in any pane to jump to the filter box and filter instantly. "
            L"Press Down Arrow in the filter box to move focus into the active pane for keyboard navigation, "
            L"or Esc to clear the filter.",
            WS_GROUP | SS_NOPREFIX, x + 8, y, w - 8, 54, 0);

        write_ui(get_search_settings());
        m_dark.AddDialogWithControls(m_hwnd);
    }

    void write_ui(const SearchSettings& s) {
        m_populating = true;
        bool play_now = (s.enter_action == SearchEnterAction::PlayImmediately);
        SendMessageW(m_radio_play_now, BM_SETCHECK, play_now ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(m_radio_focus_pane, BM_SETCHECK, play_now ? BST_UNCHECKED : BST_CHECKED, 0);
        m_populating = false;
    }

    SearchSettings read_ui() const {
        SearchSettings s;
        bool focus_first = (SendMessageW(m_radio_focus_pane, BM_GETCHECK, 0, 0) == BST_CHECKED);
        s.enter_action = focus_first ? SearchEnterAction::FocusPaneFirst : SearchEnterAction::PlayImmediately;
        return s;
    }

    preferences_page_callback::ptr m_callback;
    fb2k::CCoreDarkModeHooks m_dark;
    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    bool m_populating = false;
    HFONT m_font = nullptr;
    HFONT m_font_bold = nullptr;
    HBRUSH m_bg_brush = nullptr;
    COLORREF m_bg_col = RGB(255, 255, 255);
    COLORREF m_text_col = RGB(0, 0, 0);

    HWND m_radio_play_now = nullptr;
    HWND m_radio_focus_pane = nullptr;
};

class ColorFacetSearchPrefsPage : public preferences_page_v3 {
public:
    const char* get_name() override { return "Search"; }
    GUID get_guid() override { return guid_colorfacet_search_prefs; }
    GUID get_parent_guid() override { return guid_colorfacet_prefs; }

    preferences_page_instance::ptr instantiate(fb2k::hwnd_t parent, preferences_page_callback::ptr callback) override {
        return new service_impl_t<ColorFacetSearchPrefsInstance>(static_cast<HWND>(parent), callback);
    }
};

static preferences_page_factory_t<ColorFacetSearchPrefsPage> g_colorfacet_search_prefs_factory;

} // namespace
} // namespace colorfacet
