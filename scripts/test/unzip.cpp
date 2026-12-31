// scripts/test/unzip.py: unzip.exe <zip> <folder>. Prints why not, or "ok <bytes>".
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include "../../launcher/unzip.h"
#include <stdio.h>
int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return 2;
    std::atomic<bool> cancel{argc > 3}; std::atomic<uint64_t> done{0};
    const auto why = unzip::extract(argv[1], argv[2], cancel, done);
    if (why.empty()) { printf("ok %llu\n", static_cast<unsigned long long>(done.load())); return 0; }
    printf("%ls\n", why.c_str()); return 1;
}
