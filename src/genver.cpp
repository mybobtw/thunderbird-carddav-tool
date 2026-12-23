// Build helper: writes build\version.h from the local time (YYYYMMDD_HHMMSS).
#include <windows.h>
#include <cstdio>

int main() {
    SYSTEMTIME t; GetLocalTime(&t);
    char v[32];
    snprintf(v, sizeof(v), "%04d%02d%02d_%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    FILE* f = nullptr;
    if (fopen_s(&f, "build\\version.h", "w") != 0) return 1;
    fprintf(f, "#define APP_VERSION \"%s\"\n", v);
    fprintf(f, "#define APP_VERSION_W L\"%s\"\n", v);
    fprintf(f, "#define APP_VERSION_NUM %d,%d,%d,%d\n", t.wYear, t.wMonth * 100 + t.wDay, t.wHour * 100 + t.wMinute, t.wSecond);
    fprintf(f, "#define APP_FILEVERSION \"%d.%d.%d.%d\"\n", t.wYear, t.wMonth * 100 + t.wDay, t.wHour * 100 + t.wMinute, t.wSecond);
    return fclose(f) ? 1 : 0;
}
