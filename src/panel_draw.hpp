#pragma once
#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <algorithm>
#include <string>
#include <stdexcept>
#include <vector>

namespace ui {
using Microsoft::WRL::ComPtr;
using Box = D2D1_RECT_F;
using Color = D2D1::ColorF;

inline Color rgb(COLORREF c) {
    return Color(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f);
}

inline float brightness(Color c) {
    return .299f * c.r + .587f * c.g + .114f * c.b;
}

inline Color mix(Color a, Color b, float t) {
    return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t);
}

struct Theme {
    Color bg{0xf3f3f3}, card{0xffffff}, ink{0x1a1a1a}, muted{0x616161}, edge{0xe2e2e2}, accent{0x0067c0},
        onAccent{0xffffff};

    void update(HWND hwnd) {
        HIGHCONTRAST contrast{};
        contrast.cbSize = sizeof contrast;
        SystemParametersInfo(SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0);
        DWORD light = 1, bytes = sizeof light;
        RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
        BOOL dark = !light;
        *this = Theme{};
        if (contrast.dwFlags & HCF_HIGHCONTRASTON) {
            bg = card = rgb(GetSysColor(COLOR_WINDOW));
            ink = muted = edge = rgb(GetSysColor(COLOR_WINDOWTEXT));
            accent = rgb(GetSysColor(COLOR_HIGHLIGHT));
            onAccent = rgb(GetSysColor(COLOR_HIGHLIGHTTEXT));
            dark = brightness(bg) < .5f;
        } else {
            DWORD color = 0;
            BOOL opaque = FALSE;
            if (SUCCEEDED(DwmGetColorizationColor(&color, &opaque)))
                accent = Color(color & 0xffffff);
            if (dark) {
                bg = Color(0x202020);
                card = Color(0x2d2d2d);
                edge = Color(0x414141);
                ink = Color(0xf5f5f5);
                muted = Color(0xbdbdbd);
                if (brightness(accent) < .62f)
                    accent = mix(accent, ink, .48f);
            } else if (brightness(accent) > .57f)
                accent = mix(accent, ink, .36f);
            onAccent = brightness(accent) > .52f ? Color(0x101010) : Color(0xffffff);
        }
        if (FAILED(DwmSetWindowAttribute(hwnd, 20, &dark, sizeof dark)))
            DwmSetWindowAttribute(hwnd, 19, &dark, sizeof dark);
        int backdrop = (contrast.dwFlags & HCF_HIGHCONTRASTON) ? 1 : 2;
        DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof backdrop);
    }
};

// Bind a single DC target to each native control only while it needs repainting.
class Canvas {
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1DCRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IDWriteTextFormat> fonts[5];

    static void check(HRESULT hr) {
        if (FAILED(hr))
            throw std::runtime_error("Cannot initialize Windows graphics");
    }

    ID2D1Brush* paint(Color color) {
        brush->SetColor(color);
        return brush.Get();
    }

  public:
    enum Font { Small, Body, Bold, Heading, Icon };

    Canvas() {
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        constexpr float sizes[]{12, 14, 14, 20, 17};
        for (int i = 0; i < 5; ++i) {
            auto& font = fonts[i];
            check(write->CreateTextFormat(
                i == Icon ? L"Segoe MDL2 Assets" : L"Segoe UI", nullptr,
                i == Bold || i == Heading ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, sizes[i], L"zh-cn", &font));
            font->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            font->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            ComPtr<IDWriteInlineObject> ellipsis;
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            if (SUCCEEDED(write->CreateEllipsisTrimmingSign(font.Get(), &ellipsis)))
                font->SetTrimming(&trim, ellipsis.Get());
        }
    }

    void release() {
        brush.Reset();
        target.Reset();
    }

    void begin(HDC dc, RECT area, float scale, Color background) {
        if (!target) {
            auto props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            check(factory->CreateDCRenderTarget(&props, &target));
            check(target->CreateSolidColorBrush(background, &brush));
        }
        check(target->BindDC(dc, &area));
        target->SetDpi(96 * scale, 96 * scale);
        target->BeginDraw();
        target->Clear(background);
    }

    void end(HWND h) {
        if (FAILED(target->EndDraw())) {
            release();
            InvalidateRect(h, nullptr, FALSE);
        }
    }

    void rect(Box r, float radius, Color fill, Color border, float stroke = 1) {
        auto shape = D2D1::RoundedRect(r, radius, radius);
        target->FillRoundedRectangle(shape, paint(fill));
        if (stroke)
            target->DrawRoundedRectangle(shape, paint(border), stroke);
    }

    void text(const std::wstring& s, Box r, Color color, Font kind = Body, bool center = false) {
        auto& font = fonts[kind];
        font->SetTextAlignment(center ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        target->DrawText(s.data(), UINT32(s.size()), font.Get(), r, paint(color),
                         D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }

    void image(HBITMAP bitmap, Box r) {
        BITMAP bm{};
        if (!GetObject(bitmap, sizeof bm, &bm) || !bm.bmWidth || !bm.bmHeight)
            return;
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), bm.bmWidth, -bm.bmHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        std::vector<DWORD> pixels(size_t(bm.bmWidth) * bm.bmHeight);
        HDC dc = GetDC(nullptr);
        int lines = GetDIBits(dc, bitmap, 0, bm.bmHeight, pixels.data(), &info, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
        if (!lines)
            return;
        ComPtr<ID2D1Bitmap> img;
        auto props =
            D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        if (FAILED(target->CreateBitmap(D2D1::SizeU(bm.bmWidth, bm.bmHeight), pixels.data(), bm.bmWidth * 4,
                                        props, &img)))
            return;
        float fit = std::max((r.right - r.left) / bm.bmWidth, (r.bottom - r.top) / bm.bmHeight);
        float x = (bm.bmWidth - (r.right - r.left) / fit) / 2,
              y = (bm.bmHeight - (r.bottom - r.top) / fit) / 2;
        target->DrawBitmap(img.Get(), r, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR,
                           D2D1::RectF(x, y, bm.bmWidth - x, bm.bmHeight - y));
    }
};
} // namespace ui
