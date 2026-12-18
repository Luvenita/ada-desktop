#pragma once
#include <string>

namespace ada {
// printf-style logging to OutputDebugString and %LOCALAPPDATA%\Ada\ada.log
void logf(const wchar_t* fmt, ...);
std::wstring app_data_dir();   // %APPDATA%\Ada        (created on demand)
std::wstring local_data_dir(); // %LOCALAPPDATA%\Ada   (created on demand)
std::wstring exe_dir();
} // namespace ada

#define ADA_LOG(...) ::ada::logf(__VA_ARGS__)
