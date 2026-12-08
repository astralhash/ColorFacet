#include "pch.h"
#include "art_downloader.h"

namespace colorfacet {

namespace {

constexpr wchar_t kPickerClassName[] = L"ColorFacetMatchPickerWnd";

enum PickerCtrlId : int {
    kBtnAccept = 4001,
    kBtnSkip,
    kBtnSkipAll,
};

struct DecodedPreview {
    uint32_t orig_w = 0;
    uint32_t orig_h = 0;
    uint32_t thumb_w = 0;
    uint32_t thumb_h = 0;
    std::vector<uint8_t> pixels; // 32bpp PBGRA
    ComPtr<ID2D1Bitmap> gpu_bmp;
};

class MatchPickerWindow {
public:
    static MatchPickerWindow& get() {
        static MatchPickerWindow inst;
        return inst;
    }

    void on_new_review_available() {
        if (!m_has_current) {
            if (!load_next_review()) return;
        }
        if (!m_hwnd || !IsWindow(m_hwnd)) {
            create_window();
        } else {
            update_title();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }

private:
    MatchPickerWindow() = default;
    ~MatchPickerWindow() {
        discard_d2d();
        if (m_hwnd && IsWindow(m_hwnd)) DestroyWindow(m_hwnd);
    }

    static ATOM register_class() {
        static ATOM atom = 0;
        if (!atom) {
            WNDCLASSEXW wc = {};
            wc.cbSize = sizeof(wc);
            wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
            wc.lpfnWndProc = &MatchPickerWindow::wnd_proc;
            wc.hInstance = core_api::get_my_instance();
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kPickerClassName;
            atom = RegisterClassExW(&wc);
        }
        return atom;
    }

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<MatchPickerWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = reinterpret_cast<MatchPickerWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->m_hwnd = hwnd;
        }
        if (self) return self->handle_message(msg, wp, lp);
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    int S(int d) const { return MulDiv(d, static_cast<int>(m_dpi), 96); }
    float dpi_scale() const { return m_dpi / 96.0f; }

    bool load_next_review() {
        m_previews.clear();
        m_selected_idx = 0;
        m_hover_idx = -1;
        if (!ArtDownloader::get().pop_pending_review(m_current)) {
            m_has_current = false;
            return false;
        }
        m_has_current = true;
        decode_previews();
        return true;
    }

    void decode_previews() {
        m_previews.clear();
        ComPtr<IWICImagingFactory> wic;
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wic.GetAddressOf()));

        for (const auto& c : m_current.candidates) {
            DecodedPreview dp;
            if (wic && !c.image_bytes.empty()) {
                ComPtr<IWICStream> stream;
                if (SUCCEEDED(wic->CreateStream(stream.GetAddressOf())) &&
                    SUCCEEDED(stream->InitializeFromMemory(
                        static_cast<WICInProcPointer>(const_cast<uint8_t*>(c.image_bytes.data())),
                        static_cast<DWORD>(c.image_bytes.size())))) {
                    ComPtr<IWICBitmapDecoder> dec;
                    ComPtr<IWICBitmapFrameDecode> frame;
                    if (SUCCEEDED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, dec.GetAddressOf())) &&
                        SUCCEEDED(dec->GetFrame(0, frame.GetAddressOf()))) {
                        UINT sw = 0, sh = 0;
                        if (SUCCEEDED(frame->GetSize(&sw, &sh)) && sw > 0 && sh > 0) {
                            dp.orig_w = sw;
                            dp.orig_h = sh;
                            constexpr UINT kMax = 240;
                            UINT dw = sw, dh = sh;
                            if (sw > kMax || sh > kMax) {
                                double sc = std::min(static_cast<double>(kMax) / sw, static_cast<double>(kMax) / sh);
                                dw = std::max<UINT>(1, static_cast<UINT>(std::round(sw * sc)));
                                dh = std::max<UINT>(1, static_cast<UINT>(std::round(sh * sc)));
                            }
                            ComPtr<IWICBitmapSource> src = frame;
                            if (dw != sw || dh != sh) {
                                ComPtr<IWICBitmapScaler> scaler;
                                if (SUCCEEDED(wic->CreateBitmapScaler(scaler.GetAddressOf())) &&
                                    SUCCEEDED(scaler->Initialize(frame.Get(), dw, dh, WICBitmapInterpolationModeFant))) {
                                    src = scaler;
                                } else {
                                    dw = sw; dh = sh;
                                }
                            }
                            ComPtr<IWICFormatConverter> conv;
                            if (SUCCEEDED(wic->CreateFormatConverter(conv.GetAddressOf())) &&
                                SUCCEEDED(conv->Initialize(src.Get(), GUID_WICPixelFormat32bppPBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                                dp.thumb_w = dw;
                                dp.thumb_h = dh;
                                dp.pixels.resize(static_cast<size_t>(dw) * dh * 4);
                                if (FAILED(conv->CopyPixels(nullptr, dw * 4, static_cast<UINT>(dp.pixels.size()), dp.pixels.data()))) {
                                    dp.pixels.clear();
                                    dp.thumb_w = dp.thumb_h = 0;
                                }
                            }
                        }
                    }
                }
            }
            m_previews.push_back(std::move(dp));
        }
    }

    void create_window() {
        register_class();
        HWND main_wnd = static_cast<HWND>(core_api::get_main_window());
        m_dpi = GetDpiForWindow(main_wnd ? main_wnd : GetDesktopWindow());
        if (m_dpi < 96) m_dpi = 96;
        m_is_dark = ui_config_manager::g_is_dark_mode();

        if (m_btn_font) DeleteObject(m_btn_font);
        m_btn_font = CreateFontW(-MulDiv(9, static_cast<int>(m_dpi), 72), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

        DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN;
        RECT wr = { 0, 0, S(760), S(540) };
        AdjustWindowRectExForDpi(&wr, style, FALSE, 0, m_dpi);
        int w = wr.right - wr.left;
        int h = wr.bottom - wr.top;
        RECT orc = {};
        if (main_wnd) GetWindowRect(main_wnd, &orc);
        int x = main_wnd ? (orc.left + orc.right - w) / 2 : CW_USEDEFAULT;
        int y = main_wnd ? (orc.top + orc.bottom - h) / 2 : CW_USEDEFAULT;

        m_hwnd = CreateWindowExW(0, kPickerClassName, L"ColorFacet \u2014 Select Artwork", style,
            x, y, w, h, main_wnd, nullptr, core_api::get_my_instance(), this);
        if (!m_hwnd) return;

        if (m_is_dark) {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(m_hwnd, 20, &dark, sizeof(dark));
        }

        auto mk_btn = [&](const wchar_t* txt, DWORD cs, int id) -> HWND {
            HWND hw = CreateWindowExW(0, L"BUTTON", txt, WS_CHILD | WS_VISIBLE | cs,
                0, 0, 10, 10, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                core_api::get_my_instance(), nullptr);
            SendMessageW(hw, WM_SETFONT, reinterpret_cast<WPARAM>(m_btn_font), FALSE);
            if (m_is_dark) SetWindowTheme(hw, L"DarkMode_Explorer", nullptr);
            return hw;
        };

        m_btn_accept   = mk_btn(L"Use Selected && Save", BS_DEFPUSHBUTTON | WS_TABSTOP, kBtnAccept);
        m_btn_skip     = mk_btn(L"Skip",                BS_PUSHBUTTON | WS_TABSTOP, kBtnSkip);
        m_btn_skip_all = mk_btn(L"Skip All",            BS_PUSHBUTTON | WS_TABSTOP, kBtnSkipAll);

        rebuild_dwrite();
        update_title();
        layout_buttons();
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }

    void update_title() {
        if (!m_hwnd || !IsWindow(m_hwnd)) return;
        size_t remaining = ArtDownloader::get().pending_review_count();
        wchar_t buf[128];
        if (remaining > 0) {
            swprintf_s(buf, L"ColorFacet \u2014 Select Artwork (%zu more waiting)", remaining);
        } else {
            swprintf_s(buf, L"ColorFacet \u2014 Select Artwork");
        }
        SetWindowTextW(m_hwnd, buf);
    }

    void layout_buttons() {
        if (!m_hwnd) return;
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;
        int pad = S(12);
        int bh = S(28);
        int by = h - pad - bh;
        int w_acc = S(148), w_sk = S(76), w_ska = S(84), gap = S(8);

        MoveWindow(m_btn_skip_all, pad, by, w_ska, bh, TRUE);
        MoveWindow(m_btn_skip,     w - pad - w_sk, by, w_sk, bh, TRUE);
        MoveWindow(m_btn_accept,   w - pad - w_sk - gap - w_acc, by, w_acc, bh, TRUE);
    }

    void create_d2d() {
        if (m_rt || !m_hwnd) return;
        ID2D1Factory* fac = get_d2d_factory();
        if (!fac) return;
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        props.dpiX = static_cast<float>(m_dpi);
        props.dpiY = static_cast<float>(m_dpi);
        if (SUCCEEDED(fac->CreateHwndRenderTarget(
                props,
                D2D1::HwndRenderTargetProperties(m_hwnd, D2D1::SizeU(
                    std::max<LONG>(1, rc.right - rc.left), std::max<LONG>(1, rc.bottom - rc.top))),
                m_rt.GetAddressOf()))) {
            m_rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::White), m_brush.GetAddressOf());
            m_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
        }
    }

    void discard_d2d() {
        for (auto& dp : m_previews) dp.gpu_bmp.Reset();
        m_brush.Reset();
        m_rt.Reset();
    }

    void rebuild_dwrite() {
        IDWriteFactory* dw = get_dwrite_factory();
        if (!dw) return;
        auto mk = [&](float sz, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT al) {
            ComPtr<IDWriteTextFormat> f;
            dw->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, sz, L"", f.GetAddressOf());
            if (f) {
                f->SetTextAlignment(al);
                f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
                f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                DWRITE_TRIMMING tr = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
                ComPtr<IDWriteInlineObject> el;
                dw->CreateEllipsisTrimmingSign(f.Get(), el.GetAddressOf());
                f->SetTrimming(&tr, el.Get());
            }
            return f;
        };
        m_fmt_title = mk(14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
        m_fmt_name  = mk(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
        m_fmt_sub   = mk(10.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    struct GridMetrics {
        float top = 46.0f;
        float bottom_bar = 52.0f;
        int cols = 3;
        int rows = 2;
        float cell_w = 220.0f;
        float cell_h = 210.0f;
        float pad = 12.0f;
    };

    GridMetrics compute_grid() const {
        GridMetrics gm;
        RECT rc;
        GetClientRect(m_hwnd, &rc);
        float w = (rc.right - rc.left) / dpi_scale();
        float h = (rc.bottom - rc.top) / dpi_scale();
        int n = static_cast<int>(m_current.candidates.size());
        gm.cols = (n <= 2) ? std::max(1, n) : 3;
        gm.rows = std::max(1, (n + gm.cols - 1) / gm.cols);
        gm.cell_w = std::max(100.0f, (w - gm.pad * 2.0f) / gm.cols);
        gm.cell_h = std::max(120.0f, (h - gm.top - gm.bottom_bar) / gm.rows);
        return gm;
    }

    int hit_test(float xd, float yd) const {
        GridMetrics gm = compute_grid();
        if (yd < gm.top) return -1;
        int col = static_cast<int>((xd - gm.pad) / gm.cell_w);
        int row = static_cast<int>((yd - gm.top) / gm.cell_h);
        if (col < 0 || col >= gm.cols || row < 0 || row >= gm.rows) return -1;
        int idx = row * gm.cols + col;
        if (idx < 0 || idx >= static_cast<int>(m_current.candidates.size())) return -1;
        return idx;
    }

    void on_paint() {
        PAINTSTRUCT ps;
        BeginPaint(m_hwnd, &ps);
        create_d2d();
        if (!m_rt || !m_brush) {
            EndPaint(m_hwnd, &ps);
            return;
        }

        m_rt->BeginDraw();
        D2D1_COLOR_F bg = m_is_dark ? D2D1::ColorF(0.125f, 0.125f, 0.125f) : D2D1::ColorF(0.95f, 0.95f, 0.95f);
        D2D1_COLOR_F fg = m_is_dark ? D2D1::ColorF(0.94f, 0.94f, 0.94f) : D2D1::ColorF(0.1f, 0.1f, 0.1f);
        D2D1_COLOR_F muted = fg; muted.a = 0.65f;
        D2D1_COLOR_F sel = D2D1::ColorF(0.0f, 0.47f, 0.84f);

        m_rt->Clear(bg);

        RECT rc;
        GetClientRect(m_hwnd, &rc);
        float w = (rc.right - rc.left) / dpi_scale();

        // Header prompt
        std::wstring hdr = L"Low-certainty matches for: " + utf8_to_wide(m_current.label);
        if (m_fmt_title) {
            m_brush->SetColor(fg);
            m_rt->DrawTextW(hdr.c_str(), static_cast<UINT32>(hdr.size()), m_fmt_title.Get(),
                D2D1::RectF(14.0f, 12.0f, w - 14.0f, 40.0f), m_brush.Get());
        }

        GridMetrics gm = compute_grid();
        for (size_t i = 0; i < m_current.candidates.size(); ++i) {
            int col = static_cast<int>(i) % gm.cols;
            int row = static_cast<int>(i) / gm.cols;
            float x = gm.pad + col * gm.cell_w;
            float y = gm.top + row * gm.cell_h;
            D2D1_RECT_F card = D2D1::RectF(x + 5.0f, y + 5.0f, x + gm.cell_w - 5.0f, y + gm.cell_h - 5.0f);

            bool is_sel = (static_cast<int>(i) == m_selected_idx);
            bool is_hov = (static_cast<int>(i) == m_hover_idx);

            if (is_sel) {
                m_brush->SetColor(D2D1::ColorF(sel.r, sel.g, sel.b, m_is_dark ? 0.35f : 0.22f));
                m_rt->FillRoundedRectangle(D2D1::RoundedRect(card, 6.0f, 6.0f), m_brush.Get());
                m_brush->SetColor(sel);
                m_rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 6.0f, 6.0f), m_brush.Get(), 2.0f);
            } else if (is_hov) {
                m_brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.08f));
                m_rt->FillRoundedRectangle(D2D1::RoundedRect(card, 6.0f, 6.0f), m_brush.Get());
            } else {
                m_brush->SetColor(D2D1::ColorF(fg.r, fg.g, fg.b, 0.14f));
                m_rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 6.0f, 6.0f), m_brush.Get(), 1.0f);
            }

            float thumb_area_h = std::max(40.0f, (card.bottom - card.top) - 56.0f);
            float thumb_sz = std::min(thumb_area_h, (card.right - card.left) - 16.0f);
            float ax = (card.left + card.right - thumb_sz) * 0.5f;
            float ay = card.top + 8.0f;
            D2D1_RECT_F abox = D2D1::RectF(ax, ay, ax + thumb_sz, ay + thumb_sz);

            if (i < m_previews.size() && !m_previews[i].pixels.empty()) {
                auto& dp = m_previews[i];
                if (!dp.gpu_bmp) {
                    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
                    m_rt->CreateBitmap(D2D1::SizeU(dp.thumb_w, dp.thumb_h), dp.pixels.data(),
                        dp.thumb_w * 4, &bp, dp.gpu_bmp.GetAddressOf());
                }
                if (dp.gpu_bmp) {
                    float sc = std::min(thumb_sz / dp.thumb_w, thumb_sz / dp.thumb_h);
                    float dw = dp.thumb_w * sc, dh = dp.thumb_h * sc;
                    D2D1_RECT_F dst = D2D1::RectF(
                        abox.left + (thumb_sz - dw) * 0.5f, abox.top + (thumb_sz - dh) * 0.5f,
                        abox.left + (thumb_sz + dw) * 0.5f, abox.top + (thumb_sz + dh) * 0.5f);
                    m_rt->DrawBitmap(dp.gpu_bmp.Get(), dst, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                }
            }

            const auto& cand = m_current.candidates[i];
            std::wstring line1 = utf8_to_wide(cand.matched_album.empty() ? cand.matched_artist : cand.matched_album);
            std::wstring line2 = utf8_to_wide(cand.matched_album.empty() ? "" : cand.matched_artist);
            wchar_t meta[128];
            if (i < m_previews.size() && m_previews[i].orig_w > 0) {
                swprintf_s(meta, L"%S \u2022 %d%% \u2022 %ux%u", cand.source_name.c_str(),
                    cand.certainty, m_previews[i].orig_w, m_previews[i].orig_h);
            } else {
                swprintf_s(meta, L"%S \u2022 %d%%", cand.source_name.c_str(), cand.certainty);
            }

            float ty = abox.bottom + 5.0f;
            if (m_fmt_name) {
                m_brush->SetColor(fg);
                m_rt->DrawTextW(line1.c_str(), static_cast<UINT32>(line1.size()), m_fmt_name.Get(),
                    D2D1::RectF(card.left + 6.0f, ty, card.right - 6.0f, ty + 16.0f), m_brush.Get());
                ty += 15.0f;
            }
            if (!line2.empty() && m_fmt_sub) {
                m_brush->SetColor(muted);
                m_rt->DrawTextW(line2.c_str(), static_cast<UINT32>(line2.size()), m_fmt_sub.Get(),
                    D2D1::RectF(card.left + 6.0f, ty, card.right - 6.0f, ty + 15.0f), m_brush.Get());
                ty += 14.0f;
            }
            if (m_fmt_sub) {
                m_brush->SetColor(muted);
                m_rt->DrawTextW(meta, static_cast<UINT32>(wcslen(meta)), m_fmt_sub.Get(),
                    D2D1::RectF(card.left + 6.0f, ty, card.right - 6.0f, card.bottom - 2.0f), m_brush.Get());
            }
        }

        if (m_rt->EndDraw() == D2DERR_RECREATE_TARGET) {
            discard_d2d();
        }
        EndPaint(m_hwnd, &ps);
    }

    void advance_or_close() {
        if (load_next_review()) {
            update_title();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        } else {
            DestroyWindow(m_hwnd);
        }
    }

    void accept_selected() {
        if (m_has_current && m_selected_idx >= 0 &&
            m_selected_idx < static_cast<int>(m_current.candidates.size())) {
            ArtDownloader::get().apply_manual_selection(m_current, static_cast<size_t>(m_selected_idx));
        }
        advance_or_close();
    }

    LRESULT handle_message(UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT:
                on_paint();
                return 0;
            case WM_SIZE: {
                RECT rc;
                GetClientRect(m_hwnd, &rc);
                if (m_rt && rc.right > rc.left && rc.bottom > rc.top) {
                    m_rt->Resize(D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top));
                }
                layout_buttons();
                InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            case WM_LBUTTONDOWN: {
                int idx = hit_test(GET_X_LPARAM(lp) / dpi_scale(), GET_Y_LPARAM(lp) / dpi_scale());
                if (idx >= 0) {
                    m_selected_idx = idx;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_LBUTTONDBLCLK: {
                int idx = hit_test(GET_X_LPARAM(lp) / dpi_scale(), GET_Y_LPARAM(lp) / dpi_scale());
                if (idx >= 0) {
                    m_selected_idx = idx;
                    accept_selected();
                }
                return 0;
            }
            case WM_MOUSEMOVE: {
                int idx = hit_test(GET_X_LPARAM(lp) / dpi_scale(), GET_Y_LPARAM(lp) / dpi_scale());
                if (idx != m_hover_idx) {
                    m_hover_idx = idx;
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_KEYDOWN: {
                int n = static_cast<int>(m_current.candidates.size());
                if (wp == VK_RETURN) { accept_selected(); return 0; }
                if (wp == VK_ESCAPE) { advance_or_close(); return 0; }
                if (n > 0) {
                    GridMetrics gm = compute_grid();
                    if (wp == VK_LEFT)  m_selected_idx = std::max(0, m_selected_idx - 1);
                    if (wp == VK_RIGHT) m_selected_idx = std::min(n - 1, m_selected_idx + 1);
                    if (wp == VK_UP)    m_selected_idx = std::max(0, m_selected_idx - gm.cols);
                    if (wp == VK_DOWN)  m_selected_idx = std::min(n - 1, m_selected_idx + gm.cols);
                    InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                return 0;
            }
            case WM_COMMAND:
                switch (LOWORD(wp)) {
                    case kBtnAccept:
                        accept_selected();
                        return 0;
                    case kBtnSkip:
                        advance_or_close();
                        return 0;
                    case kBtnSkipAll:
                        ArtDownloader::get().clear_pending_reviews();
                        m_has_current = false;
                        DestroyWindow(m_hwnd);
                        return 0;
                }
                break;
            case WM_CLOSE:
                ArtDownloader::get().clear_pending_reviews();
                m_has_current = false;
                DestroyWindow(m_hwnd);
                return 0;
            case WM_DESTROY:
                discard_d2d();
                m_previews.clear();
                m_has_current = false;
                m_hwnd = nullptr;
                return 0;
        }
        return DefWindowProcW(m_hwnd, msg, wp, lp);
    }

    HWND m_hwnd = nullptr;
    HWND m_btn_accept = nullptr;
    HWND m_btn_skip = nullptr;
    HWND m_btn_skip_all = nullptr;
    HFONT m_btn_font = nullptr;
    UINT m_dpi = 96;
    bool m_is_dark = false;

    bool m_has_current = false;
    PendingMatchReview m_current;
    std::vector<DecodedPreview> m_previews;
    int m_selected_idx = 0;
    int m_hover_idx = -1;

    ComPtr<ID2D1HwndRenderTarget> m_rt;
    ComPtr<ID2D1SolidColorBrush> m_brush;
    ComPtr<IDWriteTextFormat> m_fmt_title;
    ComPtr<IDWriteTextFormat> m_fmt_name;
    ComPtr<IDWriteTextFormat> m_fmt_sub;
};

} // namespace

void notify_match_picker_available() {
    MatchPickerWindow::get().on_new_review_available();
}

} // namespace colorfacet
