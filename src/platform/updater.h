#pragma once
#include "core/version.h"
#include "core/types.h"
#include <windows.h>

namespace px {
enum class UpdateResult { Current, Installed, Failed, NotWritable };
// Distinguish an unavailable response from an HTTP 200 body that did not pass
// transport checks (e.g. truncated or over the limit). Only Ok supplies a full body.
enum class UpdateFetchResult { Unavailable, Invalid, Ok };
// The optional manual-reset event must stay valid for all of checkUpdate and interrupts pending I/O.
using UpdateFetch = UpdateFetchResult (*)(std::string_view url, size_t cap, HANDLE cancel, Text& bytes);
UpdateResult checkUpdate(const Text& target, HANDLE cancel, Text& version, std::string_view current = appVersion,
                         UpdateFetch fetch = nullptr);
// Called from the Studio's initialized COM apartment.
void saveStudioShortcut(const Text& exe, const Text& menuDirectory);
// True when the default open command was successfully changed.
bool registerSessionType(HKEY classes, const Text& exe);

Text updateExePath();
void cleanupUpdate(const Text& target);
bool stripPortable(int& argc, wchar_t** argv);
bool inBuildTree(const Text& exe);
Text studioCommand(const Text& exe, const Vector<Text>& arguments);
bool launchStudio(const Text& exe, const Vector<Text>& arguments);
Text installStudio(const Text& sourceExe, const Text& localAppData);
// True when the canonical Studio has taken over the launch.
bool handoffStudio(const Text& exe, const Vector<Text>& arguments);
} // namespace px
