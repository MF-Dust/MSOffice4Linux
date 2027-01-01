// Host-side non-execution check: map/bind/validate a fixture without PROT_EXEC
// and verify /proc/self/maps has no executable mapping for any guest segment,
// and guest constructors/terminators never ran. Links loader objects directly.
#include "loader.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {
struct MapsRow {
    uintptr_t lo = 0, hi = 0;
    std::string perms;
    std::string text;
};

bool read_maps(std::vector<MapsRow> &out) {
    std::ifstream in("/proc/self/maps");
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line)) {
        unsigned long long lo = 0, hi = 0;
        char perms[8] = {0};
        if (std::sscanf(line.c_str(), "%llx-%llx %7s", &lo, &hi, perms) == 3) {
            out.push_back(MapsRow{static_cast<uintptr_t>(lo), static_cast<uintptr_t>(hi),
                                 std::string(perms), line});
        }
    }
    return true;
}

int check_lifetime(const std::string &exe, int round) {
    uintptr_t mapped_lo = 0, mapped_hi = 0;
    {
        guest_macho::LoadedProgram prog(exe);
        prog.discover();
        prog.map_rebase_bind(false);
        prog.validate_tables_and_tls(false);
        // Repeat calls must remain non-executing and not trigger guest code.
        prog.map_rebase_bind(false);
        prog.validate_tables_and_tls(false);
        if (!prog.loaded_non_exec()) {
            std::cerr << "loaded_non_exec() false in round " << round << "\n";
            return 10;
        }

        std::vector<MapsRow> rows;
        if (!read_maps(rows)) {
            std::cerr << "cannot read /proc/self/maps\n";
            return 11;
        }

        size_t checked_lines = 0, checked_images = 0;
        bool found_marker = false;
        for (guest_macho::Image *img : prog.init_order()) {
            if (!img || !img->memory) {
                std::cerr << "image missing memory mapping\n";
                return 12;
            }
            uintptr_t lo = reinterpret_cast<uintptr_t>(img->memory);
            uintptr_t hi = lo + img->mapping_size();
            size_t overlaps = 0;
            for (const auto &r : rows) {
                if (r.lo < hi && r.hi > lo) {
                    ++overlaps;
                    ++checked_lines;
                    if (r.perms.find('x') != std::string::npos ||
                        r.perms.find('X') != std::string::npos) {
                        std::cerr << "EXECUTABLE GUEST MAPPING BUG: " << r.text << "\n";
                        return 13;
                    }
                }
            }
            if (overlaps == 0) {
                std::cerr << "no /proc/self/maps rows overlap image " << img->rel_path << "\n";
                return 14;
            }
            ++checked_images;
            if (img->rel_path == "guest") {
                auto it = img->exports.definitions.find("_noexec_side_effect");
                if (it == img->exports.definitions.end()) {
                    std::cerr << "_noexec_side_effect export missing\n";
                    return 15;
                }
                int32_t value = -1;
                std::memcpy(&value, img->memory + it->second.offset, sizeof(value));
                if (value != 0) {
                    std::cerr << "guest ctor/terminator side effect observed: "
                              << value << " (expected initial 0)\n";
                    return 16;
                }
                found_marker = true;
            }
        }
        if (!found_marker) {
            std::cerr << "root image marker not verified\n";
            return 17;
        }

        // Snapshot ranges to verify teardown unmaps them after prog goes out of scope.
        const guest_macho::Image *root_img = prog.root();
        mapped_lo = reinterpret_cast<uintptr_t>(root_img->memory);
        mapped_hi = mapped_lo + root_img->mapping_size();
        std::cout << "round " << round << " non-exec images=" << checked_images
                  << " maps_lines=" << checked_lines
                  << " all_without_x=true marker_initial=0" << std::endl;
    }

    std::vector<MapsRow> after;
    if (!read_maps(after)) {
        std::cerr << "cannot re-read /proc/self/maps\n";
        return 18;
    }
    for (const auto &r : after) {
        if (r.lo < mapped_hi && r.hi > mapped_lo) {
            std::cerr << "residual mapping after LoadedProgram teardown: " << r.text << "\n";
            return 19;
        }
    }
    return 0;
}
} // namespace

int main(int argc, char **argv) {
    if (argc != 2) {
        std::cerr << "usage: noexec_check GUEST_EXECUTABLE\n";
        return 2;
    }
    for (int round = 1; round <= 2; ++round) {
        int rc = check_lifetime(argv[1], round);
        if (rc != 0)
            return rc;
    }
    std::cout << "PASS preflight_no_exec_mappings" << std::endl;
    return 0;
}
