// Direct2D and DirectWrite helpers for the launcher's window (ui.cpp). One Canvas per render target.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite_3.h>
#include <wincodec.h>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace ui {
template <class T> struct Ref {
    T* p = nullptr;
    Ref() = default;
    ~Ref() { reset(); }
    Ref(const Ref&) = delete;
    Ref(Ref&& o) noexcept : p(o.p) { o.p = nullptr; }
    Ref& operator=(Ref&& o) noexcept { std::swap(p, o.p); return *this; }
    T** put() { reset(); return &p; }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct Color { float r, g, b, a; };
constexpr Color hex(unsigned rgb, float a = 1) { return {(rgb >> 16 & 255) / 255.f, (rgb >> 8 & 255) / 255.f, (rgb & 255) / 255.f, a}; }
constexpr Color white(float a) { return {1, 1, 1, a}; }
constexpr Color kBack = hex(0x0b0c0e), kInk = hex(0xf6f6f4), kDim = hex(0xa3a6ac), kSoft = hex(0xc9cbcf), kBlue = hex(0x0055ff);

struct Rect {
    float x = 0, y = 0, w = 0, h = 0;
    float right() const { return x + w; }
    float bottom() const { return y + h; }
    bool has(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    Rect inset(float d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
    D2D1_RECT_F d2d() const { return {x, y, x + w, y + h}; }
};

enum class Face { text, medium, title };
struct Style { Face face; float size, line; };
constexpr Style kText{Face::text, 15, 22.5f}, kMedium{Face::medium, 15, 22.5f}, kSmall{Face::text, 14, 21}, kSmallMedium{Face::medium, 14, 21},
                kNote{Face::text, 13.5f, 19}, kHead{Face::title, 30, 32}, kBig{Face::title, 62, 65}, kGo{Face::title, 30, 32}, kSay{Face::text, 16, 24},
                kVersion{Face::title, 15, 22.5f};

struct Pixels { unsigned w = 0, h = 0; std::vector<uint8_t> bgra; };   // premultiplied

// An image file as pixels, no larger than needed to cover max_w x max_h (0: as it is).
inline bool load_image(const std::wstring& file, unsigned max_w, unsigned max_h, Pixels& out) {
    Ref<IWICImagingFactory> f; Ref<IWICBitmapDecoder> d; Ref<IWICBitmapFrameDecode> frame; Ref<IWICFormatConverter> c; Ref<IWICBitmapScaler> s;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put()))) ||
        FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, d.put())) ||
        FAILED(d->GetFrame(0, frame.put()))) return false;
    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || !w || !h || w > 16384 || h > 16384) return false;
    IWICBitmapSource* source = frame.p;
    if (max_w && max_h && w > max_w && h > max_h) {
        const double k = std::max((double)max_w / w, (double)max_h / h);
        w = std::max(1u, (unsigned)(w * k + .5)); h = std::max(1u, (unsigned)(h * k + .5));
        if (FAILED(f->CreateBitmapScaler(s.put())) || FAILED(s->Initialize(source, w, h, WICBitmapInterpolationModeFant))) return false;
        source = s.p;
    }
    if (FAILED(f->CreateFormatConverter(c.put())) ||
        FAILED(c->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    out.w = w; out.h = h; out.bgra.resize((size_t)w * h * 4);
    return SUCCEEDED(c->CopyPixels(nullptr, w * 4, (UINT)out.bgra.size(), out.bgra.data()));
}

// Fonts and shapes: made once, for any render target.
struct Shared2D {
    Ref<ID2D1Factory> d2d;
    Ref<IDWriteFactory> write;
    Ref<IDWriteFontCollection1> fonts;   // Archivo from the exe; without it Segoe UI
    Ref<IDWriteInMemoryFontFileLoader> loader;
    Ref<IDWriteFactory5> write5;
    Ref<ID2D1StrokeStyle> round;
    Ref<ID2D1PathGeometry> logo[3], play, tick, mark;
    std::map<std::pair<int, float>, Ref<IDWriteTextFormat>> formats;

    ~Shared2D() {
        formats.clear(); fonts.reset();
        if (write5 && loader) write5->UnregisterFontFileLoader(loader.p);
    }
    bool make() {
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d.put())) ||
            FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(write.put())))) return false;
        make_fonts();
        d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
                               nullptr, 0, round.put());
        // assets/branding: the PT5 mark, as in the mock-up.
        logo[0] = shape(L"M235 435H575C622 437 642 462 632 497L592 590C575 627 545 646 505 646H266L220 752H92L176 560H488C504 558 515 535 515 528Q514 521 506 521H193Z");
        logo[1] = shape(L"M664 435H1100L1063 521H895L797 752H671L771 521H626Z");
        logo[2] = shape(L"M948 668H1131L1116 703H977L967 725H1078C1100 727 1110 745 1104 762L1090 795C1078 820 1050 833 1022 833H870L888 794H1030C1042 793 1053 775 1054 768Q1053 762 1046 761H905Z");
        play = shape(L"M2.2 0.9C1.3 0.3 0 0.9 0 2.1L0 19.9C0 21.1 1.3 21.7 2.2 21.1L17.8 12.2C18.8 11.6 18.8 10.4 17.8 9.8Z");
        tick = shape(L"M1.5 6.5L5.1 10.1L12.4 2");
        mark = shape(L"M5.2 8.2L7.2 10.2L10.9 6.2");
        return true;
    }
    void make_fonts() {
        if (FAILED(write->QueryInterface(IID_PPV_ARGS(write5.put())))) return;
        Ref<IDWriteFontSetBuilder1> set_builder; Ref<IDWriteFontSet> set;
        if (FAILED(write5->CreateInMemoryFontFileLoader(loader.put())) || FAILED(write5->RegisterFontFileLoader(loader.p))) { loader.reset(); return; }
        if (FAILED(write5->CreateFontSetBuilder(set_builder.put()))) return;
        for (int id : {201, 202, 203}) {
            const HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
            const HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
            Ref<IDWriteFontFile> file;
            if (!g || FAILED(loader->CreateInMemoryFontFileReference(write5.p, LockResource(g), SizeofResource(nullptr, r), nullptr, file.put())) ||
                FAILED(set_builder->AddFontFile(file.p))) return;
        }
        if (SUCCEEDED(set_builder->CreateFontSet(set.put()))) write5->CreateFontCollectionFromFontSet(set.p, fonts.put());
    }
    // The few path commands the shapes above use, all absolute.
    Ref<ID2D1PathGeometry> shape(const wchar_t* path) {
        Ref<ID2D1PathGeometry> g; Ref<ID2D1GeometrySink> s;
        if (FAILED(d2d->CreatePathGeometry(g.put())) || FAILED(g->Open(s.put()))) return g;
        float x = 0, y = 0; bool open = false; wchar_t c = 0;
        const wchar_t* p = path;
        const auto number = [&] { wchar_t* e; while (*p == L' ' || *p == L',') ++p; const float v = wcstof(p, &e); p = e; return v; };
        while (*p) {
            if (*p == L' ') { ++p; continue; }
            if (iswalpha(*p)) c = *p++;
            if (c == L'M') { x = number(); y = number(); s->BeginFigure({x, y}, D2D1_FIGURE_BEGIN_FILLED); open = true; }
            else if (c == L'L') { x = number(); y = number(); s->AddLine({x, y}); }
            else if (c == L'H') { x = number(); s->AddLine({x, y}); }
            else if (c == L'C') { D2D1_BEZIER_SEGMENT b; b.point1 = {number(), 0}; b.point1.y = number(); b.point2 = {number(), 0}; b.point2.y = number();
                                  x = number(); y = number(); b.point3 = {x, y}; s->AddBezier(b); }
            else if (c == L'Q') { D2D1_QUADRATIC_BEZIER_SEGMENT q; q.point1 = {number(), 0}; q.point1.y = number(); x = number(); y = number(); q.point2 = {x, y}; s->AddQuadraticBezier(q); }
            else if (c == L'Z') { s->EndFigure(D2D1_FIGURE_END_CLOSED); open = false; c = 0; }
            else break;
        }
        if (open) s->EndFigure(D2D1_FIGURE_END_OPEN);
        s->Close();
        return g;
    }
    const wchar_t* fallback_family() {
        static std::wstring family;
        static bool probed = false;
        if (!probed) {
            probed = true;
            family = L"Segoe UI";
            Ref<IDWriteFontCollection> sys;
            if (SUCCEEDED(write->GetSystemFontCollection(sys.put(), FALSE)) && sys) {
                for (const wchar_t* name : {L"Segoe UI", L"Arial", L"Liberation Sans", L"DejaVu Sans", L"Tahoma", L"Noto Sans"}) {
                    UINT32 idx = 0; BOOL exists = FALSE;
                    if (SUCCEEDED(sys->FindFamilyName(name, &idx, &exists)) && exists) { family = name; break; }
                }
            }
        }
        return family.c_str();
    }
    IDWriteTextFormat* format(const Style& s) {
        auto& f = formats[{(int)s.face, s.size}];
        if (!f) {
            const wchar_t* names[] = {L"PT5 Archivo Text", L"PT5 Archivo Medium", L"PT5 Archivo Title"};
            const DWRITE_FONT_WEIGHT weights[] = {DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_WEIGHT_SEMI_BOLD};
            write->CreateTextFormat(fonts ? names[(int)s.face] : fallback_family(), fonts.p, fonts ? DWRITE_FONT_WEIGHT_NORMAL : weights[(int)s.face],
                                    DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, s.size, L"en-us", f.put());
        }
        return f.p;
    }
};

enum class Align { left, right, center };

struct Canvas {
    Shared2D& s;
    ID2D1RenderTarget* rt = nullptr;     // borrowed
    Ref<ID2D1SolidColorBrush> brush;
    std::map<int, Ref<ID2D1GradientStopCollection>> stops;
    std::unordered_map<std::wstring, Ref<ID2D1Bitmap>> bitmaps;   // button symbols, by file
    std::unordered_map<std::wstring, Ref<IDWriteTextLayout>> layouts;
    float alpha = 1;                     // of everything drawn next
    explicit Canvas(Shared2D& shared) : s(shared) {}

    void target(ID2D1RenderTarget* t) {
        rt = t; brush.reset(); stops.clear(); bitmaps.clear();
        if (!rt) return;
        rt->CreateSolidColorBrush(D2D1::ColorF(0), brush.put());
        rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    }
    ID2D1Brush* paint(Color c) { brush->SetColor(D2D1::ColorF(c.r, c.g, c.b, c.a * alpha)); return brush.p; }

    void fill(const Rect& r, Color c, float radius = 0) {
        if (radius > 0) rt->FillRoundedRectangle({r.d2d(), radius, radius}, paint(c)); else rt->FillRectangle(r.d2d(), paint(c));
    }
    void frame(const Rect& r, Color c, float radius, float width) {   // drawn inside r
        const Rect i = r.inset(width / 2);
        rt->DrawRoundedRectangle({i.d2d(), radius - width / 2, radius - width / 2}, paint(c), width);
    }
    void line(float x0, float y0, float x1, float y1, Color c, float width) { rt->DrawLine({x0, y0}, {x1, y1}, paint(c), width, s.round.p); }
    void circle(float x, float y, float r, Color c) { rt->FillEllipse({{x, y}, r, r}, paint(c)); }
    void ring(float x, float y, float r, Color c, float width) { rt->DrawEllipse({{x, y}, r, r}, paint(c), width); }
    void shape(ID2D1Geometry* g, float x, float y, float scale, Color c, float stroke = 0) {
        if (!g) return;
        D2D1_MATRIX_3X2_F old; rt->GetTransform(&old);
        rt->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(x, y) * old);
        if (stroke > 0) rt->DrawGeometry(g, paint(c), stroke, s.round.p); else rt->FillGeometry(g, paint(c));
        rt->SetTransform(old);
    }
    // A shade between two points; list: position, alpha pairs of one colour.
    void shade(const Rect& r, int id, Color c, std::initializer_list<std::pair<float, float>> list, float x0, float y0, float x1, float y1, float a = 1) {
        auto& stop = stops[id];
        if (!stop) {
            std::vector<D2D1_GRADIENT_STOP> v;
            for (const auto& [at, al] : list) v.push_back({at, D2D1::ColorF(c.r, c.g, c.b, al)});
            rt->CreateGradientStopCollection(v.data(), (UINT)v.size(), D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, stop.put());
        }
        Ref<ID2D1LinearGradientBrush> b;
        if (!stop || FAILED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({x0, y0}, {x1, y1}), stop.p, b.put()))) return;
        b->SetOpacity(alpha * a);
        rt->FillRectangle(r.d2d(), b.p);
    }
    // Text layouts are kept: most words are the same in every picture.
    IDWriteTextLayout* layout(std::wstring_view t, const Style& st, float width, bool wrap) {
        std::wstring key = std::to_wstring((int)st.face) + L"/" + std::to_wstring((int)(st.size * 10)) + L"/" + std::to_wstring((int)(width * 4)) + (wrap ? L"w" : L"-");
        key += t;
        if (layouts.size() > 500) layouts.clear();
        auto& l = layouts[key];
        if (!l) {
            if (FAILED(s.write->CreateTextLayout(t.data(), (UINT32)t.size(), s.format(st), std::max(width, 1.f), 10000, l.put()))) return nullptr;
            l->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_EMERGENCY_BREAK : DWRITE_WORD_WRAPPING_NO_WRAP);
            l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, st.line, st.line / 2 + st.size * .334f);
            if (st.face == Face::title && st.size > 20) {
                Ref<IDWriteTextLayout1> l1;
                if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(l1.put())))) l1->SetCharacterSpacing(0, -.018f * st.size, 0, {0, (UINT32)t.size()});
            }
            if (!wrap) {
                DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                Ref<IDWriteInlineObject> sign;
                if (SUCCEEDED(s.write->CreateEllipsisTrimmingSign(l.p, sign.put()))) l->SetTrimming(&trim, sign.p);
            }
        }
        return l.p;
    }
    float width(std::wstring_view t, const Style& st) {
        auto* l = layout(t, st, 4000, false); DWRITE_TEXT_METRICS m{};
        if (l) l->GetMetrics(&m);
        return std::ceil(m.widthIncludingTrailingWhitespace);
    }
    float height(std::wstring_view t, const Style& st, float w) {
        auto* l = layout(t, st, w, true); DWRITE_TEXT_METRICS m{};
        if (l) l->GetMetrics(&m);
        return m.lineCount * st.line;
    }
    // One line, vertically centred on cy; cut with an ellipsis at max. Returns its width.
    float text(std::wstring_view t, const Style& st, float x, float cy, Color c, float max = 4000, Align a = Align::left) {
        if (t.empty()) return 0;
        const float w = std::min(width(t, st), max);
        auto* l = layout(t, st, w + 1, false);
        if (l) rt->DrawTextLayout({a == Align::left ? x : a == Align::right ? x - w : x - w / 2, cy - st.line / 2}, l, paint(c));
        return w;
    }
    void paragraph(std::wstring_view t, const Style& st, float x, float y, float w, Color c) {
        if (auto* l = layout(t, st, w, true)) rt->DrawTextLayout({x, y}, l, paint(c));
    }
    ID2D1Bitmap* bitmap(const Pixels& p) {
        ID2D1Bitmap* b = nullptr;
        if (p.w && SUCCEEDED(rt->CreateBitmap({p.w, p.h}, p.bgra.data(), p.w * 4, D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &b))) return b;
        return nullptr;
    }
    void image(ID2D1Bitmap* b, const Rect& to, float a, const Rect* from = nullptr) {
        if (!b || a * alpha <= .003f) return;
        const D2D1_RECT_F source = from ? from->d2d() : D2D1_RECT_F{};
        rt->DrawBitmap(b, to.d2d(), a * alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, from ? &source : nullptr);
    }
    // A button symbol from assets/glyphs/kenney.
    void symbol(const std::wstring& folder, const std::wstring& name, float x, float y, float size, float a = 1) {
        auto it = bitmaps.find(name);
        if (it == bitmaps.end()) {
            Pixels p; Ref<ID2D1Bitmap> b;
            if (load_image(folder + L"\\" + name + L".png", 0, 0, p)) {
                // Half the pack's 128 pixels: a plain 2x2 average keeps the edges clean at the small sizes used here.
                if (p.w >= 128 && size * dpi <= 64) {
                    Pixels q; q.w = p.w / 2; q.h = p.h / 2; q.bgra.resize((size_t)q.w * q.h * 4);
                    for (unsigned j = 0; j < q.h; ++j) for (unsigned i = 0; i < q.w; ++i) for (int c = 0; c < 4; ++c) {
                        const auto at = [&](unsigned dx, unsigned dy) { return (unsigned)p.bgra[((size_t)(j * 2 + dy) * p.w + i * 2 + dx) * 4 + c]; };
                        q.bgra[((size_t)j * q.w + i) * 4 + c] = (uint8_t)((at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1) + 2) / 4);
                    }
                    p = std::move(q);
                }
                *b.put() = bitmap(p);
            }
            it = bitmaps.emplace(name, std::move(b)).first;
        }
        image(it->second.p, {x, y, size, size}, a);
    }
    float dpi = 1;                       // pixels per unit
    void clip(const Rect& r) { rt->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
    void unclip() { rt->PopAxisAlignedClip(); }
};
}
