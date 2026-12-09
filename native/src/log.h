#pragma once
#include <windows.h>
#include <string>

namespace ms {

// Opens <asi name>.log next to the .asi (the previous one is kept as <asi name>.prev.log).
void LogOpen(HMODULE self);
// One line, prefixed with the UTC time as T8Mods.log does (2026-12-09T09:22:16.946Z).
void Log(const char* fmt, ...);

const std::wstring& ModDir();   // folder of the .asi, with its trailing backslash
const std::wstring& ModStem();  // file name of the .asi without its extension

}  // namespace ms
