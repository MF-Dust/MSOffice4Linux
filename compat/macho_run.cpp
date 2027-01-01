// Run trusted x86_64 Darwin C executables on Linux. This is a process entry
// point, not a sandbox. Loading must finish before any guest code runs.
#include "bindings.h"
#include "lifecycle.h"
#include "libsystem_extra.h"
#include "loader.h"
#include "preflight.h"
#include "tls.h"
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/raw_ostream.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <unistd.h>

#if !defined(__linux__) || !defined(__x86_64__)
#error "macho-run requires x86_64 Linux"
#endif

namespace {
std::string real_path_of(const char *arg) {
    llvm::SmallString<256> real;
    if (auto ec = llvm::sys::fs::real_path(arg, real))
        throw guest_macho::LoadFailure(guest_macho::LoadStage::ParseId, "path_not_found",
                                       (llvm::Twine(arg) + ": " + ec.message()).str());
    return std::string(real.str());
}
} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--exports")) {
        list_exports();
        return 0;
    }
    if (argc >= 2 && !std::strcmp(argv[1], "--preflight")) {
        std::string json_file;
        int argi = 2;
        if (argi + 1 < argc && !std::strcmp(argv[argi], "--json")) {
            json_file = argv[argi + 1];
            argi += 2;
        }
        if (argi >= argc) {
            llvm::errs() << "usage: macho-run --preflight [--json FILE] TRUSTED_MACH_O [args...]\n";
            return 2;
        }
        bool ok = false;
        std::string json;
        try {
            std::string exe = real_path_of(argv[argi]);
            json = guest_macho::run_preflight_json(exe, ok);
        } catch (const guest_macho::LoadFailure &e) {
            llvm::errs() << "macho-run: " << e.message << "\n";
            return 126;
        }
        if (!json_file.empty()) {
            std::ofstream out(json_file, std::ios::binary | std::ios::trunc);
            if (!out) {
                llvm::errs() << "macho-run: cannot write preflight JSON: " << json_file << "\n";
                return 126;
            }
            out << json;
        } else {
            llvm::outs() << json;
        }
        return ok ? 0 : 126;
    }
    if (argc < 2 || !std::strcmp(argv[1], "--help")) {
        llvm::errs() << "usage: macho-run --exports | --preflight [--json FILE] TRUSTED_MACH_O [args...] | TRUSTED_MACH_O [args...]\n";
        return argc < 2 ? 2 : 0;
    }

    try {
        std::string exe = real_path_of(argv[1]);
        guest_macho::LoadedProgram prog(exe);
        prog.discover();
        prog.map_rebase_bind(true);
        guest_lifecycle::reset();
        guest_tls::reset();
        prog.validate_tables_and_tls(true);

        int gargc = argc - 1;
        char **gargv = argv + 1;
        guest_libextra::set_main_program_info(gargc, gargv, prog.root()->memory);
        char **envp = environ;
        char *apple[] = {gargv[0], nullptr};
        prog.run_initializers(gargc, gargv, envp, apple);
        int ret = prog.call_main(gargc, gargv, envp, apple);
        ret = guest_lifecycle::finish_normal_exit(ret);
        std::fflush(nullptr);
        return ret;
    } catch (const guest_macho::LoadFailure &e) {
        llvm::errs() << "macho-run: " << e.message << "\n";
        return 126;
    } catch (const std::exception &e) {
        llvm::errs() << "macho-run: internal error: " << e.what() << "\n";
        return 126;
    }
}
