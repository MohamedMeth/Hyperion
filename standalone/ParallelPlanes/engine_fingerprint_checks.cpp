#include "engine_fingerprint.hpp"

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    return hyperion::gta::verified_disk_fingerprint(argv[1]) &&
        !hyperion::gta::verified_disk_fingerprint(argv[2]) ? 0 : 1;
}
