#pragma once
#include "core/types.h"
#include <guiddef.h>

struct HWND__;
namespace px {
enum class Picker { files, folder, session, xlsx };
struct PickerSettings {
    GUID client;
    const wchar_t* title;
};
// Process-lifetime IDs and titles. Changing an ID resets Explorer history for that workflow.
const PickerSettings& pickerSettings(Picker kind);
// Call on the owner's OLE STA. Show borrows the HWND and pumps messages while the owner is disabled.
// Cancellation returns no paths and leaves error empty.
Vector<Text> pickPaths(HWND__* owner, Picker kind, Text& error);
// Successful conversions include the terminating NUL for Win32 calls.
Vector<wchar_t> widePath(std::string_view text, Text& error);
Vector<wchar_t> wideText(std::string_view text, Text& error);
Text narrowPath(std::wstring_view text, Text& error);
} // namespace px
