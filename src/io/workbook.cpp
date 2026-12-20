#include "workbook.h"
#include "../core/numeric.h"
#include "../core/utf.h"
#include "../core/zip.h"
#include <algorithm>
#include <bit>
#include <charconv>
#include <type_traits>

namespace px {
namespace {
using View = std::string_view;
bool badXml(Text& error) {
    if (error.empty()) error = "Malformed workbook XML";
    return false;
}
size_t integer(View text, Text& error, int radix = 10) {
    size_t n = 0;
    const auto end = text.data() + text.size();
    const auto [ptr, err] = std::from_chars(text.data(), end, n, radix);
    if (err != std::errc{} || ptr != end) badXml(error);
    return n;
}
void appendDecoded(Text& out, View text, Text& error) {
    while (!text.empty()) {
        const auto i = text.find('&');
        out += text.substr(0, i);
        if (i == View::npos) break;
        const auto end = text.find(';', i + 1);
        if (end == View::npos) {
            badXml(error);
            return;
        }
        auto entity = text.substr(i + 1, end - i - 1);
        if (entity == "amp")
            out += '&';
        else if (entity == "lt")
            out += '<';
        else if (entity == "gt")
            out += '>';
        else if (entity == "quot")
            out += '"';
        else if (entity == "apos")
            out += '\'';
        else if (entity.starts_with('#')) {
            const bool hex = entity.starts_with("#x");
            size_t cp = integer(entity.substr(hex ? 2 : 1), error, hex ? 16 : 10);
            if (cp > 0x10ffff || cp == 0) {
                badXml(error);
                return;
            }
            if (!appendUtf8(out, static_cast<char32_t>(cp))) {
                error = invalidUnicode;
                return;
            }
        } else {
            badXml(error);
            return;
        }
        text.remove_prefix(end + 1);
    }
}
View local(View name) {
    const auto i = name.find(':');
    return i == name.npos ? name : name.substr(i + 1);
}
struct Event {
    enum Kind { Start, End, Content } kind;
    View name, body;
    View parent{}; // Enclosing element at start, including for self-closing tags.
    Text attr(View key, Text& error) const {
        auto rest = trimWhitespace(body);
        while (!rest.empty()) {
            const auto eq = rest.find('=');
            if (eq == rest.npos) {
                badXml(error);
                return {};
            }
            const auto k = trimWhitespace(rest.substr(0, eq));
            rest = trimWhitespace(rest.substr(eq + 1));
            if (rest.empty() || (rest.front() != '"' && rest.front() != '\'')) {
                badXml(error);
                return {};
            }
            const auto close = rest.find(rest.front(), 1);
            if (close == rest.npos) {
                badXml(error);
                return {};
            }
            if (local(k) == key) {
                Text value;
                appendDecoded(value, rest.substr(1, close - 1), error);
                return value;
            }
            rest = trimWhitespace(rest.substr(close + 1));
        }
        return {};
    }
};
// Only the OOXML subset used by worksheets is needed. Never resolve external entities.
class Xml {
    View rest, selfClose;
    Vector<View> stack;

public:
    explicit Xml(View s) : rest(s) {}
    bool next(Event& e, Text& error) {
        if (!error.empty()) return false;
        if (!selfClose.empty()) {
            e = {Event::End, selfClose, {}};
            selfClose = {};
            return true;
        }
        while (!rest.empty()) {
            if (rest.front() != '<') {
                auto text = rest.substr(0, rest.find('<'));
                rest.remove_prefix(text.size());
                e = {Event::Content, {}, text};
                return true;
            }
            if (rest.starts_with("<?") || rest.starts_with("<!--")) {
                const View terminator = rest.starts_with("<?") ? "?>" : "-->";
                const auto stop = rest.find(terminator);
                if (stop == rest.npos) return badXml(error);
                rest.remove_prefix(stop + terminator.size());
                continue;
            }
            // Reject DTDs and entity declarations. Only built-in escapes and numeric
            // references can contribute cell text, with no external entity resolution.
            if (rest.starts_with("<!")) return badXml(error);
            size_t stop = 1;
            char quote = 0;
            for (; stop < rest.size(); ++stop) {
                const char c = rest[stop];
                if (quote) {
                    if (c == quote) quote = 0;
                } else if (c == '"' || c == '\'')
                    quote = c;
                else if (c == '>')
                    break;
            }
            if (stop == rest.size()) return badXml(error);
            auto tag = trimWhitespace(rest.substr(1, stop - 1));
            rest.remove_prefix(stop + 1);
            if (tag.empty()) return badXml(error);
            if (tag.front() == '/') {
                if (stack.empty() || tag.substr(1) != stack.back()) return badXml(error);
                stack.pop_back();
                e = {Event::End, local(tag.substr(1)), {}};
                return true;
            }
            const bool empty = tag.back() == '/';
            if (empty) tag.remove_suffix(1);
            const auto name = tag.substr(0, tag.find_first_of(" \t\n\r"));
            if (name.empty()) return badXml(error);
            const auto parent = stack.empty() ? View{} : local(stack.back());
            if (empty)
                selfClose = local(name);
            else
                stack.push_back(name);
            e = {Event::Start, local(name), tag.substr(name.size()), parent};
            return true;
        }
        if (!stack.empty()) return badXml(error);
        return false;
    }
};

Vector<Text> readStrings(View xml, Text& error) {
    Xml scan(xml);
    Event e{};
    Vector<Text> strings;
    bool text = false, phonetic = false;
    while (scan.next(e, error)) {
        if (e.name == "si" && e.kind == Event::Start) strings.emplace_back();
        if (e.name == "rPh") phonetic = e.kind == Event::Start;
        if (e.name == "t") text = e.kind == Event::Start;
        if (e.kind == Event::Content && text && !phonetic) {
            if (strings.empty()) {
                badXml(error);
                return {};
            }
            appendDecoded(strings.back(), e.body, error);
        }
    }
    return strings;
}
template <class T> Vector<Vector<T>> worksheet(View xml, const Vector<Text>& strings, Text& error) {
    Xml scan(xml);
    Event e{};
    Vector<Vector<T>> grid;
    size_t row = 0, col = 0, allocatedCells = 0;
    Text type, value;
    View textParent;
    bool inCell = false, inRow = false, hasValue = false, capture = false;
    while (scan.next(e, error)) {
        if (e.name == "row") {
            if (inCell || (inRow && e.kind == Event::Start)) {
                badXml(error);
                return {};
            }
            inRow = e.kind == Event::Start;
            if (inRow) {
                const auto r = e.attr("r", error);
                if (!error.empty()) return {};
                row = r.empty() ? grid.size() + 1 : integer(r, error);
                if (row <= grid.size() || row > 1048576) {
                    badXml(error);
                    return {};
                }
                grid.resize(row);
                // Avoid repeated growth on dense instrument tables without
                // multiplying a single sparse row's full width across the sheet.
                if (row > 1) grid.back().reserve(std::min<size_t>(grid[row - 2].size(), 16));
                col = 0;
            }
        } else if (e.name == "c" && e.kind == Event::Start) {
            if (!inRow || inCell) {
                badXml(error);
                return {};
            }
            const auto r = e.attr("r", error);
            if (!r.empty()) {
                size_t n = 0, p = 0;
                while (p < r.size() && r[p] >= 'A' && r[p] <= 'Z') {
                    n = n * 26 + (r[p++] - 'A' + 1);
                    if (n > 16384) {
                        badXml(error);
                        return {};
                    }
                }
                if (!n || n <= col || integer(View(r).substr(p), error) != row) {
                    badXml(error);
                    return {};
                }
                col = n;
            } else
                ++col;
            if (col > 16384) {
                badXml(error);
                return {};
            }
            inCell = true;
            value.clear();
            hasValue = false;
            textParent = {};
            type = e.attr("t", error);
        } else if (inCell) {
            if (capture && e.kind == Event::Start) {
                badXml(error);
                return {};
            }
            if (e.kind == Event::Start && (e.name == "v" || e.name == "is")) {
                // Count the container, even when empty. A formula may precede its cached <v>.
                if (hasValue || e.parent != "c" || (e.name == "is") != (type == "inlineStr")) {
                    badXml(error);
                    return {};
                }
                hasValue = true;
                capture = e.name == "v";
                textParent = capture ? View{} : e.name;
            } else if (e.name == "r" || e.name == "rPh") {
                // One <t> per plain string or rich run. Phonetic text is not part of the value.
                textParent = e.kind == Event::Start && e.parent == "is" ? e.name : View{};
            } else if (e.kind == Event::Start && e.name == "t") {
                if (textParent.empty() || e.parent != textParent) {
                    badXml(error);
                    return {};
                }
                capture = textParent != "rPh";
                textParent = {};
            } else if (e.kind == Event::End && (e.name == "t" || e.name == "v"))
                capture = false;
            else if (e.kind == Event::Content && capture)
                appendDecoded(value, e.body, error);
            else if (e.name == "c" && e.kind == Event::End) {
                auto& cells = grid[row - 1];
                allocatedCells += col - cells.size();
                if (allocatedCells > 16 * 1024 * 1024) {
                    error = "Worksheet exceeds 16 million cells";
                    return {};
                }
                cells.resize(col);
                auto& cell = cells.back();
                if (type == "s") {
                    const size_t n = integer(value, error);
                    if (!error.empty() || n >= strings.size()) {
                        badXml(error);
                        return {};
                    }
                    cell = strings[n];
                } else if (type == "inlineStr" || type == "str" || type == "e" || type == "d")
                    cell = std::move(value);
                else if (!value.empty()) {
                    if (type == "b") value.insert(0, "Boolean ");
                    if constexpr (std::is_same_v<T, Cell>) {
                        double v;
                        if ((type.empty() || type == "n") && parseNumber(value, v))
                            cell = v;
                        else
                            cell = std::move(value);
                    } else
                        cell = std::move(value);
                }
                inCell = false;
            }
        }
    }
    return grid;
}

constexpr char mainNs[] = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr char relNs[] = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr char relationships[] =
    "<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">";
constexpr char mime[] = "application/vnd.openxmlformats-officedocument.spreadsheetml.";
Text columnName(size_t col) {
    Text name;
    while (col) {
        --col;
        name += char('A' + col % 26);
        col /= 26;
    }
    std::reverse(name.begin(), name.end());
    return name;
}
void appendParts(Text& target, std::initializer_list<View> pieces) {
    for (auto piece : pieces) target.append(piece);
}

template <class T> Vector<Worksheet<T>> readSheets(View bytes, Text& error) {
    auto files = readZip(bytes, error);
    if (!error.empty()) return {};
    auto part = [&](const Text& path) -> View {
        auto it = files.find(path);
        if (it == files.end()) {
            if (error.empty()) error = "Missing XLSX part: " + path;
            return {};
        }
        if (!validUtf8(it->second)) {
            error = invalidUnicode;
            return {};
        }
        return it->second;
    };
    Vector<Text> shared;
    ZipFiles sheets;
    Xml rels(part("xl/_rels/workbook.xml.rels"));
    Event e{};
    while (rels.next(e, error))
        if (e.kind == Event::Start && e.name == "Relationship") {
            const auto type = e.attr("Type", error);
            if (!type.ends_with("/worksheet") && !type.ends_with("/sharedStrings")) continue;
            if (e.attr("TargetMode", error) == "External") {
                error = "External worksheet relationship";
                return {};
            }
            auto target = e.attr("Target", error);
            if (target.starts_with('/'))
                target.erase(0, 1);
            else
                target = "xl/" + target;
            if (type.ends_with("/worksheet"))
                sheets.emplace(e.attr("Id", error), std::move(target));
            else
                shared = readStrings(part(target), error);
        }
    if (!error.empty()) return {};
    Xml book(part("xl/workbook.xml"));
    Vector<Worksheet<T>> result;
    while (book.next(e, error))
        if (e.kind == Event::Start && e.name == "sheet") {
            const auto name = e.attr("name", error), id = e.attr("id", error);
            if (!error.empty()) return {};
            const auto it = sheets.find(id);
            if (it == sheets.end()) {
                error = "Missing worksheet relationship for " + name;
                return {};
            }
            result.push_back({name, worksheet<T>(part(it->second), shared, error)});
        }
    if (!error.empty()) return {};
    if (result.empty()) error = "Workbook contains no sheets";
    return result;
}
} // namespace

Text escapeXml(View s, Text& error) {
    if (!validUtf8(s)) {
        error = invalidUnicode;
        return {};
    }
    Text out;
    for (char c : s) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            if (static_cast<unsigned char>(c) < 32 && c != '\t' && c != '\r' && c != '\n') {
                error = "Illegal XML control character";
                return {};
            }
            out += c;
        }
    }
    return out;
}
Vector<Sheet> readWorkbook(std::string_view bytes, Text& error) {
    return readSheets<Cell>(bytes, error);
}
Vector<Worksheet<Text>> readMeasurementRows(std::string_view bytes, Text& error) {
    return readSheets<Text>(bytes, error);
}

namespace {
void csvText(Text& out, View text) {
    const bool quote = text.find_first_of(",\"\r\n") != View::npos;
    if (quote) out += '"';
    if (!text.empty() && View("=+-@").find(text.front()) != View::npos) out += '\'';
    if (quote) {
        for (char c : text) {
            if (c == '"') out += '"';
            out += c;
        }
        out += '"';
    } else
        out += text;
}

// Result rows repeat identity, bounds and fit statistics down each column.
// Reuse just the previous encoding, keeping memory independent of row count.
struct EncodedColumn {
    Text prefix, data;
    const Cell* last = nullptr;

    void encode(const Cell& cell, bool xml, Text& error) {
        const auto* value = std::get_if<double>(&cell);
        if (last && last->index() == cell.index()) {
            if (value ? std::bit_cast<uint64_t>(*value) == std::bit_cast<uint64_t>(std::get<double>(*last))
                      : cell == *last)
                return;
        }
        last = &cell;
        data.clear();
        if (value) {
            if (xml) data += "\"><v>";
            appendNumber(data, *value, error);
            if (xml) data += "</v></c>";
        } else if (const auto* text = std::get_if<Text>(&cell)) {
            if (!xml)
                csvText(data, *text);
            else {
                data += "\" t=\"inlineStr\"><is><t";
                if (trimWhitespace(*text).size() != text->size()) data += " xml:space=\"preserve\"";
                data += ">";
                data += escapeXml(*text, error);
                data += "</t></is></c>";
            }
        } else if (xml)
            data += "\"/>";
    }
};

void emitRows(Text& out, const Grid& rows, bool xml, Text& error) {
    Vector<EncodedColumn> columns;
    if (xml && rows.size() > 1048576) {
        error = "Worksheet row limit exceeded";
        return;
    }
    for (size_t j = 0; j < rows.size(); ++j) {
        const auto& row = rows[j];
        if (xml && row.size() > 16384) {
            error = "Worksheet column limit exceeded";
            return;
        }
        while (columns.size() < row.size()) {
            auto& col = columns.emplace_back();
            if (xml) col.prefix = "<c r=\"" + columnName(columns.size());
        }
        const auto r = xml ? std::to_string(j + 1) : Text{};
        if (xml) appendParts(out, {"<row r=\"", r, "\">"});
        for (size_t k = 0; k < row.size(); ++k) {
            auto& col = columns[k];
            if (xml) {
                if (std::holds_alternative<std::monostate>(row[k]) && k + 1 < row.size()) continue;
                out.append(col.prefix).append(r);
            } else if (k)
                out += ',';
            col.encode(row[k], xml, error);
            if (!error.empty()) return;
            out += col.data;
        }
        out += xml ? "</row>" : "\r\n";
    }
}
} // namespace
Text writeCsv(const Grid& rows, Text& error) {
    if (!error.empty()) return {};
    Text out;
    emitRows(out, rows, false, error);
    if (!error.empty()) return {};
    return out;
}

Text writeWorkbook(const Vector<Sheet>& sheets, Text& error) {
    error.clear();
    if (sheets.empty()) {
        error = "Workbook requires a worksheet";
        return {};
    }
    ZipFiles parts;
    Text book;
    appendParts(book, {"<workbook xmlns=\"", mainNs, "\" xmlns:r=\"", relNs, "\"><sheets>"});
    Text rels = relationships;
    Text types =
        "<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>";
    appendParts(types, {"<Override PartName=\"/xl/workbook.xml\" ContentType=\"", mime, "sheet.main+xml\"/>"});
    for (size_t i = 0; i < sheets.size(); ++i) {
        const auto& sheet = sheets[i];
        size_t units = 0;
        for (size_t pos = 0; pos < sheet.name.size();) {
            auto cp = nextUtf8(sheet.name, pos);
            if (cp == invalidCode) {
                error = invalidUnicode;
                return {};
            }
            units += cp >= 0x10000 ? 2 : 1;
        }
        if (!error.empty()) return {};
        if (sheet.name.empty() || units > 31 || sheet.name.find_first_of("[]:*?/\\") != Text::npos) {
            error = "Invalid worksheet name";
            return {};
        }
        const auto id = std::to_string(i + 1), path = "worksheets/sheet" + id + ".xml";
        appendParts(book, {"<sheet name=\"", escapeXml(sheet.name, error), "\" sheetId=\"", id, "\" r:id=\"rId",
                           id, "\"/>"});
        appendParts(rels,
                    {"<Relationship Id=\"rId", id, "\" Type=\"", relNs, "/worksheet\" Target=\"", path, "\"/>"});
        appendParts(types, {"<Override PartName=\"/xl/", path, "\" ContentType=\"", mime, "worksheet+xml\"/>"});
        if (!error.empty()) return {};
        auto& xml = parts["xl/" + path];
        appendParts(xml, {"<worksheet xmlns=\"", mainNs, "\"><sheetData>"});
        emitRows(xml, sheet.rows, true, error);
        if (!error.empty()) return {};
        xml += "</sheetData></worksheet>";
    }
    appendParts(parts["_rels/.rels"], {relationships, "<Relationship Id=\"rId1\" Type=\"", relNs,
                                       "/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"});
    book += "</sheets></workbook>";
    rels += "</Relationships>";
    types += "</Types>";
    parts.emplace("xl/workbook.xml", std::move(book));
    parts.emplace("xl/_rels/workbook.xml.rels", std::move(rels));
    parts.emplace("[Content_Types].xml", std::move(types));
    return writeZip(parts, error);
}
} // namespace px
