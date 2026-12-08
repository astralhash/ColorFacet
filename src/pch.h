#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <foobar2000/SDK/foobar2000.h>

using Microsoft::WRL::ComPtr;

namespace colorfacet {

inline std::wstring utf8_to_wide(const char* s, size_t len = std::string::npos) {
    if (!s) return {};
    int slen = (len == std::string::npos) ? -1 : static_cast<int>(len);
    if (slen == 0) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, s, slen, nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out;
    if (slen == -1) {
        out.resize(needed - 1);
        MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), needed);
    } else {
        out.resize(needed);
        MultiByteToWideChar(CP_UTF8, 0, s, slen, out.data(), needed);
    }
    return out;
}

inline std::wstring utf8_to_wide(const std::string& s) {
    return utf8_to_wide(s.c_str(), s.size());
}

inline std::string wide_to_utf8(const wchar_t* s, size_t len = std::wstring::npos) {
    if (!s) return {};
    int slen = (len == std::wstring::npos) ? -1 : static_cast<int>(len);
    if (slen == 0) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, s, slen, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out;
    if (slen == -1) {
        out.resize(needed - 1);
        WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), needed, nullptr, nullptr);
    } else {
        out.resize(needed);
        WideCharToMultiByte(CP_UTF8, 0, s, slen, out.data(), needed, nullptr, nullptr);
    }
    return out;
}

inline std::string wide_to_utf8(const std::wstring& s) {
    return wide_to_utf8(s.c_str(), s.size());
}

inline D2D1_COLOR_F colorref_to_d2d(COLORREF cr, float alpha = 1.0f) {
    return D2D1::ColorF(
        GetRValue(cr) / 255.0f,
        GetGValue(cr) / 255.0f,
        GetBValue(cr) / 255.0f,
        alpha);
}

inline D2D1_COLOR_F blend_color(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    return D2D1::ColorF(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t);
}

inline std::wstring format_duration(double seconds) {
    if (seconds < 0.0) seconds = 0.0;
    uint64_t total = static_cast<uint64_t>(seconds + 0.5);
    uint64_t days = total / 86400;
    uint64_t hours = (total % 86400) / 3600;
    uint64_t mins = (total % 3600) / 60;
    uint64_t secs = total % 60;
    wchar_t buf[64];
    if (days > 0) {
        swprintf_s(buf, L"%llud %llu:%02llu:%02llu", days, hours, mins, secs);
    } else if (hours > 0) {
        swprintf_s(buf, L"%llu:%02llu:%02llu", hours, mins, secs);
    } else {
        swprintf_s(buf, L"%llu:%02llu", mins, secs);
    }
    return buf;
}

// Shared Direct2D / DirectWrite factories (main thread)
ID2D1Factory* get_d2d_factory();
IDWriteFactory* get_dwrite_factory();

} // namespace colorfacet
