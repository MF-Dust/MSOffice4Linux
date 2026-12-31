// Run trusted x86_64 Darwin C executables on Linux. This is a process entry
// point, not a sandbox. Unimplemented dyld features fail before LC_MAIN.
#include "bindings.h"
#include <llvm/Object/MachO.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/raw_ostream.h>
#include <cerrno>
#include <cstdlib>
#include <cstring>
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

[[noreturn]] void fail(const Twine &message) {
    errs() << "macho-run: " << message << "\n";
    std::exit(126);
}

void protect(void *start, size_t size, int permissions) {
    if (mprotect(start, size, permissions))
        fail(Twine("mprotect: ") + std::strerror(errno));
}

struct Image {
    MachOObjectFile &obj;
    std::vector<segment_command_64> segments;
    std::vector<StringRef> libraries;
    uint64_t base = 0, end = 0, entry = 0;
    uint64_t text_offset = 0, text_size = 0;
    uint8_t *memory = nullptr;

    explicit Image(MachOObjectFile &file) : obj(file) {}

    void parse() {
        if (!obj.is64Bit() || !obj.isLittleEndian() ||
            obj.getHeader64().cputype != CPU_TYPE_X86_64)
            fail("expected a thin x86_64 Mach-O");
        const auto &h = obj.getHeader64();
        if (h.filetype != MH_EXECUTE || !(h.flags & MH_PIE) || !(h.flags & MH_TWOLEVEL))
            fail("expected a two-level PIE executable");
        if (h.flags & MH_HAS_TLV_DESCRIPTORS)
            fail("thread-local variables are unsupported");

        bool dyld_info = false;
        for (const auto &lc : obj.load_commands()) {
            switch (lc.C.cmd) {
            case LC_SEGMENT_64:
                add_segment(lc);
                break;
            case LC_MAIN:
                entry = obj.getEntryPointCommand(lc).entryoff;
                break;
            case LC_LOAD_DYLIB:
            case LC_LOAD_WEAK_DYLIB: {
                auto offset = obj.getDylibIDLoadCommand(lc).dylib.name;
                if (offset < sizeof(dylib_command) || offset >= lc.C.cmdsize)
                    fail("invalid dylib name offset");
                StringRef field(lc.Ptr + offset, lc.C.cmdsize - offset);
                auto name = field.split('\0').first;
                if (name.empty() || name.size() == field.size())
                    fail("invalid dylib name");
                if (!provides_library(name) && lc.C.cmd != LC_LOAD_WEAK_DYLIB)
                    fail(Twine("unsupported library: ") + name);
                libraries.push_back(name);
                break;
            }
            case LC_DYLD_INFO:
            case LC_DYLD_INFO_ONLY:
                if (obj.getDyldInfoLoadCommand(lc).weak_bind_size)
                    fail("weak definition coalescing is unsupported");
                dyld_info = true;
                break;
            case LC_DYLD_CHAINED_FIXUPS:
                fail("chained fixups are unsupported");
            case LC_BUILD_VERSION:
                if (obj.getBuildVersionLoadCommand(lc).platform != PLATFORM_MACOS)
                    fail("expected macOS platform");
                break;
            case LC_VERSION_MIN_MACOSX:
            case LC_LOAD_DYLINKER:
            case LC_UUID:
            case LC_SOURCE_VERSION:
            case LC_SYMTAB:
            case LC_DYSYMTAB:
            case LC_FUNCTION_STARTS:
            case LC_DATA_IN_CODE:
            case LC_CODE_SIGNATURE:
            case LC_RPATH:
                break;
            default:
                fail(Twine("unsupported load command: ") + Twine(lc.C.cmd));
            }
        }
        if (!dyld_info || !entry || !end)
            fail("missing dyld info, LC_MAIN or mapped segments");
        if (entry < text_offset || entry - text_offset >= text_size ||
            entry < sizeof(mach_header_64) + uint64_t(h.sizeofcmds))
            fail("LC_MAIN outside executable text");
    }

    void add_segment(const MachOObjectFile::LoadCommandInfo &lc) {
        auto s = obj.getSegment64LoadCommand(lc);
        // Keep the page-zero ordinal for fixups, but never map the null page.
        if (!s.vmaddr && !s.initprot && !s.filesize && segments.empty()) {
            segments.push_back(s);
            return;
        }
        if (!end)
            base = s.vmaddr;
        if (s.vmaddr < end || s.vmaddr % sysconf(_SC_PAGESIZE) || !s.vmsize ||
            s.vmsize > UINT64_MAX - s.vmaddr || s.filesize > s.vmsize ||
            s.fileoff > obj.getData().size() || s.filesize > obj.getData().size() - s.fileoff)
            fail("invalid segment layout");
        if (s.initprot & ~(PROT_READ | PROT_WRITE | PROT_EXEC) ||
            ((s.initprot & PROT_WRITE) && (s.initprot & PROT_EXEC)))
            fail("invalid segment permissions");
        end = s.vmaddr + s.vmsize;
        if (end - base > (1ULL << 30))
            fail("image exceeds the 1 GiB limit");
        for (unsigned i = 0; i < s.nsects; ++i) {
            auto section = obj.getSection64(lc, i);
            // LC_MAIN is a file offset from the Mach header. Restrict this
            // first runner to code in the executable image's __text section.
            if (s.vmaddr == base && !s.fileoff && (s.initprot & PROT_EXEC) &&
                !std::strncmp(section.sectname, "__text", sizeof(section.sectname)) &&
                section.addr - base == section.offset && section.offset <= s.filesize &&
                section.size <= s.filesize - section.offset) {
                text_offset = section.offset;
                text_size = section.size;
            }
            unsigned type = section.flags & SECTION_TYPE;
            if (type == S_MOD_INIT_FUNC_POINTERS || type == S_MOD_TERM_FUNC_POINTERS ||
                type == S_INIT_FUNC_OFFSETS ||
                (type >= S_THREAD_LOCAL_REGULAR && type <= S_THREAD_LOCAL_INIT_FUNCTION_POINTERS))
                fail("initializers, terminators and thread-local storage are unsupported");
        }
        segments.push_back(s);
    }

    uint8_t *slot(unsigned index, uint64_t offset) {
        if (index >= segments.size())
            fail("invalid fixup segment");
        const auto &s = segments[index];
        if (!(s.initprot & PROT_WRITE) || offset > s.vmsize || s.vmsize - offset < sizeof(uintptr_t))
            fail("fixup outside writable data");
        return memory + (s.vmaddr - base) + offset;
    }

    void bind(bool lazy) {
        Error error = Error::success();
        for (const auto &item : lazy ? obj.lazyBindTable(error) : obj.bindTable(error)) {
            int ordinal = item.ordinal();
            // Lazy streams default to pointers and often omit SET_TYPE_IMM.
            bool implicit_pointer = lazy && item.typeName() == "unknown";
            if (ordinal < 1 || static_cast<size_t>(ordinal) > libraries.size() ||
                (!implicit_pointer && item.typeName() != "pointer"))
                fail(Twine("unsupported binding for ") + item.symbolName() + " type=" +
                     item.typeName() + " ordinal=" + Twine(ordinal));
            auto library = libraries[ordinal - 1];
            auto symbol = item.symbolName();
            uintptr_t address = resolve(library, symbol);
            if (!address && !(item.flags() & BIND_SYMBOL_FLAGS_WEAK_IMPORT))
                fail(Twine("missing import: ") + library + " " + symbol);
            if (address)
                address += item.addend();
            std::memcpy(slot(item.segmentIndex(), item.segmentOffset()), &address, sizeof(address));
        }
        if (error)
            fail(toString(std::move(error)));
    }

    void load() {
        void *mapping = mmap(nullptr, end - base, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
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
        bind(false);
        bind(true); // Resolve lazy pointers eagerly, before any code runs.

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
    auto buffer = llvm::MemoryBuffer::getFile(argv[1], false);
    if (!buffer)
        fail(buffer.getError().message());
    auto file = llvm::object::ObjectFile::createObjectFile((*buffer)->getMemBufferRef());
    if (!file)
        fail(llvm::toString(file.takeError()));
    auto *macho = llvm::dyn_cast<llvm::object::MachOObjectFile>(file->get());
    if (!macho)
        fail("expected a thin x86_64 Mach-O");
    Image image(*macho);
    image.parse();
    image.load();
    using Main = int (*)(int, char **, char **, char **);
    auto guest = reinterpret_cast<Main>(image.memory + image.entry);
    char *apple[] = {argv[1], nullptr};
    return guest(argc - 1, argv + 1, environ, apple);
}
