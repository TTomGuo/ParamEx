#include "measurement.h"
#include "workbook.h"
#include "../core/numeric.h"
#include "../core/utf.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <set>
#include <span>

namespace px {
namespace {
using View = std::string_view;
using Row = std::span<const View>;
using Meta = decltype(Sweep::meta);

// Column labels ignore punctuation and ASCII case. Unit prefixes keep case because m and M differ by 10⁹.
bool digit(char c) {
    return c >= '0' && c <= '9';
}
bool letter(char c) {
    return asciiLower(c) >= 'a' && asciiLower(c) <= 'z';
}
Text key(View label) {
    Text out;
    for (char c : label)
        if (letter(c) || digit(c)) out += asciiLower(c);
    return out;
}
// Role spelling and unit validation see the same bracket groups.
bool labelParts(View label, auto plain, auto unit) {
    while (!label.empty()) {
        const auto open = label.find_first_of("([{)]}");
        plain(label.substr(0, open));
        if (open == label.npos) break;
        const char closing = label[open] == '(' ? ')' : label[open] == '[' ? ']' : label[open] == '{' ? '}' : '\0';
        const auto end = label.find_first_of("([{)]}", open + 1);
        if (end == label.npos || label[end] != closing) return false;
        unit(trimWhitespace(label.substr(open + 1, end - open - 1)));
        label.remove_prefix(end + 1);
    }
    return true;
}
Role roleOf(View label) {
    Text normalized;
    labelParts(label, [&](View part) { normalized += key(part); }, [](View) {});
    static constexpr std::pair<View, Role> names[] = {
        {"vg", Role::VG},
        {"vgs", Role::VG},
        {"gatev", Role::VG},
        {"gatevoltage", Role::VG},
        {"v", Role::VG},
        {"voltage", Role::VG},
        {"voltagev", Role::VG},
        {"biasv", Role::VG},
        {"vbias", Role::VG},
        {"vd", Role::VD},
        {"vds", Role::VD},
        {"drainv", Role::VD},
        {"drainvoltage", Role::VD},
        {"id", Role::ID},
        {"ids", Role::ID},
        {"draini", Role::ID},
        {"draincurrent", Role::ID},
        {"absid", Role::ID},
        {"ig", Role::IG},
        {"gatei", Role::IG},
        {"gatecurrent", Role::IG},
        {"absig", Role::IG},
        {"is", Role::IS},
        {"sourcei", Role::IS},
        {"sourcecurrent", Role::IS},
        {"absis", Role::IS},
    };
    for (auto [name, role] : names)
        if (normalized == name) return role;
    return Role::Unknown;
}
using Shift = std::optional<int>; // exact power of ten; nullopt means unsupported
Shift unitShift(View unit, View base) {
    if (unit.size() >= base.size() && asciiEqual(unit.substr(unit.size() - base.size()), base)) {
        unit.remove_suffix(base.size());
        if (unit.empty()) return 0;
        if (unit == "f") return -15;
        if (unit == "p") return -12;
        if (unit == "n") return -9;
        if (unit == "u" || unit == "µ" || unit == "μ") return -6;
        if (unit == "m") return -3;
        if (unit == "k" || unit == "K") return 3;
        if (unit == "M") return 6;
        if (unit == "G") return 9;
    }
    return {};
}
Shift unitShift(View unit, Role role) {
    return unitShift(unit, role == Role::VG || role == Role::VD ? "V" : "A");
}
struct Units {
    Shift declared;
    const char* accept(Shift shift) {
        if (!shift) return "Unsupported";
        if (declared && shift != declared) return "Conflicting";
        declared = shift;
        return nullptr;
    }
};
Shift columnShift(View label, Role role, const char*& problem) {
    Units units;
    if (!labelParts(
            label, [](View) {},
            [&](View unit) {
                if (!problem) problem = units.accept(unitShift(unit, role));
            }))
        problem = "Unclosed";
    return problem ? Shift{} : Shift{units.declared.value_or(0)};
}
Shift areaShift(View unit) {
    for (View exponent : {"^2", "²", "2"})
        if (unit.ends_with(exponent)) {
            unit.remove_suffix(exponent.size());
            if (unit == "cm") return 0;
            if (unit == "mm") return -2;
            if (unit == "um" || unit == "µm" || unit == "μm") return -8;
            if (unit == "m") return 4;
            break;
        }
    return {};
}

// A newline inside a rival quoted cell cannot establish an independent record.
// Claim order lets max() retain the strongest overlap across the row.
enum class Claim { none, interiorFault, torn, closed };
struct QuotedCell {
    View payload;
    const char* record;
    Claim kind;
    bool containsOrigin(const QuotedCell& other) const {
        const auto begin = payload.data(), end = begin + payload.size();
        const auto opener = other.payload.data() - 1;
        return kind == Claim::closed &&
               ((begin <= opener && opener <= end) || (begin <= other.record && other.record < end));
    }
};
constexpr char ambiguousDelimiter[] = "Ambiguous delimiter; use .csv for comma or .tsv for tab.";
struct DialectEvidence {
    size_t fault = View::npos;
    Claim overlap = Claim::none; // strongest rival claim cut by an acquisition record
    bool recognized = false, independent = false;
};
// Views point into the source. Allocate field text only for quote-doubled fields.
class Delimited {
    View source, data;
    char sep;
    std::span<const QuotedCell> foreign;
    Claim overlap = Claim::none;
    bool independentTag = false;
    Text unescaped;
    char other() const { return sep == ',' ? '\t' : ','; }
    bool decode(Vector<View>& row, Text& error, auto visit) {
        if (data.empty()) return false;
        row.clear();
        const View record = data;
        auto fail = [&](const char* reason) {
            // Report the physical start line of the unreadable record, even after multiline cells.
            const auto prefix = source.substr(0, source.size() - record.size());
            size_t line = 1;
            for (size_t i = 0; i < prefix.size(); ++i)
                if (prefix[i] == '\r' || (prefix[i] == '\n' && (!i || prefix[i - 1] != '\r'))) ++line;
            error = "Line " + std::to_string(line) + ": " + reason;
            return false;
        };
        bool doubled = false;
        for (;;) {
            View value;
            while (data.starts_with(' ')) data.remove_prefix(1);
            const bool quoted = data.starts_with('"');
            if (quoted) {
                data.remove_prefix(1);
                size_t quote = 0;
                for (;;) {
                    quote = data.find('"', quote);
                    if (quote == data.npos || quote + 1 == data.size() || data[quote + 1] != '"') break;
                    doubled = true;
                    quote += 2;
                }
                value = data.substr(0, quote);
                data.remove_prefix(value.size());
                if (quote == data.npos) {
                    visit(value, true);
                    return fail("Unterminated quoted cell");
                }
                data.remove_prefix(1);
                while (data.starts_with(' ')) data.remove_prefix(1);
            } else {
                auto stop = [this](char c) { return c == sep || c == '\r' || c == '\n'; };
                value = View(data.begin(), std::ranges::find_if(data, stop));
                data.remove_prefix(value.size());
            }
            visit(value, quoted);
            row.push_back(trimWhitespace(value));
            if (data.empty()) break;
            const char end = data.front();
            data.remove_prefix(1);
            if (end == sep) continue;
            if (end == '\r' && data.starts_with('\n')) data.remove_prefix(1);
            if (end == '\r' || end == '\n') break;
            return fail("Unexpected text after quoted cell");
        }
        const auto length = record.size() - data.size();
        if (!validUtf8(record.substr(0, length))) return fail(invalidUnicode);
        if (doubled) {
            unescaped.clear();
            unescaped.reserve(length);
            for (auto& field : row)
                if (field.find("\"\"") != View::npos) {
                    const auto start = unescaped.size();
                    for (size_t i = 0; i < field.size(); ++i) {
                        unescaped += field[i];
                        if (field[i] == '"' && i + 1 < field.size() && field[i + 1] == '"') ++i;
                    }
                    field = View(unescaped).substr(start);
                }
        }
        return true;
    }

public:
    explicit Delimited(View s, char delimiter, std::span<const QuotedCell> quotes = {})
        : source(s), data(s), sep(delimiter), foreign(quotes) {}
    Delimited remaining() const { return Delimited(data, sep, foreign); }
    bool independent() const { return overlap == Claim::none; }
    bool independentControl() const { return independentTag; }
    void attribute(DialectEvidence& evidence) const { evidence.overlap = std::max(evidence.overlap, overlap); }
    // Decode both from byte zero, without restarting at physical newlines.
    // Complete fields are counterevidence, not votes for their dialect.
    static auto quoteClaims(View bytes) {
        std::array<Vector<QuotedCell>, 2> claims;
        if (bytes.find('"') == View::npos) return claims;
        Delimited files[] = {Delimited(bytes, ','), Delimited(bytes, '\t')};
        Vector<View> cells;
        Text problem;
        for (size_t i = 0; i < 2; ++i) {
            auto& lexer = files[i];
            const char splits[] = {lexer.other(), '\r', '\n', 0};
            while (!lexer.data.empty()) {
                const auto start = lexer.data.data();
                const auto begin = claims[i].size();
                if (lexer.decode(cells, problem, [&](View field, bool quoted) {
                        if (quoted && field.find_first_of(splits) != field.npos)
                            claims[i].push_back({field, start, Claim::closed});
                    }))
                    continue;
                const View last = claims[i].size() > begin ? claims[i].back().payload : View{};
                claims[i].resize(begin); // no fields from a malformed record
                if (!last.empty() && last.data() + last.size() == bytes.data() + bytes.size())
                    claims[i].push_back({last, start, Claim::torn});
                break;
            }
        }
        // Starting inside a rival field weakens a fault but does not erase it:
        // samples found only inside that suffix cannot corroborate themselves.
        for (size_t i = 0; i < 2; ++i)
            if (!claims[i].empty() && claims[i].back().kind == Claim::torn) {
                auto& torn = claims[i].back();
                for (const auto& rival : claims[1 - i])
                    if (rival.containsOrigin(torn)) {
                        // At most two disjoint cells contain the record start/opener.
                        // A closing quote borrowed from an earlier field isn't a witness.
                        if (std::ranges::none_of(claims[i],
                                                 [&](const auto& field) { return field.containsOrigin(rival); }))
                            torn.kind = Claim::interiorFault;
                    }
            }
        return claims;
    }
    bool next(Vector<View>& row, Text& error, DialectEvidence* evidence = nullptr) {
        const View start = data;
        overlap = Claim::none;
        // Compare the actual field/record terminator, after any closing quote
        // and padding. One grammar's closing quote can be the other's opener.
        auto boundaryAt = [&](const char* boundary) {
            while (!foreign.empty()) {
                const auto claim = foreign.front();
                if (boundary < claim.payload.data()) break;
                const char* end = claim.payload.data() + claim.payload.size();
                if (boundary < end) {
                    overlap = std::max(overlap, claim.kind);
                    break;
                }
                foreign = foreign.subspan(1);
            }
        };
        if (!start.empty()) boundaryAt(start.data());
        const bool ok = decode(row, error, [&](View, bool) {
            if (!data.empty()) boundaryAt(data.data());
            if (row.empty()) independentTag = independent();
        });
        if (!ok && evidence && !error.empty()) evidence->fault = source.size() - start.size();
        return ok;
    }
};

View suffix(View path) {
    const auto dot = path.rfind('.');
    return dot == View::npos ? View{} : path.substr(dot);
}
double lengthToken(View part) {
    double x;
    for (size_t i = 0; i < part.size(); ++i) {
        if (i && (letter(part[i - 1]) || digit(part[i - 1]))) continue;
        size_t start = i;
        const bool prefixed = asciiLower(part[start]) == 'l';
        if (prefixed) {
            ++start;
            if (start < part.size() && (part[start] == '=' || part[start] == '_')) ++start;
        }
        size_t end = start;
        while (end < part.size() && (digit(part[end]) || part[end] == '.')) ++end;
        if (end == start || !parseNumber(part.substr(start, end - start), x) || x <= 0) continue;
        bool unit = false;
        for (View u : {"um", "µm", "μm"})
            if (asciiEqual(part.substr(end, u.size()), u)) {
                end += u.size();
                unit = true;
                break;
            }
        if ((prefixed || unit) && (end == part.size() || (!letter(part[end]) && !digit(part[end])))) return x;
    }
    return missing;
}
} // namespace

double channelLengthFromPath(std::string_view filename, bool allowNumericParent) {
    bool folder = false;
    double numeric = missing;
    for (;;) {
        const auto slash = filename.find_last_of("/\\");
        auto part = slash == filename.npos ? filename : filename.substr(slash + 1);
        if (!folder) {
            const auto dot = part.rfind('.');
            if (dot != part.npos && dot + 1 < part.size() && letter(part[dot + 1])) part = part.substr(0, dot);
        }
        const double l = lengthToken(part);
        if (std::isfinite(l)) return l;
        if (folder && allowNumericParent) {
            if (!parseNumber(part, numeric) || numeric <= 0) numeric = missing;
            allowNumericParent = false;
        }
        if (slash == filename.npos) return numeric;
        filename = filename.substr(0, slash);
        folder = true;
    }
}

namespace {
// Apply a power-of-ten unit conversion before rounding to double.
// Rounding the input and then multiplying can split aliases or erase a real step.
double scaledDecimal(View value, int shift, Text& decimal) {
    double result;
    if (!shift) return parseNumber(value, result) ? result : missing;
    const auto exponentAt = value.find_first_of("eE");
    int exponent = 0;
    if (exponentAt != value.npos) {
        auto digits = value.substr(exponentAt + 1);
        if (digits.starts_with('+')) {
            digits.remove_prefix(1);
            if (digits.empty() || !digit(digits.front())) return missing;
        }
        const auto end = digits.data() + digits.size();
        auto parsed = std::from_chars(digits.data(), end, exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return missing;
    }
    decimal.assign(value.substr(0, exponentAt));
    decimal += 'e';
    decimal += std::to_string(static_cast<long long>(exponent) + shift);
    return parseNumber(decimal, result) ? result : missing;
}
// A scalar declaration can carry the same unit on the tag, role, magnitude or in
// a separate cell. Resolve all declarations before interpreting the decimal.
enum class Quantity { voltage, length, capacitanceDensity };
Text scalarValue(Row row, size_t magnitude, Quantity quantity, Text& error) {
    const bool voltage = quantity == Quantity::voltage;
    const Text name = voltage ? "voltage" : quantity == Quantity::length ? "length" : "Ci";
    auto shiftOf = [quantity](View unit) -> Shift {
        if (quantity == Quantity::voltage) return unitShift(unit, Role::VG);
        if (quantity == Quantity::length) {
            if (unit == "µm" || unit == "μm" || unit == "um") return 0;
            if (unit == "nm") return -3;
            if (unit == "mm") return 3;
            if (unit == "cm") return 4;
            if (unit == "m") return 6;
        } else if (const auto slash = unit.find('/'); slash != View::npos) {
            auto c = unitShift(trimWhitespace(unit.substr(0, slash)), "F"),
                 area = areaShift(trimWhitespace(unit.substr(slash + 1)));
            if (c && area) return *c + 9 - *area;
        }
        return {};
    };
    Units units;
    View first;
    auto declare = [&](View unit) {
        if (!error.empty()) return;
        if (const auto problem = units.accept(shiftOf(unit))) {
            error = Text(problem) + " " + name;
            error += View(problem) == "Conflicting" ? " units '" + Text(first) + "' and '" : " unit '";
            error += Text(unit) + "'";
        } else
            first = unit;
    };
    for (View label : row.first(magnitude)) {
        auto open = label.find_first_of("([{");
        const auto k = key(label.substr(0, open));
        if (quantity == Quantity::length && k.ends_with("um")) declare("um");
        if (quantity == Quantity::capacitanceDensity && k.starts_with("cinfcm")) declare("nF/cm2");
        if (!labelParts(label, [](View) {}, declare)) error = "Unclosed " + name + " unit in " + Text(label);
    }
    auto cells = row.subspan(magnitude);
    View value;
    if (!cells.empty()) {
        value = cells.front();
        cells = cells.subspan(1);
    }
    const auto suffix = value.find_first_not_of("+-0123456789.eE");
    if (suffix != value.npos && (suffix != 0 || shiftOf(value))) {
        declare(trimWhitespace(value.substr(suffix)));
        value = value.substr(0, suffix);
    }
    for (View cell : cells) {
        double numeric;
        if (!cell.empty() && (!voltage || !parseNumber(cell, numeric))) declare(cell);
    }
    if (!error.empty()) return error;
    if (voltage && value.empty()) return {};
    Text decimal;
    const double scaled = scaledDecimal(value, units.declared.value_or(0), decimal);
    if (!voltage && !(scaled > 0))
        return error = "Expected a positive " + name + " magnitude, got '" + Text(value) + "'";
    if (!std::isfinite(scaled)) return error = "Invalid " + name + " magnitude '" + Text(value) + "'";
    return number(scaled == 0 ? 0 : scaled);
}

// EasyEXPERT setup scope spans DataName blocks until a new title resets the declarations.
enum class Marker { ordinary, title, header, sample, wrapper, ignored };
Marker marker(View tag) {
    if (tag.empty() || !letter(tag.front())) return Marker::ordinary;
    if (asciiEqual(tag, "DataValue")) return Marker::sample;
    if (asciiEqual(tag, "DataName")) return Marker::header;
    if (asciiEqual(tag, "SetupTitle")) return Marker::title;
    if (asciiEqual(tag, "SetupParameters") || asciiEqual(tag, "SetupParameter") ||
        asciiEqual(tag, "TestParameter") || asciiEqual(tag, "MetaData"))
        return Marker::wrapper;
    if (asciiEqual(tag, "PrimitiveTest") || asciiEqual(tag, "AnalysisSetup") || asciiEqual(tag, "Dimension1") ||
        asciiEqual(tag, "Dimension2"))
        return Marker::ignored;
    return Marker::ordinary;
}
// One value per field per sweep. Compare canonical values, never row spellings
// or a readback tolerance. Only a new block can replace inherited evidence.
struct Declaration {
    enum class Kind { scalar, missingMagnitude, invalid, conflict };
    Kind kind = Kind::scalar;
    Text value;
    bool inherited = false;
    void declare(Row row, size_t magnitude, Quantity quantity) {
        Text error;
        Text declared = scalarValue(row, magnitude, quantity, error);
        Kind next = error.empty() ? Kind::scalar : Kind::invalid;
        if (declared.empty()) {
            next = Kind::missingMagnitude;
            declared = "Invalid voltage magnitude ''";
        }
        merge(std::move(declared), next);
    }
    void merge(Text declared, Kind next) {
        if (inherited || value.empty()) {
            value = std::move(declared);
            kind = next;
        } else if (value != declared) {
            value = Sweep::conflictingBias;
            kind = Kind::conflict;
        }
        inherited = false;
    }
    void apply(Sweep& sweep, const Text& field) const {
        const Role role = field == "VDS" ? Role::VD : field == "VGS" ? Role::VG : Role::Unknown;
        if (role != Role::Unknown && (kind == Kind::conflict || kind == Kind::missingMagnitude)) {
            const bool measured = sweep.get(role) != nullptr;
            const Text reason = kind == Kind::conflict ? Text("Conflicting ") + field + " declarations"
                                                       : Text(field) + ": " + value;
            sweep.diagnostics.push_back(
                reason + "; " +
                (measured ? "using measured column only." : "no measured column; correct this sweep's setup."));
            if (measured) {
                sweep.meta.erase(field);
                return;
            }
        } else if (kind != Kind::scalar) {
            const Text reason = kind == Kind::conflict ? "Conflicting " + field + " declarations" : value;
            sweep.diagnostics.push_back(field + ": " + reason);
            sweep.meta[field] = reason;
            return;
        }
        sweep.meta[field] = value;
    }
};
Text setupKey(View tag) {
    return key(tag.substr(0, tag.find_first_of("([{")));
}
Role biasRole(View label, Row values) {
    if (label == "measurementbias" && !values.empty()) {
        const auto r = roleOf(values.front());
        if (r == Role::VD || r == Role::VG) return r;
    }
    if (label == "vd" || label == "vds" || label == "fixedvds" || label == "measurementbiasvds" ||
        label == "measurementbiasvd")
        return Role::VD;
    if (label == "vg" || label == "vgs" || label == "fixedvgs" || label == "measurementbiasvgs" ||
        label == "measurementbiasvg")
        return Role::VG;
    return Role::Unknown;
}
// A numeric prefix suffices: validating attached units belongs to Setup.
bool startsWithMagnitude(View value) {
    if (value.starts_with('+') || value.starts_with('-')) value.remove_prefix(1);
    return (!value.empty() && digit(value.front())) ||
           (value.size() > 1 && value.front() == '.' && digit(value[1])) || asciiEqual(value, "nan") ||
           asciiEqual(value, "inf") || asciiEqual(value, "infinity");
}
// The numeric fields are a closed vocabulary, in diagnostic emission order.
enum Field {
    ci,
    channelLength,
    vds,
    vgs,
    gateStep,
    channelWidth,
    drainPrimary,
    startVoltage,
    stopVoltage,
    numericFieldCount,
    integrationTime = numericFieldCount,
    timestamp,
    unknown
};
constexpr const char* fieldNames[] = {
    "Ci",       "L_um",          "VDS",           "VGS",          "VGS_step",
    "W_um",     "drain_primary", "primary_start", "primary_stop", "integration_time",
    "timestamp"};
static_assert(std::size(fieldNames) == unknown);
Field scalarField(View label) {
    if (label == "measurementprimarystart" || label == "primarystart") return startVoltage;
    if (label == "measurementprimarystop" || label == "primarystop") return stopVoltage;
    if (label == "vgsstep" || label == "vgstep" || label.ends_with("secondarystep") || label.ends_with("vgsstep"))
        return gateStep;
    if (label.ends_with("integrationtime")) return integrationTime;
    if (label.ends_with("timestamp") || label == "datetime" || label == "measurementtime") return timestamp;
    if (label == "l" || label == "length" || label == "lum" || label == "channellength" ||
        label == "channellengthum")
        return channelLength;
    if (label == "w" || label == "width" || label == "wum" || label == "channelwidth" || label == "channelwidthum")
        return channelWidth;
    if (label == "cox" || label == "ci" || label == "cinfcm2" || label == "cinfcm") return ci;
    return unknown;
}
bool textField(Field field) {
    return field == integrationTime || field == timestamp;
}
// The channel-name and nominal-value lists may arrive in either order. Keep
// each distinct layout until both are known; don't silently choose the last.
struct SetupList {
    std::set<Vector<Text>> rows;
    bool inherited = false;
    void add(Row cells) {
        if (inherited) rows.clear();
        inherited = false;
        while (!cells.empty() && cells.back().empty()) cells = cells.first(cells.size() - 1);
        rows.emplace(cells.begin(), cells.end());
    }
};
struct Setup {
    Meta meta;
    std::array<Declaration, numericFieldCount> declarations;
    SetupList channels, biases;
    void add(Row row) {
        if (row.empty()) return;
        auto tag = marker(row[0]);
        if (tag == Marker::wrapper) {
            row = row.subspan(1);
            if (!row.empty()) tag = marker(row[0]);
        }
        if (tag == Marker::ignored) return;
        if (tag == Marker::title) {
            while (row.size() > 1 && row.back().empty()) row = row.first(row.size() - 1);
        }
        if (row.empty() || row[0].empty()) return;
        const auto label = setupKey(row[0]);
        const auto values = row.subspan(1);
        if (!values.empty()) {
            Text joined(values[0]);
            for (auto v : values.subspan(1)) {
                joined += ", ";
                joined += v;
            }
            meta[tag == Marker::title ? "SetupTitle" : Text(row[0])] = std::move(joined);
        }
        const Role bias = biasRole(label, values);
        if (bias != Role::Unknown) {
            declarations[bias == Role::VG ? vgs : vds].declare(row, label == "measurementbias" ? 2 : 1,
                                                               Quantity::voltage);
            return;
        }
        const auto field = scalarField(label);
        if (field < numericFieldCount) {
            const auto quantity = field == ci                                       ? Quantity::capacitanceDensity
                                  : field == channelWidth || field == channelLength ? Quantity::length
                                                                                    : Quantity::voltage;
            declarations[field].declare(row, 1, quantity);
            return;
        }
        if (label == "measurementprimarysource") {
            const Role role = values.empty() ? Role::Unknown : roleOf(values.front());
            const bool valid = role == Role::VD || role == Role::VG;
            declarations[drainPrimary].merge(valid ? role == Role::VD ? "1" : "0"
                                                   : "Unknown primary voltage source",
                                             valid ? Declaration::Kind::scalar : Declaration::Kind::invalid);
        }
        if (label == "channelvname") channels.add(values);
        if (label == "measurementbiassource") biases.add(values);
        if (textField(field) && !values.empty()) meta[fieldNames[field]] = values.front();
    }
    void apply(Sweep& sweep) const {
        sweep.meta = meta;
        for (auto role : {Role::VD, Role::VG}) {
            const auto field = role == Role::VD ? vds : vgs;
            if (!declarations[field].value.empty() || biases.rows.empty()) continue;
            Declaration nominal;
            bool absent = false;
            for (const auto& names : channels.rows) {
                bool found = false;
                for (size_t i = 0; i < names.size(); ++i)
                    if (roleOf(names[i]) == role) {
                        for (const auto& values : biases.rows) {
                            const View cells[] = {names[i], i < values.size() ? View(values[i]) : View{}};
                            nominal.declare(cells, 1, Quantity::voltage);
                        }
                        found = true;
                    }
                absent |= !found;
            }
            if (nominal.value.empty()) continue;
            if (absent) nominal.merge(Sweep::conflictingBias, Declaration::Kind::conflict);
            nominal.apply(sweep, fieldNames[field]);
            // A channel nominal on the swept drain is not itself a hold.
            if (role == Role::VD && nominal.kind == Declaration::Kind::scalar)
                sweep.meta["VDS_from_channels"] = "1";
        }
        for (size_t i = 0; i < declarations.size(); ++i)
            if (!declarations[i].value.empty()) declarations[i].apply(sweep, fieldNames[i]);
    }
};
constexpr char noHeader[] =
    "No measurement header in first 200 rows. Use VG/ID, VD/ID or V/C columns; split wide sweeps first.";
auto columnCount(Row row) {
    return std::ranges::count_if(row, [](View v) { return roleOf(v) != Role::Unknown; });
}
// Records with structural tags or a scalar magnitude are setup, even when
// their trailing unit/channel cells also spell valid column roles.
bool setupRecord(Row row) {
    if (row.empty()) return true;
    auto tag = marker(row.front());
    if (tag == Marker::wrapper || tag == Marker::ignored || tag == Marker::title) return true;
    const auto label = setupKey(row.front());
    if (label == "measurementbias" || label == "channelvname" || label == "measurementbiassource" ||
        label == "measurementprimarysource")
        return true;
    const auto values = row.subspan(1);
    const Role bias = biasRole(label, values);
    const auto field = scalarField(label);
    if (bias == Role::Unknown && field >= numericFieldCount) return false;
    if (roleOf(row.front()) == Role::Unknown || values.empty() || startsWithMagnitude(values.front())) return true;
    return bias != Role::Unknown && std::none_of(values.begin(), values.end(), [&](View v) {
               return roleOf(v) != Role::Unknown && !unitShift(v, bias);
           });
}
// Both flat grammars bind the original decimal text after resolving header units.
struct FlatRows {
    std::optional<Delimited> file;
    std::span<const Vector<Text>> sheet;

    bool next(Vector<View>& row, Text& error, DialectEvidence* evidence = nullptr) {
        if (file) return file->next(row, error, evidence);
        if (sheet.empty()) return false;
        row.clear();
        row.reserve(sheet.front().size());
        for (auto& cell : sheet.front()) row.push_back(trimWhitespace(cell));
        sheet = sheet.subspan(1);
        return true;
    }
};
// A setup row can contain column names too. Another header before samples
// resolves the tie. Check sample positions, not the ancillary date/index cell.
bool headerAhead(Row candidate, FlatRows probe) {
    Vector<std::pair<size_t, int>> positions;
    for (size_t i = 0; i < candidate.size(); ++i) {
        const auto role = roleOf(candidate[i]);
        if (role == Role::Unknown) continue;
        const char* problem = nullptr;
        // Even an invalid header can be followed by numeric rows. Binding diagnoses it.
        positions.emplace_back(i, columnShift(candidate[i], role, problem).value_or(0));
    }
    Vector<View> row;
    Text decimal, ignored;
    for (size_t i = 0; i < 200; ++i) {
        if (!probe.next(row, ignored)) return false;
        if (setupRecord(row)) continue;
        for (auto [j, shift] : positions) {
            double raw;
            if (j < row.size() &&
                (std::isfinite(scaledDecimal(row[j], shift, decimal)) || (shift && parseNumber(row[j], raw))))
                return false;
        }
        if (columnCount(row) >= 2) return true;
    }
    return true; // No evidence of samples within the scan limit: don't guess.
}

// Keep missing samples in their original rows so the gate and drain traces stay aligned.
struct Columns {
    struct Binding {
        size_t pos;
        Shift shift;
        size_t bad = 0, firstBad = 0;
    };
    Vector<Binding> indices;
    Text decimal;
    bool infer(Row row, Sweep& sweep, Text& error, const FlatRows& remaining) {
        if (row.size() < 2 || setupRecord(row) || columnCount(row) < 2) return false;
        const Role first = roleOf(row.front());
        if ((first == Role::Unknown || first == Role::VG || first == Role::VD) && headerAhead(row, remaining))
            return false;
        return bind(row, sweep, error);
    }
    bool bind(Row row, Sweep& sweep, Text& error) {
        std::array<View, static_cast<size_t>(Role::Unknown)> seen{};
        for (size_t i = 0; i < row.size(); ++i) {
            const Role role = roleOf(row[i]);
            if (role == Role::Unknown) continue;
            auto& first = seen[static_cast<size_t>(role)];
            if (!first.empty()) {
                error = "Ambiguous columns '" + Text(first) + "' and '" + Text(row[i]) + "'";
                return false;
            }
            first = row[i];
            const char* problem = nullptr;
            // Retain the measured role, not a usable value or an absent-column fallback.
            indices.push_back({i, columnShift(row[i], role, problem)});
            if (problem) sweep.diagnostics.push_back(Text(problem) + " unit in column " + Text(row[i]));
            sweep.columns.push_back({role, Text(row[i]), {}});
        }
        if (indices.empty()) {
            error = "DataName header has no recognized measurement columns";
            return false;
        }
        return true;
    }
    bool sample(Row row, size_t line, Sweep& sweep) {
        bool measured = false;
        for (size_t j = 0; j < indices.size(); ++j) {
            auto& binding = indices[j];
            double value = missing;
            if (binding.shift && binding.pos < row.size())
                value = scaledDecimal(row[binding.pos], *binding.shift, decimal);
            if (!std::isfinite(value) && binding.shift && !binding.bad++) binding.firstBad = line;
            sweep.columns[j].values.push_back(value);
            measured |= std::isfinite(value);
        }
        return measured;
    }
    void finish(Sweep& sweep) const {
        for (size_t i = 0; i < sweep.columns.size(); ++i) {
            const auto& binding = indices[i];
            if (binding.bad)
                sweep.diagnostics.push_back(sweep.columns[i].label + ": " + std::to_string(binding.bad) +
                                            " missing or non-finite value(s), first at row " +
                                            std::to_string(binding.firstBad));
        }
        if (!sweep.columns.empty() && sweep.columns.front().values.empty())
            sweep.diagnostics.emplace_back("Header has no data rows");
    }
};
bool padding(Row row) {
    return std::ranges::all_of(row, [](View cell) { return cell.empty(); });
}
bool control(Marker tag) {
    return tag == Marker::title || tag == Marker::header || tag == Marker::sample;
}
bool taggedData(Row row) {
    if (row.empty()) return false;
    const auto tag = marker(row.front());
    return tag == Marker::header || tag == Marker::sample;
}
bool preambleRecord(Row row) {
    return setupRecord(row) || (!row.empty() && textField(scalarField(setupKey(row.front()))));
}

// A flat table has one header. Never pool a second table/preamble on that sheet.
bool flatBoundary(Row row) {
    if (std::ranges::all_of(row, [](View cell) { return cell.empty() || startsWithMagnitude(cell); }))
        return false;
    return control(marker(row.front())) || preambleRecord(row) || columnCount(row) >= 2;
}
constexpr char flatBlockError[] = "Unexpected acquisition record inside flat table; split measurement blocks.";

// Tagged acquisition can salvage closed blocks. The active block remains provisional until a boundary or clean
// EOF.
struct TaggedSweeps {
    enum class State { start, prologue, titled, preamble, bound, rejected, unknownScope };
    State state = State::start;
    Setup setup;
    Columns columns;
    Vector<Sweep> sweeps;
    size_t width = 0;
    bool independentHeader = false;

    // Reserve generated names too. A real title can itself end in " [2]".
    std::map<Text, size_t> nextSuffix;
    Text nextName() {
        auto it = setup.meta.find("SetupTitle");
        const Text title = it != setup.meta.end() ? it->second : "Sweep " + std::to_string(sweeps.size() + 1);
        auto [entry, fresh] = nextSuffix.try_emplace(title, 2);
        if (fresh) return title;
        for (;;) {
            Text name = title + " [" + std::to_string(entry->second++) + "]";
            if (nextSuffix.try_emplace(name, 2).second) return name;
        }
    }

    Sweep& openBlock() {
        if (!sweeps.empty()) columns.finish(sweeps.back());
        for (auto& declaration : setup.declarations) declaration.inherited = true;
        setup.channels.inherited = setup.biases.inherited = true;
        columns.indices.clear();
        Text name = nextName();
        auto& sweep = sweeps.emplace_back();
        sweep.name = std::move(name);
        return sweep;
    }

    void rejectBlock(const char* reason) {
        openBlock().diagnostics.emplace_back(reason);
        state = State::rejected;
    }

    void invalidateBlock(const char* reason) {
        sweeps.back().diagnostics.emplace_back(reason);
        sweeps.back().columns.clear();
        columns.indices.clear();
        state = State::rejected;
    }

    Vector<Sweep> finish(Text& error) {
        if (!error.empty()) {
            if (state == State::bound) {
                // No decoded boundary after these samples: even a plausible fit is untrusted.
                error += " (block: " + sweeps.back().name + ")";
                sweeps.pop_back();
                return std::move(sweeps); // Earlier blocks were finalized by openBlock().
            }
            if (state == State::titled || state == State::preamble)
                error += " (block: " + nextName() + ")";
            else if (state == State::rejected)
                error += " (block: " + sweeps.back().name + ")";
        } else if (state == State::titled || state == State::preamble)
            rejectBlock("Setup has no DataName block");
        if (!sweeps.empty()) columns.finish(sweeps.back());
        return std::move(sweeps);
    }

    Vector<Sweep> read(Delimited file, Text& error, DialectEvidence* evidence);
};

Vector<Sweep> TaggedSweeps::read(Delimited file, Text& error, DialectEvidence* evidence) {
    Vector<View> row;
    size_t line = 0;
    while (file.next(row, error, evidence)) {
        ++line;
        if (padding(row)) continue;
        const auto tag = marker(row.front());
        if (evidence && (control(tag) || setupRecord(row))) {
            file.attribute(*evidence);
            if (file.independentControl() && row.size() > 1 && control(tag)) evidence->recognized = true;
        }
        if (tag == Marker::title) {
            if (state == State::titled || state == State::preamble) rejectBlock("Setup has no DataName block");
            setup = {};
            if (row.size() < 2 || row[1].empty() || control(marker(row[1]))) {
                rejectBlock("SetupTitle has no valid sweep name");
                state = State::unknownScope;
            } else {
                setup.add(row);
                state = State::titled;
            }
        } else if (state == State::unknownScope)
            continue; // No attributable name or geometry until the next title.
        else if (state == State::prologue && control(tag)) {
            rejectBlock("Unknown setup identity before measurement; expected SetupTitle");
            state = State::unknownScope;
        } else if (tag == Marker::header) {
            auto& sweep = openBlock();
            independentHeader = file.independent();
            Text problem;
            if (row.size() > 1 && control(marker(row[1])))
                problem = "Unexpected control in DataName header";
            else
                columns.bind(Row(row).subspan(1), sweep, problem);
            state = problem.empty() ? State::bound : State::rejected;
            if (!problem.empty()) {
                sweep.diagnostics.push_back(std::move(problem));
                sweep.columns.clear();
                columns.indices.clear();
            }
            setup.apply(sweep);
            width = row.size() - 1;
        } else if (tag == Marker::sample) {
            if (state == State::bound) {
                const Row cells = Row(row).subspan(1);
                if (cells.size() <= columns.indices.back().pos ||
                    (cells.size() > width && !padding(cells.subspan(width))) || padding(cells) ||
                    control(marker(cells.front())))
                    invalidateBlock("DataValue does not match its DataName header");
                else if (columns.sample(cells, line, sweeps.back()) && evidence && independentHeader &&
                         file.independent())
                    evidence->independent = true;
            } else if (state != State::rejected)
                rejectBlock("DataValue precedes DataName for this block");
        } else if (asciiEqual(row.front(), "Comment"))
            setup.add(row);
        else if (tag == Marker::wrapper && row.size() > 1 && control(marker(row[1]))) {
            rejectBlock("Acquisition control nested in setup metadata");
            state = State::unknownScope;
        } else if (preambleRecord(row)) {
            if (state == State::bound || state == State::rejected) state = State::preamble;
            setup.add(row);
        } else if (columnCount(row) >= 2) {
            const bool unknownTitle = state == State::prologue;
            rejectBlock("Expected DataName before measurement columns");
            if (unknownTitle) state = State::unknownScope;
        } else if (state == State::titled && !startsWithMagnitude(row.front())) {
            setup.add(row); // Instrument metadata within an explicitly opened setup.
        } else if ((state == State::start || state == State::prologue) && !startsWithMagnitude(row.front())) {
            state = State::prologue; // File metadata before a title, or a damaged title: don't guess yet.
        } else {
            // A damaged sample could change a fit even if the remaining points look valid.
            if (state == State::bound && std::ranges::any_of(row, startsWithMagnitude))
                invalidateBlock("Unexpected untagged sample; expected DataValue or a new SetupTitle");
            else if (state != State::rejected)
                rejectBlock("Unrecognized acquisition record; cannot attribute block until next SetupTitle");
            state = State::unknownScope;
        }
    }
    return finish(error);
}

void readFlat(FlatRows rows, Setup& setup, Sweep& sweep, Text& error, DialectEvidence* evidence = nullptr) {
    Columns columns;
    Vector<View> row;
    bool independentHeader = false;
    for (size_t line = 1; error.empty() && rows.next(row, error, evidence); ++line) {
        if (rows.file) {
            if (row.size() == 1 && row.front().empty()) continue;
            if (evidence && (!sweep.columns.empty() || setupRecord(row))) rows.file->attribute(*evidence);
        } else if (taggedData(row)) {
            error = "Tagged measurement record on flat workbook sheet; use a plain header and data rows.";
            break;
        }
        if (sweep.columns.empty()) {
            if (rows.file && padding(row)) continue;
            if (line > 200) break;
            const bool bound = columns.infer(row, sweep, error, rows);
            if (rows.file && evidence && (bound || !error.empty())) {
                independentHeader = rows.file->independent();
                evidence->recognized |= independentHeader;
                if (bound) rows.file->attribute(*evidence);
            }
            if (!bound) {
                if (error.empty()) setup.add(row);
            } else if (rows.file)
                setup.apply(sweep);
            else {
                for (auto& col : sweep.columns) col.values.reserve(rows.sheet.size());
            }
        } else if (flatBoundary(row)) {
            error = flatBlockError;
            break;
        } else if (columns.sample(row, line, sweep) && evidence && independentHeader && rows.file->independent())
            evidence->independent = true;
    }
    if (error.empty()) columns.finish(sweep);
}

Vector<Sweep> decodeSweeps(Delimited file, View filename, Text& error, DialectEvidence* evidence = nullptr) {
    // Structural evidence anywhere in the source takes precedence over flat inference,
    // including DataValue after what looks like an ancillary-column flat header.
    Vector<View> row;
    for (auto probe = file.remaining(); probe.next(row, error, evidence);)
        if (control(marker(row.front()))) return TaggedSweeps{}.read(std::move(file), error, evidence);
    if (!error.empty()) return {};
    Setup setup;
    Vector<Sweep> sweeps(1);
    sweeps.front().name = filename.substr(filename.find_last_of("/\\") + 1);
    readFlat({std::move(file), {}}, setup, sweeps.front(), error, evidence);
    if (error.empty() && sweeps.front().columns.empty()) error = noHeader;
    if (!error.empty()) return {};
    return sweeps;
}

enum class Evidence { none, recognized, measured };
struct Interpretation {
    DialectEvidence evidence;
    Text problem;
    Vector<Sweep> sweeps;
    Evidence support;
    Interpretation(Delimited file, View filename)
        : sweeps(decodeSweeps(file, filename, problem, &evidence)),
          support(evidence.recognized ? Evidence::recognized : Evidence::none) {
        const bool corroborated =
            evidence.independent || (evidence.overlap == Claim::interiorFault && evidence.recognized);
        if (corroborated) {
            for (const auto& sweep : sweeps) {
                for (const auto& column : sweep.columns) {
                    if (std::ranges::any_of(column.values, [](double value) { return std::isfinite(value); }))
                        support = Evidence::measured;
                }
            }
        }
        // Independent evidence can contest a rival. It cannot make another
        // block cut from a complete quoted cell publishable in this file.
        if (evidence.overlap >= Claim::torn ||
            (evidence.overlap == Claim::interiorFault && !evidence.recognized)) {
            sweeps.clear();
            problem = ambiguousDelimiter;
        }
    }
};
Vector<Sweep> textSweeps(View bytes, View filename, View ext, Text& error) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    if (ext == ".csv" || ext == ".tsv")
        return decodeSweeps(Delimited(bytes, ext == ".csv" ? ',' : '\t'), filename, error);

    const auto claims = Delimited::quoteClaims(bytes);
    auto parse = [&](View input, size_t i) {
        return Interpretation(Delimited(input, i ? '\t' : ',', claims[1 - i]), filename);
    };
    auto comma = parse(bytes, 0), tab = parse(bytes, 1);
    auto commaSupport = comma.support, tabSupport = tab.support;
    const auto commaFault = comma.evidence.fault, tabFault = tab.evidence.fault;
    const auto cut = std::min(commaFault, tabFault);
    if (cut != View::npos &&
        ((commaSupport >= tabSupport && tabFault == cut) || (tabSupport >= commaSupport && commaFault == cut))) {
        // The rival may have found its first measurement *after* the fault.
        // Compare the common prefix for dialect evidence only. Never return
        // those provisional samples: the full parse drops the unfinished block.
        const auto prefix = bytes.substr(0, cut);
        const auto prefixComma = parse(prefix, 0).support, prefixTab = parse(prefix, 1).support;
        if ((commaFault == cut && prefixComma != Evidence::none) ||
            (tabFault == cut && prefixTab != Evidence::none)) {
            commaSupport = prefixComma;
            tabSupport = prefixTab;
        }
    }
    // A disputed interpretation cannot borrow a good sample elsewhere to
    // overrule an independently recognized (even invalid) competing scope.
    if ((commaSupport > tabSupport && comma.evidence.overlap != Claim::none && tabSupport != Evidence::none) ||
        (tabSupport > commaSupport && tab.evidence.overlap != Claim::none && commaSupport != Evidence::none)) {
        error = ambiguousDelimiter;
        return {};
    }
    if (commaSupport != tabSupport) {
        auto& chosen = commaSupport > tabSupport ? comma : tab;
        error = std::move(chosen.problem);
        return std::move(chosen.sweeps);
    }
    if (commaSupport != Evidence::none || comma.evidence.overlap != Claim::none ||
        tab.evidence.overlap != Claim::none)
        error = ambiguousDelimiter;
    else if (!comma.problem.empty() && comma.problem != noHeader)
        error = std::move(comma.problem);
    else
        error = tab.problem.empty() ? noHeader : std::move(tab.problem);
    return {};
}

bool named(View sheet, View prefix) {
    return sheet.size() >= prefix.size() && asciiEqual(sheet.substr(0, prefix.size()), prefix) &&
           (sheet.size() == prefix.size() || sheet[prefix.size()] == '(' || sheet[prefix.size()] == ' ');
}
Vector<Sweep> bookSweeps(View bytes, Text& error) {
    const auto book = readMeasurementRows(bytes, error);
    if (!error.empty()) return {};
    Vector<Sweep> out;
    Vector<View> row;
    for (const auto& sheet : book) {
        const View name = trimWhitespace(sheet.name);
        if (named(name, "Setup")) continue;
        Setup setup;
        Text headerError;
        if (named(name, "List")) {
            for (const auto& config : book) {
                const View configName = trimWhitespace(config.name);
                if (!named(configName, "Setup") ||
                    !asciiEqual(trimWhitespace(configName.substr(5)), trimWhitespace(name.substr(4))))
                    continue;
                FlatRows metadata{{}, config.rows};
                while (metadata.next(row, headerError)) {
                    if (taggedData(row)) {
                        headerError = "Measurement record in paired Setup sheet";
                        break;
                    }
                    setup.add(row);
                }
            }
        }
        auto& sweep = out.emplace_back();
        sweep.name = sheet.name;
        readFlat({{}, sheet.rows}, setup, sweep, headerError);
        if (!headerError.empty()) {
            sweep.columns.clear();
            sweep.diagnostics.push_back(std::move(headerError));
        } else if (sweep.columns.empty()) {
            // Notes with only prose are ancillary. Never discard a numeric table or a broken header.
            if (asciiEqual(trimWhitespace(sheet.name), "Notes") &&
                std::ranges::all_of(sheet.rows, [](const auto& row) {
                    return std::ranges::all_of(row, [](const Text& cell) {
                        double value;
                        return roleOf(cell) == Role::Unknown && !parseNumber(cell, value);
                    });
                })) {
                out.pop_back();
                continue;
            }
            sweep.diagnostics.emplace_back(noHeader);
        }
        setup.apply(sweep);
    }
    if (out.empty()) error = "Workbook contains no measurement sheets";
    return out;
}
} // namespace

std::string_view measurementExtension(std::string_view filename) {
    const auto ext = suffix(filename);
    for (auto type : {".csv", ".tsv", ".txt", ".dat", ".xlsx"})
        if (asciiEqual(ext, type)) return type;
    return {};
}

Vector<Sweep> readMeasurement(std::string_view filename, std::string_view bytes, Text& error) {
    error.clear();
    const auto ext = measurementExtension(filename);
    Vector<Sweep> sweeps;
    if (ext == ".xlsx")
        sweeps = bookSweeps(bytes, error);
    else if (!ext.empty())
        sweeps = textSweeps(bytes, filename, ext, error);
    else {
        error = "Unsupported measurement file extension: " + asciiLower(Text(suffix(filename)));
        return {};
    }
    const double l = channelLengthFromPath(filename);
    if (std::isfinite(l))
        for (auto& s : sweeps)
            if (s.meta.emplace("L_um", number(l)).second) s.diagnostics.emplace_back("L inferred from path");
    return sweeps;
}
} // namespace px
