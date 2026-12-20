#include "test.h"
#include "core/numeric.h"
#include "core/utf.h"
#include "io/session.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include <clocale>
#include <cmath>
#include <limits>
using namespace px;

void test_core() {
    px::Text error;
    CHECK(asciiLower(Text("MµA_Ω.CSV")) == "mµa_Ω.csv");
    CHECK(asciiEqual("DataName", "dATAnAME") && !asciiEqual("Id", "Ids") && !asciiEqual("µ", "μ"));
    constexpr std::string_view sample = "aµ界😀";
    CHECK(validUtf8("sheet1: µA, 42 界 😀 end"));
    CHECK(!validUtf8("sheet1: µA, 42 \x80") && !validUtf8("sheet1: \xe2\x82"));
    for (size_t boundary : {0u, 1u, 3u, 6u, 10u}) {
        CHECK(utf8Floor(sample, boundary) == boundary && utf8Ceil(sample, boundary) == boundary);
    }
    CHECK(utf8Floor(sample, 2) == 1 && utf8Ceil(sample, 2) == 3);
    CHECK(utf8Floor(sample, 5) == 3 && utf8Ceil(sample, 4) == 6);
    CHECK(utf8Floor(sample, 9) == 6 && utf8Ceil(sample, 7) == sample.size());
    double d = 0;
    CHECK(parseNumber("  +1.2345678901234567 \n", d) && d == 1.2345678901234567);
    CHECK(parseNumber(number(d), d) && d == 1.2345678901234567);
    CHECK(!parseNumber("1,5", d) && !parseNumber("nan", d) && !parseNumber("1e309", d));
    CHECK(parseNumber("\t+.5E+1\r", d) && d == 5);
    for (auto bad : {"+", "+-1", "++1", " + 1", "1e", "1.0px", "0x10", "0x1p2", "nan", "inf", "-inf", "1e400",
                     "1e-400", "-1e-999"}) {
        CHECK(!parseNumber(bad, d) && d == 5);
    }
    CHECK(parseNumber("+1.25e-3", d) && d == .00125);
    CHECK(parseNumber("+.5", d) && d == .5);
    CHECK(parseNumber("1e-315", d) && d == 1e-315 && std::fpclassify(d) == FP_SUBNORMAL);
    CHECK(parseNumber("1.7976931348623157e308", d) && d == std::numeric_limits<double>::max());
    auto roundTrip = [&](double v) {
        CHECK(parseNumber(number(v), d) && d == v && std::signbit(d) == std::signbit(v));
        const auto brief = formatNumber(v, 15);
        CHECK(number(v) == (parseNumber(brief, d) && d == v ? brief : formatNumber(v, 17)));
        Text serialized;
        appendNumber(serialized, v, error);
        CHECK(serialized == number(v));
        CHECK(error.empty() && parseNumber(serialized, d) && d == v && std::signbit(d) == std::signbit(v));
    };
    for (double v : {std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::max(),
                     std::nextafter(1., 0.), std::nextafter(1., 2.), std::numeric_limits<double>::min(),
                     std::nextafter(std::numeric_limits<double>::min(), 0.), .2, 0.}) {
        roundTrip(v);
        roundTrip(-v);
    }
    for (int exponent = -323; exponent <= 308; ++exponent) {
        const double power = std::pow(10., exponent);
        for (double v : {std::nextafter(power, 0.), power, std::nextafter(power, INFINITY)}) {
            roundTrip(v);
            roundTrip(-v);
        }
    }
    const Text previousLocale = std::setlocale(LC_NUMERIC, nullptr);
    CHECK(std::setlocale(LC_NUMERIC, "German_Germany.1252"));
    CHECK(std::string_view(std::localeconv()->decimal_point) == ",");
    CHECK(parseNumber("+12.5", d) && d == 12.5 && !parseNumber("12,5", d));
    CHECK(number(d) == "12.5" && formatNumber(d, 3) == "12.5");
    CHECK(formatNumber(d, 4, NumberStyle::padded) == "12.50");
    CHECK(formatNumber(d, 3, NumberStyle::fixed) == "12.500");
    CHECK(formatNumber(2.5, 1) == "2" && formatNumber(3.5, 1) == "4");
    CHECK(number(-0.) == "-0" && number(999999999999999.) == "999999999999999");
    CHECK(std::setlocale(LC_NUMERIC, previousLocale.c_str()));
    CHECK(number(0.30000000000000004) == "0.30000000000000004");
    CHECK(number(0.0001) == "0.0001" && number(100000) == "100000");
    CHECK(formatNumber(12.3456, 4) == "12.35");
    px::Vector<Point> xy = {{1, 3}, {2, 5}, {3, 7}};
    auto fit = regress(xy);
    CHECK(fit.slope == 2 && fit.intercept == 1 && fit.r2 == 1 && fit.variance == 0);
    CHECK(std::abs(regress(xy, true).slope - 34.0 / 14) < 1e-12);
    RegressionPrefix prefix, slopes;
    Vector<Point> offset;
    offset.reserve(80);
    for (int i = 0; i < 80; ++i) {
        offset.push_back({1e8 + .003 * i, 1e-7 * (i + (i % 3) * .01)});
        const auto grown = prefix.extend(offset);
        const double slope = slopes.extendSlope(offset);
        CHECK(i ? slope == grown.slope : !std::isfinite(slope));
        if (i < 2) continue;
        const auto single = regress(offset);
        CHECK(grown.slope == single.slope && grown.intercept == single.intercept && grown.r2 == single.r2 &&
              grown.variance == single.variance);
    }
    const auto copy = offset;
    CHECK(!std::isfinite(prefix.extend(copy).slope));
    CHECK(!std::isfinite(slopes.extendSlope(copy)));
    CHECK(!std::isfinite(slopes.extendSlope(std::span(offset).first(2))));
    CHECK(prefix.extend(offset).slope == regress(offset).slope);
    CHECK(quantile({2, 0, 3, 1}, 0.25) == 0.75 && quantile({2, 0, 3, 1}, 0.75) == 2.25);
    const auto wide = wideText("試料 µ Φ 🧪", error);
    CHECK(error.empty() && !wide.empty() && wide.back() == L'\0');
    CHECK(narrowPath({wide.data(), wide.size() - 1}, error) == "試料 µ Φ 🧪");
    CHECK(wideText("\xed\xa0\x80", error).empty() && error == invalidUnicode);
    error.clear();
    CHECK(narrowPath(std::wstring(1, wchar_t(0xd800)), error).empty() && error == invalidUnicode);
    auto unicodeJson = parseJson("{\"key\":[null,true,false,\"\\uD83E\\uDDEA\"]}", error);
    CHECK(unicodeJson.find("key") && unicodeJson.find("key")->children.at(3).text == "🧪");
    for (auto bad : {"01", "1e", "1e999", "[1,]", "{\"x\":1,\"x\":2}", "\"\\ud800\"", "{} tail"}) {
        CHECK(parseJson(bad, error).kind == Json::Null && !error.empty());
    }
    error.clear();
    CHECK(sha256("abc", error) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}
void test_session() {
    px::Text error;
    auto s = readSession(
        R"({"version":2,"future":true,"cohorts":[{"name":"C","geometry":{"widthUm":100,"ci":8.0625,"ciSource":"Manual"},"substrates":[{"name":"S","devices":[{"name":"D","geometry":{"lengthUm":10},"files":[{"path":"a.csv","futureFile":3}],"overrides":[{"metric":"VT","branch":"Forward","xMin":-10,"xMax":-2,"source":"a.csv","sweep":"a.csv"}]}]}]}]})",
        error);
    auto encoded = writeSession(s, error);
    auto copy = readSession(encoded, error);
    CHECK(writeSession(copy, error) == encoded);
    const auto& cohort = copy.cohorts.at(0);
    const auto& dev = cohort.substrates.at(0).devices.at(0);
    auto futureFile = parseJson("{" + dev.files[0].extra + "}", error);
    CHECK(futureFile.find("futureFile")->scalar == 3 &&
          parseJson(encoded, error).find("future")->kind == Json::True);
    auto geometry = inheritGeometry(cohort.geometry, dev.geometry);
    CHECK(geometry.lengthUm == 10 && geometry.ci == 8.0625 && geometry.widthUm == 100);
    CHECK(dev.overrides[0].source == "a.csv" && dev.overrides[0].sweep == "a.csv");
    auto incomplete = encoded;
    constexpr std::string_view field = R"(,"sweep":"a.csv")";
    const auto sweep = incomplete.find(field);
    CHECK(sweep != Text::npos);
    incomplete.erase(sweep, field.size());
    CHECK(readSession(incomplete, error).cohorts.empty() && error.find("sweep") != Text::npos);
    auto unnamed = s;
    unnamed.cohorts.front().substrates.front().devices.front().overrides.front().sweep.clear();
    const auto explicitScope = writeSession(unnamed, error);
    CHECK(error.empty() && explicitScope.find(R"("sweep":"")") != Text::npos);
    auto roundTrip = readSession(explicitScope, error);
    CHECK(error.empty() && writeSession(roundTrip, error) == explicitScope);
    auto rejectPath = [](const px::Text&, const void*, px::Text& why) -> px::Text {
        why = "Path conversion failed";
        return {};
    };
    CHECK(writeSession(s, error, rejectPath).empty() && error == "Path conversion failed");
    CHECK(readSession(R"({"version":2,"cohorts":false})", error).cohorts.empty() &&
          error == "Unexpected JSON value type for field cohorts");
    auto& window = s.cohorts[0].substrates[0].devices[0].overrides[0];
    for (auto key : {"VT", "SS", "g_ohmic", "gds", "TLM"}) {
        window.metric = key;
        window.xMin = -3.141592653589793;
        window.xMax = std::nextafter(window.xMin, 0.);
        auto bytes = writeSession(s, error);
        CHECK(error.empty());
        auto reopened = readSession(bytes, error);
        CHECK(error.empty());
        const auto& saved = reopened.cohorts.at(0).substrates.at(0).devices.at(0).overrides.at(0);
        CHECK(saved.xMin == window.xMin && saved.xMax == window.xMax && saved.metric == key);
        window.xMax = window.xMin;
        CHECK(writeSession(s, error).empty() && error.find("bounds") != Text::npos);
    }
    auto nested = readSession(
        R"({"version":2,"cohorts":[{"name":"A","substrates":[{"name":"S","devices":[{"name":"D","files":[],"geometry":{"future":{"":[null,"☃"]}}},{"name":"E","files":[]}]}]},{"name":"B","substrates":[{"name":"S","devices":[{"name":"D","files":[]}]}]}]})",
        error);
    auto fromNested = readSession(writeSession(nested, error), error);
    CHECK(fromNested.cohorts.size() == 2 && fromNested.cohorts[0].substrates[0].devices.size() == 2);
    CHECK(fromNested.cohorts[0].substrates[0].devices[0].geometry.extra == "\"future\":{\"\":[null,\"☃\"]}");
    for (
        auto duplicate :
        {R"({"version":2,"cohorts":[{"name":"A","substrates":[]},{"name":"A","substrates":[]}]})",
         R"({"version":2,"cohorts":[{"name":"C","substrates":[{"name":"A","devices":[]},{"name":"A","devices":[]}]}]})",
         R"({"version":2,"cohorts":[{"name":"C","substrates":[{"name":"S","devices":[{"name":"A","files":[]},{"name":"A","files":[]}]}]}]})"}) {
        CHECK(readSession(duplicate, error).cohorts.empty() && error.starts_with("Duplicate session name"));
    }
}
