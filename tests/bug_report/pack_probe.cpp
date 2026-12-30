// pack_probe FOLDER ZIP HOME MOST: cyc_bug_pack for test_bug_pack.py.
#include "cyc_bug_upload.h"
#include <cstdio>
#include <cstdlib>
int main(int argc, char **argv) {
    char err[300] = "";
    if (argc != 5) return 2;
    if (cyc_bug_pack(argv[1], argv[2], argv[3], std::strtoull(argv[4], nullptr, 10), err, sizeof(err))) return 0;
    std::printf("%s\n", err);
    return 1;
}
