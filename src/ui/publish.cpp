#include "workspace.h"
#include "platform/files.h"
#include <map>

namespace px {
namespace {
// A bundle is prepared in the destination volume before replacing any file.
// Keep old versions until every rename succeeds, including when Excel has a workbook locked.
class Staging {
public:
    const Text& out;
    Text path;
    explicit Staging(const Text& dest, Text& error) : out(dest), path(createStagingDirectory(dest, error)) {}
    bool finish(const Workspace& w, const Text& protectedSession, Text& error,
                std::string_view expected = {}) const {
        if (path.empty()) return false;
        bool keepBackups = false;
        if (error.empty()) install(w, protectedSession, keepBackups, error, expected);
        if (!keepBackups) {
            Text cleanup;
            if (!discardStaging(path, cleanup)) {
                if (!error.empty()) error += "\n";
                error += cleanup;
            }
        }
        return error.empty();
    }

private:
    void install(const Workspace& w, const Text& protectedSession, bool& keepBackups, Text& error,
                 std::string_view expected) const {
        PublicationLock lock(out, error);
        if (!error.empty()) return;
        struct File {
            Text name;
            bool backedUp = false, published = false;
        };
        Vector<File> files;
        for (auto& f : listFiles(path, error)) {
            if (!flushFile(f, error)) return;
            files.push_back({fileName(f)});
        }
        Vector<Text> sources;
        if (!protectedSession.empty()) sources.push_back(protectedSession);
        for (auto& c : w.session.cohorts)
            for (auto& sub : c.substrates)
                for (auto& d : sub.devices)
                    for (auto& f : d.files) sources.push_back(joinPath(w.base, f.path, error));
        for (auto& file : files) {
            auto dest = joinPath(out, file.name, error);
            if (!expected.empty() && error.empty()) {
                const auto disk = readBytes(dest, error);
                if (!error.empty()) return;
                if (sha256(disk, error) != expected) {
                    if (error.empty()) error = "The session changed on disk. Use Save As to keep your edits.";
                    return;
                }
            }
            const auto status = fileStatus(dest, error);
            if (!std::filesystem::exists(status)) continue;
            for (auto& src : sources)
                if (samePath(src, dest, error)) {
                    error = "Output would overwrite an input: " + dest;
                    return;
                }
            if (std::filesystem::is_directory(status)) {
                error = "Expected output file: " + dest;
                return;
            }
        }
        auto old = path + "/previous";
        makeDirectory(old, error);
        for (size_t i = 0; i < files.size() && error.empty(); ++i) {
            auto& f = files[i];
            auto dest = out + "/" + f.name;
            if (exists(dest, error)) f.backedUp = renameFile(dest, old + "/" + f.name, error);
            f.published = renameFile(path + "/" + f.name, dest, error);
        }
        if (error.empty()) return;
        for (size_t i = files.size(); i-- > 0;) {
            auto& f = files[i];
            if (!f.published && !f.backedUp) continue;
            auto dest = out + "/" + f.name;
            Text undo;
            if (f.published) renameFile(dest, path + "/" + f.name, undo);
            if (f.backedUp) renameFile(old + "/" + f.name, dest, undo);
            if (!undo.empty()) {
                if (!keepBackups) error.append("\nRollback failed. Staged files retained in ").append(path);
                error.append("\n").append(undo);
                keepBackups = true;
            }
        }
    }
};
Vector<Sheet> tablesAt(const Workspace& w, const Text& directory, Text& error) {
    auto sheets = resultTables(w.results);
    std::map<Text, Text> paths;
    for (auto& sheet : sheets) {
        if (sheet.name == "Summary") continue;
        for (size_t i = 1; i < sheet.rows.size(); ++i) {
            auto& source = std::get<Text>(sheet.rows[i][4]);
            if (source.empty()) continue;
            auto [it, inserted] = paths.try_emplace(source);
            if (inserted) {
                auto path = relativePath(joinPath(w.base, source, error), directory, error, /*preserveCase=*/true);
                if (!error.empty()) return {};
                // Keep formula-like relative filenames literal in both spreadsheet formats.
                if (path.find_first_of("=+-@") == 0) path.insert(0, "./");
                it->second = std::move(path);
            }
            source = it->second;
        }
    }
    return sheets;
}
bool saveFile(const Workspace& w, const Text& dest, std::string_view bytes, const Text& protectedSession,
              Text& error, std::string_view expected = {}) {
    auto out = parentPath(dest);
    Staging stage(out, error);
    if (stage.path.empty()) return false;
    auto staged = stage.path + "/" + fileName(dest);
    writeBytes(staged, bytes, error);
    return stage.finish(w, protectedSession, error, expected);
}
} // namespace
bool Workspace::save(const Text& path, Text& error, Text* fingerprint) const {
    error.clear();
    auto dest = absolutePath(path, error);
    auto bytes = sessionAt(parentPath(dest), error);
    auto digest = fingerprint ? sha256(bytes, error) : Text{};
    const bool inPlace = !loadedSession.empty() && samePath(loadedSession, dest, error);
    if (!saveFile(*this, dest, bytes, {}, error,
                  inPlace ? std::string_view(savedFingerprint) : std::string_view{}))
        return false;
    if (fingerprint) *fingerprint = std::move(digest);
    return true;
}
bool Workspace::matchesSavedSession(const Text& path) const {
    if (path.empty()) return false;
    Text error;
    auto current = sessionAt(parentPath(path), error);
    auto saved = readBytes(path, error);
    if (!error.empty()) return false;
    if (current == saved) return true;
    // Earlier sessions can spell the same numeric values differently.
    auto json = parseJson(saved, error);
    return error.empty() && current == writeJson(json, error);
}
bool Workspace::exportTable(const Text& path, Text& error) const {
    error.clear();
    auto dest = absolutePath(path, error);
    if (!error.empty()) return false;
    const bool csv = path.size() > 4 && samePath(path.substr(path.size() - 4), ".csv", error);
    if (!csv && (path.size() <= 5 || !samePath(path.substr(path.size() - 5), ".xlsx", error))) {
        if (error.empty()) error = "Select .xlsx or .csv";
        return false;
    }
    auto sheets = tablesAt(*this, parentPath(dest), error);
    if (!error.empty()) return false;
    auto bytes = csv ? writeCsv(sheets.front().rows, error) : writeWorkbook(sheets, error);
    return saveFile(*this, dest, bytes, loadedSession, error);
}
bool Workspace::bundle(const Text& directory, Text& error) const {
    error.clear();
    auto out = absolutePath(directory, error);
    makeDirectories(out, error);
    Staging stage(out, error);
    if (stage.path.empty()) return false;
    auto sheets = tablesAt(*this, out, error);
    for (auto& sheet : sheets) {
        if (!error.empty()) break;
        writeBytes(stage.path + "/" + sheet.name + ".csv", writeCsv(sheet.rows, error), error);
    }
    if (error.empty()) writeBytes(stage.path + "/results.xlsx", writeWorkbook(sheets, error), error);
    if (error.empty()) writeBytes(stage.path + "/session.paramex", sessionAt(out, error), error);
    return stage.finish(*this, loadedSession, error);
}
} // namespace px
