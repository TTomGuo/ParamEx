#include "dwrite_measurer.h"
#include "dialogs.h"
#include <dwrite_1.h>
#include <functional>
#include <wrl/client.h>

namespace px {
using Microsoft::WRL::ComPtr;
namespace {
bool require(HRESULT hr, Text& error) {
    if (SUCCEEDED(hr)) return true;
    error = "DirectWrite could not measure Studio text";
    return false;
}
} // namespace
struct DirectWriteMeasurer::Fonts {
    struct Cached {
        Text text;
        float size;
        bool bold;
        ComPtr<IDWriteTextLayout> layout;
        float advance, baseline, height;
    };
    // Four ways per hash bucket keep lookup bounded even when many labels collide.
    struct Bucket {
        Cached runs[4]{};
        size_t next = 0;
    };
    Bucket cache[256];
    ComPtr<IDWriteFactory> factory;
    ComPtr<IDWriteTypography> tabular;
};
DirectWriteMeasurer::DirectWriteMeasurer() {
    reset();
}
DirectWriteMeasurer::~DirectWriteMeasurer() = default;
float DirectWriteMeasurer::advance(std::string_view line, float size, bool bold) {
    float width = 0;
    textRuns(line, [&](std::string_view part, char script) {
        width += layout(part, script ? size * .75f : size, bold).advance;
    });
    return width;
}
void DirectWriteMeasurer::reset() {
    error.clear();
    fonts = std::make_unique<Fonts>();
    if (!require(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                     reinterpret_cast<IUnknown**>(fonts->factory.GetAddressOf())),
                 error))
        return;
    if (!require(fonts->factory->CreateTypography(&fonts->tabular), error)) return;
    require(fonts->tabular->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1}), error);
}
MeasuredText DirectWriteMeasurer::layout(std::string_view text, float size, bool bold) {
    if (!error.empty()) return {};
    const auto hash = std::hash<std::string_view>{}(text) ^ std::hash<float>{}(size) ^ size_t(bold);
    auto& bucket = fonts->cache[hash % std::size(fonts->cache)];
    for (const auto& run : bucket.runs)
        if (run.layout && run.size == size && run.bold == bold && run.text == text)
            return {run.layout.Get(), run.advance, run.baseline, run.height};
    auto u = wideText(text, error);
    if (!error.empty()) return {};
    auto length = static_cast<UINT32>(u.size() - 1);
    ComPtr<IDWriteTextFormat> format;
    auto weight = !bold        ? DWRITE_FONT_WEIGHT_NORMAL
                  : size >= 18 ? DWRITE_FONT_WEIGHT_BOLD
                               : DWRITE_FONT_WEIGHT_SEMI_BOLD;
    if (!require(fonts->factory->CreateTextFormat(L"Segoe UI", nullptr, weight, DWRITE_FONT_STYLE_NORMAL,
                                                  DWRITE_FONT_STRETCH_NORMAL, size, L"en-US", &format),
                 error))
        return {};
    if (!require(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP), error)) return {};
    ComPtr<IDWriteTextLayout> layout;
    if (!require(fonts->factory->CreateTextLayout(u.data(), length, format.Get(), 4096, 256, &layout), error) ||
        !require(layout->SetTypography(fonts->tabular.Get(), {0, length}), error))
        return {};
    if (bold) {
        // Some Segoe UI Semibold tnum glyphs are narrower than the other digits.
        ComPtr<IDWriteTextLayout1> spacing;
        for (UINT32 i = 0; i < length; ++i) {
            if (u[i] < L'0' || u[i] > L'9') continue;
            if (!spacing && !require(layout.As(&spacing), error)) return {};
            if (!require(spacing->SetCharacterSpacing(0, 0, size * .5625f, {i, 1}), error)) return {};
        }
    }
    DWRITE_TEXT_METRICS metrics{};
    DWRITE_LINE_METRICS line{};
    UINT32 count = 0;
    if (!require(layout->GetMetrics(&metrics), error) || !require(layout->GetLineMetrics(&line, 1, &count), error))
        return {};
    MeasuredText result{layout.Get(), metrics.widthIncludingTrailingWhitespace, line.baseline, line.height};
    auto& run = bucket.runs[bucket.next++ % std::size(bucket.runs)];
    run = {Text(text), size, bold, std::move(layout), result.advance, result.baseline, result.height};
    return result;
}
} // namespace px
