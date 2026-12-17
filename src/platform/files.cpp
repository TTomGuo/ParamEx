#include "files.h"
#include "dialogs.h"
#include "core/json.h"
#include "core/numeric.h"
#include <windows.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <memory>

namespace px {
void CloseKernelHandle::operator()(HANDLE handle) const noexcept {
    CloseHandle(handle);
}

UniqueHandle fileHandle(HANDLE file) noexcept {
    return UniqueHandle(file == INVALID_HANDLE_VALUE ? nullptr : file);
}

namespace {
namespace fs = std::filesystem;

fs::path nativePath(const Text& text, Text& error) {
    auto wide = widePath(text, error);
    if (!error.empty()) return {};
    fs::path path(wide.data());
    path.make_preferred();
    return path;
}
Text utf8Path(const fs::path& path, Text& error) {
    auto text = narrowPath(path.native(), error);
    std::replace(text.begin(), text.end(), '\\', '/');
    return text;
}
void fail(const char* what, const Text& path, Text& error, int code = GetLastError()) {
    error = Text(what) + ' ' + path + " (Win32 " + std::to_string(code) + ')';
}
fs::path resolve(const fs::path& path, Text& error) {
    if (!error.empty()) return {};
    std::error_code ec;
    auto result = fs::absolute(path, ec);
    if (ec || result.empty()) {
        fail("Cannot resolve", utf8Path(path, error), error, ec ? ec.value() : ERROR_INVALID_NAME);
        return {};
    }
    if (!result.has_filename() && result.has_relative_path()) result = result.parent_path();
    return result;
}
fs::path resolveFrom(const Text& base, const Text& ref, Text& error) {
    auto child = nativePath(ref, error);
    if (!child.empty() && !child.has_root_path()) child = nativePath(base, error) / child;
    return resolve(child, error);
}
bool equalPath(const fs::path& a, const fs::path& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}
} // namespace
Text environmentPath(const wchar_t* name) {
    wchar_t path[32768];
    auto n = GetEnvironmentVariableW(name, path, static_cast<DWORD>(std::size(path)));
    Text error;
    return n && n < std::size(path) ? narrowPath({path, n}, error) : Text();
}
namespace {
constexpr size_t recentLimit = 5;
bool sessionPath(const Text& path) {
    Text error;
    return equalPath(nativePath(path, error).extension(), L".paramex");
}
void saveRecentSessions(const Text& file, const Vector<Text>& paths) {
    if (file.empty()) return; // Portable Studio keeps only an in-memory list.
    Json array(Json::Array);
    for (const auto& path : paths) array.children.emplace_back(Json::String).text = path;
    Text error;
    auto bytes = writeJson(array, error);
    if (makeDirectories(parentPath(file), error)) writeBytes(file, bytes, error);
}
} // namespace
bool loadDarkTheme(const Text& file) {
    Text error;
    return !file.empty() && trimWhitespace(readBytes(file, error)) == "dark";
}
void saveTheme(const Text& file, bool dark) {
    Text error;
    if (!file.empty() && makeDirectories(parentPath(file), error))
        writeBytes(file, dark ? "dark" : "light", error);
}
Vector<Text> loadRecentSessions(const Text& file) {
    Text error;
    auto bytes = readBytes(file, error);
    if (!error.empty()) return {};
    auto array = parseJson(bytes, error);
    Vector<Text> paths;
    if (!error.empty() || array.kind != Json::Array) return paths;
    for (const auto& entry : array.children) {
        Text problem;
        const auto& path = entry.text;
        if (entry.kind != Json::String || !sessionPath(path) || !fs::is_regular_file(fileStatus(path, problem)) ||
            !problem.empty() ||
            std::ranges::any_of(paths, [&](const Text& p) { return samePath(path, p, problem); }))
            continue;
        paths.push_back(path);
        if (paths.size() == recentLimit) break;
    }
    if (paths.size() != array.children.size()) saveRecentSessions(file, paths);
    return paths;
}
void recordRecentSession(const Text& file, Vector<Text>& sessions, const Text& path) {
    if (!sessionPath(path)) return;
    Text error;
    auto full = absolutePath(path, error);
    if (!error.empty()) return;
    std::erase_if(sessions, [&](const Text& p) { return samePath(p, full, error); });
    sessions.insert(sessions.begin(), std::move(full));
    if (sessions.size() > recentLimit) sessions.resize(recentLimit);
    saveRecentSessions(file, sessions);
}
void removeRecentSession(const Text& file, Vector<Text>& sessions, const Text& path) {
    if (std::erase_if(sessions, [&](const Text& p) {
            Text error;
            return samePath(p, path, error);
        }))
        saveRecentSessions(file, sessions);
}
Text absolutePath(const Text& path, Text& error) {
    return utf8Path(resolve(nativePath(path, error), error), error);
}
Text joinPath(const Text& base, const Text& path, Text& error) {
    return utf8Path(resolveFrom(base, path, error), error);
}
Text fileName(const Text& path) {
    Text error;
    return utf8Path(nativePath(path, error).filename(), error);
}
Text parentPath(const Text& path) {
    Text error;
    return utf8Path(nativePath(path, error).parent_path(), error);
}
bool samePath(const Text& a, const Text& b, Text& error) {
    auto left = nativePath(a, error), right = nativePath(b, error);
    return error.empty() && equalPath(left, right);
}
bool PathSet::Less::operator()(const fs::path& a, const fs::path& b) const {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
}
bool PathSet::insert(const Text& path, Text& error) {
    auto key = nativePath(path, error);
    return error.empty() && paths.insert(std::move(key)).second;
}
Text relativePath(const Text& path, const Text& base, Text& error, bool preserveCase) {
    auto target = resolve(nativePath(path, error), error);
    auto from = resolve(nativePath(base, error), error);
    if (!error.empty()) return {};
    const auto root = target.root_name();
    if (!equalPath(root, from.root_name())) return utf8Path(target, error);

    // The first component after a UNC server names the share. Keep it inside the volume boundary.
    auto dest = target.relative_path(), source = from.relative_path();
    auto [next, parent] = std::mismatch(
        dest.begin(), dest.end(), source.begin(), source.end(),
        [preserveCase](const fs::path& a, const fs::path& b) { return preserveCase ? a == b : equalPath(a, b); });
    if (root.native().starts_with(L"\\\\") && (next != dest.end() || parent != source.end())) {
        const bool extendedUnc =
            root == L"\\\\?" && dest.begin() != dest.end() && equalPath(*dest.begin(), L"UNC");
        const auto volumeComponents = extendedUnc ? 3 : 1;
        if (std::distance(dest.begin(), next) < volumeComponents) return utf8Path(target, error);
    }

    fs::path relative;
    for (; parent != source.end(); ++parent) relative /= L"..";
    for (; next != dest.end(); ++next) relative /= *next;
    return relative.empty() ? "." : utf8Path(relative, error);
}
std::filesystem::file_status fileStatus(const Text& path, Text& error) {
    auto native = nativePath(path, error);
    if (!error.empty()) return {};
    std::error_code ec;
    auto status = fs::status(native, ec);
    if (ec && status.type() != fs::file_type::not_found) fail("Cannot inspect", path, error, ec.value());
    return status;
}
namespace {
void appendProblem(Text& diagnostics, const Text& problem) {
    if (problem.empty()) return;
    if (!diagnostics.empty()) diagnostics += '\n';
    diagnostics += problem;
}
void enumerate(const fs::path& dir, bool recursive, const fs::path& exclude, Vector<Text>& files, Text& error) {
    std::error_code ec;
    fs::directory_iterator it(dir, ec), end;
    while (!ec && it != end) {
        Text problem;
        const auto& entry = *it;
        const auto& path = entry.path();
        auto name = utf8Path(path, problem);
        if (problem.empty()) {
            if (!entry.is_directory(ec)) {
                if (!ec) files.push_back(std::move(name));
            } else if (recursive && !equalPath(path, exclude)) {
                // Windows also has directory reparse points other than symlinks and junctions.
                auto attributes = GetFileAttributesW(path.c_str());
                if (attributes == INVALID_FILE_ATTRIBUTES)
                    fail("Cannot inspect", name, problem);
                else if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                    enumerate(path, true, exclude, files, problem);
            }
            if (ec) fail("Cannot inspect", name, problem, ec.value());
        }
        appendProblem(error, problem);
        it.increment(ec);
    }
    if (ec) {
        Text problem;
        auto name = utf8Path(dir, problem);
        if (problem.empty()) fail("Cannot list", name, problem, ec.value());
        appendProblem(error, problem);
    }
}
} // namespace
Vector<Text> listFiles(const Text& directory, Text& error, bool recursive, const Text& exclude) {
    auto dir = resolve(nativePath(directory, error), error);
    auto skip = exclude.empty() ? fs::path{} : resolve(nativePath(exclude, error), error);
    Vector<Text> files;
    if (error.empty()) enumerate(dir, recursive, skip, files, error);
    if (!recursive && !error.empty()) return {};
    std::sort(files.begin(), files.end());
    return files;
}
bool makeDirectory(const Text& path, Text& error) {
    auto native = nativePath(path, error);
    if (!error.empty()) return false;
    std::error_code ec;
    auto created = fs::create_directory(native, ec);
    if (ec) fail("Cannot create directory", path, error, ec.value());
    return created;
}
Text createStagingDirectory(const Text& out, Text& error) {
    for (auto tag = GetTickCount64(); error.empty(); ++tag) {
        auto candidate = out + "/paramex-stage-" + std::to_string(tag);
        if (makeDirectory(candidate, error)) return candidate;
    }
    return {};
}
bool makeDirectories(const Text& path, Text& error) {
    auto native = nativePath(path, error);
    if (!error.empty()) return false;
    std::error_code ec;
    fs::create_directories(native, ec);
    if (ec) fail("Cannot create directory", path, error, ec.value());
    return error.empty();
}
bool flushFile(const Text& path, Text& error) {
    auto w = widePath(path, error);
    if (!error.empty()) return false;
    auto file =
        fileHandle(CreateFileW(w.data(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!file) {
        fail("Cannot open for flush", path, error);
        return false;
    }
    if (!FlushFileBuffers(file.get())) fail("Cannot flush", path, error);
    return error.empty();
}
bool renameFile(const Text& from, const Text& to, Text& error) {
    auto source = nativePath(from, error), dest = nativePath(to, error);
    if (!error.empty()) return false;
    // Publication and rollback require an atomic no-replace rename, including against external writers.
    if (!MoveFileW(source.c_str(), dest.c_str())) {
        const auto code = GetLastError();
        if (code == ERROR_SHARING_VIOLATION)
            fail("File in use. Close it and retry:", fileName(from), error, code);
        else
            fail("Cannot rename to", to, error, code);
    }
    return error.empty();
}
PublicationLock::PublicationLock(const Text& directory, Text& error) {
    auto lock = widePath(directory + "/.paramex-publish.lock", error);
    if (!error.empty()) return;
    handle = fileHandle(CreateFileW(lock.data(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    if (!handle) fail("Cannot lock output directory", directory, error);
}
// Only called on staging directories created by createStagingDirectory under PublicationLock.
bool discardStaging(const Text& dir, Text& error) {
    auto native = nativePath(dir, error);
    if (!error.empty()) return false;
    std::error_code ec;
    fs::remove_all(native, ec);
    if (ec) fail("Cannot remove", dir, error, ec.value());
    return error.empty();
}
Text readBytes(const Text& path, Text& error, size_t limit) {
    auto w = widePath(path, error);
    if (!error.empty()) return {};
    FILE* raw = nullptr;
    if (auto code = _wfopen_s(&raw, w.data(), L"rb")) {
        error = (code == ENOENT ? "Cannot open missing file " : "Cannot open ") + path;
        return {};
    }
    std::unique_ptr<FILE, int (*)(FILE*)> file(raw, std::fclose);
    if (_fseeki64(raw, 0, SEEK_END)) {
        error = "Cannot seek " + path;
        return {};
    }
    auto len = _ftelli64(raw);
    if (len < 0 || _fseeki64(raw, 0, SEEK_SET)) {
        error = "Cannot measure " + path;
        return {};
    }
    if (static_cast<size_t>(len) > limit) {
        error = "File too large: " + path;
        return {};
    }
    Text data(static_cast<size_t>(len), '\0');
    if (std::fread(data.data(), 1, data.size(), raw) != data.size()) {
        error = "Short read " + path;
        return {};
    }
    return data;
}
bool writeBytes(const Text& path, std::string_view bytes, Text& error) {
    auto w = widePath(path, error);
    if (!error.empty()) return false;
    FILE* raw = nullptr;
    if (_wfopen_s(&raw, w.data(), L"wb")) {
        error = "Cannot create " + path;
        return false;
    }
    bool complete = std::fwrite(bytes.data(), 1, bytes.size(), raw) == bytes.size();
    if (std::fclose(raw) != 0 || !complete) {
        error = "Write failed " + path;
        return false;
    }
    return true;
}
} // namespace px
