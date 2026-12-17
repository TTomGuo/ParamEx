#include "session.h"
#include "core/numeric.h"
#include "core/utf.h"
#include <cmath>
#include <set>
#include <span>

namespace px {
namespace {
using View = std::string_view;
struct Dimension {
    const char* name;
    double Geometry::* field;
};
constexpr Dimension fields[] = {
    {"widthUm", &Geometry::widthUm}, {"lengthUm", &Geometry::lengthUm}, {"ci", &Geometry::ci}};
bool validate(const Review& r, Text& error) {
    if (r.source.empty() || !r.valid()) {
        error = "fit override requires source, fit metric, branch and ordered finite bounds";
        return false;
    }
    return true;
}
template <class T> bool checkNames(const Vector<T>& siblings, Text& error) {
    std::set<View> seen;
    for (const auto& item : siblings) {
        const auto& name = item.name;
        if (trimWhitespace(name).empty()) {
            error = "Missing or empty session field name";
            return false;
        }
        if (!seen.insert(name).second) {
            error = "Duplicate session name within parent: " + name;
            return false;
        }
    }
    return true;
}
bool checkHierarchy(const Session& s, Text& error) {
    if (!checkNames(s.cohorts, error)) return false;
    for (auto& c : s.cohorts) {
        if (!checkNames(c.substrates, error)) return false;
        for (auto& sub : c.substrates)
            if (!checkNames(sub.devices, error)) return false;
    }
    return true;
}
struct Reader {
    Text& error;
    void absent(const char* key) {
        if (error.empty()) error = Text("Missing or empty session field ") + key;
    }
    Text textField(Json& object, const char* key, bool required = false) {
        auto* f = object.take(key, error);
        if (!f) {
            if (required) absent(key);
            return {};
        }
        if (!f->require(Json::String, error)) return {};
        if (required && f->text.find_first_not_of(" \t\r\n") == f->text.npos) absent(key);
        return std::move(f->text);
    }
    bool boolField(Json& object, const char* key) {
        auto* f = object.take(key, error);
        if (!f) return false;
        if (f->kind == Json::True) return true;
        f->require(Json::False, error);
        return false;
    }
    double numericField(Json& object, const char* key) {
        auto* f = object.take(key, error);
        if (!f) return missing;
        if (!f->require(Json::Number, error)) return missing;
        return f->scalar;
    }
    std::span<Json> listField(Json& object, const char* key, bool required = true) {
        auto* f = object.take(key, error);
        if (!f) {
            if (required) absent(key);
            return {};
        }
        if (!f->require(Json::Array, error)) return {};
        return f->children;
    }
    // Store just the unclaimed object members as compact JSON. Known fields always come from the domain model.
    Text remaining(const Json& object) {
        if (!error.empty()) return {};
        for (auto& member : object.children)
            if (!member.taken) {
                auto s = writeJson(object, error);
                if (!error.empty()) return {};
                return s.substr(1, s.size() - 2);
            }
        return {};
    }
    void readGeometry(Json& parent, Settings& g) {
        auto* obj = parent.take("geometry", error);
        if (!obj) return;
        g.ciSource = textField(*obj, "ciSource");
        if (obj->find("regime")) {
            const auto regime = textField(*obj, "regime");
            if (regime == "Sat")
                g.regime = Regime::sat;
            else if (regime == "Lin")
                g.regime = Regime::lin;
            else {
                error = "Expected Sat or Lin for geometry regime";
                return;
            }
        }
        if (!g.ciSource.empty() && g.ciSource != "Manual" && g.ciSource != "Stack") {
            error = "Expected Manual or Stack for geometry ciSource";
            return;
        }
        for (auto f : fields) {
            g.*f.field = numericField(*obj, f.name);
            if (std::isfinite(g.*f.field) && g.*f.field <= 0) {
                error = Text("nonpositive geometry ") + f.name;
                return;
            }
        }
        for (auto& row : listField(*obj, "layers", false)) {
            DielectricLayer layer{numericField(row, "epsilonR"), numericField(row, "thicknessNm"),
                                  textField(row, "label")};
            if (layer.epsilonR <= 0 || layer.thicknessNm <= 0) error = "nonpositive dielectric layer";
            if (!layer.blank()) g.layers.push_back(std::move(layer));
        }
        g.extra = remaining(*obj);
    }
    void readSource(Json& obj, Source& s) {
        s.path = textField(obj, "path", true);
        s.sha256 = textField(obj, "sha256");
        s.family = textField(obj, "family");
        if (!s.sha256.empty() &&
            (s.sha256.size() != 64 || s.sha256.find_first_not_of("0123456789abcdefABCDEF") != s.sha256.npos)) {
            if (error.empty()) error = "invalid source SHA-256";
            return;
        }
        for (char& c : s.sha256) c = asciiLower(c);
        s.lengthUm = numericField(obj, "lengthUm");
        if (s.lengthUm <= 0) error = "Nonpositive source lengthUm";
        s.extra = remaining(obj);
    }
    void readReview(Json& obj, Review& r) {
        r.metric = textField(obj, "metric", true);
        r.branch = textField(obj, "branch", true);
        r.source = textField(obj, "source", true);
        // An explicit empty name selects an unnamed sweep. An absent key has no scope.
        if (!obj.find("sweep") && error.empty()) error = "Missing fit review field sweep";
        r.sweep = textField(obj, "sweep");
        r.xMin = numericField(obj, "xMin");
        r.xMax = numericField(obj, "xMax");
        if (error.empty()) validate(r, error);
    }
    Session session(Json& root) {
        const double version = numericField(root, "version");
        if (version != 2) {
            error = "unsupported session version";
            return {};
        }
        Session s;
        for (auto& co : listField(root, "cohorts")) {
            if (!error.empty()) return {};
            auto& c = s.cohorts.emplace_back();
            c.name = textField(co, "name", true);
            readGeometry(co, c.geometry);
            for (auto& so : listField(co, "substrates")) {
                if (!error.empty()) return {};
                auto& sub = c.substrates.emplace_back();
                sub.name = textField(so, "name", true);
                for (auto& dev : listField(so, "devices")) {
                    if (!error.empty()) return {};
                    auto& d = sub.devices.emplace_back();
                    d.name = textField(dev, "name", true);
                    readGeometry(dev, d.geometry);
                    d.excluded = boolField(dev, "excluded");
                    for (auto& f : listField(dev, "files")) {
                        readSource(f, d.files.emplace_back());
                        if (!error.empty()) return {};
                    }
                    for (auto& r : listField(dev, "overrides", false)) {
                        readReview(r, d.overrides.emplace_back());
                        if (!error.empty()) return {};
                    }
                    d.extra = remaining(dev);
                }
                sub.extra = remaining(so);
            }
            c.extra = remaining(co);
        }
        s.extra = remaining(root);
        if (!error.empty() || !checkHierarchy(s, error)) return {};
        return s;
    }
};
class Writer {
public:
    Text& error;
    MapPath mapPath;
    const void* context;
    Text out;
    void key(View name) {
        if (out.back() != '{') out += ',';
        appendJsonString(out, name, error);
        out += ':';
    }
    void object(View extras) {
        if (!out.empty() && out.back() == '}') out += ','; // next array item
        out += '{';
        out += extras;
    }
    void text(View name, View value) {
        key(name);
        appendJsonString(out, value, error);
    }
    void path(View name, const Text& value) {
        if (!error.empty()) return;
        if (mapPath)
            text(name, mapPath(value, context, error));
        else
            text(name, value);
    }
    void real(View name, double value) {
        key(name);
        appendNumber(out, value, error);
    }
    void list(View name) {
        key(name);
        out += '[';
    }
    void geometry(const Settings& g) {
        key("geometry");
        object(g.extra);
        for (auto f : fields)
            if (std::isfinite(g.*f.field)) real(f.name, g.*f.field);
        if (g.regime != Regime::auto_) text("regime", g.regime == Regime::sat ? "Sat" : "Lin");
        bool wroteLayers = false;
        for (const auto& layer : g.layers) {
            if (layer.blank()) continue;
            if (!wroteLayers) list("layers");
            wroteLayers = true;
            object({});
            if (!layer.label.empty()) text("label", layer.label);
            if (std::isfinite(layer.epsilonR)) real("epsilonR", layer.epsilonR);
            if (std::isfinite(layer.thicknessNm)) real("thicknessNm", layer.thicknessNm);
            out += '}';
        }
        if (wroteLayers) out += ']';
        if (!g.ciSource.empty()) text("ciSource", g.ciSource);
        out += '}';
    }
    void source(const Source& s) {
        object(s.extra);
        path("path", s.path);
        text("sha256", s.sha256);
        if (!s.family.empty()) text("family", s.family);
        if (std::isfinite(s.lengthUm)) real("lengthUm", s.lengthUm);
        out += '}';
    }
    void review(const Review& r) {
        if (!error.empty() || !validate(r, error)) return;
        object({});
        text("metric", r.metric);
        text("branch", r.branch);
        real("xMin", r.xMin);
        real("xMax", r.xMax);
        path("source", r.source);
        text("sweep", r.sweep);
        out += '}';
    }
};
} // namespace
Session readSession(std::string_view text, Text& error) {
    auto root = parseJson(text, error);
    if (!error.empty()) return {};
    return Reader{error}.session(root);
}
Text writeSession(const Session& s, Text& error, MapPath mapPath, const void* context) {
    error.clear();
    if (!checkHierarchy(s, error)) return {};
    Writer w{error, mapPath, context, {}};
    w.object(s.extra);
    w.real("version", 2);
    w.list("cohorts");
    for (auto& c : s.cohorts) {
        w.object(c.extra);
        w.text("name", c.name);
        w.geometry(c.geometry);
        w.list("substrates");
        for (auto& sub : c.substrates) {
            w.object(sub.extra);
            w.text("name", sub.name);
            w.list("devices");
            for (auto& d : sub.devices) {
                w.object(d.extra);
                w.text("name", d.name);
                w.geometry(d.geometry);
                if (d.excluded) {
                    w.key("excluded");
                    w.out += "true";
                }
                w.list("files");
                for (auto& f : d.files) w.source(f);
                w.out += ']';
                w.list("overrides");
                for (auto& r : d.overrides) w.review(r);
                w.out += "]}";
            }
            w.out += "]}";
        }
        w.out += "]}";
    }
    w.out += "]}";
    if (!error.empty()) return {};
    return std::move(w.out);
}
Geometry inheritGeometry(const Geometry& cohort, const Geometry& device) {
    Geometry result = cohort;
    for (auto f : fields)
        if (std::isfinite(device.*f.field)) result.*f.field = device.*f.field;
    if (device.regime != Regime::auto_) result.regime = device.regime;
    if (!device.layers.empty()) result.layers = device.layers;
    if (!device.ciSource.empty()) result.ciSource = device.ciSource;
    if (device.ciSource == "Stack") result.ci = missing;
    if (!std::isfinite(device.ci) && device.ciSource != cohort.ciSource && !device.ciSource.empty())
        result.ci = missing;
    return result;
}
} // namespace px
