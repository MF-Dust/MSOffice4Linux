// Mach-O dependency graph loader. All checks throw LoadFailure; no guest code
// runs inside this file. Execution is driven by macho_run.cpp (or host tests).
#include "loader.h"
#include "unwind_macho.h"
extern "C" int guest_foundation_register_classes(void) __attribute__((weak));
#include "bindings.h"
#include "objc_rt.h"
#include <algorithm>
#include "lifecycle.h"
#include "tls.h"
#include <llvm/ADT/STLExtras.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/MathExtras.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <sys/mman.h>
#include <unistd.h>

#if !defined(__linux__) || !defined(__x86_64__)
#error "macho-run requires x86_64 Linux"
#endif

namespace guest_unwind {
RegisterImagesHookFn register_images_hook = nullptr;
UnregisterImageHookFn unregister_image_hook = nullptr;
}

namespace guest_macho {
using namespace llvm;
using namespace llvm::MachO;
using object::MachOObjectFile;

namespace {
struct StageContext {
    LoadStage stage = LoadStage::ParseId;
    std::string image;
};
thread_local StageContext g_ctx;

struct StageScope {
    LoadStage prev;
    std::string prev_img;
    StageScope(LoadStage s, std::string img = {}) : prev(g_ctx.stage), prev_img(g_ctx.image) {
        g_ctx.stage = s;
        if (!img.empty())
            g_ctx.image = std::move(img);
    }
    ~StageScope() {
        g_ctx.stage = prev;
        g_ctx.image = std::move(prev_img);
    }
};

[[noreturn]] void fail(const Twine &message) {
    throw LoadFailure(g_ctx.stage, "load_rejected", message.str(), g_ctx.image);
}

[[noreturn]] void fail_code(const char *code, LoadStage stage, const Twine &message,
                            StringRef library = {}, StringRef symbol = {}, int ordinal = 0,
                            StringRef strength = "strong") {
    throw LoadFailure(stage, code, message.str(), g_ctx.image, library.str(), symbol.str(), ordinal, strength.str());
}

void protect(void *start, size_t size, int permissions) {
    if (mprotect(start, size, permissions))
        fail(Twine("mprotect: ") + std::strerror(errno));
}

constexpr uint64_t mapping_limit = 1ULL << 30;
constexpr size_t dylib_limit = 128;

struct RangeEntry {
    const void *image_ptr;
    uintptr_t mem_lo, mem_hi, base_addr;
};
std::vector<RangeEntry> g_ranges;

struct DyldEntry {
    const void *header;
    intptr_t slide;
    std::string name; // string buffer kept in g_dyld_string_pool
    uintptr_t lo, hi;
};
std::vector<DyldEntry> g_dyld_images;
std::vector<std::unique_ptr<std::string>> g_dyld_string_pool;
std::vector<void (*)(const void *, intptr_t)> g_dyld_add_cbs, g_dyld_remove_cbs;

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

} // namespace

const char *stage_name(LoadStage stage) {
    switch (stage) {
    case LoadStage::ParseId: return "parse_id";
    case LoadStage::PathsBudget: return "paths_budget";
    case LoadStage::DependencyGraph: return "dependency_graph";
    case LoadStage::MapRelocate: return "map_relocate";
    case LoadStage::Bind: return "bind";
    case LoadStage::TablesTls: return "tables_tls";
    case LoadStage::MetadataRuntime: return "metadata_runtime";
    }
    return "unknown";
}

LoadFailure::LoadFailure(LoadStage stage_, std::string code_, std::string message_,
                         std::string image_, std::string library_, std::string symbol_,
                         int ordinal_, std::string strength_)
    : stage(stage_), code(std::move(code_)), message(std::move(message_)),
      image(std::move(image_)), library(std::move(library_)), symbol(std::move(symbol_)),
      ordinal(ordinal_), strength(std::move(strength_)) {
    std::replace(message.begin(), message.end(), '\n', ' ');
}

Image::Image(StringRef path, StringRef id) : file(open_object(path)), obj(*cast<MachOObjectFile>(file.getBinary())) {
    resolved_path = path.str();
    rel_path = sys::path::filename(path).str();
    parse(id);
}

Image::~Image() {
    if (guest_unwind::unregister_image_hook)
        guest_unwind::unregister_image_hook(this);
    if (memory)
        munmap(memory, mapping_size());
    auto it = std::remove_if(g_ranges.begin(), g_ranges.end(),
                             [this](const RangeEntry &e) { return e.image_ptr == this; });
    g_ranges.erase(it, g_ranges.end());
}

void Image::parse(StringRef id) {
    StageScope scope(LoadStage::ParseId, rel_path);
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
    tls_flag = (h.flags & MH_HAS_TLV_DESCRIPTORS) != 0;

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
            rpaths.push_back(command_string(lc, offset, sizeof(rpath_command), "rpath").str());
            break;
        }
        case LC_ID_DYLIB:
        case LC_LOAD_DYLIB:
        case LC_LOAD_WEAK_DYLIB:
        case LC_REEXPORT_DYLIB: {
            auto offset = obj.getDylibIDLoadCommand(lc).dylib.name;
            auto name = command_string(lc, offset, sizeof(dylib_command), "dylib name").str();
            if (lc.C.cmd == LC_ID_DYLIB) {
                if (!install_name.empty())
                    fail(Twine("invalid dylib ID: ") + name + ", expected " + id);
                install_name = name;
                break;
            }
            bool builtin = provides_library(name);
            bool weak = lc.C.cmd == LC_LOAD_WEAK_DYLIB;
            if (!builtin && !StringRef(name).starts_with("@loader_path/") &&
                !StringRef(name).starts_with("@executable_path/") && !StringRef(name).starts_with("@rpath/"))
                fail(Twine("unsupported library: ") + name);
            libraries.push_back({name, weak, builtin, lc.C.cmd == LC_REEXPORT_DYLIB, nullptr});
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
    StringRef name = id.empty() ? obj.getFileName() : id;
    auto defs = guest_macho::read_exports(obj, libraries.size());
    if (!defs)
        fail(Twine(name) + ": " + toString(defs.takeError()));
    exports = std::move(*defs);
    for (const auto &[symbol, def] : exports.definitions)
        if (!mapped(def.offset))
            fail(Twine("export outside mapped segments: ") + name + " " + symbol);
}

bool Image::in_text(uint64_t offset) const {
    return offset >= sizeof(mach_header_64) + uint64_t(obj.getHeader64().sizeofcmds) &&
           offset >= text_offset && offset - text_offset < text_size;
}

bool Image::in_exec_segment(uint64_t addr) const {
    if (!memory || addr < reinterpret_cast<uintptr_t>(memory))
        return false;
    uint64_t off = addr - reinterpret_cast<uintptr_t>(memory);
    for (const auto &s : segments) {
        if ((s.initprot & PROT_EXEC) && off >= s.vmaddr - base && off - (s.vmaddr - base) < s.vmsize)
            return true;
    }
    return false;
}

void Image::add_segment(const MachOObjectFile::LoadCommandInfo &lc) {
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
    uint64_t this_base = end ? base : s.vmaddr;
    end = s.vmaddr + s.vmsize;
    if (end - this_base > mapping_limit)
        fail("image exceeds the 1 GiB limit");
    for (unsigned i = 0; i < s.nsects; ++i) {
        auto section = obj.getSection64(lc, i);
        unsigned type = section.flags & SECTION_TYPE;
        if (section.addr < s.vmaddr || section.addr - s.vmaddr > s.vmsize ||
            section.size > s.vmsize - (section.addr - s.vmaddr))
            fail(Twine("section outside segment: ") + obj.getFileName());
        SectionRecord rec;
        rec.addr = section.addr;
        rec.size = section.size;
        rec.offset = section.offset;
        rec.seg_vmaddr = s.vmaddr;
        rec.seg_vmsize = s.vmsize;
        rec.seg_filesize = s.filesize;
        rec.seg_fileoff = s.fileoff;
        rec.flags = section.flags;
        rec.align = section.align;
        rec.initprot = s.initprot;
        rec.seg_index = segments.size();
        rec.sectname = std::string(section.sectname, strnlen(section.sectname, sizeof(section.sectname)));
        rec.segname = std::string(section.segname, strnlen(section.segname, sizeof(section.segname)));
        sections.push_back(rec);

        // Initializer and terminator targets are restricted to file-backed __text.
        if (type == S_REGULAR && s.vmaddr == this_base && !s.fileoff && (s.initprot & PROT_EXEC) &&
            !std::strncmp(section.sectname, "__text", sizeof(section.sectname)) &&
            section.addr - this_base == section.offset && section.offset <= s.filesize &&
            section.size <= s.filesize - section.offset) {
            text_offset = section.offset;
            text_size = section.size;
        }
        if (type == S_MOD_INIT_FUNC_POINTERS || type == S_INIT_FUNC_OFFSETS ||
            type == S_MOD_TERM_FUNC_POINTERS) {
            uint64_t stride = type == S_INIT_FUNC_OFFSETS ? sizeof(uint32_t) : sizeof(uintptr_t);
            uint64_t delta = section.addr - s.vmaddr;
            bool ok = (s.initprot & PROT_READ) && delta <= s.filesize &&
                      section.size <= s.filesize - delta &&
                      section.offset == s.fileoff + delta &&
                      section.addr % stride == 0 && section.size % stride == 0 &&
                      section.offset >= sizeof(mach_header_64) + uint64_t(obj.getHeader64().sizeofcmds);
            if (!ok) {
                if (type == S_MOD_TERM_FUNC_POINTERS)
                    fail_code("invalid_terminator_section", LoadStage::TablesTls,
                              Twine("invalid terminator section: ") + obj.getFileName());
                fail(Twine("invalid initializer section: ") + obj.getFileName());
            }
            if (type == S_MOD_TERM_FUNC_POINTERS)
                terminator_tables.push_back({section.addr - this_base, section.size, stride});
            else
                initializer_tables.push_back({section.addr - this_base, section.size, stride});
            continue;
        }
        switch (type) {
        case S_THREAD_LOCAL_REGULAR:
        case S_THREAD_LOCAL_ZEROFILL: {
            uint64_t align_bytes = (section.align < 63) ? (1ULL << section.align) : 0;
            uint64_t delta = section.addr - s.vmaddr;
            bool ok = align_bytes && (section.addr % align_bytes == 0) &&
                      !(s.initprot & PROT_EXEC) && (s.initprot & PROT_READ);
            if (type == S_THREAD_LOCAL_REGULAR)
                ok = ok && delta <= s.filesize && section.size <= s.filesize - delta &&
                     section.offset == s.fileoff + delta && section.size > 0;
            else
                ok = ok && section.size > 0; // zero-size TLS sections are not valid variables
            if (!ok)
                fail_code("invalid_tls_section", LoadStage::TablesTls,
                          Twine("invalid TLS section: ") + obj.getFileName());
            break;
        }
        case S_THREAD_LOCAL_VARIABLES:
        case S_THREAD_LOCAL_VARIABLE_POINTERS: {
            uint64_t delta = section.addr - s.vmaddr;
            uint64_t stride = type == S_THREAD_LOCAL_VARIABLES ? 24 : sizeof(uintptr_t);
            bool ok = (s.initprot & PROT_READ) && (s.initprot & PROT_WRITE) &&
                      delta <= s.filesize && section.size <= s.filesize - delta &&
                      section.offset == s.fileoff + delta &&
                      section.addr % 8 == 0 && section.size % stride == 0 &&
                      (type != S_THREAD_LOCAL_VARIABLES || section.size > 0);
            if (!ok)
                fail_code("invalid_tls_section", LoadStage::TablesTls,
                          Twine("invalid TLS section: ") + obj.getFileName());
            if (type == S_THREAD_LOCAL_VARIABLES)
                tls_descriptor_tables.push_back({section.addr - this_base, section.size, 24});
            break;
        }
        case S_THREAD_LOCAL_INIT_FUNCTION_POINTERS:
            fail_code("unsupported_tls_init", LoadStage::TablesTls,
                      "thread-local initializer callbacks are unsupported");
            break;
        default:
            break;
        }
    }
    segments.push_back(s);
}

uint64_t Image::tls_min_addr() const {
    uint64_t lo = 0;
    bool found = false;
    for (const auto &sec : sections)
        if (sec.type() == S_THREAD_LOCAL_REGULAR || sec.type() == S_THREAD_LOCAL_ZEROFILL) {
            if (!found || sec.addr < lo)
                lo = sec.addr;
            found = true;
        }
    return found ? lo : 0;
}

uint64_t Image::tls_template_size() const {
    uint64_t lo = 0, hi = 0;
    bool found = false;
    for (const auto &sec : sections)
        if (sec.type() == S_THREAD_LOCAL_REGULAR || sec.type() == S_THREAD_LOCAL_ZEROFILL) {
            if (!found || sec.addr < lo)
                lo = sec.addr;
            if (!found || sec.addr + sec.size > hi)
                hi = sec.addr + sec.size;
            found = true;
        }
    return found && hi > lo ? hi - lo : 0;
}

uint64_t Image::mapping_size() const {
    return alignTo(end - base, sysconf(_SC_PAGESIZE));
}

bool Image::mapped(uint64_t offset) const {
    if (offset >= end - base)
        return false;
    uint64_t addr = base + offset;
    for (const auto &s : segments) {
        if (s.initprot && addr >= s.vmaddr && addr - s.vmaddr < s.vmsize)
            return true;
    }
    return false;
}

uint8_t *Image::slot(unsigned index, uint64_t offset) {
    if (index >= segments.size())
        fail("invalid fixup segment");
    const auto &s = segments[index];
    if (!(s.initprot & PROT_WRITE) || offset > s.vmsize || s.vmsize - offset < sizeof(uintptr_t))
        fail("fixup outside writable data");
    return memory + (s.vmaddr - base) + offset;
}

uintptr_t Image::address_of(const guest_macho::Export &def) const {
    return reinterpret_cast<uintptr_t>(memory + def.offset);
}

void Image::write_bind(uint8_t *target, uintptr_t address, StringRef symbol, int64_t addend) {
    if (address && __builtin_add_overflow(address, addend, &address))
        fail(Twine("binding addend overflow: ") + symbol);
    std::memcpy(target, &address, sizeof(address));
}

uintptr_t Image::lookup(const Dependency &start, StringRef symbol, const WeakDefinitions &weak) {
    // Renaming can legitimately revisit an image under a different symbol.
    SmallVector<std::pair<const Dependency *, std::string>, 4> work{{&start, symbol.str()}};
    std::set<std::pair<size_t, std::string>> seen;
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
        if (auto it = table.definitions.find(name); it != table.definitions.end())
            return it->second.weak ? weak.at(name) : image->address_of(it->second);
        if (!seen.emplace(image->index, name).second)
            continue;
        if (auto it = table.reexports.find(name); it != table.reexports.end()) {
            const auto &alias = it->second;
            work.emplace_back(&image->libraries[alias.ordinal - 1],
                              alias.import_name.empty() ? name : alias.import_name);
            continue;
        }
        // LIFO: try only whole-library re-exports, in declaration order.
        for (const auto &child : reverse(image->libraries))
            if (child.reexport)
                work.emplace_back(&child, name);
    }
    return 0;
}

void Image::bind_imports(bool lazy, const WeakDefinitions &weak, WeakSlots &pending) {
    Error error = Error::success();
    for (const auto &item : lazy ? obj.lazyBindTable(error) : obj.bindTable(error)) {
        int ordinal = item.ordinal();
        bool implicit_pointer = lazy && item.typeName() == "unknown";
        if (ordinal < 1 || static_cast<size_t>(ordinal) > libraries.size() ||
            (!implicit_pointer && item.typeName() != "pointer"))
            fail(Twine("unsupported binding for ") + item.symbolName() + " type=" +
                 item.typeName() + " ordinal=" + Twine(ordinal));
        const auto &library = libraries[ordinal - 1];
        auto symbol = item.symbolName();
        auto *target = slot(item.segmentIndex(), item.segmentOffset());
        bool is_weak = (item.flags() & BIND_SYMBOL_FLAGS_WEAK_IMPORT) != 0;
        if (auto it = pending.find(target); it != pending.end()) {
            if (library.builtin || it->second.symbol != symbol || it->second.addend != item.addend())
                fail(Twine("conflicting weak binding: ") + symbol);
            pending.erase(it);
        }
        uintptr_t address = lookup(library, symbol, weak);
        if (!address && !is_weak)
            fail_code("missing_import", LoadStage::Bind,
                      Twine("missing import: ") + library.name + " " + symbol,
                      library.name, symbol, ordinal, "strong");
        write_bind(target, address, symbol, item.addend());
        if (is_weak) {
            if (address)
                ++import_stats.weak_bound;
            else
                ++import_stats.weak_null;
        } else {
            ++import_stats.strong_import_entries;
            if (address)
                ++import_stats.strong_bound;
        }
    }
    if (error)
        fail(toString(std::move(error)));
}

void Image::bind(const WeakDefinitions &weak) {
    for (const auto &[name, alias] : exports.reexports) {
        const auto &library = libraries[alias.ordinal - 1];
        if (!alias.weak && !library.weak &&
            !lookup(library, alias.import_name.empty() ? name : alias.import_name, weak))
            fail_code("unresolved_reexport", LoadStage::Bind,
                      Twine("unresolved re-export: ") + name + " from " + library.name,
                      library.name, name, static_cast<int>(alias.ordinal), "strong");
    }
    WeakSlots pending;
    Error error = Error::success();
    for (const auto &item : obj.weakBindTable(error)) {
        auto symbol = item.symbolName();
        if (item.flags() == BIND_SYMBOL_FLAGS_NON_WEAK_DEFINITION) {
            auto it = exports.definitions.find(symbol.str());
            if (it == exports.definitions.end() || it->second.weak)
                fail(Twine("invalid strong definition marker: ") + symbol);
            continue;
        }
        if (item.flags() || item.typeName() != "pointer" || symbol.empty())
            fail(Twine("unsupported weak binding: ") + symbol);
        auto *target = slot(item.segmentIndex(), item.segmentOffset());
        if (!pending.emplace(target, WeakFixup{symbol.str(), item.addend()}).second)
            fail(Twine("duplicate weak binding: ") + symbol);
    }
    if (error)
        fail(toString(std::move(error)));

    bind_imports(false, weak, pending);
    bind_imports(true, weak, pending); // Resolve lazy pointers before any code runs.
    for (const auto &[target, fixup] : pending) {
        auto it = exports.definitions.find(fixup.symbol);
        if (it == exports.definitions.end() || !it->second.weak)
            fail(Twine("missing local weak definition: ") + fixup.symbol);
        write_bind(target, weak.at(fixup.symbol), fixup.symbol, fixup.addend);
    }
}

void Image::map_and_rebase(bool allow_execution) {
    StageScope scope(LoadStage::MapRelocate, rel_path);
    (void)allow_execution; // Mapping is always PROT_NONE then RW; exec is only restored in seal(true).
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

std::vector<Initializer> Image::collect_initializers() const {
    std::vector<Initializer> calls;
    for (const auto &table : initializer_tables) {
        for (uint64_t i = 0; i < table.size; i += table.stride) {
            uintptr_t offset = 0;
            std::memcpy(&offset, memory + table.offset + i, table.stride);
            if (table.stride == sizeof(uintptr_t))
                offset -= reinterpret_cast<uintptr_t>(memory);
            if (!in_text(offset))
                fail_code("invalid_initializer_target", LoadStage::TablesTls,
                          Twine("invalid initializer target: ") + obj.getFileName());
            calls.push_back(reinterpret_cast<Initializer>(memory + offset));
        }
    }
    return calls;
}

std::vector<uintptr_t> Image::collect_terminators() const {
    std::vector<uintptr_t> terms;
    for (const auto &table : terminator_tables) {
        for (uint64_t i = 0; i < table.size; i += table.stride) {
            uintptr_t addr = 0;
            std::memcpy(&addr, memory + table.offset + i, sizeof(addr));
            if (addr < reinterpret_cast<uintptr_t>(memory) ||
                !in_text(addr - reinterpret_cast<uintptr_t>(memory)))
                fail_code("invalid_terminator_target", LoadStage::TablesTls,
                          Twine("invalid terminator target: ") + obj.getFileName());
            terms.push_back(addr);
        }
    }
    return terms;
}

void Image::seal(bool allow_execution) {
    StageScope scope(LoadStage::MapRelocate, rel_path);
    for (const auto &s : segments) {
        if (s.initprot) {
            int prot = s.initprot;
            if (!allow_execution)
                prot &= ~PROT_EXEC;
            if (s.flags & SG_READ_ONLY)
                prot &= ~PROT_WRITE;
            protect(memory + (s.vmaddr - base), s.vmsize, prot);
        }
    }
}

DependencyGraph::DependencyGraph(StringRef executable)
    : paths(executable), remaining(mapping_limit), executable_dir(sys::path::parent_path(executable).str()),
      root_name(sys::path::filename(executable).str()) {}

void DependencyGraph::discover(Image &image, StringRef name, ArrayRef<std::string> inherited) {
    g_ctx.image = image.rel_path;
    uint64_t size = image.mapping_size();
    {
        StageScope budget(LoadStage::PathsBudget, image.rel_path);
        if (size > remaining)
            fail("exceeded 1 GiB total image size");
        remaining -= size;
    }
    image.index = image.low = load_order.size();
    load_order.push_back(&image);
    stack.push_back(&image);
    image.on_stack = true;
    StringRef loader = sys::path::parent_path(image.obj.getFileName());
    SmallVector<std::string, 4> search;
    {
        StageScope budget(LoadStage::PathsBudget, image.rel_path);
        for (auto &spec : image.rpaths) {
            auto dir = paths.directory(spec, loader);
            if (!dir)
                fail(Twine("invalid rpath: ") + spec + " declared by " + name);
            if (!is_contained(search, *dir))
                search.push_back(*dir);
        }
    }
    for (const auto &dir : inherited)
        if (!is_contained(search, dir))
            search.push_back(dir);

    for (auto &lib : image.libraries) {
        if (lib.builtin)
            continue;
        {
            StageScope budget(LoadStage::PathsBudget, image.rel_path);
            auto file = paths.resolve(lib.name, loader, search);
            if (!file) {
                auto ec = file.getError();
                if (ec == std::errc::no_such_file_or_directory) {
                    if (lib.weak)
                        continue;
                    throw LoadFailure(LoadStage::PathsBudget, "missing_library",
                                      (Twine("missing library: ") + lib.name + " required by " + name).str(),
                                      image.rel_path, lib.name, {}, 0, "strong");
                }
                fail(Twine("invalid library path: ") + lib.name + " required by " + name +
                     ": " + ec.message());
            }
            if (dylibs.size() >= dylib_limit && !dylibs.count(file->id))
                fail(Twine("exceeded ") + Twine(dylib_limit) + " dylibs");
            auto it = dylibs.find(file->id);
            bool inserted = (it == dylibs.end());
            if (inserted) {
                auto img = std::make_unique<Image>(file->path, lib.name);
                // Deterministic path relative to executable directory.
                img->rel_path = std::filesystem::path(img->resolved_path)
                                    .lexically_relative(std::filesystem::path(executable_dir))
                                    .generic_string();
                if (img->rel_path.empty() || img->rel_path.find("..") == 0)
                    img->rel_path = sys::path::filename(img->resolved_path).str();
                it = dylibs.emplace(file->id, std::move(img)).first;
            }
            lib.image = it->second.get();
            if (!file->matches_id(lib.name, lib.image->install_name))
                fail(Twine("invalid dylib ID: ") + lib.image->install_name + ", expected " + lib.name);
            if (inserted) {
                StageScope graph_stage(LoadStage::DependencyGraph, lib.image->rel_path);
                discover(*lib.image, lib.name, search);
                image.low = std::min(image.low, lib.image->low);
            } else if (lib.image->on_stack) {
                image.low = std::min(image.low, lib.image->index);
            }
        }
    }
    if (image.low == image.index) {
        StageScope graph_stage(LoadStage::DependencyGraph, image.rel_path);
        do {
            images.push_back(stack.back());
            stack.back()->on_stack = false;
            stack.pop_back();
        } while (images.back() != &image);
    }
}

void DependencyGraph::bind() {
    StageScope scope(LoadStage::Bind, root_name);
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
    for (auto *image : images) {
        g_ctx.image = image->rel_path;
        image->bind(weak);
    }
}

size_t DependencyGraph::builtin_edge_count() const {
    size_t n = 0;
    for (auto *img : load_order)
        for (const auto &lib : img->libraries)
            if (lib.builtin)
                ++n;
    return n;
}

size_t DependencyGraph::weak_edge_count() const {
    size_t n = 0;
    for (auto *img : load_order)
        for (const auto &lib : img->libraries)
            if (lib.weak)
                ++n;
    return n;
}

uintptr_t image_base_for_address(uintptr_t addr) {
    for (const auto &e : g_ranges)
        if (addr >= e.mem_lo && addr < e.mem_hi)
            return e.base_addr;
    return 0;
}

bool is_guest_exec_address(uintptr_t addr) {
    for (const auto &e : g_ranges)
        if (addr >= e.mem_lo && addr < e.mem_hi) {
            auto *img = static_cast<Image *>(const_cast<void *>(e.image_ptr));
            return img->in_exec_segment(addr);
        }
    return false;
}

LoadedProgram::LoadedProgram(const std::string &executable_path)
    : executable_path_(executable_path), executable_dir_(sys::path::parent_path(executable_path).str()) {
    root_ = std::make_unique<Image>(executable_path_);
    root_->rel_path = std::filesystem::path(executable_path_)
                          .filename().generic_string();
    graph_ = std::make_unique<DependencyGraph>(executable_path_);
}

LoadedProgram::~LoadedProgram() {
    // Remove this program's images from global address ranges before unmapping.
    for (auto &kv : graph_->dylibs)
        g_ranges.erase(std::remove_if(g_ranges.begin(), g_ranges.end(),
                                      [&](const RangeEntry &e) { return e.image_ptr == kv.second.get(); }),
                       g_ranges.end());
    if (root_)
        g_ranges.erase(std::remove_if(g_ranges.begin(), g_ranges.end(),
                                      [&](const RangeEntry &e) { return e.image_ptr == root_.get(); }),
                       g_ranges.end());
}

void LoadedProgram::discover() {
    if (discovered_)
        return;
    {
        StageScope scope(LoadStage::DependencyGraph, root_->rel_path);
        graph_->discover(*root_, root_->rel_path);
    }
    discovered_ = true;
}

void LoadedProgram::map_rebase_bind(bool allow_execution) {
    if (mapped_)
        return;
    if (!discovered_)
        discover();
    for (auto *image : graph_->images) {
        image->map_and_rebase(allow_execution);
        g_ranges.erase(std::remove_if(g_ranges.begin(), g_ranges.end(),
                                      [image](const RangeEntry &e) { return e.image_ptr == image; }),
                       g_ranges.end());
        g_ranges.push_back({image, reinterpret_cast<uintptr_t>(image->memory),
                            reinterpret_cast<uintptr_t>(image->memory) + (image->end - image->base),
                            reinterpret_cast<uintptr_t>(image->memory)});
    }
    graph_->bind();
    if (allow_execution && guest_unwind::register_images_hook) {
        std::string uerr;
        if (!guest_unwind::register_images_hook(graph_->images, uerr))
            throw LoadFailure(LoadStage::Bind, "unwind_register_failed",
                              "unwind bridge: " + uerr, root_->rel_path);
    }

    // Populate dyld image table with main executable at index 0 (dyld convention).
    // Reset any previous program's table so no unmapped header pointers remain.
    g_dyld_images.clear();
    g_dyld_add_cbs.clear();
    g_dyld_remove_cbs.clear();
    {
        auto add_img = [](Image *im, const std::string &display) {
            DyldEntry e;
            e.header = im->memory;
            e.slide = static_cast<intptr_t>(reinterpret_cast<uintptr_t>(im->memory)) -
                      static_cast<intptr_t>(im->base);
            g_dyld_string_pool.push_back(std::make_unique<std::string>(display));
            e.name = *g_dyld_string_pool.back();
            e.lo = reinterpret_cast<uintptr_t>(im->memory);
            e.hi = e.lo + (im->end - im->base);
            g_dyld_images.push_back(std::move(e));
        };
        std::string main_name = !root_->install_name.empty() ? root_->install_name : executable_path_;
        add_img(root_.get(), main_name);
        for (auto *im : graph_->images) {
            if (im == root_.get())
                continue;
            add_img(im, !im->install_name.empty() ? im->install_name : im->rel_path);
        }
    }

    mapped_ = true;
    mapped_exec_ = allow_execution;
}

uint32_t loaded_dyld_image_count() {
    return static_cast<uint32_t>(g_dyld_images.size());
}
const void *loaded_dyld_image_header(uint32_t index) {
    return index < g_dyld_images.size() ? g_dyld_images[index].header : nullptr;
}
intptr_t loaded_dyld_image_slide(uint32_t index) {
    return index < g_dyld_images.size() ? g_dyld_images[index].slide : 0;
}
const char *loaded_dyld_image_name(uint32_t index) {
    return index < g_dyld_images.size() ? g_dyld_images[index].name.c_str() : nullptr;
}
const void *loaded_dyld_header_containing(uintptr_t addr) {
    for (const auto &e : g_dyld_images)
        if (addr >= e.lo && addr < e.hi)
            return e.header;
    return nullptr;
}
void register_dyld_add_callback(void (*fn)(const void *, intptr_t)) {
    if (!fn)
        return;
    // dyld semantics: immediately invoked for every already-loaded image.
    for (const auto &e : g_dyld_images)
        fn(e.header, e.slide);
    g_dyld_add_cbs.push_back(fn);
}
void register_dyld_remove_callback(void (*fn)(const void *, intptr_t)) {
    if (fn)
        g_dyld_remove_cbs.push_back(fn);
}

void LoadedProgram::validate_tables_and_tls(bool allow_execution) {
    if (validated_)
        return;
    if (!mapped_)
        map_rebase_bind(allow_execution);
    // Fresh lifecycle/TLS registries per LoadedProgram preparation so repeated
    // non-executing preflight calls or sequential loads in one host process never
    // collide with stale descriptor addresses after munmap/mmap reuse.
    guest_lifecycle::reset();
    guest_tls::reset();
    StageScope scope(LoadStage::TablesTls, root_->rel_path);

    guest_lifecycle::set_image_base_resolver(&image_base_for_address);
    guest_lifecycle::set_code_validator(&is_guest_exec_address);

    image_inits_.clear();
    for (auto *image : graph_->images) {
        auto inits = image->collect_initializers();
        auto terms = image->collect_terminators();
        guest_lifecycle::register_terminators(image->memory, std::move(terms));
        image_inits_.push_back(std::move(inits));
    }

    std::vector<guest_tls::ImageTlsSpec> specs;
    for (auto *image : graph_->images) {
        if (!image->tls_flag && image->tls_descriptor_tables.empty() &&
            image->tls_template_size() == 0)
            continue;
        guest_tls::ImageTlsSpec spec;
        spec.image_base_mem = image->memory;
        spec.preferred_base = image->base;
        for (const auto &sec : image->sections) {
            uint32_t t = sec.type();
            if (t < S_THREAD_LOCAL_REGULAR || t > S_THREAD_LOCAL_INIT_FUNCTION_POINTERS)
                continue;
            guest_tls::SectionRange r;
            r.addr = sec.addr;
            r.size = sec.size;
            r.offset = sec.offset;
            r.seg_vmaddr = sec.seg_vmaddr;
            r.seg_vmsize = sec.seg_vmsize;
            r.seg_filesize = sec.seg_filesize;
            r.type = t;
            r.align = sec.align;
            r.initprot = sec.initprot;
            spec.sections.push_back(r);
        }
        specs.push_back(std::move(spec));
    }
    if (!specs.empty()) {
        std::string tls_err;
        if (!guest_tls::prepare_images(specs, tls_err))
            fail_code("invalid_tls_layout", LoadStage::TablesTls, tls_err.empty() ? "invalid TLS layout" : tls_err);
    }

    // D15/D17 Foundation bridge (if linked): register synthetic NS classes after
    // host static constructors finished and before guest ObjC class registration.
    if (allow_execution && guest_foundation_register_classes) {
        if (!guest_foundation_register_classes())
            fail_code("foundation_register_failed", LoadStage::MetadataRuntime,
                      "Foundation bridge class registration failed");
    }

    // D14 ObjC hook: collect & register ObjC classes/categories after all images are
    // mapped, rebased and bound, while pages are still writable (before seal), and
    // before any guest code (+load or __mod_init_func initializers) executes.
    if (allow_execution) {
        std::vector<guest_objc::ImageSections> objc_images;
        for (auto *image : graph_->images) {
            guest_objc::ImageSections spec;
            spec.image_key = image->memory;
            spec.image_begin = reinterpret_cast<uintptr_t>(image->memory);
            spec.image_end = reinterpret_cast<uintptr_t>(image->memory) + (image->end - image->base);
            uint64_t mapped_size = image->end - image->base;
            for (const auto &sec : image->sections) {
                if (!(sec.initprot & PROT_READ) || sec.addr < image->base)
                    continue;
                uint64_t rel = sec.addr - image->base;
                if (rel > mapped_size || sec.size > mapped_size - rel || (sec.size % 8) != 0)
                    continue;
                const void *addr = image->memory + rel;
                if (sec.sectname == "__objc_classlist") {
                    spec.classlist = addr;
                    spec.class_count = sec.size / 8;
                } else if (sec.sectname == "__objc_catlist") {
                    spec.catlist = addr;
                    spec.cat_count = sec.size / 8;
                } else if (sec.sectname == "__objc_nlcatlist") {
                    spec.nlcatlist = addr;
                    spec.nlcat_count = sec.size / 8;
                } else if (sec.sectname == "__objc_selrefs" && (sec.initprot & PROT_WRITE)) {
                    spec.selrefs = addr;
                    spec.selref_count = sec.size / 8;
                    spec.selrefs_writable = true;
                }
            }
            if (spec.class_count || spec.cat_count)
                objc_images.push_back(spec);
        }
        if (!objc_images.empty()) {
            if (!guest_objc::register_images)
                fail_code("objc_runtime_unlinked", LoadStage::MetadataRuntime,
                          "Objective-C metadata present but ObjC runtime is not linked");
            std::string objc_err;
            if (!guest_objc::register_images(objc_images, objc_err))
                fail_code("invalid_objc_metadata", LoadStage::MetadataRuntime,
                          objc_err.empty() ? "Objective-C metadata registration failed" : objc_err);
        }
    }

    for (auto *image : graph_->images)
        image->seal(allow_execution);
    validated_ = true;
}

void LoadedProgram::run_initializers(int argc, char **argv, char **envp, char **apple) {
    if (!validated_ || !mapped_exec_)
        throw LoadFailure(LoadStage::TablesTls, "execution_not_allowed",
                          "initializers require an execution-enabled mapping", root_->rel_path);
    for (size_t i = 0; i < init_order().size(); ++i) {
        Image *image = init_order()[i];
        guest_lifecycle::enter_image(image->memory);
        // D14 ObjC hook: per-image +load methods run after dependent images are
        // initialized and before this image's C __mod_init_func initializers,
        // matching dyld notifySingle(dyld_image_state_dependents_initialized)
        // (sNotifyObjCInit) before doInitialization/doModInitFunctions.
        if (guest_objc::run_load_methods_for_image)
            guest_objc::run_load_methods_for_image(image->memory);
        for (auto init : image_inits_[i])
            init(argc, argv, envp, apple);
        guest_lifecycle::leave_image();
        guest_lifecycle::mark_image_initialized(image->memory);
    }
}

int LoadedProgram::call_main(int argc, char **argv, char **envp, char **apple) {
    if (!validated_ || !mapped_exec_)
        throw LoadFailure(LoadStage::TablesTls, "execution_not_allowed",
                          "entry requires an execution-enabled mapping", root_->rel_path);
    using Main = int (*)(int, char **, char **, char **);
    auto guest = reinterpret_cast<Main>(root_->memory + root_->entry);
    return guest(argc, argv, envp, apple);
}

std::string LoadedProgram::display_path(const Image &image) const {
    return image.rel_path;
}

} // namespace guest_macho
