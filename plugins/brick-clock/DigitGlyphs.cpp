#include "plugins/brick-clock/DigitGlyphs.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wrl.h>

#include <algorithm>
#include <array>
#include <functional>
#include <limits>
#include <stdexcept>

namespace brickclock {
namespace {
using Microsoft::WRL::ComPtr;

void require(HRESULT result) {
    if (FAILED(result)) {
        throw std::runtime_error("cannot load brick clock digit outlines");
    }
}

// DirectWrite supplies the actual font contours. Flatten once for both drawing and debris sampling.
class ContourSink final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          ID2D1SimplifiedGeometrySink> {
public:
    explicit ContourSink(Contours& contours) : contours_(contours) {}

    void STDMETHODCALLTYPE SetFillMode(D2D1_FILL_MODE) override {}

    void STDMETHODCALLTYPE SetSegmentFlags(D2D1_PATH_SEGMENT) override {}

    void STDMETHODCALLTYPE BeginFigure(D2D1_POINT_2F point, D2D1_FIGURE_BEGIN) override {
        try {
            contours_.get().push_back({{point.x, point.y}});
        } catch (...) {
            status_ = E_OUTOFMEMORY;
        }
    }

    void STDMETHODCALLTYPE AddLines(const D2D1_POINT_2F* points, UINT32 count) override {
        if (FAILED(status_)) {
            return;
        }
        try {
            for (UINT32 i = 0; i < count; ++i) {
                contours_.get().back().push_back({points[i].x, points[i].y});
            }
        } catch (...) {
            status_ = E_OUTOFMEMORY;
        }
    }

    void STDMETHODCALLTYPE AddBeziers(const D2D1_BEZIER_SEGMENT*, UINT32) override {
        status_ = E_UNEXPECTED;
    }

    void STDMETHODCALLTYPE EndFigure(D2D1_FIGURE_END) override {}

    HRESULT STDMETHODCALLTYPE Close() override {
        return status_;
    }

private:
    std::reference_wrapper<Contours> contours_;
    HRESULT status_ = S_OK;
};

std::array<Contours, 10> flatGlyphs() {
    ComPtr<IDWriteFactory> write;
    require(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown**>(write.GetAddressOf())));
    ComPtr<IDWriteFontCollection> fonts;
    require(write->GetSystemFontCollection(&fonts));
    UINT32 familyIndex = 0;
    BOOL exists = FALSE;
    for (const auto name : {L"Arial Rounded MT Bold", L"Segoe UI Variable Display", L"Segoe UI"}) {
        require(fonts->FindFamilyName(name, &familyIndex, &exists));
        if (exists) {
            break;
        }
    }
    if (!exists) {
        throw std::runtime_error("brick clock requires a system sans serif font");
    }
    ComPtr<IDWriteFontFamily> family;
    require(fonts->GetFontFamily(familyIndex, &family));
    ComPtr<IDWriteFont> font;
    require(family->GetFirstMatchingFont(DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STRETCH_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                         &font));
    ComPtr<IDWriteFontFace> face;
    require(font->CreateFontFace(&face));
    ComPtr<ID2D1Factory> drawing;
    require(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, drawing.GetAddressOf()));

    std::array<Contours, 10> result;
    std::array<D2D1_RECT_F, 10> bounds{};
    double top = std::numeric_limits<double>::max(), bottom = std::numeric_limits<double>::lowest(), width = 0;
    for (size_t i = 0; i < result.size(); ++i) {
        const UINT32 code = UINT32('0' + i);
        UINT16 index = 0;
        require(face->GetGlyphIndices(&code, 1, &index));
        ComPtr<ID2D1PathGeometry> geometry;
        require(drawing->CreatePathGeometry(&geometry));
        ComPtr<ID2D1GeometrySink> sink;
        require(geometry->Open(&sink));
        require(face->GetGlyphRunOutline(100, &index, nullptr, nullptr, 1, FALSE, FALSE, sink.Get()));
        require(sink->Close());
        require(geometry->GetBounds(nullptr, &bounds[i]));
        auto flattened = Microsoft::WRL::Make<ContourSink>(result[i]);
        if (!flattened) {
            throw std::bad_alloc();
        }
        require(geometry->Simplify(D2D1_GEOMETRY_SIMPLIFICATION_OPTION_LINES, nullptr, .15f, flattened.Get()));
        require(flattened->Close());
        top = std::min(top, double(bounds[i].top));
        bottom = std::max(bottom, double(bounds[i].bottom));
        width = std::max(width, double(bounds[i].right - bounds[i].left));
    }
    if (width <= 0 || bottom <= top) {
        throw std::runtime_error("brick clock font has empty digit outlines");
    }
    const double scale = std::min(60 / width, 100 / (bottom - top));
    for (size_t i = 0; i < result.size(); ++i) {
        const double left = (60 - (bounds[i].right - bounds[i].left) * scale) / 2;
        for (auto& contour : result[i]) {
            for (auto& point : contour) {
                point = {left + (point.x - bounds[i].left) * scale,
                         (100 - (bottom - top) * scale) / 2 + (point.y - top) * scale};
            }
        }
    }
    return result;
}

const Contours& legacyGlyph(int digit) {
    static const std::array<Contours, 10> shapes{{
        {{{0, 0}, {60, 0}, {60, 100}, {0, 100}}, {{20, 20}, {20, 80}, {40, 80}, {40, 20}}},
        {{{8, 18}, {30, 0}, {46, 0}, {46, 82}, {60, 82}, {60, 100}, {8, 100}, {8, 82}, {26, 82}, {26, 26}, {8, 38}}},
        {{{0, 0},
          {60, 0},
          {60, 60},
          {20, 60},
          {20, 80},
          {60, 80},
          {60, 100},
          {0, 100},
          {0, 40},
          {40, 40},
          {40, 20},
          {0, 20}}},
        {{{0, 0},
          {60, 0},
          {60, 100},
          {0, 100},
          {0, 80},
          {40, 80},
          {40, 60},
          {10, 60},
          {10, 40},
          {40, 40},
          {40, 20},
          {0, 20}}},
        {{{0, 0}, {20, 0}, {20, 40}, {40, 40}, {40, 0}, {60, 0}, {60, 100}, {40, 100}, {40, 60}, {0, 60}}},
        {{{0, 0},
          {60, 0},
          {60, 20},
          {20, 20},
          {20, 40},
          {60, 40},
          {60, 100},
          {0, 100},
          {0, 80},
          {40, 80},
          {40, 60},
          {0, 60}}},
        {{{0, 0}, {60, 0}, {60, 20}, {20, 20}, {20, 40}, {60, 40}, {60, 100}, {0, 100}},
         {{20, 60}, {20, 80}, {40, 80}, {40, 60}}},
        {{{0, 0}, {60, 0}, {60, 24}, {30, 100}, {8, 100}, {38, 20}, {0, 20}}},
        {{{0, 0}, {60, 0}, {60, 100}, {0, 100}},
         {{20, 20}, {20, 40}, {40, 40}, {40, 20}},
         {{20, 60}, {20, 80}, {40, 80}, {40, 60}}},
        {{{0, 0}, {60, 0}, {60, 100}, {0, 100}, {0, 80}, {40, 80}, {40, 60}, {0, 60}},
         {{20, 20}, {20, 40}, {40, 40}, {40, 20}}},
    }};
    return shapes.at(size_t(std::clamp(digit, 0, 9)));
}

}  // namespace

const Contours& glyph(int digit, DigitFace face) {
    const auto index = size_t(std::clamp(digit, 0, 9));
    if (face == DigitFace::Flat) {
        static const auto shapes = flatGlyphs();
        return shapes[index];
    }
    return legacyGlyph(digit);
}

bool inGlyph(int digit, Point point, DigitFace face) {
    bool inside = false;
    for (const auto& contour : glyph(digit, face)) {
        for (size_t i = 0, j = contour.size() - 1; i < contour.size(); j = i++) {
            const Point a = contour[i], b = contour[j];
            if ((a.y > point.y) != (b.y > point.y) && point.x < (b.x - a.x) * (point.y - a.y) / (b.y - a.y) + a.x) {
                inside = !inside;
            }
        }
    }
    return inside;
}
}  // namespace brickclock
