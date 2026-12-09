// Small Win32 helpers shared by the platform layer (UTF-8 <-> UTF-16, error text, long paths).
#pragma once

#include <windows.h>

#include <filesystem>
#include <string>
#include <string_view>

namespace ulana::win32 {

std::wstring widen(std::string_view utf8);
std::string narrow(std::wstring_view wide);
// "\\?\"-prefixed absolute wide path for file APIs (long paths).
std::wstring long_path(const std::filesystem::path& p);
std::string last_error_text(DWORD code = GetLastError());

}  // namespace ulana::win32
