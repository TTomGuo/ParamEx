#include "platform/updater.h"
#include "core/json.h"
#include "core/utf.h"
#include "platform/dialogs.h"
#include "platform/files.h"
#include "platform/win32.h"
#include <algorithm>
#include <shlobj.h>
#include <winhttp.h>

namespace px {
namespace {
constexpr Str webLatest = "https://github.com/TTomGuo/ParamEx/releases/latest";
constexpr Str apiLatest = "https://api.github.com/repos/TTomGuo/ParamEx/releases/latest";
constexpr Str downloads = "https://github.com/TTomGuo/ParamEx/releases/download/";
constexpr Str sumsName = "SHA256SUMS.txt", fallback = "ParamEx-windows-x64.exe";
constexpr size_t metadataCap = 256 * 1024, checksumCap = 65536, binaryCap = 16 * 1024 * 1024;

struct InternetHandle {
    HINTERNET h;
    ~InternetHandle() {
        if (h) WinHttpCloseHandle(h);
    }
};

struct Response {
    UniqueHandle ready{CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    DWORD status{}, count{};
    char buffer[8192];
};

void CALLBACK notify(HINTERNET, DWORD_PTR context, DWORD status, void*, DWORD length) {
    auto r = reinterpret_cast<Response*>(context);
    if (status == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING) {
        delete r; // WinHTTP has finished using the pending read buffer.
    } else if (r && status != WINHTTP_CALLBACK_STATUS_HANDLE_CREATED) {
        r->status = status;
        r->count = length;
        SetEvent(r->ready.get());
    }
}

UpdateFetchResult httpsGet(Str url, size_t cap, HANDLE cancel, Text& bytes) {
    using enum UpdateFetchResult;
    // Only the two fixed HTTPS feeds and this repository's download prefix may
    // start requests. GitHub redirects assets to a CDN, so forbid scheme downgrades.
    const bool api = url == apiLatest, web = url == webLatest;
    if (!api && !web && !url.starts_with(downloads)) return Invalid;
    const auto deadline = GetTickCount64() + 60000;
    Text error;
    auto userAgent = wideText(Text("ParamEx/").append(appVersion), error);
    auto path = wideText(url.substr(url.find('/', 8)), error);
    if (!error.empty()) return Invalid;
    InternetHandle session{
        WinHttpOpen(userAgent.data(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, WINHTTP_FLAG_ASYNC)};
    if (!session.h || !WinHttpSetTimeouts(session.h, 10000, 10000, 10000, 10000)) return Unavailable;
    InternetHandle connection{
        WinHttpConnect(session.h, api ? L"api.github.com" : L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
    if (!connection.h) return Unavailable;
    InternetHandle request{
        WinHttpOpenRequest(connection.h, L"GET", path.data(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE)};
    auto h = request.h;
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
    if (!h || !WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy)) ||
        !WinHttpSetOption(h, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)))
        return Unavailable;
    auto r = new Response;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(r);
    constexpr DWORD signals = WINHTTP_CALLBACK_FLAG_HANDLES | WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE |
                              WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE | WINHTTP_CALLBACK_FLAG_READ_COMPLETE |
                              WINHTTP_CALLBACK_FLAG_REQUEST_ERROR;
    if (!r->ready || !WinHttpSetOption(h, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) ||
        WinHttpSetStatusCallback(h, notify, signals, 0) == WINHTTP_INVALID_STATUS_CALLBACK) {
        delete r;
        return Unavailable;
    }
    auto completed = [&](BOOL started, DWORD status) {
        if (!started && GetLastError() != ERROR_IO_PENDING) return false;
        auto now = GetTickCount64();
        if (now >= deadline) return false;
        HANDLE events[]{cancel, r->ready.get()};
        auto timeout = static_cast<DWORD>(deadline - now);
        return WaitForMultipleObjects(cancel ? 2 : 1, cancel ? events : events + 1, FALSE, timeout) ==
                   WAIT_OBJECT_0 + (cancel ? 1u : 0u) &&
               r->status == status;
    };
    auto headers = api ? L"Accept: application/vnd.github+json" : web ? L"Accept: application/json" : L"";
    if (!completed(WinHttpSendRequest(h, headers, DWORD(-1), nullptr, 0, 0, context),
                   WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE) ||
        !completed(WinHttpReceiveResponse(h, nullptr), WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE))
        return Unavailable;
    DWORD status{}, n = sizeof(status);
    if (!WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n,
                             nullptr) ||
        status != 200)
        return Unavailable;
    do {
        if (!completed(WinHttpReadData(h, r->buffer, sizeof(r->buffer), nullptr),
                       WINHTTP_CALLBACK_STATUS_READ_COMPLETE) ||
            r->count > cap - bytes.size())
            return Invalid;
        bytes.append(Str(r->buffer, r->count));
    } while (r->count);
    return Ok;
}

Str field(const Json& object, Str key) {
    auto p = object.find(key);
    return p && p->kind == Json::String ? Str(p->text) : Str();
}

bool releaseFlags(const Json& release, bool required, bool& stable) {
    stable = true;
    for (auto key : {"draft", "prerelease"}) {
        const auto flag = release.find(key);
        if (!flag && !required) continue;
        if (!flag || (flag->kind != Json::False && flag->kind != Json::True)) return false;
        if (flag->kind == Json::True) stable = false;
    }
    return true;
}

// Distinguish a missing preferred asset from an ambiguous or untrusted asset.
bool findAsset(const Json& assets, Str name, const Text& prefix, const Json*& found) {
    for (auto& asset : assets.children) {
        if (field(asset, "name") != name) continue;
        if (found || field(asset, "browser_download_url") != prefix + Text(name)) return false;
        found = &asset;
    }
    return true;
}

const Json* selectApiAsset(const Json* assets, const Text& prefix, Str& name) {
    const Json* asset = nullptr;
    if (!assets || assets->kind != Json::Array || !findAsset(*assets, name, prefix, asset)) return nullptr;
    if (!asset) {
        name = fallback;
        if (!findAsset(*assets, name, prefix, asset)) return nullptr;
    }
    return asset;
}

bool validDigest(Str digest) {
    return digest.size() == 64 && digest.find_first_not_of("0123456789abcdefABCDEF") == Str::npos;
}

// A missing entry leaves digest empty; a malformed or repeated entry fails.
bool checksum(Str lines, Str name, Str& digest) {
    digest = {};
    while (!lines.empty()) {
        auto end = lines.find('\n');
        auto line = lines.substr(0, end);
        lines.remove_prefix(end == Str::npos ? lines.size() : end + 1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        // Find the filename even if the digest length or separator is wrong.
        auto sep = line.find_first_of(" \t");
        auto file = sep == Str::npos ? 0 : line.find_first_not_of(" \t", sep);
        if (file == Str::npos) continue;
        auto filename = line.substr(file);
        if (filename.starts_with('*')) filename.remove_prefix(1);
        if (filename != name) continue;
        if (!digest.empty() || line.size() < 66 || line[64] != ' ' || (line[65] != ' ' && line[65] != '*') ||
            line.substr(66) != name || !validDigest(line.substr(0, 64)))
            return false;
        digest = line.substr(0, 64);
    }
    return true;
}

// Installation, background checks and startup cleanup share an exclusive
// delete-on-close lock. No other instance may reuse .new or .old during the swap.
struct InstallLock {
    UniqueHandle h;
    Vector<wchar_t> target, old, staged;
    explicit InstallLock(const Text& exe) {
        if (exe.empty()) return;
        Text error;
        target = widePath(exe, error);
        old = widePath(exe + ".old", error);
        staged = widePath(exe + ".new", error);
        auto lock = widePath(exe + ".update-lock", error);
        if (error.empty())
            h = fileHandle(CreateFileW(lock.data(), DELETE, 0, nullptr, CREATE_NEW,
                                       FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    }
};

bool cancelled(HANDLE cancel) {
    return cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0;
}

bool moveAside(const wchar_t* from, const wchar_t* to, HANDLE cancel) {
    for (int i = 0; !cancelled(cancel); ++i) {
        if (MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING)) return true;
        if (GetLastError() != ERROR_ACCESS_DENIED || i == 4) break;
        if (cancel)
            WaitForSingleObject(cancel, 100);
        else
            Sleep(100);
    }
    return false;
}

struct Stage {
    const wchar_t* path;
    UniqueHandle h;
    explicit Stage(const wchar_t* staged) : path(staged) {
        DeleteFileW(path);
        h = fileHandle(CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h) path = nullptr;
    }
    ~Stage() {
        h.reset();
        if (path) DeleteFileW(path);
    }
    bool replace(const InstallLock& install, Str bytes, HANDLE cancel, bool allowFirstInstall = false) {
        DWORD written{};
        if (!WriteFile(h.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
            written != bytes.size() || !FlushFileBuffers(h.get()))
            return false;
        h.reset();
        const auto target = install.target.data(), old = install.old.data();
        // Flush and close .new before moving the running image to .old. Each rename
        // is atomic on this volume, but the pair can fail between moves.
        const bool hadTarget = moveAside(target, old, cancel);
        if (!hadTarget && !(allowFirstInstall && GetLastError() == ERROR_FILE_NOT_FOUND)) return false;
        if (!MoveFileExW(path, target, 0)) {
            if (hadTarget) moveAside(old, target, nullptr); // Roll back even during shutdown.
            return false;
        }
        path = nullptr;
        return true;
    }
};

} // namespace

Text updateExePath() {
    wchar_t path[32768];
    DWORD n = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    Text error;
    return n && n < std::size(path) ? narrowPath({path, n}, error) : Text();
}

bool stripPortable(int& argc, wchar_t** argv) {
    int kept = 1;
    for (int i = 1; i < argc; ++i)
        if (std::wstring_view(argv[i]) != L"--portable") argv[kept++] = argv[i];
    bool portable = kept < argc;
    argc = kept;
    argv[argc] = nullptr;
    return portable;
}

bool inBuildTree(const Text& exe) {
    Text error;
    auto parent = parentPath(parentPath(absolutePath(exe, error)));
    for (int i = 0; i < 2 && !parent.empty(); ++i) {
        if (exists(parent + "/build/build-cpp.ps1", error)) return true;
        parent = parentPath(parent);
    }
    return false;
}

Text studioCommand(const Text& exe, const Vector<Text>& arguments) {
    Text command = "\"" + exe + '"';
    for (auto& arg : arguments) {
        command += " \"";
        size_t slashes = 0;
        for (char c : arg) {
            if (c == '\\') {
                ++slashes;
            } else {
                // A quote preceded by n literal backslashes needs 2n+1 escapes.
                if (c == '"') command += Text(slashes + 1, '\\');
                slashes = 0;
            }
            command += c;
        }
        command += Text(slashes, '\\');
        command += '"';
    }
    return command;
}

bool launchStudio(const Text& exe, const Vector<Text>& arguments) {
    Text error;
    auto executable = widePath(exe, error);
    auto command = widePath(studioCommand(exe, arguments), error);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!error.empty() || !CreateProcessW(executable.data(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                          nullptr, &startup, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

Text installStudio(const Text& sourceExe, const Text& localAppData) {
    if (sourceExe.empty() || localAppData.empty()) return {};
    Text error;
    auto dir = joinPath(localAppData, "Programs/ParamEx", error);
    auto target = dir + "/ParamEx.exe";
    std::replace(target.begin(), target.end(), '/', '\\');
    if (samePath(sourceExe, target, error)) return target;
    if (!makeDirectories(dir, error)) return {};
    InstallLock lock(target);
    if (!lock.h) return {};
    auto bytes = readBytes(sourceExe, error);
    if (!error.empty() || bytes.empty()) return {};
    Stage stage(lock.staged.data());
    if (!stage.h || !stage.replace(lock, bytes, nullptr, true)) return {};
    return target;
}

bool handoffStudio(const Text& exe, const Vector<Text>& arguments) {
    if (exe.empty() || inBuildTree(exe)) return false;
    auto target = installStudio(exe, environmentPath(L"LOCALAPPDATA"));
    if (target.empty()) return false;
    auto roaming = environmentPath(L"APPDATA");
    if (!roaming.empty()) saveStudioShortcut(target, roaming + "\\Microsoft\\Windows\\Start Menu\\Programs");
    HKEY classes;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr,
                        &classes, nullptr) == ERROR_SUCCESS) {
        bool changed = registerSessionType(classes, target);
        RegCloseKey(classes);
        if (changed) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    Text error;
    return !samePath(exe, target, error) && launchStudio(target, arguments);
}

// A running process can keep .old mapped until exit. Retry cleanup on startup
// only with a live target, since .old could be the sole copy after interruption.
void cleanupUpdate(const Text& target) {
    InstallLock lock(target);
    if (!lock.h || GetFileAttributesW(lock.target.data()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileW(lock.old.data());
    DeleteFileW(lock.staged.data());
}

UpdateResult checkUpdate(const Text& target, HANDLE cancel, Text& version, Str current, UpdateFetch fetch) {
    using enum UpdateResult;
    using enum UpdateFetchResult;
    version.clear();
    if (!fetch) fetch = httpsGet;
    auto get = [&](Str url, size_t cap, Text& out) {
        if (cancelled(cancel)) return Invalid;
        out.clear();
        auto result = fetch(url, cap, cancel, out);
        return out.size() > cap || cancelled(cancel) ? Invalid : result;
    };
    Text bytes, error;
    auto web = get(webLatest, metadataCap, bytes);
    if (web == Invalid || (web == Unavailable && get(apiLatest, metadataCap, bytes) != Ok)) return Failed;
    auto release = parseJson(bytes, error);
    bool stable;
    if (!error.empty() || !releaseFlags(release, web != Ok, stable)) return Failed;
    if (!stable) return Current;
    auto tag = field(release, "tag_name"), remote = tag;
    if (remote.starts_with('v') || remote.starts_with('V')) remote.remove_prefix(1);
    if (!validSemVer(remote)) return Failed;
    if (compareSemVer(remote, current) <= 0) return Current;

    const auto prefix = Text(downloads).append(tag) + "/";
    const auto primary = Text("ParamEx-").append(tag) + "-windows-x64.exe";
    Str name = primary, expected;
    const Json* assets = nullptr;
    const Json* asset = nullptr;
    if (web != Ok) {
        assets = release.find("assets");
        if (!(asset = selectApiAsset(assets, prefix, name))) return Failed;
    }
    InstallLock lock(target);
    if (!lock.h) return NotWritable;
    Stage stage(lock.staged.data());
    if (!stage.h) return NotWritable;
    const auto manifestUrl = Text(prefix).append(sumsName);
    Text manifest;
    Json legacy;
    if (web == Ok) {
        auto sums = get(manifestUrl, checksumCap, manifest);
        if (sums == Ok) {
            Str generic;
            if (!checksum(manifest, primary, expected) || !checksum(manifest, fallback, generic)) return Failed;
            if (expected.empty()) {
                name = fallback;
                expected = generic;
            }
        } else if (sums == Unavailable) {
            // The web feed and REST may disagree during publication of a release.
            if (get(apiLatest, metadataCap, bytes) != Ok) return Failed;
            legacy = parseJson(bytes, error);
            if (!error.empty() || !releaseFlags(legacy, true, stable) || !stable ||
                field(legacy, "tag_name") != tag)
                return Failed;
            assets = legacy.find("assets");
            if (!(asset = selectApiAsset(assets, prefix, name))) return Failed;
        } else
            return Failed; // Never downgrade a broken HTTP 200 manifest to REST.
    }

    if (asset) {
        if (asset->find("digest")) {
            expected = field(*asset, "digest");
            if (!expected.starts_with("sha256:")) return Failed;
            expected.remove_prefix(7);
        } else {
            const Json* sums = nullptr;
            if (!findAsset(*assets, sumsName, prefix, sums) || !sums ||
                get(manifestUrl, checksumCap, manifest) != Ok || !checksum(manifest, name, expected))
                return Failed;
        }
    }
    if (!validDigest(expected)) return Failed;
    if (get(Text(prefix).append(name), binaryCap, bytes) != Ok || bytes.size() < 65536 || !bytes.starts_with("MZ"))
        return Failed;
    // The MZ prefix catches error pages. Only a SHA-256 match against the selected
    // release asset binds the downloaded bytes to the expected version.
    auto actual = sha256(bytes, error);
    if (!error.empty() || !asciiEqual(actual, expected) || !stage.replace(lock, bytes, cancel)) return Failed;
    version = remote;
    return Installed;
}
} // namespace px
