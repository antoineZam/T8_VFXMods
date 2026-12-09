#include "log.h"

#include <share.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace ms {

static std::mutex g_mu;
static FILE* g_file = nullptr;
static std::wstring g_dir, g_stem;

const std::wstring& ModDir() { return g_dir; }
const std::wstring& ModStem() { return g_stem; }

void LogOpen(HMODULE self) {
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring p(path);
    size_t slash = p.find_last_of(L"\\/");
    g_dir = p.substr(0, slash + 1);
    g_stem = p.substr(slash + 1);
    size_t dot = g_stem.find_last_of(L'.');
    if (dot != std::wstring::npos) g_stem.resize(dot);
    std::wstring log = g_dir + g_stem + L".log";
    std::wstring prev = g_dir + g_stem + L".prev.log";
    MoveFileExW(log.c_str(), prev.c_str(), MOVEFILE_REPLACE_EXISTING);
    g_file = _wfsopen(log.c_str(), L"w", _SH_DENYWR);  // other programs can read it while the game runs
}

void Log(const char* fmt, ...) {
    SYSTEMTIME t;
    GetSystemTime(&t);
    char line[4096];
    int n = snprintf(line, sizeof line, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ ", t.wYear, t.wMonth, t.wDay, t.wHour,
                     t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - n, fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_file) return;
    fputs(line, g_file);
    fputc('\n', g_file);
    fflush(g_file);
}

}  // namespace ms
