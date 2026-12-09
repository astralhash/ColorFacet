#include "pch.h"
#include <foobar2000/SDK/coreDarkMode.h>
#include "downloader_config.h"
#include "art_downloader.h"

namespace colorfacet {

namespace {

constexpr wchar_t kDlPrefsClassName[] = L"ColorFacetDlPrefsPageWnd";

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

        m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, kDlPrefsClassName, L"ColorFacet Artwork Downloader",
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
    const char* get_name() override { return "ColorFacet Artwork Downloader"; }
    GUID get_guid() override { return guid_colorfacet_downloader_prefs; }
    GUID get_parent_guid() override { return preferences_page::guid_tools; }

    preferences_page_instance::ptr instantiate(fb2k::hwnd_t parent, preferences_page_callback::ptr callback) override {
        return new service_impl_t<ColorFacetDownloaderPrefsInstance>(static_cast<HWND>(parent), callback);
    }
};

static preferences_page_factory_t<ColorFacetDownloaderPrefsPage> g_colorfacet_dl_prefs_factory;

} // namespace

} // namespace colorfacet
