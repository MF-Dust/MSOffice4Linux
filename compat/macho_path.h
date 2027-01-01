#pragma once
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/ErrorOr.h>
#include <llvm/Support/FileSystem/UniqueID.h>
#include <optional>
#include <string>

namespace guest_macho {

struct LibraryFile {
    std::string path;
    llvm::sys::fs::UniqueID id;
    std::string search_dir;

    bool matches_id(llvm::StringRef requested, llvm::StringRef actual) const;
};

// The executable and loader directories are physical paths. The trusted
// directory tree must stay unchanged throughout discovery and loading.
class LibraryPaths {
    std::string executable_dir, frameworks_dir;

public:
    explicit LibraryPaths(llvm::StringRef executable);
    std::optional<std::string> directory(llvm::StringRef spec, llvm::StringRef loader) const;
    llvm::ErrorOr<LibraryFile> resolve(llvm::StringRef install_name, llvm::StringRef loader,
                                       llvm::ArrayRef<std::string> rpaths) const;
};

} // namespace guest_macho
