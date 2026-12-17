#include "workspace.h"
#include "core/utf.h"
#include "platform/files.h"
#include "io/measurement.h"
#include "io/session.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace px {
namespace {
Text stem(const Text& path) {
    auto name = fileName(path);
    return name.substr(0, name.rfind('.'));
}
Text companionBase(const Text& name) {
    auto suffixKey = asciiLower(name);
    for (char& c : suffixKey)
        if (c == ' ' || c == '_') c = '-';
    for (std::string_view suffix : {"-output-curve", "-id-vd", "-output"})
        if (suffixKey.ends_with(suffix) && name.size() > suffix.size())
            return name.substr(0, name.size() - suffix.size());
    if (suffixKey.size() > 1 && suffixKey.back() == 'o' && suffixKey[name.size() - 2] >= '0' &&
        suffixKey[name.size() - 2] <= '9')
        return name.substr(0, name.size() - 1);
    return name;
}
bool lengthFolder(const Text& dir) {
    Text s = asciiLower(fileName(dir));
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
    for (size_t n = 0; std::ranges::find(sub.devices, name, &Device::name) != sub.devices.end(); ++n)
        name = prefix + fileName(path) + (n ? " (" + std::to_string(n) + ")" : "");
    auto& device = sub.devices.emplace_back();
    device.name = std::move(name);
    return device;
}
// Ignore generated CSV/TSV names during folder scans, but keep other measurements beside them.
bool exportedTable(std::string_view name) {
    auto digits = [](std::string_view s) { return !s.empty() && s.find_first_not_of("0123456789") == s.npos; };
    if (name.starts_with("Lot-") && digits(name.substr(4))) return true;
    auto stamped = [&](std::string_view stem) {
        if (stem.size() <= 16) return false;
        auto stamp = stem.substr(stem.size() - 16); // -yyyyMMdd-HHmmss
        return stamp[0] == '-' && stamp[9] == '-' && digits(stamp.substr(1, 8)) && digits(stamp.substr(10));
    };
    const auto suffix = name.rfind('-');
    return stamped(name) ||
           (suffix != name.npos && digits(name.substr(suffix + 1)) && stamped(name.substr(0, suffix)));
}
bool measurementExtension(const Text& path) {
    auto pos = path.rfind('.');
    if (pos == path.npos) return false;
    auto ext = asciiLower(path.substr(pos));
    for (auto type : {".csv", ".tsv", ".txt", ".dat", ".xlsx"})
        if (ext == type) return true;
    return false;
}
void rebaseSession(Session& session, const Text& from, const Text& out, Text& error) {
    auto rebase = [&](const Text& ref) {
        return relativePath(joinPath(from, ref, error), out, error, /*preserveCase=*/true);
    };
    for (auto& c : session.cohorts) {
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
    const auto family = asciiLower(name);
    if (family == "transfer") return "Transfer";
    if (family == "output") return "Output";
    if (family == "tlm") return "TLM";
    return nullptr;
}
const char* familyOf(const Sweep& s, const Source& f, const Text& path, Text& error) {
    if (!s.get(Role::ID)) {
        error = "Unsupported measurement: drain current is required";
        return nullptr;
    }
    if (!f.family.empty()) {
        if (auto family = assignedFamily(f.family)) return family;
        error = "Unknown assigned family " + f.family;
        return nullptr;
    }
    auto setup = s.meta.find("SetupTitle");
    auto hint = fileName(path);
    hint += ' ';
    hint += s.name;
    if (setup != s.meta.end()) {
        hint += ' ';
        hint += setup->second;
    }
    hint = asciiLower(std::move(hint));
    const auto parent = parentPath(path);
    const auto folder = fileName(parent);
    double numeric;
    if (hint.find("tlm") != hint.npos || asciiLower(folder).find("tlm") != hint.npos ||
        (lengthFolder(parent) &&
         (!parseNumber(folder, numeric) || asciiLower(fileName(parentPath(parent))).find("tlm") != hint.npos)))
        return "TLM";
    if (varies(s.get(Role::VD))) {
        if (!s.get(Role::VG) || heldGateSteps(s)) return "Output";
        // A nominal VDS is fit evidence, not proof that the drain was held.
        if (varies(s.get(Role::VG)) && std::isfinite(fixedDrain(s, /*measuredOnly=*/true))) return "Transfer";
        error = "Both gate and drain vary without a resolved gate step or fixed drain bias";
        return nullptr;
    }
    if (s.get(Role::VG)) return "Transfer";
    if (s.get(Role::VD)) return "Output";
    error = "Unrecognized measurement family";
    return nullptr;
}
struct Dimension {
    const char* key;
    double Geometry::* value;
};
constexpr Dimension dimensions[] = {
    {"L_um", &Geometry::lengthUm}, {"W_um", &Geometry::widthUm}, {"Ci", &Geometry::ci}};
Geometry geometryFor(const Sweep& s, const Cohort& cohort, const Device& device, bool appliedWL, bool appliedCi,
                     std::string_view family) {
    const Geometry& own = device.geometry;
    Geometry g = inheritGeometry(cohort.geometry, own);
    if (own.ciSource.empty() && std::isfinite(own.ci)) g.ciSource = "Manual";
    for (auto [key, field] : dimensions) {
        if (std::isfinite(own.*field) || (field == &Geometry::ci && !own.ciSource.empty())) continue;
        if ((appliedWL && (field == &Geometry::widthUm || (family != "TLM" && field == &Geometry::lengthUm))) ||
            ((appliedCi || family != "Transfer") && field == &Geometry::ci))
            continue;
        auto it = s.meta.find(key);
        double value;
        if (it == s.meta.end()) continue;
        // Presence, including invalid evidence, supersedes the lot default.
        g.*field = parseNumber(it->second, value) && value > 0 ? value : missing;
        if (field == &Geometry::ci) g.ciSource = "Manual";
    }
    return g;
}
bool covers(const Review& w, const Result& r) {
    return (w.source.empty() || w.source == r.source) && (w.sweep.empty() || w.sweep == r.sweep);
}
void appendReviews(Vector<Override>& reviews, const Device& d, const Result& r) {
    for (const auto& w : d.overrides)
        if (covers(w, r)) reviews.push_back(w);
}
Analysis fitMeasurement(const Sweep& sweep, const Result& r, const Device& d, const Override* draft = nullptr) {
    // A legacy regime-specific override can change which model an automatic
    // VT review selects. In that case resolve the model again on the full sweep.
    if (draft && r.family == "Transfer" && (draft->metric == "VT" || draft->metric == "SS") &&
        std::ranges::none_of(d.overrides, [&](const Review& w) {
            return covers(w, r) && w.branch == draft->branch && w.metric != "VT" && w.metric != "SS";
        })) {
        if (!r.fitGeometry) return {};
        return previewTransfer(sweep, *r.fitGeometry, r.analysis, *draft);
    }
    Vector<Override> windows;
    if (draft) windows.push_back(*draft);
    appendReviews(windows, d, r);
    if (r.family == "Output") return output(sweep, windows);
    if (!r.fitGeometry) return {};
    if (r.family == "Transfer") return transfer(sweep, *r.fitGeometry, windows);
    return {};
}
Json extras(const Text& members, Text& error) {
    return parseJson("{" + members + "}", error);
}
} // namespace
bool containsSession(std::span<const Text> paths) {
    return std::any_of(paths.begin(), paths.end(), [](const Text& path) {
        return path.size() >= 8 && asciiLower(path.substr(path.size() - 8)) == ".paramex";
    });
}
bool matchesReview(const Review& review, const Result& r, std::string_view metric, std::string_view branch) {
    auto fit = [](std::string_view key) -> std::string_view {
        if (key == "vt" || key == "lin" || key == "mu_lin" || key == "gm_max" || key == "mu_sat" || key == "K")
            return "VT";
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
    unsaved = loadedSession.empty() ? !session.cohorts.empty()
                                    : writeSession(session, error) != savedContent || !error.empty();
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
    return true;
}
Workspace::Input Workspace::readInput(const Source& f, const Text& path, Text problem) {
    Input input;
    input.path = path;
    input.error = std::move(problem);
    auto bytes = readBytes(path, input.error);
    auto hash = sha256(bytes, input.error);
    if (!input.error.empty()) return input;
    if (!f.sha256.empty() && f.sha256 != hash) {
        input.error = "Source SHA-256 differs from saved session";
        return input;
    }
    input.digest = std::move(hash);
    input.sweeps = readMeasurement(path, bytes, input.error);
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
    struct Import {
        Input input;
        unsigned outcome = 0;
    };
    std::map<Text, Import> fresh;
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
        double fallback = missing;
        if (!next.extra.empty()) {
            auto object = extras(next.extra, error);
            // Normalize the alias on import so older releases can read the next save.
            if (error.empty() && object.find("fallbackVds")) {
                object.take("tlmFallbackVds", error);
                for (auto& member : object.children)
                    if (member.name == "fallbackVds") member.name = "tlmFallbackVds";
                const auto json = writeJson(object, error);
                if (error.empty()) next.extra = json.substr(1, json.size() - 2);
            }
            const auto* v = object.find("tlmFallbackVds");
            if (v) {
                if (v->kind == Json::Number && v->scalar != 0)
                    fallback = v->scalar;
                else
                    error = "Invalid fallback drain bias.";
            }
        }
        if (!error.empty()) return false;
        if (base.empty()) base = from;
        session = std::move(next);
        fallbackVds = fallback;
        opened = path;
    } else {
        if (base.empty()) base = parentPath(absolutePath(paths.front(), error));
        if (!error.empty()) return false;
        auto& c = firstCohort(session);
        PathSet seen;
        Vector<Text> existing;
        for (auto& co : session.cohorts)
            for (auto& sub : co.substrates)
                for (auto& d : sub.devices)
                    for (auto& file : d.files)
                        seen.insert(existing.emplace_back(joinPath(base, file.path, error)), error);
        std::map<std::pair<Text, Text>, Vector<Text>> candidates;
        auto add = [&](const Text& path, Text problem = {}) {
            if (!seen.insert(path, error)) return;
            auto& files = candidates[{parentPath(path), companionBase(stem(path))}];
            auto& ref = files.emplace_back(relativePath(path, base, error, /*preserveCase=*/true));
            fresh.emplace(ref, Import{readInput({}, path, std::move(problem))});
        };
        for (auto& input : paths) {
            auto path = absolutePath(input, error);
            if (!error.empty()) break;
            Text problem;
            bool found = false;
            if (std::filesystem::is_directory(fileStatus(path, problem)))
                for (auto& child : listFiles(path, problem, true, excludeDirectory))
                    if (measurementExtension(child)) {
                        if ((child.ends_with(".csv") || child.ends_with(".tsv")) &&
                            fileName(parentPath(child)) == "ParamEx exports" && exportedTable(stem(child)))
                            continue;
                        add(child);
                        found = true;
                    }
            if (!found || !problem.empty()) add(path, std::move(problem));
        }
        auto onlyFamily = [&](const Text& ref, std::string_view expected) {
            const auto& in = fresh.at(ref).input;
            return in.error.empty() && !in.sweeps.empty() && std::ranges::all_of(in.sweeps, [&](const Sweep& s) {
                       Text why;
                       auto family = familyOf(s, {}, in.path, why);
                       return family && family == expected;
                   });
        };
        for (auto& [key, files] : candidates) {
            std::sort(files.begin(), files.end());
            if (files.size() == 2) {
                if (stem(files[1]) == key.second) std::swap(files[0], files[1]);
                if (stem(files[0]) == key.second && stem(files[1]) != key.second &&
                    onlyFamily(files[0], "Transfer") && onlyFamily(files[1], "Output") &&
                    std::ranges::none_of(existing, [&](const Text& p) {
                        return companionBase(stem(p)) == key.second && samePath(parentPath(p), key.first, error);
                    })) {
                    auto& d = addDevice(c, fresh.at(files[0]).input.path, base, error);
                    for (auto& ref : files) d.files.emplace_back().path = std::move(ref);
                    continue;
                }
            }
            for (auto& ref : files) {
                auto& d = addDevice(c, fresh.at(ref).input.path, base, error);
                d.files.emplace_back().path = std::move(ref);
            }
        }
    }
    inputs.clear();
    for (auto& c : session.cohorts)
        for (auto& sub : c.substrates)
            for (auto& d : sub.devices)
                for (auto& f : d.files) {
                    if (auto it = fresh.find(f.path); it != fresh.end())
                        inputs.push_back(std::move(it->second.input));
                    else {
                        Text problem;
                        auto path = joinPath(base, f.path, problem);
                        inputs.push_back(readInput(f, path, std::move(problem)));
                    }
                }
    recompute();
    if (importOutcome && opened.empty()) {
        // Count newly imported files, not sheets, group fits, or files from an earlier drop.
        for (const auto& r : results)
            if (auto it = fresh.find(r.source); it != fresh.end())
                it->second.outcome |= r.analysis.metrics.empty() && r.analysis.curves.empty() ? 2u : 1u;
        size_t counts[4]{};
        for (const auto& entry : fresh) ++counts[entry.second.outcome];
        *importOutcome =
            "Files: " + std::to_string(counts[1]) + " loaded, " + std::to_string(counts[2]) + " rejected";
        if (counts[3]) importOutcome->append(", " + std::to_string(counts[3]) + " partial");
        if (counts[2] || counts[3]) importOutcome->append(". Select rejected rows for details.");
    }
    if (!opened.empty()) markSaved(opened, std::move(fingerprint));
    return error.empty();
}
void Workspace::recompute() {
    results.clear();
    size_t offset = 0;
    const Text fallback = std::isfinite(fallbackVds) ? number(fallbackVds) : Text{};
    for (auto& c : session.cohorts) {
        Text error;
        const auto flags = extras(c.geometry.extra, error);
        auto applied = [&](const char* key) {
            const auto* flag = flags.find(key);
            return flag && flag->kind == Json::Number && flag->scalar == 1;
        };
        const bool appliedWL = applied("appliedWL"), appliedCi = applied("appliedCi");
        Vector<Result> groups; // Keep aggregate rows after all source rows.
        for (auto& sub : c.substrates) {
            Vector<TlmInput> lengths;
            Vector<Override> lengthReviews;
            for (auto& d : sub.devices) {
                Result::Origin origin{size_t(&c - session.cohorts.data()), size_t(&sub - c.substrates.data()),
                                      size_t(&d - sub.devices.data()), offset};
                for (auto& file : d.files) {
                    const auto hint = assignedFamily(file.family);
                    origin.input = offset;
                    auto addRow = [&]() -> Result& {
                        auto& r = results.emplace_back();
                        r.origin = origin;
                        r.cohort = c.name;
                        r.substrate = sub.name;
                        r.device = d.name;
                        r.excluded = d.excluded;
                        r.source = file.path;
                        r.family = hint ? hint : file.family;
                        return r;
                    };
                    auto& input = inputs[offset++];
                    for (auto& sweep : input.sweeps) {
                        auto& r = addRow();
                        r.origin.sweep = size_t(&sweep - input.sweeps.data());
                        r.sweep = sweep.name;
                        // A family hint must not turn a rejected sheet into a measurement.
                        if (sweep.columns.empty() || sweep.columns.front().values.empty()) {
                            r.analysis.diagnostics = sweep.diagnostics;
                            continue;
                        }
                        Text problem;
                        auto family = familyOf(sweep, file, input.path, problem);
                        if (!family) {
                            r.analysis.diagnostics = sweep.diagnostics;
                            r.analysis.diagnostics.push_back(std::move(problem));
                            continue;
                        }
                        r.family = family;
                        if ((r.family == "TLM" || r.family == "Transfer") &&
                            std::binary_search(input.missingDrain.begin(), input.missingDrain.end(),
                                               r.origin.sweep)) {
                            if (fallback.empty())
                                sweep.meta.erase("VDS");
                            else {
                                sweep.meta["VDS"] = fallback;
                                r.condition = "Fallback VDS=" + fallback + " V";
                            }
                        }
                        r.fitGeometry = geometryFor(sweep, c, d, appliedWL, appliedCi, r.family);
                        if (r.family == "TLM") {
                            auto& g = *r.fitGeometry;
                            r.analysis.diagnostics = sweep.diagnostics;
                            if (std::isfinite(file.lengthUm)) {
                                g.lengthUm = file.lengthUm;
                            } else if (!std::isfinite(d.geometry.lengthUm) && !sweep.meta.contains("L_um")) {
                                double length = channelLengthFromPath(input.path, true);
                                if (!std::isfinite(length)) length = channelLengthFromPath(sweep.name);
                                if (std::isfinite(length)) {
                                    g.lengthUm = length;
                                    r.analysis.diagnostics.emplace_back("L inferred from path");
                                }
                            }
                            r.lengthUm = g.lengthUm;
                            if (!d.excluded) {
                                lengths.push_back({&sweep, g, r.source});
                                appendReviews(lengthReviews, d, r);
                            }
                            auto& count = r.analysis.metrics.emplace_back();
                            count.key = "rows";
                            count.branch = "Input";
                            count.value = static_cast<double>(sweep.columns.front().values.size());
                            auto vg = sweep.get(Role::VG), vd = sweep.get(Role::VD), id = sweep.get(Role::ID);
                            const bool gate = varies(vg) || (!vd && vg);
                            auto axis = gate ? vg : vd;
                            if (id && axis) {
                                auto& trace = r.analysis.curves.emplace_back();
                                trace.key = gate ? "TlmGateId" : "TlmDrainId";
                                trace.branch = "Input";
                                const auto n = std::min(id->size(), axis->size());
                                trace.points.reserve(n);
                                for (size_t k = 0; k < n; ++k)
                                    trace.points.push_back({(*axis)[k], std::abs((*id)[k])});
                            }
                        } else {
                            if (r.family == "Transfer" && r.condition.empty()) {
                                const double bias = fixedDrain(sweep);
                                if (std::isfinite(bias))
                                    r.condition = "VDS=" + number(bias) + " V";
                                else if (sweep.get(Role::VD) || sweep.meta.contains("VDS"))
                                    r.condition = "Invalid VDS";
                            }
                            r.analysis = fitMeasurement(sweep, r, d);
                        }
                    }
                    if (!input.error.empty()) {
                        auto& r = addRow();
                        if (r.family == "TLM")
                            r.lengthUm = std::isfinite(file.lengthUm)
                                             ? file.lengthUm
                                             : inheritGeometry(c.geometry, d.geometry).lengthUm;
                        r.analysis.diagnostics.push_back(input.error);
                    }
                    if (input.error.empty() && file.sha256.empty()) file.sha256 = input.digest;
                }
            }
            if (!lengths.empty()) {
                auto& group = groups.emplace_back();
                group.cohort = c.name;
                group.substrate = sub.name;
                group.device = "Length series";
                group.family = "TLM";
                group.analysis = tlm(lengths, lengthReviews);
                if (group.analysis.tlmGates.empty()) group.condition = "Unknown VDS";
            }
        }
        Vector<TlmGate*> gates;
        for (auto& group : groups)
            for (auto& gate : group.analysis.tlmGates) gates.push_back(&gate);
        labelTlmPopulations(gates);
        for (auto& group : groups) results.push_back(std::move(group));
    }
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
} // namespace
void Workspace::clearGlobalWL(Device& d) {
    if (d.geometry.extra.empty()) return;
    Text error;
    setExtraNumber(d.geometry.extra, "globalWL", missing, error);
}
bool Workspace::setLotWL(size_t row, const Geometry& g, Text& error) {
    auto* lot = cohort(row);
    if (!lot || !std::isfinite(g.widthUm) || !std::isfinite(g.lengthUm) || g.widthUm <= 0 || g.lengthUm <= 0) {
        error = "Enter positive W and L first.";
        return false;
    }
    error.clear();
    if (!setExtraNumber(lot->geometry.extra, "appliedWL", 1, error)) return false;
    lot->geometry.widthUm = g.widthUm;
    lot->geometry.lengthUm = g.lengthUm;
    std::set<std::pair<std::string_view, std::string_view>> tlmDevices;
    for (const auto& r : results)
        if (r.cohort == lot->name && r.family == "TLM" && !r.source.empty())
            tlmDevices.emplace(r.substrate, r.device);
    for (auto& sub : lot->substrates)
        for (auto& d : sub.devices) {
            d.geometry.widthUm = missing;
            if (!tlmDevices.contains({sub.name, d.name})) d.geometry.lengthUm = missing;
            clearGlobalWL(d);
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
bool Workspace::setRegime(size_t row, Regime regime, Text& error) {
    auto* d = device(row);
    if (!d) {
        error = "Select a device to set its transfer regime.";
        return false;
    }
    error.clear();
    d->geometry.regime = regime;
    recompute();
    return true;
}
bool Workspace::setExcluded(size_t row, bool excluded, Text& error) {
    auto* d = device(row);
    if (!d) {
        error = "Select a device to change its summary inclusion.";
        return false;
    }
    error.clear();
    d->excluded = excluded;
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
void Workspace::remove(size_t row, RemovalScope scope) {
    if (row >= results.size()) return;
    auto erase = [&](size_t i) {
        auto* d = device(i);
        if (!d) return;
        const auto& r = results[i];
        const auto& p = r.origin;
        for (size_t k = d->files.size(); k-- > 0;) {
            if (scope != RemovalScope::device && d->files[k].path != r.source) continue;
            inputs.erase(inputs.begin() + p.firstInput + k);
            d->files.erase(d->files.begin() + k);
        }
        if (d->files.empty()) {
            auto& devices = session.cohorts[p.cohort].substrates[p.substrate].devices;
            devices.erase(devices.begin() + p.device);
        } else
            std::erase_if(d->overrides, [&](const Review& review) { return review.source == r.source; });
    };
    if (scope == RemovalScope::group) {
        // Source rows follow file order. Erasing backwards preserves earlier device and input offsets.
        const auto& group = results[row];
        for (size_t i = results.size(); i-- > 0;)
            if (results[i].inTlmGroup(group.cohort, group.substrate)) erase(i);
    } else
        erase(row);
    recompute();
}
const Cohort* Workspace::cohort(size_t row) const {
    if (row < results.size())
        for (auto& c : session.cohorts)
            if (c.name == results[row].cohort) return &c;
    return nullptr;
}
const Device* Workspace::device(size_t row) const {
    if (row >= results.size()) return nullptr;
    const auto& r = results[row];
    const auto& p = r.origin;
    if (p.cohort >= session.cohorts.size()) return nullptr;
    const auto& c = session.cohorts[p.cohort];
    if (c.name != r.cohort || p.substrate >= c.substrates.size()) return nullptr;
    const auto& sub = c.substrates[p.substrate];
    if (sub.name != r.substrate || p.device >= sub.devices.size()) return nullptr;
    const auto& d = sub.devices[p.device];
    return d.name == r.device ? &d : nullptr;
}
bool Workspace::setLotCi(size_t row, const Geometry& g, Text& error) {
    auto* lot = cohort(row);
    const double ci = resolvedCi(g);
    if (!lot || !std::isfinite(ci) || ci <= 0) {
        error = "Select a measurement with positive capacitance.";
        return false;
    }
    error.clear();
    auto& dest = lot->geometry;
    const bool stack = g.ciSource == "Stack" || g.ciSource == "stack" ||
                       (g.ciSource.empty() && !(g.ci > 0 && std::isfinite(g.ci)));
    dest.ciSource = stack ? "Stack" : "Manual";
    dest.ci = stack ? missing : ci;
    dest.layers = stack ? g.layers : Vector<DielectricLayer>{};
    std::erase_if(dest.layers, [](const auto& layer) { return layer.blank(); });
    if (!setExtraNumber(dest.extra, "appliedCi", 1, error)) return false;
    for (auto& sub : lot->substrates)
        for (auto& d : sub.devices) {
            auto& own = d.geometry;
            own.ci = missing;
            own.layers.clear();
            own.ciSource.clear();
        }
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
        auto matches = [&](const Review& prior) { return matchesReview(prior, r, w.metric, w.branch); };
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
    const auto* d = device(row);
    if (!d) return {};
    const auto& r = results[row];
    const auto& p = r.origin;
    if (p.input >= inputs.size() || p.sweep >= inputs[p.input].sweeps.size() || p.input < p.firstInput ||
        p.input - p.firstInput >= d->files.size() || d->files[p.input - p.firstInput].path != r.source)
        return {};
    return fitMeasurement(inputs[p.input].sweeps[p.sweep], r, *d, draft);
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
