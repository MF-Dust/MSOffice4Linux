#include "macho_path.h"
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <tuple>

namespace guest_macho {
using namespace llvm;
namespace fs = sys::fs;
namespace path = sys::path;

LibraryPaths::LibraryPaths(StringRef executable)
    : executable_dir(path::parent_path(executable).str()) {
    StringRef contents = path::parent_path(executable_dir);
    StringRef bundle = path::filename(path::parent_path(contents));
    if (path::filename(executable_dir) == "MacOS" && path::filename(contents) == "Contents" &&
        bundle.ends_with(".app") && bundle.size() > 4)
        frameworks_dir = (contents + "/Frameworks").str();
}

static bool version_directory(StringRef dir) {
    StringRef versions = path::parent_path(dir);
    return path::filename(versions) == "Versions" &&
           path::filename(path::parent_path(versions)).ends_with(".framework");
}

std::optional<std::string> LibraryPaths::directory(StringRef spec, StringRef loader) const {
    if (spec.consume_front("@executable_path"))
        loader = executable_dir;
    else if (!spec.consume_front("@loader_path"))
        return std::nullopt;
    if (spec.empty())
        return loader.str();
    if (frameworks_dir.empty())
        return std::nullopt;
    if (loader == executable_dir)
        return spec == "/../Frameworks" ? std::optional(frameworks_dir) : std::nullopt;

    // Recognize literal routes from known physical directories, not arbitrary '..'.
    StringRef parent = path::parent_path(loader);
    if (version_directory(loader)) {
        if (spec == "/../../.." || spec == "/../../../" || spec == "/../../../../Frameworks")
            return path::parent_path(path::parent_path(parent)).str();
        if (spec == "/Libraries" || spec == "/Resources" || spec == "/Frameworks")
            return (loader + spec).str();
    }
    if (spec == "/../Frameworks" && path::filename(loader) == "Frameworks")
        return loader.str();
    if (spec == "/../.." && path::filename(loader) == "Resources" && version_directory(parent))
        return path::parent_path(parent).str();
    return std::nullopt;
}

namespace {
struct Request {
    StringRef spec, framework, version, leaf;
};

bool component(StringRef part) {
    return !part.empty() && part != "." && part != ".." && !part.contains('/');
}

bool dylib(StringRef name) {
    return name.consume_back(".dylib") && component(name);
}

std::optional<Request> parse(StringRef name) {
    if (name.contains('\0') || name.contains("//"))
        return std::nullopt;
    size_t marker = name.find(".framework/");
    if (marker == StringRef::npos) {
        auto [spec, leaf] = name.rsplit('/');
        if (dylib(leaf))
            return Request{spec, {}, {}, leaf};
        return std::nullopt;
    }
    auto [spec, stem] = name.take_front(marker).rsplit('/');
    if (spec.empty() || !component(stem))
        return std::nullopt;
    auto [framework, leaf] = name.drop_front(spec.size() + 1).split('/');
    StringRef version;
    if (leaf.consume_front("Versions/")) {
        std::tie(version, leaf) = leaf.split('/');
        if (!component(version))
            return std::nullopt;
    }
    auto [folder, file] = leaf.split('/');
    if (leaf != stem && !((folder == "Resources" || folder == "Libraries") && dylib(file)))
        return std::nullopt;
    return Request{spec, framework, version, leaf};
}

std::error_code check_dir(const Twine &dir) {
    fs::file_status st;
    if (auto ec = fs::status(dir, st, false))
        return ec;
    if (!fs::is_directory(st))
        return std::make_error_code(std::errc::not_a_directory);
    return {};
}

// A missing dependency permits fallback; a present but broken alias does not.
std::error_code path_error(std::error_code ec, bool alias) {
    if (alias && ec == std::errc::no_such_file_or_directory)
        return std::make_error_code(std::errc::invalid_argument);
    return ec;
}

ErrorOr<LibraryFile> lookup(StringRef dir, Request req) {
    if (auto ec = check_dir(dir))
        return ec;
    SmallString<256> candidate(dir);
    bool leaf_alias = !req.framework.empty() && req.version.empty();
    if (!req.framework.empty()) {
        path::append(candidate, req.framework);
        if (auto ec = check_dir(candidate))
            return ec;

        // Follow at most two standard relative aliases, never a general symlink chain.
        auto [first, file] = req.leaf.split('/');
        SmallString<128> target, current;
        if (leaf_alias) {
            if (auto ec = fs::readlink(candidate + "/" + first, target))
                return ec;
            StringRef link = target;
            if (!link.consume_front("Versions/"))
                return std::errc::invalid_argument;
            auto [version, destination] = link.split('/');
            if (!component(version) || destination != first)
                return std::errc::invalid_argument;
            req.version = version;
        }
        path::append(candidate, "Versions");
        if (auto ec = check_dir(candidate))
            return path_error(ec, leaf_alias);
        bool current_alias = req.version == "Current";
        if (current_alias) {
            if (auto ec = fs::readlink(candidate + "/Current", current))
                return path_error(ec, leaf_alias);
            if (!component(current) || current == "Current")
                return std::errc::invalid_argument;
            req.version = current;
        }
        path::append(candidate, req.version);
        if (auto ec = check_dir(candidate))
            return path_error(ec, leaf_alias || current_alias);
        if (!file.empty()) {
            path::append(candidate, first);
            if (auto ec = check_dir(candidate))
                return path_error(ec, leaf_alias);
            leaf_alias = false;
            req.leaf = file;
        }
    }
    path::append(candidate, req.leaf);
    fs::file_status st;
    if (auto ec = fs::status(candidate, st, false))
        return path_error(ec, leaf_alias);
    if (!fs::is_regular_file(st))
        return std::errc::not_supported;
    return LibraryFile{candidate.str().str(), st.getUniqueID(), dir.str()};
}
} // namespace

bool LibraryFile::matches_id(StringRef requested, StringRef actual) const {
    if (requested == actual)
        return true;
    auto from = parse(requested), to = parse(actual);
    if (!from || !to || from->framework.empty() || from->spec != to->spec ||
        from->framework != to->framework || from->leaf != to->leaf)
        return false;
    // Only a version alias within the same selected framework may spell the ID differently.
    auto other = lookup(search_dir, *to);
    return other && other->path == path;
}

ErrorOr<LibraryFile> LibraryPaths::resolve(StringRef name, StringRef loader,
                                           ArrayRef<std::string> rpaths) const {
    auto req = parse(name);
    if (!req)
        return std::errc::invalid_argument;
    auto allowed = [&](StringRef dir) {
        return req->framework.empty() || (dir != executable_dir && path::filename(dir) == "Frameworks");
    };
    if (req->spec != "@rpath") {
        auto dir = directory(req->spec, loader);
        if (!dir || !allowed(*dir))
            return std::errc::invalid_argument;
        return lookup(*dir, *req);
    }
    for (const auto &dir : rpaths) {
        if (!allowed(dir))
            continue;
        auto file = lookup(dir, *req);
        if (file.getError() != std::errc::no_such_file_or_directory)
            return file;
    }
    return std::errc::no_such_file_or_directory;
}

} // namespace guest_macho
