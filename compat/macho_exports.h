#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <llvm/Support/Error.h>

namespace llvm::object {
class MachOObjectFile;
} // namespace llvm::object

namespace guest_macho {
struct Export {
    uint64_t offset; // From the image base; zero is a valid definition.
    bool weak;
};
struct Reexport {
    uint64_t ordinal;
    std::string import_name; // Empty means the same name in the target library.
    bool weak;
};
struct Exports {
    std::map<std::string, Export> definitions;
    std::map<std::string, Reexport> reexports;
};

llvm::Expected<Exports> read_exports(const llvm::object::MachOObjectFile &obj, size_t library_count);
} // namespace guest_macho
