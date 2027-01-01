// Run trusted x86_64 Darwin C executables on Linux. This is a process entry
// point, not a sandbox. Loading must finish before any guest code runs.
#include "bindings.h"
#include "macho_exports.h"
#include "macho_path.h"
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Object/MachO.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MathExtras.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>

#if !defined(__linux__) || !defined(__x86_64__)
#error "macho-run requires x86_64 Linux"
#endif

namespace {
using namespace llvm;
using namespace llvm::MachO;
using object::MachOObjectFile;
using Initializer = void (*)(int, char **, char **, char **);
using WeakDefinitions = std::map<StringRef, uintptr_t>;

[[noreturn]] void fail(const Twine &message) {
    errs() << "macho-run: " << message << "\n";
    std::exit(126);
}

void protect(void *start, size_t size, int permissions) {
    if (mprotect(start, size, permissions))
        fail(Twine("mprotect: ") + std::strerror(errno));
}

constexpr uint64_t mapping_limit = 1ULL << 30;
constexpr size_t dylib_limit = 128;

object::OwningBinary<object::ObjectFile> open_object(StringRef path) {
    auto file = object::ObjectFile::createObjectFile(path);
    if (!file)
        fail(Twine(path) + ": " + toString(file.takeError()));
    if (!isa<MachOObjectFile>(file->getBinary()))
        fail("expected a thin x86_64 Mach-O");
    return std::move(*file);
}

StringRef command_string(const MachOObjectFile::LoadCommandInfo &lc, unsigned offset,
                         unsigned minimum, StringRef field_name) {
    if (offset < minimum || offset >= lc.C.cmdsize)
        fail(Twine("invalid ") + field_name + " offset");
    StringRef field(lc.Ptr + offset, lc.C.cmdsize - offset);
    auto [value, padding] = field.split('\0');
    if (value.empty() || value.size() == field.size() ||
        padding.find_first_not_of('\0') != StringRef::npos)
        fail(Twine("invalid ") + field_name);
    return value;
}

struct Image {
    struct Dependency {
        StringRef name;
        bool weak, builtin, reexport;
        Image *image = nullptr;
    };

    struct InitializerTable {
        uint64_t offset, size, stride;
    };

    // The object and its backing buffer own all load-command StringRefs.
    object::OwningBinary<object::ObjectFile> file;
    MachOObjectFile &obj;
    std::vector<segment_command_64> segments;
    std::vector<InitializerTable> initializer_tables;
    std::vector<Dependency> libraries;
    std::vector<StringRef> rpaths;
    StringRef install_name;
    guest_macho::Exports exports;
    uint64_t base = 0, end = 0, entry = 0;
    uint64_t text_offset = 0, text_size = 0;
    uint8_t *memory = nullptr;
    size_t index = 0, low = 0;
    bool on_stack = false;

    explicit Image(StringRef path, StringRef id = {})
        : file(open_object(path)), obj(*cast<MachOObjectFile>(file.getBinary())) {
        parse(id);
    }

    void parse(StringRef id) {
        if (!obj.is64Bit() || !obj.isLittleEndian() ||
            obj.getHeader64().cputype != CPU_TYPE_X86_64)
            fail("expected a thin x86_64 Mach-O");
        const auto &h = obj.getHeader64();
        bool two_level = (h.flags & MH_TWOLEVEL) && !(h.flags & MH_FORCE_FLAT);
        if (id.empty()) {
            if (h.filetype != MH_EXECUTE || !(h.flags & MH_PIE) || !two_level)
                fail("expected a two-level PIE executable");
        } else if (h.filetype != MH_DYLIB || !two_level) {
            fail(Twine("expected a two-level dylib: ") + id);
        }
        if (h.flags & MH_HAS_TLV_DESCRIPTORS)
            fail("thread-local variables are unsupported");

        bool dyld_info = false;
        for (const auto &lc : obj.load_commands()) {
            switch (lc.C.cmd) {
            case LC_SEGMENT_64:
                add_segment(lc);
                break;
            case LC_MAIN:
                if (!id.empty())
                    fail("unexpected LC_MAIN in dylib");
                entry = obj.getEntryPointCommand(lc).entryoff;
                break;
            case LC_RPATH: {
                auto offset = obj.getRpathCommand(lc).path;
                rpaths.push_back(command_string(lc, offset, sizeof(rpath_command), "rpath"));
                break;
            }
            case LC_ID_DYLIB:
            case LC_LOAD_DYLIB:
            case LC_LOAD_WEAK_DYLIB:
            case LC_REEXPORT_DYLIB: {
                auto offset = obj.getDylibIDLoadCommand(lc).dylib.name;
                auto name = command_string(lc, offset, sizeof(dylib_command), "dylib name");
                if (lc.C.cmd == LC_ID_DYLIB) {
                    if (!install_name.empty())
                        fail(Twine("invalid dylib ID: ") + name + ", expected " + id);
                    install_name = name;
                    break;
                }
                bool builtin = provides_library(name);
                bool weak = lc.C.cmd == LC_LOAD_WEAK_DYLIB;
                if (!builtin && !name.starts_with("@loader_path/") &&
                    !name.starts_with("@executable_path/") && !name.starts_with("@rpath/"))
                    fail(Twine("unsupported library: ") + name);
                libraries.push_back({name, weak, builtin, lc.C.cmd == LC_REEXPORT_DYLIB});
                break;
            }
            case LC_DYLD_INFO:
            case LC_DYLD_INFO_ONLY:
                dyld_info = true;
                break;
            case LC_DYLD_CHAINED_FIXUPS:
                fail("chained fixups are unsupported");
            case LC_BUILD_VERSION:
                if (obj.getBuildVersionLoadCommand(lc).platform != PLATFORM_MACOS)
                    fail("expected macOS platform");
                break;
            case LC_LOAD_DYLINKER:
                if (!id.empty())
                    fail("unexpected LC_LOAD_DYLINKER in dylib");
                break;
            case LC_VERSION_MIN_MACOSX:
            case LC_UUID:
            case LC_SOURCE_VERSION:
            case LC_SYMTAB:
            case LC_DYSYMTAB:
            case LC_FUNCTION_STARTS:
            case LC_DATA_IN_CODE:
            case LC_CODE_SIGNATURE:
                break;
            default:
                fail(Twine("unsupported load command: ") + Twine(lc.C.cmd));
            }
        }
        if (!id.empty()) {
            if (install_name.empty())
                fail(Twine("invalid dylib ID: expected ") + id);
            if (!dyld_info || !end)
                fail(Twine("missing dyld info or mapped segments: ") + id);
        } else {
            if (!dyld_info || !entry || !end)
                fail("missing dyld info, LC_MAIN or mapped segments");
            if (!in_text(entry))
                fail("LC_MAIN outside executable text");
        }
        // The executable can supply the winning definition just like a dylib.
        StringRef name = id.empty() ? obj.getFileName() : id;
        auto defs = guest_macho::read_exports(obj, libraries.size());
        if (!defs)
            fail(Twine(name) + ": " + toString(defs.takeError()));
        exports = std::move(*defs);
        for (const auto &[symbol, def] : exports.definitions)
            if (!mapped(def.offset))
                fail(Twine("export outside mapped segments: ") + name + " " + symbol);
    }

    bool in_text(uint64_t offset) const {
        return offset >= sizeof(mach_header_64) + uint64_t(obj.getHeader64().sizeofcmds) &&
               offset >= text_offset && offset - text_offset < text_size;
    }

    void add_segment(const MachOObjectFile::LoadCommandInfo &lc) {
        auto s = obj.getSegment64LoadCommand(lc);
        // Keep the page-zero ordinal for fixups, but never map the null page.
        if (!s.vmaddr && !s.initprot && !s.filesize && segments.empty()) {
            if (s.nsects)
                fail("unexpected sections in page zero");
            segments.push_back(s);
            return;
        }
        if (!end) {
            if (s.fileoff || !(s.initprot & PROT_READ) ||
                s.filesize < sizeof(mach_header_64) + uint64_t(obj.getHeader64().sizeofcmds))
                fail("missing mapped Mach header");
            base = s.vmaddr;
        }
        if (s.vmaddr < end || s.vmaddr % sysconf(_SC_PAGESIZE) || !s.vmsize ||
            s.vmsize > UINT64_MAX - s.vmaddr || s.filesize > s.vmsize ||
            s.fileoff > obj.getData().size() || s.filesize > obj.getData().size() - s.fileoff)
            fail("invalid segment layout");
        if (s.initprot & ~(PROT_READ | PROT_WRITE | PROT_EXEC) ||
            ((s.initprot & PROT_WRITE) && (s.initprot & PROT_EXEC)) ||
            (s.initprot == PROT_WRITE && (s.flags & SG_READ_ONLY)))
            fail("invalid segment permissions");
        end = s.vmaddr + s.vmsize;
        if (end - base > mapping_limit)
            fail("image exceeds the 1 GiB limit");
        for (unsigned i = 0; i < s.nsects; ++i) {
            auto section = obj.getSection64(lc, i);
            unsigned type = section.flags & SECTION_TYPE;
            // Both LC_MAIN and initializer targets must be in this image's file-backed code.
            if (type == S_REGULAR && s.vmaddr == base && !s.fileoff && (s.initprot & PROT_EXEC) &&
                !std::strncmp(section.sectname, "__text", sizeof(section.sectname)) &&
                section.addr - base == section.offset && section.offset <= s.filesize &&
                section.size <= s.filesize - section.offset) {
                text_offset = section.offset;
                text_size = section.size;
            }
            if (type == S_MOD_TERM_FUNC_POINTERS)
                fail("terminators are unsupported");
            if (type >= S_THREAD_LOCAL_REGULAR && type <= S_THREAD_LOCAL_INIT_FUNCTION_POINTERS)
                fail("thread-local storage is unsupported");
            if (type == S_MOD_INIT_FUNC_POINTERS || type == S_INIT_FUNC_OFFSETS) {
                uint64_t stride = type == S_INIT_FUNC_OFFSETS ? sizeof(uint32_t) : sizeof(uintptr_t);
                uint64_t delta = section.addr - s.vmaddr;
                if (!(s.initprot & PROT_READ) || delta > s.filesize || section.size > s.filesize - delta ||
                    section.offset != s.fileoff + delta || section.addr % stride || section.size % stride ||
                    section.offset < sizeof(mach_header_64) + uint64_t(obj.getHeader64().sizeofcmds))
                    fail(Twine("invalid initializer section: ") + obj.getFileName());
                initializer_tables.push_back({section.addr - base, section.size, stride});
            }
        }
        segments.push_back(s);
    }

    uint64_t mapping_size() const {
        return alignTo(end - base, sysconf(_SC_PAGESIZE));
    }

    bool mapped(uint64_t offset) const {
        if (offset >= end - base)
            return false;
        uint64_t addr = base + offset;
        for (const auto &s : segments) {
            if (s.initprot && addr >= s.vmaddr && addr - s.vmaddr < s.vmsize)
                return true;
        }
        return false;
    }

    uint8_t *slot(unsigned index, uint64_t offset) {
        if (index >= segments.size())
            fail("invalid fixup segment");
        const auto &s = segments[index];
        if (!(s.initprot & PROT_WRITE) || offset > s.vmsize || s.vmsize - offset < sizeof(uintptr_t))
            fail("fixup outside writable data");
        return memory + (s.vmaddr - base) + offset;
    }

    uintptr_t address_of(const guest_macho::Export &def) const {
        return reinterpret_cast<uintptr_t>(memory + def.offset);
    }

    struct WeakFixup {
        StringRef symbol;
        int64_t addend;
    };
    using WeakSlots = std::map<uint8_t *, WeakFixup>;

    static void write_bind(uint8_t *target, uintptr_t address, StringRef symbol, int64_t addend) {
        if (address && __builtin_add_overflow(address, addend, &address))
            fail(Twine("binding addend overflow: ") + symbol);
        std::memcpy(target, &address, sizeof(address));
    }

    static uintptr_t lookup(const Dependency &start, StringRef symbol, const WeakDefinitions &weak) {
        // Renaming can legitimately revisit an image under a different symbol.
        SmallVector<std::pair<const Dependency *, StringRef>, 4> work{{&start, symbol}};
        std::set<std::pair<size_t, StringRef>> seen;
        while (!work.empty()) {
            auto [library, name] = work.pop_back_val();
            if (library->builtin) {
                if (auto address = resolve(library->name, name))
                    return address;
                continue;
            }
            auto *image = library->image;
            if (!image)
                continue;
            const auto &table = image->exports;
            auto key = name.str();
            if (auto it = table.definitions.find(key); it != table.definitions.end())
                return it->second.weak ? weak.at(name) : image->address_of(it->second);
            if (!seen.emplace(image->index, name).second)
                continue;
            if (auto it = table.reexports.find(key); it != table.reexports.end()) {
                const auto &alias = it->second;
                work.emplace_back(&image->libraries[alias.ordinal - 1],
                                  alias.import_name.empty() ? name : StringRef(alias.import_name));
                continue;
            }
            // LIFO: try only whole-library re-exports, in declaration order.
            for (const auto &child : reverse(image->libraries))
                if (child.reexport)
                    work.emplace_back(&child, name);
        }
        return 0;
    }

    void bind_imports(bool lazy, const WeakDefinitions &weak, WeakSlots &pending) {
        Error error = Error::success();
        for (const auto &item : lazy ? obj.lazyBindTable(error) : obj.bindTable(error)) {
            int ordinal = item.ordinal();
            // Lazy streams default to pointers and often omit SET_TYPE_IMM.
            bool implicit_pointer = lazy && item.typeName() == "unknown";
            if (ordinal < 1 || static_cast<size_t>(ordinal) > libraries.size() ||
                (!implicit_pointer && item.typeName() != "pointer"))
                fail(Twine("unsupported binding for ") + item.symbolName() + " type=" +
                     item.typeName() + " ordinal=" + Twine(ordinal));
            const auto &library = libraries[ordinal - 1];
            auto symbol = item.symbolName();
            auto *target = slot(item.segmentIndex(), item.segmentOffset());
            // ld64 can describe an import in both streams. Check the ordinal
            // even then, and apply the addend once, never to a missing import.
            if (auto it = pending.find(target); it != pending.end()) {
                if (library.builtin || it->second.symbol != symbol || it->second.addend != item.addend())
                    fail(Twine("conflicting weak binding: ") + symbol);
                pending.erase(it);
            }
            uintptr_t address = lookup(library, symbol, weak);
            if (!address && !(item.flags() & BIND_SYMBOL_FLAGS_WEAK_IMPORT))
                fail(Twine("missing import: ") + library.name + " " + symbol);
            write_bind(target, address, symbol, item.addend());
        }
        if (error)
            fail(toString(std::move(error)));
    }

    void bind(const WeakDefinitions &weak) {
        for (const auto &[name, alias] : exports.reexports) {
            const auto &library = libraries[alias.ordinal - 1];
            if (!alias.weak && !library.weak &&
                !lookup(library, alias.import_name.empty() ? name : alias.import_name, weak))
                fail(Twine("unresolved re-export: ") + name + " from " + library.name);
        }
        WeakSlots pending;
        Error error = Error::success();
        for (const auto &item : obj.weakBindTable(error)) {
            auto symbol = item.symbolName();
            if (item.flags() == BIND_SYMBOL_FLAGS_NON_WEAK_DEFINITION) {
                // A strong definition announcement has no fixup address.
                auto it = exports.definitions.find(symbol.str());
                if (it == exports.definitions.end() || it->second.weak)
                    fail(Twine("invalid strong definition marker: ") + symbol);
                continue;
            }
            if (item.flags() || item.typeName() != "pointer" || symbol.empty())
                fail(Twine("unsupported weak binding: ") + symbol);
            auto *target = slot(item.segmentIndex(), item.segmentOffset());
            if (!pending.emplace(target, WeakFixup{symbol, item.addend()}).second)
                fail(Twine("duplicate weak binding: ") + symbol);
        }
        if (error)
            fail(toString(std::move(error)));

        bind_imports(false, weak, pending);
        bind_imports(true, weak, pending); // Resolve lazy pointers before any code runs.
        // Only references to this image's own weak exports lack an ordinal.
        for (const auto &[target, fixup] : pending) {
            auto it = exports.definitions.find(fixup.symbol.str());
            if (it == exports.definitions.end() || !it->second.weak)
                fail(Twine("missing local weak definition: ") + fixup.symbol);
            write_bind(target, weak.at(fixup.symbol), fixup.symbol, fixup.addend);
        }
    }

    void map_and_rebase() {
        void *mapping = mmap(nullptr, mapping_size(), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapping == MAP_FAILED)
            fail(Twine("mmap: ") + std::strerror(errno));
        memory = static_cast<uint8_t *>(mapping);
        for (const auto &s : segments) {
            if (!s.initprot)
                continue;
            auto *dest = memory + (s.vmaddr - base);
            protect(dest, s.vmsize, PROT_READ | PROT_WRITE);
            std::memcpy(dest, obj.getData().data() + s.fileoff, s.filesize);
        }

        Error error = Error::success();
        for (const auto &item : obj.rebaseTable(error)) {
            if (item.typeName() != "pointer")
                fail("unsupported rebase type");
            auto *p = slot(item.segmentIndex(), item.segmentOffset());
            uintptr_t value;
            std::memcpy(&value, p, sizeof(value));
            value += reinterpret_cast<uintptr_t>(memory) - base;
            std::memcpy(p, &value, sizeof(value));
        }
        if (error)
            fail(toString(std::move(error)));
    }

    void collect_initializers(std::vector<Initializer> &calls) const {
        for (const auto &table : initializer_tables) {
            for (uint64_t i = 0; i < table.size; i += table.stride) {
                // Little-endian: zero-extend 32-bit offsets; pointers have already been rebased.
                uintptr_t offset = 0;
                std::memcpy(&offset, memory + table.offset + i, table.stride);
                if (table.stride == sizeof(uintptr_t))
                    offset -= reinterpret_cast<uintptr_t>(memory);
                if (!in_text(offset))
                    fail(Twine("invalid initializer target: ") + obj.getFileName());
                calls.push_back(reinterpret_cast<Initializer>(memory + offset));
            }
        }
    }

    void seal() {
        for (const auto &s : segments) {
            if (s.initprot) {
                int prot = s.initprot;
                if (s.flags & SG_READ_ONLY)
                    prot &= ~PROT_WRITE;
                protect(memory + (s.vmaddr - base), s.vmsize, prot);
            }
        }
    }
};

struct DependencyGraph {
    guest_macho::LibraryPaths paths;
    std::map<sys::fs::UniqueID, Image> dylibs; // Stable addresses, one image per device/inode.
    std::vector<Image *> load_order, stack, images;
    uint64_t remaining = mapping_limit;

    explicit DependencyGraph(StringRef executable) : paths(executable) {}

    void discover(Image &image, StringRef name, ArrayRef<std::string> inherited = {}) {
        uint64_t size = image.mapping_size();
        if (size > remaining)
            fail("exceeded 1 GiB total image size");
        remaining -= size;
        // Tarjan: defer an entire cycle until all its external dependencies are ready.
        image.index = image.low = load_order.size();
        load_order.push_back(&image);
        stack.push_back(&image);
        image.on_stack = true;
        // Expand each LC_RPATH at its declaring image, never at a descendant.
        StringRef loader = sys::path::parent_path(image.obj.getFileName());
        SmallVector<std::string, 4> search;
        for (auto spec : image.rpaths) {
            auto dir = paths.directory(spec, loader);
            if (!dir)
                fail(Twine("invalid rpath: ") + spec + " declared by " + name);
            if (!is_contained(search, *dir))
                search.push_back(*dir);
        }
        for (const auto &dir : inherited)
            if (!is_contained(search, dir))
                search.push_back(dir);

        for (auto &lib : image.libraries) {
            if (lib.builtin)
                continue;
            auto file = paths.resolve(lib.name, loader, search);
            if (!file) {
                auto ec = file.getError();
                if (ec == std::errc::no_such_file_or_directory) {
                    if (lib.weak)
                        continue;
                    fail(Twine("missing library: ") + lib.name + " required by " + name);
                }
                fail(Twine("invalid library path: ") + lib.name + " required by " + name +
                     ": " + ec.message());
            }
            if (dylibs.size() >= dylib_limit && !dylibs.count(file->id))
                fail(Twine("exceeded ") + Twine(dylib_limit) + " dylibs");
            auto [it, inserted] = dylibs.try_emplace(file->id, file->path, lib.name);
            lib.image = &it->second;
            if (!file->matches_id(lib.name, lib.image->install_name))
                fail(Twine("invalid dylib ID: ") + lib.image->install_name + ", expected " + lib.name);
            if (inserted) {
                discover(*lib.image, lib.name, search);
                image.low = std::min(image.low, lib.image->low);
            } else if (lib.image->on_stack) {
                image.low = std::min(image.low, lib.image->index);
            }
        }
        if (image.low == image.index) {
            // Components in dependency order; members in reverse discovery order.
            do {
                images.push_back(stack.back());
                stack.back()->on_stack = false;
                stack.pop_back();
            } while (images.back() != &image);
        }
    }

    void bind() const {
        WeakDefinitions weak;
        for (auto *image : load_order)
            for (const auto &[name, def] : image->exports.definitions)
                if (def.weak)
                    weak.try_emplace(name, image->address_of(def));
        // First strong beats first weak. Never flatten unrelated strong exports.
        if (!weak.empty()) {
            for (auto *image : reverse(load_order)) {
                for (const auto &[name, def] : image->exports.definitions) {
                    auto it = weak.find(name);
                    if (!def.weak && it != weak.end())
                        it->second = image->address_of(def);
                }
            }
        }
        for (auto *image : images)
            image->bind(weak);
    }
};

int run(int argc, char **argv) {
    SmallString<256> executable;
    if (auto ec = sys::fs::real_path(argv[0], executable))
        fail(Twine(argv[0]) + ": " + ec.message());
    Image root(executable);
    DependencyGraph graph(executable);
    graph.discover(root, argv[0]);
    for (auto *image : graph.images)
        image->map_and_rebase();
    graph.bind();
    // Snapshot the whole graph before any constructor can mutate a later table.
    std::vector<Initializer> calls;
    for (auto *image : graph.images) {
        image->seal();
        image->collect_initializers(calls);
    }

    char *apple[] = {argv[0], nullptr};
    char **envp = environ;
    for (auto init : calls)
        init(argc, argv, envp, apple);

    using Main = int (*)(int, char **, char **, char **);
    auto guest = reinterpret_cast<Main>(root.memory + root.entry);
    return guest(argc, argv, envp, apple);
}
} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && !std::strcmp(argv[1], "--exports")) {
        list_exports();
        return 0;
    }
    if (argc < 2 || !std::strcmp(argv[1], "--help")) {
        llvm::errs() << "usage: macho-run --exports | TRUSTED_MACH_O [args...]\n";
        return argc < 2 ? 2 : 0;
    }
    return run(argc - 1, argv + 1);
}
