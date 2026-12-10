// Writes MishimaSparks.ini with the defaults, as the mod does at its first start (for the release zip).
//   default_ini.exe <path of the ini to write>
#include <windows.h>

#include <cstdio>
#include <string>

#include "../src/settings.h"

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: default_ini <path of MishimaSparks.ini to write>\n");
        return 2;
    }
    DeleteFileW(argv[1]);
    std::string report;
    ms::settings::Load(argv[1], report);
    printf("%s\n", report.c_str());
    return GetFileAttributesW(argv[1]) == INVALID_FILE_ATTRIBUTES ? 1 : 0;
}
