#include "pch.h"
#include "art_downloader.h"
#include "downloader_config.h"

namespace colorfacet {

namespace {

constexpr wchar_t kDlWndClassName[] = L"ColorFacetArtworkDownloaderWnd";

enum DlWndCtrlId : int {
    kBtnDownloadAlbums = 3001,
    kBtnDownloadArtists,
    kBtnDownloadAll,
    kBtnStop,
    kBtnSettings,
    kBtnClearLog,
    kLblStatus,
    kProgressBar,
    kLblStats,
    kListLog,
};

class ArtworkDownloaderWindow {
public:
    static ArtworkDownloaderWindow& get() {
        static ArtworkDownloaderWindow inst;
        return inst;
    }

    void show() {
        if (m_hwnd && IsWindow(m_hwnd)) {
            ShowWindow(m_hwnd, SW_SHOWNORMAL);
            SetForegroundWindow(m_hwnd);
            refresh_ui();
            return;
        }
        create_window();
    }

    void close() {
        if (m_hwnd && IsWindow(m_hwnd)) {
            DestroyWindow(m_hwnd);
        }
    }

private:
    ArtworkDownloaderWindow() = default;
    ~ArtworkDownloaderWindow() { close(); }

    static ATOM register_class() {
        static ATOM atom = 0;
        if (!atom) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = &ArtworkDownloaderWindow::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kDlWndClassName;
            atom = RegisterClassExW(&wc);
        }
        return atom;
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<ArtworkDownloaderWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<ArtworkDownloaderWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        if (self) return self->handle_message(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    int S(int dips) const { return MulDiv(dips, static_cast<int>(m_dpi), 96); }

    void create_window() {
        register_class();
        HWND main_wnd = static_cast<HWND>(core_api::get_main_window());
        m_dpi = GetDpiForWindow(main_wnd ? main_wnd : GetDesktopWindow());
        if (m_dpi < 96) m_dpi = 96;
        m_is_dark = ui_config_manager::g_is_dark_mode();

        if (m_is_dark) {
            m_bg_col = RGB(32, 32, 32);
            m_list_bg_col = RGB(24, 24, 24);
            m_text_col = RGB(240, 240, 240);
        } else {
            m_bg_col = GetSysColor(COLOR_BTNFACE);
            m_list_bg_col = GetSysColor(COLOR_WINDOW);
            m_text_col = GetSysColor(COLOR_WINDOWTEXT);
        }
        if (m_bg_brush) DeleteObject(m_bg_brush);
        m_bg_brush = CreateSolidBrush(m_bg_col);

        if (m_font) DeleteObject(m_font);
        if (m_font_bold) DeleteObject(m_font_bold);
        m_font = CreateFontW(
            -MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        m_font_bold = CreateFontW(
            -MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN;
        RECT wr = { 0, 0, S(740), S(480) };
        AdjustWindowRectExForDpi(&wr, style, FALSE, 0, m_dpi);
        int w = wr.right - wr.left;
        int h = wr.bottom - wr.top;

        RECT orc = {};
        if (main_wnd) GetWindowRect(main_wnd, &orc);
        int x = main_wnd ? (orc.left + orc.right - w) / 2 : CW_USEDEFAULT;
        int y = main_wnd ? (orc.top + orc.bottom - h) / 2 : CW_USEDEFAULT;

        m_hwnd = CreateWindowExW(
            0, kDlWndClassName, L"ColorFacet \u2014 Artwork Downloader", style,
            x, y, w, h, main_wnd, nullptr, core_api::get_my_instance(), this);
        if (!m_hwnd) return;

        if (m_is_dark) {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(m_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        }

        auto make = [&](const wchar_t* cls, const wchar_t* txt, DWORD cs, DWORD ex, int id, bool bold = false) -> HWND {
            HWND hw = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | cs,
                0, 0, 10, 10, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                core_api::get_my_instance(), nullptr);
            SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? m_font_bold : m_font), FALSE);
            if (m_is_dark) SetWindowTheme(hw, L"DarkMode_Explorer", nullptr);
            return hw;
        };

        m_btn_albums   = make(L"BUTTON", L"Download Missing Albums",  BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnDownloadAlbums);
        m_btn_artists  = make(L"BUTTON", L"Download Missing Artists", BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnDownloadArtists);
        m_btn_all      = make(L"BUTTON", L"Download All Missing",     BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnDownloadAll);
        m_btn_stop     = make(L"BUTTON", L"Stop",                     BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnStop);
        m_btn_settings = make(L"BUTTON", L"Settings...",              BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnSettings);
        m_btn_clear    = make(L"BUTTON", L"Clear Log",                BS_PUSHBUTTON | WS_TABSTOP, 0, kBtnClearLog);

        m_lbl_status = make(L"STATIC", L"Idle \u2014 click a button above to scan your Media Library for missing artwork.", 0, 0, kLblStatus, true);
        m_progress   = make(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, kProgressBar);
        m_lbl_stats  = make(L"STATIC", L"Found: 0   |   Saved to folder: 0   |   Not found / Skipped: 0", 0, 0, kLblStats);

        m_list_log = make(WC_LISTVIEWW, L"", LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | WS_BORDER, 0, kListLog);
        ListView_SetExtendedListViewStyle(m_list_log, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
        ListView_SetBkColor(m_list_log, m_list_bg_col);
        ListView_SetTextBkColor(m_list_log, m_list_bg_col);
        ListView_SetTextColor(m_list_log, m_text_col);

        auto add_col = [&](int idx, const wchar_t* title, int width_dips) {
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.pszText = const_cast<LPWSTR>(title);
            col.cx = S(width_dips);
            ListView_InsertColumn(m_list_log, idx, &col);
        };
        add_col(0, L"Item", 220);
        add_col(1, L"Result", 130);
        add_col(2, L"Details", 340);

        m_logged_count = 0;
        ArtDownloader::get().register_listener(m_hwnd);
        layout();
        refresh_ui();
    }

    void layout() {
        if (!m_hwnd) return;
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        int m = S(12);
        int gap = S(8);
        int btn_h = S(28);
        int y = m;

        int x = m;
        int w_alb = S(162), w_art = S(162), w_all = S(138), w_stop = S(68), w_set = S(84), w_clr = S(74);
        MoveWindow(m_btn_albums,   x, y, w_alb, btn_h, TRUE); x += w_alb + gap;
        MoveWindow(m_btn_artists,  x, y, w_art, btn_h, TRUE); x += w_art + gap;
        MoveWindow(m_btn_all,      x, y, w_all, btn_h, TRUE); x += w_all + gap;
        MoveWindow(m_btn_stop,     x, y, w_stop, btn_h, TRUE);
        MoveWindow(m_btn_settings, w - m - w_set, y, w_set, btn_h, TRUE);
        y += btn_h + S(12);

        MoveWindow(m_lbl_status, m, y, std::max(10, w - m * 2), S(20), TRUE);
        y += S(22);

        MoveWindow(m_progress, m, y, std::max(10, w - m * 2), S(18), TRUE);
        y += S(24);

        MoveWindow(m_lbl_stats, m, y, std::max(10, w - m * 2 - w_clr - gap), S(20), TRUE);
        MoveWindow(m_btn_clear, w - m - w_clr, y - S(2), w_clr, S(22), TRUE);
        y += S(26);

        int list_h = std::max(S(80), h - y - m);
        MoveWindow(m_list_log, m, y, std::max(10, w - m * 2), list_h, TRUE);
    }

    void refresh_ui() {
        if (!m_hwnd || !IsWindow(m_hwnd)) return;
        DownloadProgress p = ArtDownloader::get().get_progress();

        EnableWindow(m_btn_albums,  !p.active);
        EnableWindow(m_btn_artists, !p.active);
        EnableWindow(m_btn_all,     !p.active);
        EnableWindow(m_btn_stop,     p.active);

        if (p.total > 0) {
            SendMessageW(m_progress, PBM_SETRANGE32, 0, static_cast<LPARAM>(p.total));
            SendMessageW(m_progress, PBM_SETPOS, static_cast<WPARAM>(std::min(p.completed, p.total)), 0);
        } else {
            SendMessageW(m_progress, PBM_SETRANGE32, 0, 100);
            SendMessageW(m_progress, PBM_SETPOS, 0, 0);
        }

        std::wstring status;
        if (p.active) {
            wchar_t buf[128];
            swprintf_s(buf, L"Downloading %zu / %zu \u2014 ", p.completed, p.total);
            status = buf + utf8_to_wide(p.current_item);
        } else if (p.total > 0) {
            wchar_t buf[160];
            if (p.current_item == "Cancelled") {
                swprintf_s(buf, L"Cancelled (%zu / %zu processed)", p.completed, p.total);
            } else {
                swprintf_s(buf, L"Finished (%zu / %zu processed)", p.completed, p.total);
            }
            status = buf;
        } else {
            status = L"Idle \u2014 click a button above to scan your Media Library for missing artwork.";
        }
        SetWindowTextW(m_lbl_status, status.c_str());

        wchar_t sbuf[160];
        swprintf_s(sbuf, L"Found: %zu   |   Saved to folder: %zu   |   Not found / Skipped: %zu",
            p.found, p.saved, p.failed);
        SetWindowTextW(m_lbl_stats, sbuf);

        // Append any new log entries
        std::vector<DownloadLogEntry> entries;
        ArtDownloader::get().get_logs_since(m_logged_count, entries);
        if (!entries.empty()) {
            SendMessageW(m_list_log, WM_SETREDRAW, FALSE, 0);
            for (const auto& e : entries) {
                int idx = ListView_GetItemCount(m_list_log);
                std::wstring witem = utf8_to_wide(e.item);
                std::wstring wres = utf8_to_wide(e.status);
                std::wstring wdet = utf8_to_wide(e.detail);
                LVITEMW lvi = {};
                lvi.mask = LVIF_TEXT;
                lvi.iItem = idx;
                lvi.pszText = const_cast<LPWSTR>(witem.c_str());
                ListView_InsertItem(m_list_log, &lvi);
                ListView_SetItemText(m_list_log, idx, 1, const_cast<LPWSTR>(wres.c_str()));
                ListView_SetItemText(m_list_log, idx, 2, const_cast<LPWSTR>(wdet.c_str()));
                ++m_logged_count;
            }
            int last = ListView_GetItemCount(m_list_log) - 1;
            if (last >= 0) ListView_EnsureVisible(m_list_log, last, FALSE);
            SendMessageW(m_list_log, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(m_list_log, nullptr, FALSE);
        }
    }

    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_SIZE:
                layout();
                return 0;
            case WM_GETMINMAXINFO: {
                auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
                mmi->ptMinTrackSize.x = S(620);
                mmi->ptMinTrackSize.y = S(320);
                return 0;
            }
            case WM_ERASEBKGND: {
                HDC hdc = reinterpret_cast<HDC>(wp);
                RECT rc;
                GetClientRect(m_hwnd, &rc);
                FillRect(hdc, &rc, m_bg_brush);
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
                switch (LOWORD(wp)) {
                    case kBtnDownloadAlbums:
                        ArtDownloader::get().start_library_scan(true, false);
                        break;
                    case kBtnDownloadArtists:
                        ArtDownloader::get().start_library_scan(false, true);
                        break;
                    case kBtnDownloadAll:
                        ArtDownloader::get().start_library_scan(true, true);
                        break;
                    case kBtnStop:
                        ArtDownloader::get().cancel_all();
                        break;
                    case kBtnSettings:
                        ui_control::get()->show_preferences(guid_colorfacet_downloader_prefs);
                        break;
                    case kBtnClearLog:
                        ArtDownloader::get().clear_logs();
                        ListView_DeleteAllItems(m_list_log);
                        m_logged_count = 0;
                        break;
                }
                return 0;
            }
            case WM_APP_DOWNLOAD_PROGRESS:
                refresh_ui();
                return 0;
            case WM_DESTROY:
                ArtDownloader::get().unregister_listener(m_hwnd);
                m_hwnd = nullptr;
                return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    HWND m_hwnd = nullptr;
    UINT m_dpi = 96;
    bool m_is_dark = false;
    COLORREF m_bg_col = RGB(240, 240, 240);
    COLORREF m_list_bg_col = RGB(255, 255, 255);
    COLORREF m_text_col = RGB(0, 0, 0);
    HBRUSH m_bg_brush = nullptr;
    HFONT m_font = nullptr;
    HFONT m_font_bold = nullptr;

    HWND m_btn_albums = nullptr;
    HWND m_btn_artists = nullptr;
    HWND m_btn_all = nullptr;
    HWND m_btn_stop = nullptr;
    HWND m_btn_settings = nullptr;
    HWND m_btn_clear = nullptr;
    HWND m_lbl_status = nullptr;
    HWND m_progress = nullptr;
    HWND m_lbl_stats = nullptr;
    HWND m_list_log = nullptr;
    size_t m_logged_count = 0;
};

// Main menu command: Library -> ColorFacet Artwork Downloader
// {4D91E2A7-8C35-4F18-B6D0-2E7A5C81F304}
constexpr GUID guid_cmd_artwork_downloader = {
    0x4d91e2a7, 0x8c35, 0x4f18, { 0xb6, 0xd0, 0x2e, 0x7a, 0x5c, 0x81, 0xf3, 0x04 }
};

class ColorFacetMainMenu : public mainmenu_commands {
public:
    t_uint32 get_command_count() override { return 1; }
    GUID get_command(t_uint32) override { return guid_cmd_artwork_downloader; }
    void get_name(t_uint32, pfc::string_base& p_out) override {
        p_out = "ColorFacet Artwork Downloader";
    }
    bool get_description(t_uint32, pfc::string_base& p_out) override {
        p_out = "Opens the ColorFacet Artwork Downloader window to download missing album and artist artwork.";
        return true;
    }
    GUID get_parent() override { return mainmenu_groups::library; }
    void execute(t_uint32, service_ptr_t<service_base>) override {
        show_artwork_downloader_window();
    }
};

static mainmenu_commands_factory_t<ColorFacetMainMenu> g_colorfacet_mainmenu;

} // namespace

void show_artwork_downloader_window() {
    ArtworkDownloaderWindow::get().show();
}

} // namespace colorfacet
