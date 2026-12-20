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
bool xmlCharacter(size_t cp) {
    return cp == 9 || cp == 10 || cp == 13 || (cp >= 32 && cp <= 0x10ffff && cp != 0xfffe && cp != 0xffff);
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
            if (!xmlCharacter(cp)) {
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
constexpr char mainNs[] = "http://schemas.openxmlformats.org/spreadsheetml/2006/main";
constexpr char strictNs[] = "http://purl.oclc.org/ooxml/spreadsheetml/main";
constexpr char relNs[] = "http://schemas.openxmlformats.org/officeDocument/2006/relationships";
constexpr char packageNs[] = "http://schemas.openxmlformats.org/package/2006/relationships";
constexpr char xmlNs[] = "http://www.w3.org/XML/1998/namespace";
constexpr View space = " \t\r\n";

bool oneOf(View name, std::initializer_list<View> choices) {
    return std::ranges::find(choices, name) != choices.end();
}
struct Event {
    enum Kind { Start, End, Content } kind;
    View name, parent{}, body{};
};
enum class Context { Container, Value, Extension };

// Keep the qualified name for matching end tags. Only names resolved in the part's own
// namespace reach the spreadsheet reader. Namespace bindings expire with their element.
class Xml {
    struct Frame {
        View qualified, name;
        size_t bindings;
    };
    struct Binding {
        View prefix;
        Text uri;
    };
    struct Attribute {
        View name, value, uri{};
        auto key() const { return std::pair(uri, name); }
    };
    View rest, root, partUri;
    Text& error;
    Vector<Frame> stack;
    Vector<Binding> namespaces;
    Vector<Attribute> attributes;
    Text decoded;
    bool selfClose = false, started = false;

    View decode(View s) {
        if (s.find('&') == s.npos) return s;
        decoded.clear();
        appendDecoded(decoded, s, error);
        return decoded;
    }
    // All declarations on a start tag apply to that tag, irrespective of attribute order.
    View resolve(View& name) {
        const auto colon = name.find(':');
        View prefix;
        if (colon != name.npos) {
            prefix = name.substr(0, colon);
            name.remove_prefix(colon + 1);
        }
        if (prefix == "xml") return xmlNs;
        for (auto it = namespaces.rbegin(); it != namespaces.rend(); ++it)
            if (it->prefix == prefix) return it->uri;
        if (!prefix.empty()) badXml(error);
        return {};
    }
    bool skipSpace() {
        const auto n = rest.size();
        while (!rest.empty() && space.find(rest.front()) != space.npos) rest.remove_prefix(1);
        return rest.size() != n;
    }
    bool attribute(View& key, View& value) {
        const auto eq = rest.find('=');
        if (eq == rest.npos) return badXml(error);
        key = trimWhitespace(rest.substr(0, eq));
        if (!validName(key)) return badXml(error);
        rest.remove_prefix(eq + 1);
        skipSpace();
        if (!rest.starts_with('"') && !rest.starts_with('\'')) return badXml(error);
        const auto end = rest.find(rest.front(), 1);
        if (end == rest.npos) return badXml(error);
        value = rest.substr(1, end - 1);
        if (value.find('<') != value.npos) return badXml(error);
        rest.remove_prefix(end + 1);
        return true;
    }
    bool declaration() {
        // XMLDecl is ordered, with literal values: version, optional encoding, optional standalone.
        rest.remove_prefix(5);
        enum { Version, Encoding, Standalone, Done } nextField = Version;
        while (skipSpace() && !rest.starts_with("?>")) {
            View key, value;
            if (!attribute(key, value)) return false;
            if (nextField == Version && key == "version" && value == "1.0")
                nextField = Encoding;
            else if (nextField == Encoding && key == "encoding") {
                auto letter = [](char c) { return asciiLower(c) >= 'a' && asciiLower(c) <= 'z'; };
                if (value.empty() || !letter(value.front())) return badXml(error);
                for (char c : value)
                    if (!letter(c) && !(c >= '0' && c <= '9') && c != '.' && c != '_' && c != '-')
                        return badXml(error);
                nextField = Standalone;
            } else if ((nextField == Encoding || nextField == Standalone) && key == "standalone" &&
                       oneOf(value, {"yes", "no"}))
                nextField = Done;
            else
                return badXml(error);
        }
        if (nextField == Version || !rest.starts_with("?>")) return badXml(error);
        rest.remove_prefix(2);
        return true;
    }
    bool readAttributes() {
        attributes.clear();
        while (true) {
            const bool separated = skipSpace();
            if (rest.starts_with('>') || rest.starts_with("/>")) break;
            View key, value;
            if (!separated || !attribute(key, value)) return badXml(error);
            attributes.push_back({key, value});
            const auto uri = decode(value);
            if (key == "xmlns" || key.starts_with("xmlns:")) {
                const auto prefix = key == "xmlns" ? View{} : key.substr(6);
                if ((!prefix.empty() && uri.empty()) || prefix == "xmlns" || (prefix == "xml") != (uri == xmlNs) ||
                    uri == "http://www.w3.org/2000/xmlns/")
                    return badXml(error);
                namespaces.push_back({prefix, Text(uri)});
            }
        }
        selfClose = rest.front() == '/';
        rest.remove_prefix(selfClose ? 2 : 1);
        // A default namespace never applies to an unprefixed attribute.
        for (auto& a : attributes)
            if (a.name.find(':') != a.name.npos && !a.name.starts_with("xmlns:")) a.uri = resolve(a.name);
        if (attributes.size() > 1) {
            if (attributes.size() > 2) std::ranges::sort(attributes, {}, &Attribute::key);
            if (std::ranges::adjacent_find(attributes, {}, &Attribute::key) != attributes.end())
                return badXml(error);
        }
        return error.empty();
    }
    bool start(Event& e, Context context) {
        const size_t bindings = namespaces.size();
        rest.remove_prefix(1);
        const auto name = rest.substr(0, rest.find_first_of(" \t\r\n/>"));
        rest.remove_prefix(name.size());
        if (!validName(name) || !readAttributes()) return badXml(error);
        auto local = name;
        const auto uri = resolve(local);
        if (stack.empty()) {
            // Pin one dialect per part, including unqualified instrument exports.
            // Keep a literal here because the binding stack can reallocate.
            if (!namespaces.empty())
                partUri = root == "Relationships" ? packageNs : uri == strictNs ? strictNs : mainNs;
            if (started || local != root || uri != partUri) return badXml(error);
            started = true;
        } else if (uri != partUri) {
            if (context != Context::Extension && (uri == mainNs || uri == strictNs)) return badXml(error);
            local = {};
        }
        e = {Event::Start, local, stack.empty() ? View{} : stack.back().name};
        stack.push_back({name, local, bindings});
        return error.empty();
    }
    static bool validName(View name) {
        bool first = true, qualified = false;
        for (unsigned char c : name) {
            if (!first && !qualified && c == ':') {
                qualified = first = true;
                continue;
            }
            if (!(c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 128 ||
                  (!first && (c == '-' || c == '.' || (c >= '0' && c <= '9')))))
                return false;
            first = false;
        }
        return !first;
    }
    bool close(Event& e) {
        e = {Event::End, stack.back().name};
        namespaces.resize(stack.back().bindings);
        stack.pop_back();
        selfClose = false;
        return true;
    }
    bool token(Event& e, Context context) {
        if (!error.empty()) return false;
        if (selfClose) return close(e);
        while (!rest.empty()) {
            if (rest.front() != '<') {
                auto text = rest.substr(0, rest.find('<'));
                rest.remove_prefix(text.size());
                if (text.find("]]>") != text.npos) return badXml(error);
                if (stack.empty()) {
                    if (!trimWhitespace(text).empty()) return badXml(error);
                    continue;
                }
                e = {Event::Content, {}, stack.back().name, decode(text)};
                return error.empty();
            }
            if (rest.starts_with("<?") || rest.starts_with("<!--")) {
                const View terminator = rest.starts_with("<?") ? "?>" : "-->";
                const auto stop = rest.find(terminator);
                if (stop == rest.npos || (terminator == "-->" && rest.find("--", 4) != stop)) return badXml(error);
                if (terminator == "?>") {
                    const auto pi = rest.substr(2, stop - 2);
                    const auto target = pi.substr(0, pi.find_first_of(space));
                    if (!validName(target) || target.find(':') != target.npos || asciiEqual(target, "xml"))
                        return badXml(error);
                }
                rest.remove_prefix(stop + terminator.size());
                continue;
            }
            if (rest.starts_with("<![CDATA[")) {
                const auto end = rest.find("]]>", 9);
                if (stack.empty() || end == rest.npos) return badXml(error);
                e = {Event::Content, {}, stack.back().name, rest.substr(9, end - 9)};
                rest.remove_prefix(end + 3);
                return true;
            }
            // Reject DTDs and entity declarations. Never resolve external entities.
            if (rest.starts_with("<!")) return badXml(error);
            if (!rest.starts_with("</")) return start(e, context);
            rest.remove_prefix(2);
            if (stack.empty() || !rest.starts_with(stack.back().qualified)) return badXml(error);
            rest.remove_prefix(stack.back().qualified.size());
            skipSpace();
            if (!rest.starts_with('>')) return badXml(error);
            rest.remove_prefix(1);
            return close(e);
        }
        if (!started || !stack.empty()) badXml(error);
        return false;
    }

public:
    Xml(View s, View rootName, Text& err) : rest(s), root(rootName), error(err) {
        if (rest.starts_with("\xef\xbb\xbf")) rest.remove_prefix(3);
        if (rest.starts_with("<?xml") && rest.size() > 5 && space.find(rest[5]) != space.npos) declaration();
    }
    Text attr(View key, View uri = {}) {
        for (const auto& a : attributes)
            if (a.name == key &&
                (a.uri == uri ||
                 (uri == relNs && a.uri == "http://purl.oclc.org/ooxml/officeDocument/relationships")))
                return Text(decode(a.value));
        return {};
    }
    bool next(Event& e, Context context = Context::Container) {
        while (token(e, context)) {
            if (e.kind != Event::Start || e.name != "extLst") return true;
            if (context == Context::Value) return badXml(error);
            // Metadata may own extensions at any depth. Check the XML in each payload
            // without interpreting even SpreadsheetML descendants as worksheet data.
            const auto depth = stack.size();
            while (stack.size() >= depth)
                if (!token(e, Context::Extension)) return badXml(error);
        }
        return false;
    }
    // Consume a child start or the owner's end. Only whitespace may separate children.
    bool child(Event& e, Context context = Context::Value) {
        while (next(e, context)) {
            if (e.kind != Event::Content) return e.kind == Event::Start;
            if (!trimWhitespace(e.body).empty()) return badXml(error);
        }
        return badXml(error);
    }
    bool text(Text* output) {
        Event e{};
        while (next(e, Context::Value)) {
            if (e.kind == Event::End) return true;
            if (e.kind != Event::Content) return badXml(error);
            if (output) *output += e.body;
        }
        return badXml(error);
    }
};

// Both shared <si> and inline <is> strings use CT_Rst: t?, r*, rPh*, phoneticPr?.
// A run owns exactly one text element. Phonetics never contribute to the measured value.
bool richString(Xml& scan, Text& value, Text& error) {
    enum Phase { Plain, Rich, Phonetic, Done } phase = Plain;
    Event e{};
    while (scan.child(e)) {
        if (phase == Plain && e.name == "t") {
            if (!scan.text(&value)) return false;
            phase = Rich;
        } else if ((phase <= Rich && e.name == "r") || (phase <= Phonetic && e.name == "rPh")) {
            phase = e.name == "r" ? Rich : Phonetic;
            if (!scan.child(e)) return badXml(error);
            if (phase == Rich && e.name == "rPr") {
                while (scan.child(e))
                    if (!oneOf(e.name, {"rFont", "charset", "family", "b", "i", "strike", "outline", "shadow",
                                        "condense", "extend", "color", "sz", "u", "vertAlign", "scheme"}) ||
                        scan.child(e))
                        return badXml(error);
                if (!scan.child(e)) return badXml(error);
            }
            if (e.name != "t" || !scan.text(phase == Rich ? &value : nullptr) || scan.child(e))
                return badXml(error);
        } else if (phase != Done && e.name == "phoneticPr") {
            if (scan.child(e)) return badXml(error);
            phase = Done;
        } else
            return badXml(error);
    }
    return error.empty();
}
Vector<Text> readStrings(View xml, Text& error) {
    Xml scan(xml, "sst", error);
    Event e{};
    Vector<Text> strings;
    if (!scan.next(e)) return {};
    while (scan.child(e, Context::Container)) {
        if (e.name != "si" || !richString(scan, strings.emplace_back(), error)) {
            badXml(error);
            return {};
        }
    }
    scan.next(e); // Check for trailing markup after </sst>.
    return strings;
}
bool cellValue(Xml& scan, View type, Text& value, Text& error) {
    Event e{};
    if (!scan.child(e, Context::Container)) return error.empty(); // Blank cell.
    if (e.name == "f" && type != "inlineStr") {
        if (!scan.text(nullptr)) return false;
        if (!scan.child(e, Context::Container)) return error.empty(); // Formula without a cached result.
    }
    if (type == "inlineStr") {
        if (e.name != "is" || !richString(scan, value, error)) return badXml(error);
    } else if (e.name != "v" || !scan.text(&value))
        return badXml(error);
    if (scan.child(e, Context::Container)) return badXml(error); // One value container, even when empty.
    return error.empty();
}
template <class T> Vector<Vector<T>> worksheet(View xml, const Vector<Text>& strings, Text& error) {
    Xml scan(xml, "worksheet", error);
    Event e{};
    Vector<Vector<T>> grid;
    size_t row = 0, col = 0, allocatedCells = 0;
    bool sheetData = false;
    if (!scan.next(e)) return {};
    while (scan.next(e)) {
        if (e.kind == Event::End) continue;
        if (e.kind == Event::Content) {
            if ((e.parent == "row" || e.parent == "sheetData") && !trimWhitespace(e.body).empty()) {
                badXml(error);
                return {};
            }
            continue;
        }
        if (e.name == "sheetData" && e.parent == "worksheet" && !sheetData) {
            sheetData = true;
        } else if (e.name == "row" && e.parent == "sheetData") {
            const auto r = scan.attr("r");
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
        } else if (e.name == "c" && e.parent == "row") {
            const auto r = scan.attr("r");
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
            const auto type = scan.attr("t");
            Text value;
            if (!cellValue(scan, type, value, error)) return {};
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
        } else if (e.parent == "row" || e.parent == "sheetData" ||
                   oneOf(e.name,
                         {"worksheet", "sheetData", "row", "c", "t", "r", "rPr", "rPh", "v", "is", "si", "f"})) {
            badXml(error);
            return {};
        }
    }
    if (!sheetData) badXml(error);
    return grid;
}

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
        const View content = it->second;
        for (size_t i = 0; i < content.size();) {
            const auto byte = static_cast<unsigned char>(content[i]);
            if (byte >= 32 && byte < 128) {
                ++i;
                continue;
            }
            const auto code = nextUtf8(content, i);
            if (!xmlCharacter(code)) {
                if (code == invalidCode) error = invalidUnicode;
                badXml(error);
                return {};
            }
        }
        return content;
    };
    Vector<Text> shared;
    ZipFiles sheets;
    Xml rels(part("xl/_rels/workbook.xml.rels"), "Relationships", error);
    Event e{};
    while (rels.next(e))
        if (e.kind == Event::Start && e.name == "Relationship") {
            const auto type = rels.attr("Type");
            if (!type.ends_with("/worksheet") && !type.ends_with("/sharedStrings")) continue;
            if (rels.attr("TargetMode") == "External") {
                error = "External worksheet relationship";
                return {};
            }
            auto target = rels.attr("Target");
            if (target.starts_with('/'))
                target.erase(0, 1);
            else
                target = "xl/" + target;
            if (type.ends_with("/worksheet"))
                sheets.emplace(rels.attr("Id"), std::move(target));
            else
                shared = readStrings(part(target), error);
        }
    if (!error.empty()) return {};
    Xml book(part("xl/workbook.xml"), "workbook", error);
    Vector<Worksheet<T>> result;
    while (book.next(e))
        if (e.kind == Event::Start && e.name == "sheet") {
            const auto name = book.attr("name"), id = book.attr("id", relNs);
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
