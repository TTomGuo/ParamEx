#include "workspace.h"
#include "platform/files.h"
#include "io/measurement.h"
#include "io/session.h"
#include "platform/fingerprint.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace px {
namespace {
Text lower(Text s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 32;
    return s;
}
Text stem(const Text& path) {
    auto name = fileName(path);
    return name.substr(0,name.rfind('.'));
}
Text companionBase(const Text& name) {
    auto suffixKey = lower(name);
    for (char& c : suffixKey) if (c == ' ' || c == '_') c = '-';
    for (std::string_view suffix : {"-output-curve", "-id-vd", "-output"})
        if (suffixKey.ends_with(suffix) && name.size() > suffix.size()) return name.substr(0,name.size()-suffix.size());
    if (suffixKey.size() > 1 && suffixKey.back() == 'o' && suffixKey[name.size()-2] >= '0' && suffixKey[name.size()-2] <= '9')
        return name.substr(0,name.size()-1);
    return name;
}
bool lengthFolder(const Text& dir) {
    Text s = lower(fileName(dir));
    if (s.starts_with('l')) s.erase(0, 1);
    if (s.ends_with("um")) s.resize(s.size() - 2);
    double v;
    return parseNumber(s, v) && v > 0;
}
template <class T> T& named(Vector<T>& items, const Text& name) {
    for (auto& item : items)
        if (item.name == name) return item;
    items.emplace_back().name = name;
    return items.back();
}
Cohort& firstCohort(Session& session) {
    if (session.cohorts.empty()) session.cohorts.emplace_back().name = "Cohort";
    return session.cohorts.front();
}
Device& addDevice(Cohort& cohort, const Text& path, const Text& out, Text& error) {
    auto parent = parentPath(path);
    auto group = lengthFolder(parent) ? parentPath(parent) : parent;
    auto& sub = named(cohort.substrates, relativePath(group, out, error));
    const auto prefix = group != parent ? fileName(parent) + "/" : Text{};
    Text name = prefix + stem(path);
    for (size_t n = 0; std::ranges::find(sub.devices,name,&Device::name) != sub.devices.end(); ++n)
        name = prefix + fileName(path) + (n ? " (" + std::to_string(n) + ")" : "");
    auto& device = sub.devices.emplace_back();
    device.name = std::move(name);
    return device;
}
bool measurementExtension(const Text& path) {
    auto pos = path.rfind('.');
    if (pos == path.npos) return false;
    auto ext = lower(path.substr(pos));
    for (auto type : {".csv", ".tsv", ".txt", ".dat", ".xlsx"})
        if (ext == type) return true;
    return false;
}
void rebaseSession(Session& session, const Text& from, const Text& out, Text& error) {
    auto rebase = [&](const Text& ref) { return relativePath(joinPath(from, ref, error), out, error, /*preserveCase=*/true); };
    for (auto& c : session.cohorts) {
        if (!c.geometry.ciPath.empty()) c.geometry.ciPath = rebase(c.geometry.ciPath);
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices) {
                for (auto& f : d.files) {
                    // Older delimited sessions used the original source path as the sweep selector.
                    for (auto& r : d.overrides)
                        if (r.sweep == f.path && (r.source.empty() || r.source == f.path)) {
                            r.source = f.path;
                            r.sweep = fileName(joinPath(from, f.path, error));
                        }
                    f.path = rebase(f.path);
                }
                for (auto& r : d.overrides)
                    if (!r.source.empty()) r.source = rebase(r.source);
            }
    }
}
bool varies(const Vector<double>* values) {
    if (!values) return false;
    double first = missing;
    for (double v : *values)
        if (std::isfinite(v)) {
            if (std::isfinite(first) && v != first) return true;
            if (!std::isfinite(first)) first = v;
        }
    return false;
}
const char* assignedFamily(const Text& name) {
    const auto family = lower(name);
    if (family == "cv" || family == "c-v" || family == "cf" || family == "c-f") return "CV";
    if (family == "transfer") return "Transfer";
    if (family == "output") return "Output";
    if (family == "tlm") return "TLM";
    return nullptr;
}
const char* familyOf(const Sweep& s, const Source& f, const Text& path, Text& error) {
    if (!f.family.empty()) {
        if (auto family = assignedFamily(f.family)) return s.get(Role::C) ? "CV" : family;
        error = "Unknown assigned family " + f.family;
        return nullptr;
    }
    if (s.get(Role::C)) return "CV";
    auto setup = s.meta.find("SetupTitle");
    auto hint = fileName(path);
    hint += ' ';
    hint += s.name;
    if (setup != s.meta.end()) { hint += ' '; hint += setup->second; }
    hint = lower(std::move(hint));
    const auto parent = parentPath(path);
    const auto folder = fileName(parent);
    double numeric;
    if (hint.find("tlm") != hint.npos || lower(folder).find("tlm") != hint.npos ||
        (lengthFolder(parent) && s.get(Role::ID) && (!parseNumber(folder,numeric) ||
            lower(fileName(parentPath(parent))).find("tlm") != hint.npos)))
        return "TLM";
    if (s.get(Role::ID) && varies(s.get(Role::VD))) {
        if (!s.get(Role::VG) || heldGateSteps(s)) return "Output";
        // A nominal VDS is fit evidence, not proof that the drain was held.
        if (varies(s.get(Role::VG)) && std::isfinite(fixedDrain(s,/*measuredOnly=*/true))) return "Transfer";
        error = "Both gate and drain vary without a resolved gate step or fixed drain bias";
        return nullptr;
    }
    if (s.get(Role::VG) && s.get(Role::ID)) return "Transfer";
    if (s.get(Role::VD) && s.get(Role::ID)) return "Output";
    error = "Unrecognized measurement family";
    return nullptr;
}
struct Measurement {
    size_t row;
    const Sweep* sweep;
    const Device* device;
    const Text* path;
    double fileLength;
};
struct Dimension {
    const char* key;
    double Geometry::* value;
};
constexpr Dimension dimensions[] = {{"L_um", &Geometry::lengthUm},
                                    {"W_um", &Geometry::widthUm},
                                    {"area_cm2", &Geometry::areaCm2},
                                    {"Ci", &Geometry::ci}};
Geometry geometryFor(const Sweep& s, const Cohort& cohort, const Device& device) {
    const Geometry& own = device.geometry;
    Geometry g = inheritGeometry(cohort.geometry, own);
    if (own.ciSource.empty() && std::isfinite(own.ci)) g.ciSource = "Manual";
    for (auto [key, field] : dimensions) {
        if (std::isfinite(own.*field) || (field == &Geometry::ci && !own.ciSource.empty())) continue;
        auto it = s.meta.find(key);
        double value;
        if (it == s.meta.end()) continue;
        // Presence, including invalid evidence, supersedes the lot default.
        g.*field = parseNumber(it->second, value) && value > 0 ? value : missing;
        if (field == &Geometry::ci) g.ciSource = "Manual";
    }
    return g;
}
void useMeasuredCi(Settings& geometry, double value, bool expectsCv) {
    if (!std::isfinite(value) && !expectsCv && geometry.ciPath.empty()) {
        // An automatic C-V marker without a remaining source is not an override.
        if (geometry.ciSource == "CV") geometry.ciSource.clear();
        return;
    }
    if (geometry.ciSource == "CV" || (geometry.ciSource.empty() && !std::isfinite(resolvedCi(geometry)))) {
        geometry.ciSource = "CV";
        geometry.ci = value;
    }
}
double measuredCi(const Result& r) {
    const auto it = std::ranges::find(r.analysis.metrics, "Ci", &Metric::key);
    return it == r.analysis.metrics.end() ? missing : it->value;
}
SourceMatch pinSource(const Text& base, const Settings& lot, const Source& file) {
    auto match = matchSource(base, lot.ciPath, file.path);
    if (match == SourceMatch::unknown && file.expectsCv == false) {
        // A known non-C-V input (including an unrelated, previously rejected file)
        // is not a missing calibration. Never use that hint to dismiss a spelling alias.
        Text error;
        auto pin = joinPath(base, lot.ciPath, error), source = joinPath(base, file.path, error);
        if (!samePath(pin, source, error) && !exists(source, error) && error.empty()) return SourceMatch::different;
    }
    return match;
}
// All eligible assignments must prove the same normalization. No evidence is not agreement.
struct PinResolution {
    double value = missing;
    bool conflict = false, incomplete = false, assigned = false, uncertainIdentity = false;
    void observe(double ci) {
        if (!std::isfinite(value)) value = ci;
        else if (ci != value) conflict = true;
    }
    const char* diagnostic() const {
        if (uncertainIdentity) return "Reselect lot C-V or restore the source: file identity is unverified.";
        if (conflict || (incomplete && std::isfinite(value)))
            return "Reselect lot C-V: assignments disagree or are unverified.";
        if (!assigned) return "Reselect lot C-V: the pinned assignment is absent.";
        if (incomplete) return "Restore or reselect lot C-V: the pinned sweep is unavailable.";
        return nullptr;
    }
};
bool covers(const Review& w, const Result& r) {
    return (w.source.empty() || w.source == r.source) && (w.sweep.empty() || w.sweep == r.sweep);
}
void appendReviews(Vector<Override>& reviews, const Device& d, const Result& r) {
    for (const auto& w : d.overrides)
        if (covers(w, r)) reviews.push_back(w);
}
Analysis fitMeasurement(const Sweep& sweep, const Result& r, const Device& d,
                        double referenceHz, const Override* draft = nullptr) {
    Vector<Override> windows;
    if (draft) windows.push_back(*draft);
    appendReviews(windows, d, r);
    if (r.family == "Output") return output(sweep, windows);
    if (!r.fitGeometry) return {};
    if (r.family == "CV") return dielectric(sweep, *r.fitGeometry, referenceHz, windows);
    if (r.family == "Transfer") return transfer(sweep, *r.fitGeometry, windows);
    return {};
}
// Cached inputs use the session's file order. Keep the hierarchy lookup and its offset together.
struct Located {
    size_t cohort = 0, substrate = 0, device = 0, offset = 0;
};
bool locate(const Session& session, const Result& r, Located& pos) {
    if (r.source.empty()) return false;
    for (pos.cohort = 0; pos.cohort < session.cohorts.size(); ++pos.cohort) {
        const auto& c = session.cohorts[pos.cohort];
        for (pos.substrate = 0; pos.substrate < c.substrates.size(); ++pos.substrate) {
            const auto& sub = c.substrates[pos.substrate];
            const bool matches = c.name == r.cohort && sub.name == r.substrate;
            for (pos.device = 0; pos.device < sub.devices.size(); ++pos.device) {
                const auto& d = sub.devices[pos.device];
                if (matches && d.name == r.device) return true;
                pos.offset += d.files.size();
            }
        }
    }
    return false;
}
Json extras(const Text& members, Text& error) {
    return parseJson("{" + members + "}", error);
}
} // namespace
bool containsSession(std::span<const Text> paths) {
    return std::any_of(paths.begin(), paths.end(), [](const Text& path) {
        return path.size() >= 8 && lower(path.substr(path.size() - 8)) == ".paramex";
    });
}
bool matchesReview(const Review& review, const Result& r, std::string_view metric, std::string_view branch) {
    auto fit = [](std::string_view key) -> std::string_view {
        if (key == "vt" || key == "lin" || key == "mu_lin" || key == "gm_max" || key == "mu_sat" || key == "K") return "VT";
        if (key == "ss") return "SS";
        if (key == "ro" || key == "VA" || key == "lambda") return "gds";
        if (key == "Ron") return "g_ohmic";
        if (key == "RcW" || key == "Rsh" || key == "LT" || key == "2Rc" || key == "Rc") return "TLM";
        return key;
    };
    return covers(review, r) && review.branch == branch && (metric.empty() || fit(review.metric) == fit(metric));
}
void Workspace::markSaved(const Text& path, Text fingerprint) {
    loadedSession = path;
    savedFingerprint = std::move(fingerprint);
    Text error;
    savedContent = writeSession(session, error);
    unsaved = !error.empty();
}
void Workspace::checkChanges() {
    Text error;
    unsaved = loadedSession.empty() ? !session.cohorts.empty() : writeSession(session, error) != savedContent || !error.empty();
}
bool Workspace::seedFrom(const Workspace& original, Text& error) {
    auto bytes = writeSession(original.session, error);
    if (!error.empty()) return false;
    auto clone = readSession(bytes, error);
    if (!error.empty()) return false;
    session = std::move(clone);
    base = original.base;
    loadedSession = original.loadedSession;
    savedContent = original.savedContent;
    savedFingerprint = original.savedFingerprint;
    unsaved = original.unsaved;
    fallbackVds = original.fallbackVds;
    referenceHz = original.referenceHz;
    return true;
}
Workspace::Input Workspace::readInput(const Source& f, const Text& path, Text problem) {
    Input input;
    input.path = path;
    input.error = std::move(problem);
    auto bytes = readBytes(path,input.error);
    auto hash = sha256(bytes,input.error);
    if (!input.error.empty()) return input;
    if (!f.sha256.empty() && f.sha256 != hash) {
        input.error = "Source SHA-256 differs from saved session";
        return input;
    }
    input.digest = std::move(hash);
    input.sweeps = readMeasurement(path,bytes,input.error);
    for (size_t i = 0; i < input.sweeps.size(); ++i) {
        const auto& s = input.sweeps[i];
        if (!s.get(Role::VD) && !s.meta.contains("VDS")) input.missingDrain.push_back(i);
    }
    if (input.sweeps.empty() && input.error.empty()) input.error = "No measurement blocks";
    return input;
}
bool Workspace::load(std::span<const Text> paths, Text& error, const Text& excludeDirectory, Text* importOutcome) {
    error.clear();
    if (importOutcome) importOutcome->clear();
    if (paths.empty()) return true;
    Text opened, fingerprint;
    std::map<Text, Input> fresh;
    if (containsSession(paths)) {
        if (paths.size() != 1) {
            error = "Open a session on its own, then add measurements.";
            return false;
        }
        auto path = absolutePath(paths.front(), error);
        if (!error.empty()) return false;
        auto bytes = readBytes(path, error);
        if (!error.empty()) return false;
        auto next = readSession(bytes, error);
        fingerprint = sha256(bytes, error);
        if (!error.empty()) return false;
        const auto from = parentPath(path);
        rebaseSession(next, from, base.empty() ? from : base, error);
        if (!error.empty()) return false;
        double fallback = missing, reference = defaultReferenceHz;
        if (!next.extra.empty()) {
            auto object = extras(next.extra, error);
            if (const auto* hz = object.find("referenceHz")) {
                if (hz->kind == Json::Number && hz->scalar > 0 && std::isfinite(hz->scalar))
                    reference = hz->scalar;
                else error = "Reference frequency must be finite and positive.";
            }
            // Normalize the alias on import so older releases can read the next save.
            if (error.empty() && object.find("fallbackVds")) {
                object.take("tlmFallbackVds", error);
                for (auto& member : object.children)
                    if (member.name == "fallbackVds") member.name = "tlmFallbackVds";
                const auto json = writeJson(object, error);
                if (error.empty()) next.extra = json.substr(1, json.size()-2);
            }
            const auto* v = object.find("tlmFallbackVds");
            if (v) {
                if (v->kind == Json::Number && v->scalar != 0) fallback = v->scalar;
                else error = "Invalid fallback drain bias.";
            }
        }
        if (!error.empty()) return false;
        if (base.empty()) base = from;
        session = std::move(next);
        fallbackVds = fallback;
        referenceHz = reference;
        opened = path;
    } else {
        if (base.empty()) base = parentPath(absolutePath(paths.front(), error));
        if (!error.empty()) return false;
        auto& c = firstCohort(session);
        Vector<Text> seen;
        for (auto& co : session.cohorts)
            for (auto& sub : co.substrates)
                for (auto& d : sub.devices)
                    for (auto& file : d.files) seen.push_back(joinPath(base, file.path, error));
        const size_t existing = seen.size();
        std::map<std::pair<Text,Text>,Vector<Source>> candidates;
        auto add = [&](const Text& path, Text problem = {}) {
            if (std::any_of(seen.begin(), seen.end(), [&](auto& old) { return samePath(old, path, error); })) return;
            seen.push_back(path);
            auto& file = candidates[{parentPath(path),companionBase(stem(path))}].emplace_back();
            file.path = relativePath(path,base,error,/*preserveCase=*/true);
            file.expectsCv = false; // Newly added, with no prior measurement history.
            fresh.emplace(file.path,readInput(file,path,std::move(problem)));
        };
        for (auto& input : paths) {
            auto path = absolutePath(input, error);
            if (!error.empty()) break;
            Text problem;
            bool found = false;
            if (isDirectory(path, problem))
                for (auto& child : listFiles(path, problem, true, excludeDirectory))
                    if (measurementExtension(child)) {
                        add(child);
                        found = true;
                    }
            if (!found || !problem.empty()) add(path,std::move(problem));
        }
        auto onlyFamily = [&](const Source& f, std::string_view expected) {
            const auto& in = fresh.at(f.path);
            return in.error.empty() && !in.sweeps.empty() && std::ranges::all_of(in.sweeps,[&](const Sweep& s){
                Text why;
                auto family = familyOf(s,f,in.path,why);
                return family && family == expected;
            });
        };
        for (auto& [key,files] : candidates) {
            std::ranges::sort(files,{},&Source::path);
            if (files.size() == 2) {
                if (stem(files[1].path) == key.second) std::swap(files[0],files[1]);
                if (stem(files[0].path) == key.second && stem(files[1].path) != key.second &&
                    onlyFamily(files[0],"Transfer") && onlyFamily(files[1],"Output") &&
                    std::none_of(seen.begin(),seen.begin()+existing,[&](const Text& p){
                        return companionBase(stem(p)) == key.second && samePath(parentPath(p),key.first,error);
                    })) {
                    addDevice(c,fresh.at(files[0].path).path,base,error).files = std::move(files);
                    continue;
                }
            }
            for (auto& f : files) addDevice(c,fresh.at(f.path).path,base,error).files.push_back(std::move(f));
        }
    }
    inputs.clear();
    for (auto& c : session.cohorts)
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices)
                for (auto& f : d.files) {
                    if (auto it = fresh.find(f.path); it != fresh.end()) inputs.push_back(std::move(it->second));
                    else {
                        Text problem;
                        auto path = joinPath(base,f.path,problem);
                        inputs.push_back(readInput(f,path,std::move(problem)));
                    }
                }
    recompute();
    if (importOutcome && opened.empty()) {
        // Count newly imported files, not sheets, group fits, or files from an earlier drop.
        std::map<Text, unsigned> outcomes;
        for (const auto& r : results)
            if (fresh.contains(r.source)) outcomes[r.source] |=
                r.analysis.metrics.empty() && r.analysis.curves.empty() ? 2u : 1u;
        size_t counts[4]{};
        for (const auto& entry : outcomes) ++counts[entry.second];
        *importOutcome = "Files: " + std::to_string(counts[1]) + " loaded, " + std::to_string(counts[2]) + " rejected";
        if (counts[3]) importOutcome->append(", " + std::to_string(counts[3]) + " partial");
        if (counts[2] || counts[3]) importOutcome->append(". Select rejected rows for details.");
    }
    if (!opened.empty()) markSaved(opened, std::move(fingerprint));
    return error.empty();
}
void Workspace::recompute() {
    results.clear();
    Vector<std::pair<size_t, const char*>> sourceDiagnostics;
    size_t offset = 0;
    const Text fallback = std::isfinite(fallbackVds) ? number(fallbackVds) : Text{};
    for (auto& c : session.cohorts) {
        // Measured normalization is valid only after this extraction verifies its sources.
        if (c.geometry.ciSource == "CV") c.geometry.ci = missing;
        bool cohortExpectsCv = false;
        Vector<Measurement> electrical;
        Vector<double> cohortCi;
        PinResolution pin;
        Vector<size_t> pinRows;
        const size_t firstRow = results.size();
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices) {
                if (d.geometry.ciSource == "CV") d.geometry.ci = missing;
                bool deviceExpectsCv = false;
                Vector<double> deviceCi;
                for (auto& file : d.files) {
                    const size_t first = results.size();
                    const auto match = pinSource(base, c.geometry, file);
                    const bool pinned = match == SourceMatch::same;
                    const bool eligible = c.geometry.acceptsOwner(sub.name, d.name);
                    const bool candidate = pinned && eligible;
                    if (match == SourceMatch::unknown && eligible) pin.uncertainIdentity = true;
                    bool verifiedCv = false;
                    const auto hint = assignedFamily(file.family);
                    auto addRow = [&]() -> Result& {
                        auto& r = results.emplace_back();
                        r.cohort = c.name;
                        r.substrate = sub.name;
                        r.device = d.name;
                        r.source = file.path;
                        r.family = hint ? hint : file.family;
                        return r;
                    };
                    auto& input = inputs[offset++];
                    for (auto& sweep : input.sweeps) {
                        auto& r = addRow();
                        r.sweep = sweep.name;
                        r.sweepNameVerified = sweep.nameVerified;
                        // A family hint must not turn a rejected sheet into a measurement.
                        if (sweep.columns.empty() || sweep.columns.front().values.empty()) {
                            r.analysis.diagnostics = sweep.diagnostics;
                            continue;
                        }
                        Text problem;
                        auto family = familyOf(sweep, file, input.path, problem);
                        if (!family) {
                            // An invalid family assignment can't disprove the observed capacitance columns.
                            if (sweep.get(Role::C)) file.expectsCv = true;
                            r.analysis.diagnostics = sweep.diagnostics;
                            r.analysis.diagnostics.push_back(std::move(problem));
                            continue;
                        }
                        r.family = family;
                        if ((r.family == "TLM" || r.family == "Transfer") &&
                            std::binary_search(input.missingDrain.begin(), input.missingDrain.end(),
                                               static_cast<size_t>(&sweep - input.sweeps.data()))) {
                            if (fallback.empty()) sweep.meta.erase("VDS");
                            else {
                                sweep.meta["VDS"] = fallback;
                                r.condition = "Fallback VDS=" + fallback + " V";
                            }
                        }
                        if (r.family == "CV") {
                            file.expectsCv = true; // Any sweep in a packed source can supply Ci.
                            r.fitGeometry = geometryFor(sweep, c, d);
                            r.analysis = fitMeasurement(sweep, r, d, referenceHz);
                            if (const double ci = measuredCi(r); std::isfinite(ci)) {
                                deviceCi.push_back(ci);
                                if (!pinned || (r.sweepNameVerified && r.sweep == c.geometry.ciSweep)) {
                                    verifiedCv = true;
                                    r.contributesLotCi = c.geometry.ciPath.empty() || candidate;
                                    if (candidate) pin.observe(ci);
                                }
                            }
                        } else
                            electrical.push_back({results.size() - 1, &sweep, &d, &input.path, file.lengthUm});
                    }
                    if (!input.error.empty()) {
                        auto& r = addRow();
                        if (r.family == "TLM")
                            r.lengthUm = std::isfinite(file.lengthUm) ? file.lengthUm :
                                         inheritGeometry(c.geometry, d.geometry).lengthUm;
                        r.analysis.diagnostics.push_back(input.error);
                    }
                    if (pinned || (eligible && match == SourceMatch::unknown))
                        for (size_t row = first; row < results.size(); ++row) pinRows.push_back(row);
                    if (candidate) {
                        pin.assigned = true;
                        pin.incomplete |= !verifiedCv;
                    }
                    if (pinned) file.expectsCv = true;
                    if (!file.expectsCv.has_value() && match != SourceMatch::unknown) {
                        // Today's electrical sheets cannot rule out a lost capacitance sheet.
                        const bool original = !input.digest.empty() && input.digest == file.sha256;
                        if (hint) file.expectsCv = std::string_view(hint) == "CV";
                        else if (original || (c.geometry.ciSource != "CV" && d.geometry.ciSource != "CV"))
                            file.expectsCv = false;
                        else sourceDiagnostics.emplace_back(first,
                            "Legacy source role unverified; retaining measured capacitance dependency.");
                    }
                    if (file.expectsCv == true && !verifiedCv)
                        sourceDiagnostics.emplace_back(first, pinned ? "Expected linked capacitance sweep did not supply Ci."
                                                                     : "Expected capacitance source did not supply Ci.");
                    // A role identifies a dependency; only its measured Ci verifies the bytes.
                    if (match != SourceMatch::unknown && input.error.empty() && file.sha256.empty() &&
                        (verifiedCv || file.expectsCv == false))
                        file.sha256 = input.digest;
                    deviceExpectsCv |= file.expectsCv.value_or(d.geometry.ciSource == "CV");
                    cohortExpectsCv |= file.expectsCv.value_or(c.geometry.ciSource == "CV");
                }
                const double average = mean(deviceCi);
                if (!deviceCi.empty()) cohortCi.push_back(average);
                useMeasuredCi(d.geometry, average, deviceExpectsCv);
            }
        // Equal device weighting, independent of the input order or replicate count.
        const auto* pinIssue = c.geometry.ciPath.empty() ? nullptr : pin.diagnostic();
        useMeasuredCi(c.geometry, c.geometry.ciPath.empty() ? mean(cohortCi) : (pinIssue ? missing : pin.value),
                      cohortExpectsCv);
        const size_t firstGroup = results.size();
        for (size_t i = 0; i < electrical.size();) {
            auto substrate = results[electrical[i].row].substrate;
            Vector<TlmInput> lengths;
            Vector<Override> lengthReviews;
            do {
                const auto item = electrical[i++];
                auto& r = results[item.row];
                const auto& s = *item.sweep;
                r.fitGeometry = geometryFor(s, c, *item.device);
                if (r.family == "TLM") {
                    auto& g = *r.fitGeometry;
                    r.analysis.diagnostics = s.diagnostics;
                    if (std::isfinite(item.fileLength)) {
                        g.lengthUm = item.fileLength;
                    } else if (!std::isfinite(item.device->geometry.lengthUm) && !s.meta.contains("L_um")) {
                        double length = channelLengthFromPath(*item.path,true);
                        if (!std::isfinite(length)) length = channelLengthFromPath(s.name);
                        if (std::isfinite(length)) {
                            g.lengthUm = length;
                            r.analysis.diagnostics.emplace_back("L inferred from path");
                        }
                    }
                    r.lengthUm = g.lengthUm;
                    lengths.push_back({&s, g, r.source});
                    appendReviews(lengthReviews, *item.device, r);
                    auto& count = r.analysis.metrics.emplace_back();
                    count.key = "rows";
                    count.branch = "Input";
                    count.value = static_cast<double>(s.columns.empty() ? 0 : s.columns.front().values.size());
                    auto vg = s.get(Role::VG), vd = s.get(Role::VD), id = s.get(Role::ID);
                    const bool gate = varies(vg) || (!vd && vg);
                    auto axis = gate ? vg : vd;
                    if (id && axis) {
                        auto& trace = r.analysis.curves.emplace_back();
                        trace.key = gate ? "TlmGateId" : "TlmDrainId";
                        trace.branch = "Input";
                        for (size_t k = 0; k < (std::min)(id->size(), axis->size()); ++k)
                            trace.points.push_back({(*axis)[k], std::abs((*id)[k])});
                    }
                } else {
                    if (r.family == "Transfer" && r.condition.empty()) {
                        const double bias = fixedDrain(s);
                        if (std::isfinite(bias)) r.condition = "VDS=" + number(bias) + " V";
                        else if (s.get(Role::VD) || s.meta.contains("VDS")) r.condition = "Invalid VDS";
                    }
                    r.analysis = fitMeasurement(s, r, *item.device, referenceHz);
                }
            } while (i < electrical.size() && results[electrical[i].row].substrate == substrate);
            if (!lengths.empty()) {
                auto& group = results.emplace_back();
                group.cohort = c.name;
                group.substrate = std::move(substrate);
                group.device = "Length series";
                group.family = "TLM";
                group.analysis = tlm(lengths, lengthReviews);
                if (group.analysis.tlmGates.empty()) group.condition = "Unknown VDS";
            }
        }
        if (pinIssue && c.geometry.ciSource == "CV") {
            for (size_t i = firstRow; i < results.size(); ++i) {
                auto& r = results[i];
                r.contributesLotCi = false;
                const bool dependent = (r.family == "Transfer" || r.family == "TLM") && r.fitGeometry &&
                                       r.fitGeometry->ciSource == "CV" && !std::isfinite(r.fitGeometry->ci);
                if (dependent || std::ranges::binary_search(pinRows, i)) {
                    // Lead with the lot action on a dependent fit; keep a source's own read error first.
                    auto& diagnostics = r.analysis.diagnostics;
                    diagnostics.insert(dependent ? diagnostics.begin() : diagnostics.end(), pinIssue);
                }
            }
        }
        std::map<Text,Vector<TlmGate*>> byGate;
        for (size_t i = firstGroup; i < results.size(); ++i)
            for (auto& gate : results[i].analysis.tlmGates) byGate[gate.branch].push_back(&gate);
        for (auto& [branch,gates] : byGate) labelTlmPopulations(gates);
    }
    // Electrical fits above replace the analysis; attach source diagnostics to the finished rows.
    for (auto [row, message] : sourceDiagnostics) results[row].analysis.diagnostics.emplace_back(message);
    checkChanges();
}
namespace {
bool setExtraNumber(Text& members, const char* name, double v, Text& error) {
    auto object = extras(members, error);
    object.take(name, error);
    if (std::isfinite(v)) {
        auto& member = object.children.emplace_back(Json::Number);
        member.name = name;
        member.scalar = v;
    }
    auto json = writeJson(object, error);
    if (!error.empty()) return false;
    members = json.substr(1, json.size() - 2);
    return true;
}
}
bool Workspace::globalWL(const Device& d) {
    if (d.geometry.extra.empty()) return false;
    Text error;
    auto obj = extras(d.geometry.extra, error);
    auto key = obj.find("globalWL");
    return key && key->kind == Json::Number && key->scalar == 1;
}
void Workspace::markGlobalWL(Device& d, bool global) {
    if (!global && d.geometry.extra.empty()) return;
    Text error;
    setExtraNumber(d.geometry.extra, "globalWL", global ? 1 : missing, error);
}
bool Workspace::setLotWL(size_t row, const Geometry& g, Text& error) {
    auto* lot = cohort(row);
    if (!lot || !std::isfinite(g.widthUm) || !std::isfinite(g.lengthUm) || g.widthUm <= 0 || g.lengthUm <= 0) {
        error = "Select a device with positive W and L to set the lot defaults.";
        return false;
    }
    error.clear();
    lot->geometry.widthUm = g.widthUm;
    lot->geometry.lengthUm = g.lengthUm;
    // Release older copies of the lot defaults, not explicit device or source overrides.
    for (auto& sub : lot->substrates) for (auto& d : sub.devices)
        if (globalWL(d)) {
            d.geometry.widthUm = d.geometry.lengthUm = missing;
            markGlobalWL(d, false);
        }
    recompute();
    return true;
}
bool Workspace::setFallbackVds(double v, Text& error) {
    if (std::isinf(v) || v == 0) {
        error = "Invalid fallback drain bias.";
        return false;
    }
    if (!setExtraNumber(session.extra, "tlmFallbackVds", v, error)) return false;
    fallbackVds = v;
    recompute();
    return true;
}
bool Workspace::setReferenceHz(double hz, Text& error) {
    if (!std::isfinite(hz) || hz <= 0) {
        error = "Reference frequency must be finite and positive.";
        return false;
    }
    if (!setExtraNumber(session.extra, "referenceHz", hz == defaultReferenceHz ? missing : hz, error)) return false;
    referenceHz = hz;
    recompute();
    return true;
}
bool Workspace::setLengthUm(size_t row, double v, Text& error) {
    if (std::isfinite(v) && v > 0 && row < results.size() && results[row].family == "TLM") {
        if (auto* d = device(row))
            for (auto& source : d->files)
                if (source.path == results[row].source) {
                    source.lengthUm = v;
                    recompute();
                    return true;
                }
    }
    error = "Select a TLM source and enter a positive channel length.";
    return false;
}
static bool mayStillHavePin(const Text& base, const Cohort& lot) {
    for (const auto& sub : lot.substrates)
        for (const auto& device : sub.devices)
            for (const auto& file : device.files)
                if (pinSource(base, lot.geometry, file) != SourceMatch::different) return true;
    return false;
}
void Workspace::remove(size_t row, bool wholeDevice) {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return;
    auto& cohort = session.cohorts[p.cohort];
    auto& sub = cohort.substrates[p.substrate];
    auto& d = sub.devices[p.device];
    const auto& source = results[row].source;
    bool removedPinnedSource = false;
    for (size_t i = d.files.size(); i-- > 0;) {
        if (!wholeDevice && d.files[i].path != source) continue;
        removedPinnedSource |= pinSource(base, cohort.geometry, d.files[i]) == SourceMatch::same;
        inputs.erase(inputs.begin() + p.offset + i);
        d.files.erase(d.files.begin() + i);
    }
    if (d.files.empty()) sub.devices.erase(sub.devices.begin() + p.device);
    else d.overrides.erase(std::remove_if(d.overrides.begin(), d.overrides.end(),
        [&](const Review& review) { return review.source == source; }), d.overrides.end());
    // Ownership is by lot assignment; recompute verifies the retained sweep, not removal.
    if (removedPinnedSource && !mayStillHavePin(base, cohort)) {
        cohort.geometry.ciPath.clear();
        cohort.geometry.ciSweep.clear();
        cohort.geometry.ciOwner.reset();
    }
    recompute();
}
Cohort* Workspace::cohort(size_t row) {
    if (row < results.size())
        for (auto& c : session.cohorts)
            if (c.name == results[row].cohort) return &c;
    return nullptr;
}
Device* Workspace::device(size_t row) {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return nullptr;
    return &session.cohorts[p.cohort].substrates[p.substrate].devices[p.device];
}
bool Workspace::applyCi(size_t row, Text& error) {
    error.clear();
    if (row >= results.size() || results[row].family != "CV" || !std::isfinite(measuredCi(results[row]))) {
        error = "Select a valid capacitance measurement.";
        return false;
    }
    auto& r = results[row];
    if (!r.sweepNameVerified) {
        error = "Cannot pin this sweep: an earlier acquisition has an unknown identity.";
        return false;
    }
    auto& g = cohort(row)->geometry;
    g.ciSource = "CV";
    g.ciPath = r.source;
    g.ciSweep = r.sweep;
    g.ciOwner = CiOwner{r.substrate, r.device};
    recompute();
    return true;
}
bool Workspace::review(size_t row, const Override& w, Text& error) {
    error.clear();
    if (row >= results.size() || !std::isfinite(w.xMin) || !std::isfinite(w.xMax) || w.xMin >= w.xMax) {
        error = "Enter ordered finite bounds for the selected fit.";
        return false;
    }
    setReview(row, w, false);
    return true;
}
void Workspace::reset(size_t row, std::string_view metric, std::string_view branch) {
    if (row >= results.size()) return;
    Override w;
    w.metric = metric;
    w.branch = branch;
    setReview(row, w, true);
}
bool Workspace::hasReview(size_t row, std::string_view metric, std::string_view branch) {
    if (row >= results.size()) return false;
    const auto& selected = results[row];
    auto present = [&](size_t i) {
        const auto* d = device(i);
        return d && std::any_of(d->overrides.begin(), d->overrides.end(), [&](const Review& prior) {
            return matchesReview(prior, results[i], metric, branch);
        });
    };
    if (selected.family == "TLM" && selected.source.empty()) {
        for (size_t i = 0; i < results.size(); ++i)
            if (results[i].inTlmGroup(selected.cohort, selected.substrate) && present(i)) return true;
        return false;
    }
    return present(row);
}
void Workspace::setReview(size_t row, const Override& w, bool remove) {
    const auto& selected = results[row];
    auto change = [&](size_t i) {
        const auto& r = results[i];
        auto* d = device(i);
        if (!d) return false;
        auto matches = [&](const Review& prior) {
            return matchesReview(prior, r, w.metric, w.branch);
        };
        if (remove && std::none_of(d->overrides.begin(), d->overrides.end(), matches)) return false;
        Vector<Review> updated;
        if (!remove) {
            auto& entry = updated.emplace_back();
            auto prior = std::ranges::find_if(d->overrides, matches);
            if (prior != d->overrides.end()) entry = *prior;
            Text note = std::move(entry.reason);
            static_cast<Override&>(entry) = w;
            if (!w.hasReason()) entry.reason = std::move(note);
            entry.source = r.source;
            entry.sweep = r.sweep;
        }
        for (auto& previous : d->overrides) {
            if (!matches(previous)) {
                updated.push_back(std::move(previous));
                continue;
            }
            // Keep a legacy device-wide override on other matching sweeps.
            if (previous.source.empty() || previous.sweep.empty())
                for (const auto& other : results)
                    if (&other != &r && other.cohort == r.cohort && other.substrate == r.substrate &&
                        other.device == r.device && !other.source.empty() && covers(previous, other)) {
                        auto& copy = updated.emplace_back(previous);
                        copy.source = other.source;
                        copy.sweep = other.sweep;
                    }
        }
        d->overrides = std::move(updated);
        return true;
    };
    bool changed = false;
    if (selected.family == "TLM" && selected.source.empty()) {
        for (size_t i = 0; i < results.size(); ++i)
            if (results[i].inTlmGroup(selected.cohort, selected.substrate)) changed |= change(i);
    } else
        changed = change(row);
    if (!changed) return;
    if ((selected.family == "Transfer" || selected.family == "Output") && selected.analysis.diagnostics.empty()) {
        results[row].analysis = refit(row, nullptr);
        checkChanges();
    } else
        recompute();
}
Analysis Workspace::refit(size_t row, const Override* draft) const {
    Located p;
    if (row >= results.size() || !locate(session, results[row], p)) return {};
    const auto& r = results[row];
    const auto& c = session.cohorts[p.cohort];
    const auto& d = c.substrates[p.substrate].devices[p.device];
    for (auto& f : d.files) {
        const auto& input = inputs[p.offset++];
        if (f.path == r.source)
            for (auto& sweep : input.sweeps)
                if (sweep.name == r.sweep) return fitMeasurement(sweep, r, d, referenceHz, draft);
    }
    return {};
}
Metric Workspace::previewFit(size_t row, const Override& draft) const {
    for (auto& m : refit(row, &draft).metrics)
        if (m.branch == draft.branch && m.key == draft.metric) return std::move(m);
    Metric m;
    m.status = "Err";
    m.reason = "Fit unavailable for this sweep and branch.";
    return m;
}
Text Workspace::sessionAt(const Text& directory, Text& error) const {
    if (directory == base) return writeSession(session, error);
    const Text* roots[] = {&base, &directory};
    return writeSession(
        session, error,
        [](const Text& path, const void* context, Text& why) {
            auto dirs = static_cast<const Text* const*>(context);
            return relativePath(joinPath(*dirs[0], path, why), *dirs[1], why, /*preserveCase=*/true);
        },
        roots);
}
} // namespace px
