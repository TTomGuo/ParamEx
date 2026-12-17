#pragma once
#include "core/types.h"
#include "win32.h"
#include <filesystem>
#include <set>
#include <string_view>
namespace px {
Text environmentPath(const wchar_t* name);
bool loadDarkTheme(const Text& file);
void saveTheme(const Text& file, bool dark);
Vector<Text> loadRecentSessions(const Text& file);
void recordRecentSession(const Text& file, Vector<Text>& sessions, const Text& path);
void removeRecentSession(const Text& file, Vector<Text>& sessions, const Text& path);
// Fallible operations preserve the first error. An empty result can be valid.
Text absolutePath(const Text& path, Text& error);
Text joinPath(const Text& base, const Text& path, Text& error);
Text parentPath(const Text& path);
Text fileName(const Text& path);
Text relativePath(const Text& path, const Text& base, Text& error, bool preserveCase = false);
bool samePath(const Text& a, const Text& b, Text& error);
class PathSet {
    struct Less {
        bool operator()(const std::filesystem::path&, const std::filesystem::path&) const;
    };
    std::set<std::filesystem::path, Less> paths;

public:
    bool insert(const Text& path, Text& error);
};
std::filesystem::file_status fileStatus(const Text& path, Text& error);
inline bool exists(const Text& path, Text& error) {
    return std::filesystem::exists(fileStatus(path, error));
}
Vector<Text> listFiles(const Text& directory, Text& error, bool recursive = false, const Text& exclude = {});
bool makeDirectory(const Text& path, Text& error);
bool makeDirectories(const Text& path, Text& error);
bool flushFile(const Text& path, Text& error);
bool renameFile(const Text& from, const Text& to, Text& error);
Text createStagingDirectory(const Text& out, Text& error);
bool discardStaging(const Text& directory, Text& error);
// Hold the delete-on-close lock through the last promotion or rollback.
class PublicationLock {
public:
    PublicationLock(const Text& directory, Text& error);

private:
    UniqueHandle handle;
};
Text sha256(std::string_view bytes, Text& error);
// Enforce the caller's byte budget before allocating the input buffer.
Text readBytes(const Text& path, Text& error, size_t limit = Text::npos);
bool writeBytes(const Text& path, std::string_view bytes, Text& error);
} // namespace px
