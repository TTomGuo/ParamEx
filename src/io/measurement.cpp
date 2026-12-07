#include "measurement.h"
#include "workbook.h"
#include "../core/numeric.h"
#include "../core/utf.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <span>

namespace px {
namespace {
using View = std::string_view;
using Row = std::span<const View>;
using Meta = decltype(Sweep::meta);
View trim(View s) {
    const auto i = s.find_first_not_of(" \t\r\n");
    if (i == s.npos) return {};
    return s.substr(i,s.find_last_not_of(" \t\r\n")-i+1);
}
char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c+'a'-'A') : c; }
bool same(View s, View t) {
    return s.size() == t.size() && std::equal(s.begin(),s.end(),t.begin(),
        [](char a,char b){ return lower(a) == lower(b); });
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
Text key(View s) {
    Text out;
    for (char c : s) if (letter(c) || digit(c)) out += lower(c);
    return out;
}
// Role spelling and unit validation see the same bracket groups.
bool labelParts(View label, auto plain, auto unit) {
    while (!label.empty()) {
        const auto open = label.find_first_of("([{)]}");
        plain(label.substr(0,open));
        if (open == label.npos) break;
        const char closing = label[open]=='(' ? ')' : label[open]=='[' ? ']' : label[open]=='{' ? '}' : '\0';
        const auto end = label.find_first_of("([{)]}",open+1);
        if (end == label.npos || label[end] != closing) return false;
        unit(trim(label.substr(open+1,end-open-1)));
        label.remove_prefix(end+1);
    }
    return true;
}
Role roleOf(View label) {
    Text k;
    labelParts(label,[&](View part){ k += key(part); },[](View){});
    static constexpr std::pair<View,Role> names[] = {
        {"vg",Role::VG},{"vgs",Role::VG},{"gatev",Role::VG},{"gatevoltage",Role::VG},
        {"v",Role::VG},{"voltage",Role::VG},{"voltagev",Role::VG},{"biasv",Role::VG},{"vbias",Role::VG},
        {"vd",Role::VD},{"vds",Role::VD},{"drainv",Role::VD},{"drainvoltage",Role::VD},
        {"id",Role::ID},{"ids",Role::ID},{"draini",Role::ID},{"draincurrent",Role::ID},{"absid",Role::ID},
        {"ig",Role::IG},{"gatei",Role::IG},{"gatecurrent",Role::IG},{"absig",Role::IG},
        {"is",Role::IS},{"sourcei",Role::IS},{"sourcecurrent",Role::IS},{"absis",Role::IS},
        {"c",Role::C},{"cf",Role::C},{"cp",Role::C},{"cpf",Role::C},{"cs",Role::C},{"csf",Role::C},
        {"capacitance",Role::C},{"capacitancef",Role::C},{"g",Role::G},{"gp",Role::G},{"conductance",Role::G},
        {"f",Role::F},{"freq",Role::F},{"frequency",Role::F},{"frequencyhz",Role::F},{"freqhz",Role::F}
    };
    for (auto [name,role] : names) if (k == name) return role;
    return Role::Unknown;
}
using Shift = std::optional<int>; // exact power of ten; nullopt means unsupported
Shift unitShift(View u, Role role) {
    const View base = role == Role::C ? "F" : role == Role::G ? "S" : role == Role::F ? "Hz" :
                      role == Role::VG || role == Role::VD ? "V" : "A";
    if (u.size() >= base.size() && same(u.substr(u.size()-base.size()),base)) {
        u.remove_suffix(base.size());
        if (u.empty()) return 0;
        if (u == "f") return -15;
        if (u == "p") return -12;
        if (u == "n") return -9;
        if (u == "u" || u == "µ" || u == "μ") return -6;
        if (u == "m") return -3;
        if (u == "k" || u == "K") return 3;
        if (u == "M") return 6;
        if (u == "G") return 9;
    }
    return {};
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
    if (!labelParts(label,[](View){},[&](View unit){
        if (!problem) problem = units.accept(unitShift(unit,role));
    })) problem = "Unclosed";
    return problem ? Shift{} : Shift{units.declared.value_or(0)};
}
Shift areaShift(View unit) {
    for (View exponent : {"^2","²","2"}) if (unit.ends_with(exponent)) {
        unit.remove_suffix(exponent.size());
        if (unit == "cm") return 0;
        if (unit == "mm") return -2;
        if (unit == "um" || unit == "µm" || unit == "μm") return -8;
        if (unit == "m") return 4;
        break;
    }
    return {};
}

enum class Claim { none, interiorFault, torn, closed };
struct QuotedCell {
    View payload;
    const char* record;
    Claim kind;
    bool containsOrigin(const QuotedCell& other) const {
        const auto begin = payload.data(), end = begin+payload.size();
        const auto opener = other.payload.data()-1;
        return kind == Claim::closed && ((begin <= opener && opener <= end) ||
                                         (begin <= other.record && other.record < end));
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
    bool decode(Vector<View>& row,Text& error,auto visit) {
        if (data.empty()) return false;
        row.clear();
        const View record = data;
        auto fail = [&](const char* reason) {
            // Report the physical start line of the unreadable record, even after multiline cells.
            const auto prefix = source.substr(0,source.size()-record.size());
            size_t line = 1;
            for (size_t i = 0; i < prefix.size(); ++i)
                if (prefix[i] == '\r' || (prefix[i] == '\n' && (!i || prefix[i-1] != '\r'))) ++line;
            error = "Line "+std::to_string(line)+": "+reason;
            return false;
        };
        bool doubled = false;
        const char stops[] = {sep,'\r','\n','\0'};
        for (;;) {
            View value;
            while (data.starts_with(' ')) data.remove_prefix(1);
            const bool quoted = data.starts_with('"');
            if (quoted) {
                data.remove_prefix(1);
                size_t p = 0;
                for (;;) {
                    p = data.find('"',p);
                    if (p == data.npos || p+1 == data.size() || data[p+1] != '"') break;
                    doubled = true;
                    p += 2;
                }
                value = data.substr(0,p);
                data.remove_prefix(value.size());
                if (p == data.npos) { visit(value,true); return fail("Unterminated quoted cell"); }
                data.remove_prefix(1);
                while (data.starts_with(' ')) data.remove_prefix(1);
            } else {
                value = data.substr(0,data.find_first_of(stops));
                data.remove_prefix(value.size());
            }
            visit(value,quoted);
            row.push_back(trim(value));
            if (data.empty()) break;
            const char end = data.front();
            data.remove_prefix(1);
            if (end == sep) continue;
            if (end == '\r' && data.starts_with('\n')) data.remove_prefix(1);
            if (end == '\r' || end == '\n') break;
            return fail("Unexpected text after quoted cell");
        }
        const auto length = record.size()-data.size();
        if (!validUtf8(record.substr(0,length))) return fail(invalidUnicode);
        if (doubled) {
            unescaped.clear();
            unescaped.reserve(length);
            for (auto& field : row) if (field.find("\"\"") != View::npos) {
                const auto start = unescaped.size();
                for (size_t i = 0; i < field.size(); ++i) {
                    unescaped += field[i];
                    if (field[i] == '"' && i+1 < field.size() && field[i+1] == '"') ++i;
                }
                field = View(unescaped).substr(start);
            }
        }
        return true;
    }
public:
    explicit Delimited(View s,char delimiter,std::span<const QuotedCell> quotes = {}) :
        source(s), data(s), sep(delimiter), foreign(quotes) {}
    Delimited remaining() const { return Delimited(data,sep,foreign); }
    bool independent() const { return overlap == Claim::none; }
    bool independentControl() const { return independentTag; }
    void attribute(DialectEvidence& evidence) const { evidence.overlap = std::max(evidence.overlap,overlap); }
    // Decode both from byte zero, without restarting at physical newlines.
    // Complete fields are counterevidence, not votes for their dialect.
    static auto quoteClaims(View bytes) {
        std::array<Vector<QuotedCell>,2> claims;
        if (bytes.find('"') == View::npos) return claims;
        Delimited files[] = {Delimited(bytes,','),Delimited(bytes,'\t')};
        Vector<View> cells;
        Text problem;
        for (size_t i = 0; i < 2; ++i) {
            auto& f = files[i];
            const char splits[] = {f.other(),'\r','\n',0};
            while (!f.data.empty()) {
                const auto start = f.data.data();
                const auto begin = claims[i].size();
                if (f.decode(cells,problem,[&](View v,bool quoted){
                    if (quoted && v.find_first_of(splits) != v.npos) claims[i].push_back({v,start,Claim::closed});
                })) continue;
                const View last = claims[i].size() > begin ? claims[i].back().payload : View{};
                claims[i].resize(begin); // no fields from a malformed record
                if (!last.empty() && last.data()+last.size() == bytes.data()+bytes.size())
                    claims[i].push_back({last,start,Claim::torn});
                break;
            }
        }
        // Starting inside a rival field weakens a fault but does not erase it:
        // samples found only inside that suffix cannot corroborate themselves.
        for (size_t i = 0; i < 2; ++i) if (!claims[i].empty() && claims[i].back().kind == Claim::torn) {
            auto& torn = claims[i].back();
            for (const auto& rival : claims[1-i]) if (rival.containsOrigin(torn)) {
                // At most two disjoint cells contain the record start/opener.
                // A closing quote borrowed from an earlier field isn't a witness.
                if (std::ranges::none_of(claims[i],[&](const auto& field){ return field.containsOrigin(rival); }))
                    torn.kind = Claim::interiorFault;
            }
        }
        return claims;
    }
    bool next(Vector<View>& row,Text& error,DialectEvidence* evidence = nullptr) {
        const View start = data;
        overlap = Claim::none;
        // Compare the actual field/record terminator, after any closing quote
        // and padding. One grammar's closing quote can be the other's opener.
        auto boundaryAt = [&](const char* boundary) {
            while (!foreign.empty()) {
                const auto claim = foreign.front();
                if (boundary < claim.payload.data()) break;
                const char* end = claim.payload.data()+claim.payload.size();
                if (boundary < end) {
                    overlap = std::max(overlap,claim.kind);
                    break;
                }
                foreign = foreign.subspan(1);
            }
        };
        if (!start.empty()) boundaryAt(start.data());
        const bool ok = decode(row,error,[&](View,bool){
            if (!data.empty()) boundaryAt(data.data());
            if (row.empty()) independentTag = independent();
        });
        if (!ok && evidence && !error.empty()) evidence->fault = source.size()-start.size();
        return ok;
    }
};

Text suffix(View path) {
    Text e(path.substr(path.rfind('.') == path.npos ? path.size() : path.rfind('.')));
    for (auto& c : e) c = lower(c);
    return e;
}
double lengthToken(View part) {
    double x;
    for (size_t i = 0; i < part.size(); ++i) {
        if (i && (letter(part[i-1]) || digit(part[i-1]))) continue;
        size_t start = i;
        const bool prefixed = lower(part[start]) == 'l';
        if (prefixed) {
            ++start;
            if (start < part.size() && (part[start] == '=' || part[start] == '_')) ++start;
        }
        size_t end = start;
        while (end < part.size() && (digit(part[end]) || part[end] == '.')) ++end;
        if (end == start || !parseNumber(part.substr(start,end-start),x) || x <= 0) continue;
        bool unit = false;
        for (View u : {"um","µm","μm"}) if (same(part.substr(end,u.size()),u)) {
            end += u.size();
            unit = true;
            break;
        }
        if ((prefixed || unit) && (end == part.size() || (!letter(part[end]) && !digit(part[end])))) return x;
    }
    return missing;
}
}

double channelLengthFromPath(std::string_view filename, bool allowNumericParent) {
    bool folder = false;
    double numeric = missing;
    for (;;) {
        const auto slash = filename.find_last_of("/\\");
        auto part = slash == filename.npos ? filename : filename.substr(slash+1);
        if (!folder) {
            const auto dot = part.rfind('.');
            if (dot != part.npos && dot+1 < part.size() && letter(part[dot+1])) part = part.substr(0,dot);
        }
        const double l = lengthToken(part);
        if (std::isfinite(l)) return l;
        if (folder && allowNumericParent) {
            if (!parseNumber(part,numeric) || numeric <= 0) numeric = missing;
            allowNumericParent = false;
        }
        if (slash == filename.npos) return numeric;
        filename = filename.substr(0,slash);
        folder = true;
    }
}

namespace {
// Apply a power-of-ten unit conversion before rounding to double.
// Rounding the input and then multiplying can split aliases or erase a real step.
double scaledDecimal(View value, int shift) {
    double result;
    if (!shift) return parseNumber(value,result) ? result : missing;
    const auto e = value.find_first_of("eE");
    int exponent = 0;
    if (e != value.npos) {
        auto digits = value.substr(e+1);
        if (digits.starts_with('+')) {
            digits.remove_prefix(1);
            if (digits.empty() || !digit(digits.front())) return missing;
        }
        const auto end = digits.data()+digits.size();
        auto parsed = std::from_chars(digits.data(),end,exponent);
        if (parsed.ec != std::errc{} || parsed.ptr != end) return missing;
    }
    return parseNumber(Text(value.substr(0,e)) + "e" + std::to_string(static_cast<long long>(exponent)+shift),result) ? result : missing;
}
// A scalar declaration can carry the same unit on the tag, role, magnitude or in
// a separate cell. Resolve all declarations before interpreting the decimal.
enum class Quantity { voltage, area, length, capacitanceDensity, frequency };
Text scalarValue(Row row, size_t magnitude, Quantity quantity, Text& error) {
    const bool voltage = quantity == Quantity::voltage;
    const Text name = voltage ? "voltage" : quantity == Quantity::area ? "area" :
                      quantity == Quantity::length ? "length" : quantity == Quantity::frequency ? "frequency" : "Ci";
    auto shiftOf = [quantity](View unit) -> Shift {
        if (quantity == Quantity::voltage) return unitShift(unit,Role::VG);
        if (quantity == Quantity::frequency) return unitShift(unit,Role::F);
        if (quantity == Quantity::area) return areaShift(unit);
        if (quantity == Quantity::length) {
            if (unit == "µm" || unit == "μm" || unit == "um") return 0;
            if (unit == "nm") return -3;
            if (unit == "mm") return 3;
            if (unit == "cm") return 4;
            if (unit == "m") return 6;
        } else if (const auto slash = unit.find('/'); slash != View::npos) {
            auto c = unitShift(trim(unit.substr(0,slash)),Role::C), area = areaShift(trim(unit.substr(slash+1)));
            if (c && area) return *c+9-*area;
        }
        return {};
    };
    Units units;
    View first;
    auto declare = [&](View unit) {
        if (!error.empty()) return;
        if (const auto problem = units.accept(shiftOf(unit))) {
            error = Text(problem)+" "+name;
            error += View(problem)=="Conflicting" ? " units '"+Text(first)+"' and '" : " unit '";
            error += Text(unit)+"'";
        } else first = unit;
    };
    for (View label : row.first(magnitude)) {
        auto open = label.find_first_of("([{");
        const auto k = key(label.substr(0,open));
        if (quantity == Quantity::area && k.starts_with("areacm")) declare("cm2");
        if (quantity == Quantity::length && k.ends_with("um")) declare("um");
        if (quantity == Quantity::capacitanceDensity && k.starts_with("cinfcm")) declare("nF/cm2");
        if (quantity == Quantity::frequency && k.ends_with("hz")) declare("Hz");
        if (!labelParts(label,[](View){},declare)) error = "Unclosed " + name + " unit in " + Text(label);
    }
    auto cells = row.subspan(magnitude);
    View value;
    if (!cells.empty()) { value = cells.front(); cells = cells.subspan(1); }
    const auto suffix = value.find_first_not_of("+-0123456789.eE");
    if (suffix != value.npos && (suffix != 0 || shiftOf(value))) {
        declare(trim(value.substr(suffix)));
        value = value.substr(0,suffix);
    }
    for (View cell : cells) {
        double numeric;
        if (!cell.empty() && (!voltage || !parseNumber(cell,numeric))) declare(cell);
    }
    if (!error.empty()) return error;
    if (voltage && value.empty()) return {};
    const double scaled = scaledDecimal(value,units.declared.value_or(0));
    if (!voltage && !(scaled > 0)) return error = "Expected a positive " + name + " magnitude, got '" + Text(value) + "'";
    if (!std::isfinite(scaled)) return error = "Invalid " + name + " magnitude '" + Text(value) + "'";
    return number(scaled == 0 ? 0 : scaled);
}
enum class Marker { ordinary, title, header, sample, wrapper, ignored };
Marker marker(View tag) {
    if (same(tag,"DataValue")) return Marker::sample;
    if (same(tag,"DataName")) return Marker::header;
    if (same(tag,"SetupTitle")) return Marker::title;
    if (same(tag,"SetupParameters") || same(tag,"SetupParameter") || same(tag,"TestParameter") || same(tag,"MetaData"))
        return Marker::wrapper;
    if (same(tag,"PrimitiveTest") || same(tag,"AnalysisSetup") || same(tag,"Dimension1") || same(tag,"Dimension2"))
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
        Text v = scalarValue(row,magnitude,quantity,error);
        Kind next = error.empty() ? Kind::scalar : Kind::invalid;
        if (v.empty()) { next = Kind::missingMagnitude; v = "Invalid voltage magnitude ''"; }
        merge(std::move(v),next);
    }
    void merge(Text v, Kind next) {
        if (inherited || value.empty()) { value = std::move(v); kind = next; }
        else if (value != v) { value = Sweep::conflictingBias; kind = Kind::conflict; }
        inherited = false;
    }
    void apply(Sweep& s, const Text& field) const {
        const Role role = field == "VDS" ? Role::VD : field == "VGS" ? Role::VG : Role::Unknown;
        if (role != Role::Unknown && (kind == Kind::conflict || kind == Kind::missingMagnitude)) {
            const bool measured = s.get(role) != nullptr;
            const Text reason = kind == Kind::conflict ? Text("Conflicting ")+field+" declarations" : Text(field)+": "+value;
            s.diagnostics.push_back(reason+"; "+
                (measured ? "using measured column only." : "no measured column; correct this sweep's setup."));
            if (measured) { s.meta.erase(field); return; }
        } else if (kind != Kind::scalar) {
            const Text reason = kind == Kind::conflict ? "Conflicting "+(field == "area_cm2" ? "area" : field)+" declarations" : value;
            s.diagnostics.push_back(field+": "+reason);
            s.meta[field] = reason;
            return;
        }
        s.meta[field] = value;
    }
};
Text setupKey(View tag) { return key(tag.substr(0,tag.find_first_of("([{"))); }
Role biasRole(View label, Row values) {
    if (label == "measurementbias" && !values.empty()) {
        const auto r = roleOf(values.front());
        if (r == Role::VD || r == Role::VG) return r;
    }
    if (label == "vd" || label == "vds" || label == "fixedvds" || label == "measurementbiasvds" ||
        label == "measurementbiasvd") return Role::VD;
    if (label == "vg" || label == "vgs" || label == "fixedvgs" || label == "measurementbiasvgs" ||
        label == "measurementbiasvg") return Role::VG;
    return Role::Unknown;
}
// A numeric prefix suffices: validating attached units belongs to Setup.
bool startsWithMagnitude(View value) {
    if (value.starts_with('+') || value.starts_with('-')) value.remove_prefix(1);
    return (!value.empty() && digit(value.front())) ||
        (value.size() > 1 && value.front() == '.' && digit(value[1])) ||
        same(value,"nan") || same(value,"inf") || same(value,"infinity");
}
View scalarField(View label) {
    if (label == "measurementprimarystart" || label == "primarystart") return "primary_start";
    if (label == "measurementprimarystop" || label == "primarystop") return "primary_stop";
    if (label == "vgsstep" || label == "vgstep" || label.ends_with("secondarystep") || label.ends_with("vgsstep")) return "VGS_step";
    if (label == "f" || label.ends_with("frequency") || label.ends_with("frequencyhz")) return "frequency_Hz";
    if (label.ends_with("integrationtime")) return "integration_time";
    if (label.ends_with("timestamp") || label == "datetime" || label == "measurementtime") return "timestamp";
    if (label == "l" || label == "length" || label == "lum" || label == "channellength" || label == "channellengthum") return "L_um";
    if (label == "w" || label == "width" || label == "wum" || label == "channelwidth" || label == "channelwidthum") return "W_um";
    if (label == "area" || label == "areacm2" || label == "areacm" || label == "gatearea") return "area_cm2";
    if (label == "ci" || label == "cinfcm2" || label == "cinfcm") return "Ci";
    return {};
}
bool textField(View field) { return field == "integration_time" || field == "timestamp"; }
// The channel-name and nominal-value lists may arrive in either order. Keep
// each distinct layout until both are known; don't silently choose the last.
struct SetupList {
    std::set<Vector<Text>> rows;
    bool inherited = false;
    void add(Row cells) {
        if (inherited) rows.clear();
        inherited = false;
        while (!cells.empty() && cells.back().empty()) cells = cells.first(cells.size()-1);
        rows.emplace(cells.begin(),cells.end());
    }
};
struct Setup {
    Meta meta;
    std::map<Text,Declaration> declarations;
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
            while (row.size() > 1 && row.back().empty()) row = row.first(row.size()-1);
        }
        if (row.empty() || row[0].empty()) return;
        const auto label = setupKey(row[0]);
        const auto values = row.subspan(1);
        if (!values.empty()) {
            Text joined(values[0]);
            for (auto v : values.subspan(1)) { joined += ", "; joined += v; }
            meta[tag == Marker::title ? "SetupTitle" : Text(row[0])] = std::move(joined);
        }
        const Role bias = biasRole(label,values);
        if (bias != Role::Unknown) {
            declarations[bias == Role::VG ? "VGS" : "VDS"].declare(row,label == "measurementbias" ? 2 : 1,Quantity::voltage);
            return;
        }
        const View field = scalarField(label);
        if (!field.empty() && !textField(field)) {
            const auto quantity = field == "area_cm2" ? Quantity::area : field == "Ci" ? Quantity::capacitanceDensity :
                field == "W_um" || field == "L_um" ? Quantity::length : field == "frequency_Hz" ? Quantity::frequency : Quantity::voltage;
            declarations[Text(field)].declare(row,1,quantity);
            return;
        }
        if (label == "measurementprimarysource") {
            const Role role = values.empty() ? Role::Unknown : roleOf(values.front());
            const bool valid = role == Role::VD || role == Role::VG;
            declarations["drain_primary"].merge(valid ? role == Role::VD ? "1" : "0" : "Unknown primary voltage source",
                valid ? Declaration::Kind::scalar : Declaration::Kind::invalid);
        }
        if (label == "channelvname") channels.add(values);
        if (label == "measurementbiassource") biases.add(values);
        if (textField(field) && !values.empty()) meta[Text(field)] = values.front();
    }
    void apply(Sweep& s) const {
        auto& m = s.meta;
        m = meta;
        for (auto role : {Role::VD,Role::VG}) {
            const Text field = role == Role::VD ? "VDS" : "VGS";
            if (declarations.contains(field) || biases.rows.empty()) continue;
            std::set<std::pair<size_t,View>> positions;
            bool absent = false;
            for (const auto& names : channels.rows) {
                bool found = false;
                for (size_t i = 0; i < names.size(); ++i) if (roleOf(names[i]) == role) {
                    positions.emplace(i,names[i]);
                    found = true;
                }
                absent |= !found;
            }
            if (positions.empty()) continue;
            Declaration nominal;
            for (const auto& values : biases.rows) for (auto [i,label] : positions) {
                const View cells[] = {label,i < values.size() ? View(values[i]) : View{}};
                nominal.declare(cells,1,Quantity::voltage);
            }
            if (absent) nominal.merge(Sweep::conflictingBias,Declaration::Kind::conflict);
            nominal.apply(s,field);
            // A channel nominal on the swept drain is not itself a hold.
            if (role == Role::VD && nominal.kind == Declaration::Kind::scalar) m["VDS_from_channels"] = "1";
        }
        for (const auto& [field,d] : declarations) d.apply(s,field);
    }
};
constexpr char noHeader[] = "No measurement header in first 200 rows. Use VG/ID, VD/ID or V/C columns; split wide sweeps first.";
auto columnCount(Row row) {
    return std::ranges::count_if(row,[](View v){ return roleOf(v) != Role::Unknown; });
}
// Records with structural tags or a scalar magnitude are setup, even when
// their trailing unit/channel cells also spell valid column roles.
bool setupRecord(Row row) {
    if (row.empty()) return true;
    auto tag = marker(row.front());
    if (tag == Marker::wrapper || tag == Marker::ignored || tag == Marker::title) return true;
    const auto label = setupKey(row.front());
    if (label == "measurementbias" || label == "channelvname" || label == "measurementbiassource" ||
        label == "measurementprimarysource") return true;
    const auto values = row.subspan(1);
    const Role bias = biasRole(label,values);
    const auto field = scalarField(label);
    if (bias == Role::Unknown && (field.empty() || textField(field))) return false;
    if (roleOf(row.front()) == Role::Unknown || values.empty() || startsWithMagnitude(values.front())) return true;
    return bias != Role::Unknown && std::none_of(values.begin(),values.end(),[&](View v) {
        return roleOf(v) != Role::Unknown && !unitShift(v,bias);
    });
}
// A setup row can contain column names too. Another header before samples
// resolves the tie. Check sample positions, not the ancillary date/index cell.
bool headerAhead(Row candidate, auto next) {
    Vector<std::pair<size_t,int>> positions;
    for (size_t i = 0; i < candidate.size(); ++i) {
        const auto role = roleOf(candidate[i]);
        if (role == Role::Unknown) continue;
        const char* problem = nullptr;
        // Even an invalid header can be followed by numeric rows. Binding diagnoses it.
        positions.emplace_back(i,columnShift(candidate[i],role,problem).value_or(0));
    }
    Vector<View> row;
    for (size_t i = 0; i < 200; ++i) {
        if (!next(row)) return false;
        if (setupRecord(row)) continue;
        for (auto [j,shift] : positions) {
            double raw;
            if (j < row.size() && (std::isfinite(scaledDecimal(row[j],shift)) || (shift && parseNumber(row[j],raw))))
                return false;
        }
        if (columnCount(row) >= 2) return true;
    }
    return true; // No evidence of samples within the scan limit: don't guess.
}
struct Columns {
    struct Binding { size_t pos; Shift shift; size_t bad = 0, firstBad = 0; };
    Vector<Binding> indices;
    bool infer(Row row, Sweep& s, Text& error, auto laterHeader) {
        if (row.size() < 2 || setupRecord(row) || columnCount(row) < 2) return false;
        const Role first = roleOf(row.front());
        if ((first == Role::Unknown || first == Role::VG || first == Role::VD || first == Role::F) && laterHeader()) return false;
        return bind(row,s,error);
    }
    bool bind(Row row, Sweep& s, Text& error) {
        std::array<View,8> seen{};
        for (size_t i = 0; i < row.size(); ++i) {
            const Role r = roleOf(row[i]);
            if (r == Role::Unknown) continue;
            auto& first = seen[static_cast<size_t>(r)];
            if (!first.empty()) {
                error = "Ambiguous columns '" + Text(first) + "' and '" + Text(row[i]) + "'";
                return false;
            }
            first = row[i];
            const char* problem = nullptr;
            // Retain the measured role, not a usable value or an absent-column fallback.
            indices.push_back({i,columnShift(row[i],r,problem)});
            if (problem) s.diagnostics.push_back(Text(problem)+" unit in column "+Text(row[i]));
            s.columns.push_back({r,Text(row[i]),{}});
        }
        if (indices.empty()) { error = "DataName header has no recognized measurement columns"; return false; }
        return true;
    }
    bool sample(Row row, size_t line, Sweep& sweep) {
        bool measured = false;
        for (size_t j = 0; j < indices.size(); ++j) {
            auto& binding = indices[j];
            double x = missing;
            if (binding.shift && binding.pos < row.size()) x = scaledDecimal(row[binding.pos],*binding.shift);
            if (!std::isfinite(x) && binding.shift && !binding.bad++) binding.firstBad = line;
            sweep.columns[j].values.push_back(x);
            measured |= std::isfinite(x);
        }
        return measured;
    }
    void finish(Sweep& s) const {
        for (size_t i = 0; i < s.columns.size(); ++i) {
            const auto& b = indices[i];
            if (b.bad) s.diagnostics.push_back(s.columns[i].label + ": " + std::to_string(b.bad) +
                " missing or non-finite value(s), first at row " + std::to_string(b.firstBad));
        }
        if (!s.columns.empty() && s.columns.front().values.empty()) s.diagnostics.emplace_back("Header has no data rows");
    }
};
bool padding(Row row) { return std::ranges::all_of(row,[](View cell){ return cell.empty(); }); }
bool control(Marker tag) { return tag == Marker::title || tag == Marker::header || tag == Marker::sample; }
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
    if (std::ranges::all_of(row,[](View cell){ return cell.empty() || startsWithMagnitude(cell); })) return false;
    return control(marker(row.front())) || preambleRecord(row) || columnCount(row) >= 2;
}
constexpr char flatBlockError[] = "Unexpected acquisition record inside flat table; split measurement blocks.";

Vector<Sweep> taggedSweeps(Delimited file,Text& error,DialectEvidence* evidence) {
    bool independentHeader = false;
    enum class State { start, prologue, titled, preamble, bound, rejected, unknownScope };
    State state = State::start;
    Setup setup;
    Columns columns;
    Vector<Sweep> sweeps;
    bool namesVerified = true;
    size_t width = 0;
    auto nextName = [&] {
        auto it = setup.meta.find("SetupTitle");
        const Text title = it != setup.meta.end() ? it->second : "Sweep "+std::to_string(sweeps.size()+1);
        Text name = title;
        for (size_t n = 2; std::ranges::any_of(sweeps,[&](auto& s){return s.name == name;}); ++n)
            name = title+" ["+std::to_string(n)+"]";
        return name;
    };
    auto open = [&]() -> Sweep& {
        if (!sweeps.empty()) columns.finish(sweeps.back());
        for (auto& [field,d] : setup.declarations) d.inherited = true;
        setup.channels.inherited = setup.biases.inherited = true;
        columns.indices.clear();
        Text name = nextName();
        auto& s = sweeps.emplace_back();
        s.name = std::move(name);
        s.nameVerified = namesVerified;
        return s;
    };
    auto reject = [&](const char* reason) {
        open().diagnostics.emplace_back(reason);
        state = State::rejected;
    };
    auto invalidate = [&](const char* reason) {
        sweeps.back().diagnostics.emplace_back(reason);
        sweeps.back().columns.clear(); columns.indices.clear();
        state = State::rejected;
    };
    Vector<View> row;
    size_t line = 0;
    while (file.next(row,error,evidence)) {
        ++line;
        if (padding(row)) continue;
        const auto tag = marker(row.front());
        if (evidence && (control(tag) || setupRecord(row))) {
            file.attribute(*evidence);
            if (file.independentControl() && row.size() > 1 && control(tag)) evidence->recognized = true;
        }
        if (tag == Marker::title) {
            // A fresh title restores sample attribution, not the ordinal of a lost name.
            if (state == State::unknownScope) namesVerified = false;
            if (state == State::titled || state == State::preamble) reject("Setup has no DataName block");
            setup = {};
            if (row.size() < 2 || row[1].empty() || control(marker(row[1]))) {
                reject("SetupTitle has no valid sweep name");
                state = State::unknownScope;
            } else {
                setup.add(row);
                state = State::titled;
            }
        } else if (state == State::unknownScope) continue; // No attributable name or geometry until the next title.
        else if (state == State::prologue && control(tag)) {
            reject("Unknown setup identity before measurement; expected SetupTitle");
            state = State::unknownScope;
        } else if (tag == Marker::header) {
            auto& s = open();
            independentHeader = file.independent();
            Text problem;
            if (row.size() > 1 && control(marker(row[1]))) problem = "Unexpected control in DataName header";
            else columns.bind(Row(row).subspan(1),s,problem);
            state = problem.empty() ? State::bound : State::rejected;
            if (!problem.empty()) {
                s.diagnostics.push_back(std::move(problem));
                s.columns.clear(); columns.indices.clear();
            }
            setup.apply(s);
            width = row.size()-1;
        } else if (tag == Marker::sample) {
            if (state == State::bound) {
                const Row cells = Row(row).subspan(1);
                if (cells.size() <= columns.indices.back().pos || (cells.size() > width && !padding(cells.subspan(width))) ||
                    padding(cells) || control(marker(cells.front())))
                    invalidate("DataValue does not match its DataName header");
                else if (columns.sample(cells,line,sweeps.back()) && evidence && independentHeader && file.independent())
                    evidence->independent = true;
            } else if (state != State::rejected) reject("DataValue precedes DataName for this block");
        } else if (same(row.front(),"Comment")) setup.add(row);
        else if (tag == Marker::wrapper && row.size() > 1 && control(marker(row[1]))) {
            reject("Acquisition control nested in setup metadata");
            state = State::unknownScope;
        } else if (preambleRecord(row)) {
            if (state == State::bound || state == State::rejected) state = State::preamble;
            setup.add(row);
        } else if (columnCount(row) >= 2) {
            const bool unknownTitle = state == State::prologue;
            reject("Expected DataName before measurement columns");
            if (unknownTitle) state = State::unknownScope;
        } else if (state == State::titled && !startsWithMagnitude(row.front())) {
            setup.add(row); // Instrument metadata within an explicitly opened setup.
        } else if ((state == State::start || state == State::prologue) && !startsWithMagnitude(row.front())) {
            state = State::prologue; // File metadata before a title, or a damaged title: don't guess yet.
        } else {
            // A damaged sample could change a fit even if the remaining points look valid.
            if (state == State::bound && std::ranges::any_of(row,startsWithMagnitude))
                invalidate("Unexpected untagged sample; expected DataValue or a new SetupTitle");
            else if (state != State::rejected)
                reject("Unrecognized acquisition record; cannot attribute block until next SetupTitle");
            state = State::unknownScope;
        }
    }
    if (!error.empty()) {
        if (state == State::bound) {
            // No decoded boundary after these samples: even a plausible fit is untrusted.
            error += " (block: "+sweeps.back().name+")";
            sweeps.pop_back();
            return sweeps; // Earlier blocks were finalized by open().
        }
        if (state == State::titled || state == State::preamble) error += " (block: "+nextName()+")";
        else if (state == State::rejected) error += " (block: "+sweeps.back().name+")";
    } else if (state == State::titled || state == State::preamble) reject("Setup has no DataName block");
    if (!sweeps.empty()) columns.finish(sweeps.back());
    return sweeps;
}
Vector<Sweep> decodeSweeps(Delimited file,View filename,Text& error,DialectEvidence* evidence = nullptr) {
    bool independentHeader = false;
    Vector<View> row;
    Vector<Sweep> sweeps;
    Setup setup;
    Columns columns;
    size_t line = 0;
    // Structural evidence anywhere in the source takes precedence over flat inference,
    // including DataValue after what looks like an ancillary-column flat header.
    for (auto probe = file.remaining(); probe.next(row,error,evidence);)
        if (control(marker(row.front()))) return taggedSweeps(file.remaining(),error,evidence);
    if (!error.empty()) return {};
    while (file.next(row,error,evidence)) {
        ++line;
        if (row.size() == 1 && row.front().empty()) continue;
        if (evidence && (!sweeps.empty() || setupRecord(row))) file.attribute(*evidence);
        if (sweeps.empty()) {
            if (padding(row)) continue;
            if (line > 200) break;
            Sweep s;
            if (columns.infer(row,s,error,[&] {
                auto probe = file.remaining();
                Text ignored;
                return headerAhead(row,[&](Vector<View>& cells) { return probe.next(cells,ignored); });
            })) {
                independentHeader = file.independent();
                if (evidence) {
                    file.attribute(*evidence);
                    evidence->recognized |= independentHeader;
                }
                s.name = filename.substr(filename.find_last_of("/\\")+1);
                setup.apply(s);
                sweeps.push_back(std::move(s));
            } else if (!error.empty()) {
                if (evidence && file.independent()) evidence->recognized = true; // Failed binding, not a missing header.
                return {};
            } else setup.add(row);
        } else if (flatBoundary(row)) { error = flatBlockError; return {}; }
        else if (columns.sample(row,line,sweeps.back()) && evidence && independentHeader && file.independent())
            evidence->independent = true;
    }
    if (!error.empty()) return {};
    if (sweeps.empty()) error = noHeader;
    if (!sweeps.empty()) columns.finish(sweeps.back());
    return sweeps;
}

enum class Evidence { none, recognized, measured };
struct Interpretation {
    DialectEvidence evidence;
    Text problem;
    Vector<Sweep> sweeps;
    Evidence support;
    Interpretation(Delimited file,View filename) : sweeps(decodeSweeps(file,filename,problem,&evidence)),
        support(evidence.recognized ? Evidence::recognized : Evidence::none) {
        const bool corroborated = evidence.independent || (evidence.overlap == Claim::interiorFault && evidence.recognized);
        if (corroborated) for (const auto& s : sweeps) for (const auto& col : s.columns)
            if (std::ranges::any_of(col.values,[](double x){ return std::isfinite(x); })) support = Evidence::measured;
        // Independent evidence can contest a rival. It cannot make another
        // block cut from a complete quoted cell publishable in this file.
        if (evidence.overlap >= Claim::torn || (evidence.overlap == Claim::interiorFault && !evidence.recognized)) {
            sweeps.clear();
            problem = ambiguousDelimiter;
        }
    }
};
Vector<Sweep> textSweeps(View bytes, View filename, const Text& ext,Text& error) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    if (ext == ".csv" || ext == ".tsv")
        return decodeSweeps(Delimited(bytes,ext == ".csv" ? ',' : '\t'),filename,error);

    const auto claims = Delimited::quoteClaims(bytes);
    auto parse = [&](View input,size_t i) {
        return Interpretation(Delimited(input,i ? '\t' : ',',claims[1-i]),filename);
    };
    auto comma = parse(bytes,0), tab = parse(bytes,1);
    auto c = comma.support, t = tab.support;
    const auto commaFault = comma.evidence.fault, tabFault = tab.evidence.fault;
    const auto cut = std::min(commaFault,tabFault);
    if (cut != View::npos && ((c >= t && tabFault == cut) || (t >= c && commaFault == cut))) {
        // The rival may have found its first measurement *after* the fault.
        // Compare the common prefix for dialect evidence only. Never return
        // those provisional samples: the full parse drops the unfinished block.
        const auto prefix = bytes.substr(0,cut);
        const auto pc = parse(prefix,0).support, pt = parse(prefix,1).support;
        if ((commaFault == cut && pc != Evidence::none) || (tabFault == cut && pt != Evidence::none)) { c = pc; t = pt; }
    }
    // A disputed interpretation cannot borrow a good sample elsewhere to
    // overrule an independently recognized (even invalid) competing scope.
    if ((c > t && comma.evidence.overlap != Claim::none && t != Evidence::none) ||
        (t > c && tab.evidence.overlap != Claim::none && c != Evidence::none)) { error = ambiguousDelimiter; return {}; }
    if (c != t) {
        auto& chosen = c > t ? comma : tab;
        error = std::move(chosen.problem);
        return std::move(chosen.sweeps);
    }
    if (c != Evidence::none || comma.evidence.overlap != Claim::none || tab.evidence.overlap != Claim::none) error = ambiguousDelimiter;
    else if (!comma.problem.empty() && comma.problem != noHeader) error = std::move(comma.problem);
    else error = tab.problem.empty() ? noHeader : std::move(tab.problem);
    return {};
}

Vector<View> views(const Vector<Text>& cells) {
    Vector<View> out;
    out.reserve(cells.size());
    for (auto& cell : cells) out.push_back(trim(cell));
    return out;
}
bool named(View sheet, View prefix) {
    return sheet.size() >= prefix.size() && same(sheet.substr(0,prefix.size()),prefix) &&
        (sheet.size() == prefix.size() || sheet[prefix.size()] == '(' || sheet[prefix.size()] == ' ');
}
Vector<Sweep> bookSweeps(View bytes,Text& error) {
    const auto book = readMeasurementRows(bytes,error);
    if (!error.empty()) return {};
    Vector<Sweep> out;
    for (const auto& sheet : book) {
        const View name = trim(sheet.name);
        if (named(name,"Setup")) continue;
        Setup setup;
        Text headerError;
        if (named(name,"List")) {
            for (const auto& config : book) {
                const View configName = trim(config.name);
                if (named(configName,"Setup") && same(trim(configName.substr(5)),trim(name.substr(4))))
                    for (const auto& row : config.rows) {
                        auto cells = views(row);
                        if (taggedData(cells)) { headerError = "Measurement record in paired Setup sheet"; break; }
                        setup.add(cells);
                    }
            }
        }
        auto& s = out.emplace_back();
        s.name = sheet.name;
        Columns columns;
        for (size_t i = 0; headerError.empty() && i < sheet.rows.size(); ++i) {
            const auto row = views(sheet.rows[i]);
            if (taggedData(row)) {
                headerError = "Tagged measurement record on flat workbook sheet; use a plain header and data rows.";
                break;
            }
            if (s.columns.empty()) {
                if (i >= 200) break;
                if (!columns.infer(row,s,headerError,[&] {
                    size_t j = i+1;
                    return headerAhead(row,[&](Vector<View>& cells) {
                        if (j == sheet.rows.size()) return false;
                        cells = views(sheet.rows[j++]);
                        return true;
                    });
                })) {
                    if (!headerError.empty()) break;
                    setup.add(row);
                }
            } else if (flatBoundary(row)) { headerError = flatBlockError; break; }
            else columns.sample(row,i+1,s);
        }
        if (!headerError.empty()) {
            s.columns.clear();
            s.diagnostics.push_back(std::move(headerError));
        } else if (s.columns.empty()) {
            // Notes with only prose are ancillary. Never discard a numeric table or a broken header.
            if (same(trim(sheet.name),"Notes") && std::ranges::all_of(sheet.rows, [](const auto& row) {
                    return std::ranges::all_of(row, [](const Text& cell) {
                        double value;
                        return roleOf(cell) == Role::Unknown && !parseNumber(cell,value);
                    });
                })) {
                out.pop_back();
                continue;
            }
            s.diagnostics.emplace_back(noHeader);
        }
        columns.finish(s);
        setup.apply(s);
    }
    if (out.empty()) error = "Workbook contains no measurement sheets";
    return out;
}
}

Vector<Sweep> readMeasurement(std::string_view filename, std::string_view bytes,Text& error) {
    error.clear();
    const auto ext = suffix(filename);
    Vector<Sweep> sweeps;
    if (ext == ".xlsx") sweeps = bookSweeps(bytes,error);
    else if (ext == ".csv" || ext == ".tsv" || ext == ".txt" || ext == ".dat")
        sweeps = textSweeps(bytes,filename,ext,error);
    else { error = "Unsupported measurement file extension: "+ext; return {}; }
    const double l = channelLengthFromPath(filename);
    if (std::isfinite(l)) for (auto& s : sweeps)
        if (s.meta.emplace("L_um",number(l)).second) s.diagnostics.emplace_back("L inferred from path");
    return sweeps;
}
}
