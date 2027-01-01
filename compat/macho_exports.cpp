#include "macho_exports.h"
#include <llvm/ADT/StringExtras.h>
#include <llvm/Object/MachO.h>

namespace guest_macho {
llvm::Expected<Exports> read_exports(const llvm::object::MachOObjectFile &obj, size_t library_count) {
    using namespace llvm;
    using namespace llvm::MachO;

    if (!obj.is64Bit() || !(obj.getHeader64().flags & MH_TWOLEVEL))
        return createStringError("expected a two-level 64-bit Mach-O for exports");

    Exports result;
    Error error = Error::success();
    for (const auto &entry : obj.exports(error)) {
        if (error)
            return error;

        uint64_t flags = entry.flags();
        bool weak = flags & EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION;
        constexpr uint64_t supported = EXPORT_SYMBOL_FLAGS_WEAK_DEFINITION |
                                      EXPORT_SYMBOL_FLAGS_REEXPORT |
                                      EXPORT_SYMBOL_FLAGS_KIND_THREAD_LOCAL;
        if (flags & ~supported)
            return createStringError("unsupported export flags 0x" + utohexstr(flags) +
                                     " for symbol " + entry.name());
        // Kind THREAD_LOCAL (0x01) names a TLV descriptor in __thread_vars;
        // combining it with REEXPORT or ABSOLUTE is not a valid local definition.
        if ((flags & EXPORT_SYMBOL_FLAGS_KIND_THREAD_LOCAL) &&
            (flags & EXPORT_SYMBOL_FLAGS_REEXPORT))
            return createStringError("thread-local re-export flags unsupported for " + entry.name());

        StringRef name = entry.name();
        if (name.empty())
            return createStringError("export trie contains an empty symbol name");

        auto key = name.str();
        if (result.definitions.count(key) || result.reexports.count(key))
            return createStringError("duplicate export symbol: " + name);
        if (flags & EXPORT_SYMBOL_FLAGS_REEXPORT) {
            uint64_t ordinal = entry.other();
            if (!ordinal || ordinal > library_count)
                return createStringError("invalid re-export ordinal for " + name);
            result.reexports.emplace(std::move(key), Reexport{ordinal, entry.otherName().str(), weak});
        } else {
            result.definitions.emplace(std::move(key), Export{entry.address(), weak});
        }
    }
    if (error)
        return error;
    return result;
}
} // namespace guest_macho
