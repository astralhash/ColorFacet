#include "pch.h"
#include "art_cache.h"
#include "art_downloader.h"

DECLARE_COMPONENT_VERSION(
    "ColorFacet",
    "1.0.0",
    "Modern 64-bit Facets / ReFacets library browser with album art thumbnails.\n"
    "Supports multi-pane cascading filtering, Text & Album Art views (Bottom/Right/No Labels),\n"
    "Ctrl+Wheel thumbnail zoom, search filtering, dark mode, and full context menus."
);

VALIDATE_COMPONENT_FILENAME("foo_colorfacet.dll");

namespace colorfacet {

namespace {
    ComPtr<ID2D1Factory> g_d2d_factory;
    ComPtr<IDWriteFactory> g_dwrite_factory;
}

ID2D1Factory* get_d2d_factory() {
    if (!g_d2d_factory) {
        D2D1_FACTORY_OPTIONS opts = {};
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), &opts,
            reinterpret_cast<void**>(g_d2d_factory.GetAddressOf()));
    }
    return g_d2d_factory.Get();
}

IDWriteFactory* get_dwrite_factory() {
    if (!g_dwrite_factory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(g_dwrite_factory.GetAddressOf()));
    }
    return g_dwrite_factory.Get();
}

class colorfacet_initquit : public initquit {
public:
    void on_init() override {
        INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES };
        InitCommonControlsEx(&icc);
        ArtCache::get().start();
        ArtDownloader::get().start();
    }

    void on_quit() override {
        ArtDownloader::get().stop();
        ArtCache::get().stop();
        g_dwrite_factory.Reset();
        g_d2d_factory.Reset();
    }
};

static initquit_factory_t<colorfacet_initquit> g_colorfacet_initquit;

} // namespace colorfacet
