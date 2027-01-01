#include "unwind_macho.h"

#include "loader.h"

#include <dlfcn.h>
#include <exception>
#include <map>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include <cstdint>
#include <cstdlib>
#include <cstring>

extern "C" void __register_frame(const void *begin);
extern "C" void __deregister_frame(const void *begin);

namespace guest_unwind {
namespace {

// Apple compact unwind x86_64 constants (mach-o/compact_unwind_encoding.h).
constexpr uint32_t kUnwindHasLsda = 0x40000000u;
constexpr uint32_t kUnwindPersonalityMask = 0x30000000u;
constexpr uint32_t kUnwindX86_64ModeMask = 0x0f000000u;
constexpr uint32_t kModeRbpFrame = 0x01000000u;
constexpr uint32_t kModeStackImmd = 0x02000000u;
constexpr uint32_t kModeStackInd = 0x03000000u;
constexpr uint32_t kModeDwarf = 0x04000000u;

constexpr uint32_t kPageKindRegular = 2;
constexpr uint32_t kPageKindCompressed = 3;
constexpr uint32_t kUnwindSectionVersion = 1;

// DWARF CFA opcodes used in synthesized CIE/FDE instructions.
constexpr uint8_t kDwCfaDefCfa = 0x0c;
constexpr uint8_t kDwCfaOffsetExtendedSf = 0x11;

// DWARF register numbers on x86_64: RBX=3, RBP=6, RSP=7, R12..R15=12..15, RIP=16.
uint32_t dwarf_reg_from_compact(uint32_t compact_reg) {
    switch (compact_reg) {
    case 1: return 3;   // RBX
    case 2: return 12;  // R12
    case 3: return 13;  // R13
    case 4: return 14;  // R14
    case 5: return 15;  // R15
    case 6: return 6;   // RBP
    default: return 0;  // NONE or invalid
    }
}

void emit_u32(std::vector<uint8_t> &out, uint32_t v) {
    for (unsigned i = 0; i < 4; ++i)
        out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
}

void emit_u64(std::vector<uint8_t> &out, uint64_t v) {
    for (unsigned i = 0; i < 8; ++i)
        out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
}

void emit_uleb(std::vector<uint8_t> &out, uint64_t v) {
    do {
        uint8_t byte = static_cast<uint8_t>(v & 0x7f);
        v >>= 7;
        if (v)
            byte |= 0x80;
        out.push_back(byte);
    } while (v);
}

void emit_sleb(std::vector<uint8_t> &out, int64_t v) {
    bool more = true;
    while (more) {
        uint8_t byte = static_cast<uint8_t>(v & 0x7f);
        const bool sign = (byte & 0x40) != 0;
        v >>= 7;
        if ((v == 0 && !sign) || (v == -1 && sign))
            more = false;
        else
            byte |= 0x80;
        out.push_back(byte);
    }
}

void emit_offset_sf(std::vector<uint8_t> &out, uint32_t dwarf_reg, int64_t factor) {
    // DW_CFA_offset_extended_sf: value address = CFA + factor * data_alignment_factor
    // (data_alignment_factor = -8 in our CIEs).
    out.push_back(kDwCfaOffsetExtendedSf);
    emit_uleb(out, dwarf_reg);
    emit_sleb(out, factor);
}

void emit_def_cfa(std::vector<uint8_t> &out, uint32_t dwarf_reg, uint64_t byte_offset) {
    out.push_back(kDwCfaDefCfa);
    emit_uleb(out, dwarf_reg);
    emit_uleb(out, byte_offset);
}

template <typename F>
F load_fn_symbol(void *handle, const char *name) {
    void *p = handle ? dlsym(handle, name) : nullptr;
    F fn = nullptr;
    static_assert(sizeof(fn) == sizeof(p), "function pointer size mismatch");
    std::memcpy(&fn, &p, sizeof(fn));
    return fn;
}

void *stdcxx_handle() {
    static void *handle = dlopen("libstdc++.so.6", RTLD_NOW | RTLD_LOCAL);
    return handle;
}

void *gcc_handle() {
    static void *handle = dlopen("libgcc_s.so.1", RTLD_NOW | RTLD_LOCAL);
    return handle;
}

struct Reader {
    const uint8_t *data;
    size_t size;

    bool u8(size_t off, uint8_t &v) const {
        if (off >= size)
            return false;
        v = data[off];
        return true;
    }
    bool u16(size_t off, uint16_t &v) const {
        if (off > size || size - off < 2)
            return false;
        v = static_cast<uint16_t>(data[off]) |
            (static_cast<uint16_t>(data[off + 1]) << 8);
        return true;
    }
    bool u32(size_t off, uint32_t &v) const {
        if (off > size || size - off < 4)
            return false;
        v = static_cast<uint32_t>(data[off]) |
            (static_cast<uint32_t>(data[off + 1]) << 8) |
            (static_cast<uint32_t>(data[off + 2]) << 16) |
            (static_cast<uint32_t>(data[off + 3]) << 24);
        return true;
    }
};

struct CieKey {
    uintptr_t personality = 0; // 0 = no personality
    bool has_lsda = false;
    bool operator<(const CieKey &o) const {
        return std::tie(personality, has_lsda) < std::tie(o.personality, o.has_lsda);
    }
};

struct FdeSpec {
    CieKey key;
    uint64_t start = 0;  // runtime address
    uint64_t range = 0;  // byte range
    uint64_t lsda = 0;   // runtime address (0 when !key.has_lsda)
    std::vector<uint8_t> cfi;
};

// Decompress Lehmer-code register permutation (CompactUnwinder_x86_64).
bool decode_permutation(uint32_t reg_count, uint32_t perm, uint32_t out_regs[6]) {
    if (reg_count > 6)
        return false;
    uint32_t permunreg[6] = {};
    switch (reg_count) {
    case 6:
        permunreg[0] = perm / 120; perm -= permunreg[0] * 120;
        permunreg[1] = perm / 24; perm -= permunreg[1] * 24;
        permunreg[2] = perm / 6; perm -= permunreg[2] * 6;
        permunreg[3] = perm / 2; perm -= permunreg[3] * 2;
        permunreg[4] = perm;
        break;
    case 5:
        permunreg[0] = perm / 120; perm -= permunreg[0] * 120;
        permunreg[1] = perm / 24; perm -= permunreg[1] * 24;
        permunreg[2] = perm / 6; perm -= permunreg[2] * 6;
        permunreg[3] = perm / 2; perm -= permunreg[3] * 2;
        permunreg[4] = perm;
        break;
    case 4:
        permunreg[0] = perm / 60; perm -= permunreg[0] * 60;
        permunreg[1] = perm / 12; perm -= permunreg[1] * 12;
        permunreg[2] = perm / 3; perm -= permunreg[2] * 3;
        permunreg[3] = perm;
        break;
    case 3:
        permunreg[0] = perm / 20; perm -= permunreg[0] * 20;
        permunreg[1] = perm / 4; perm -= permunreg[1] * 4;
        permunreg[2] = perm;
        break;
    case 2:
        permunreg[0] = perm / 5; perm -= permunreg[0] * 5;
        permunreg[1] = perm;
        break;
    case 1:
        permunreg[0] = perm;
        break;
    default:
        break;
    }
    bool used[7] = {};
    for (uint32_t i = 0; i < reg_count; ++i) {
        uint32_t renum = 0;
        bool found = false;
        for (int u = 1; u < 7; ++u) {
            if (!used[u]) {
                if (renum == permunreg[i]) {
                    out_regs[i] = static_cast<uint32_t>(u);
                    used[u] = true;
                    found = true;
                    break;
                }
                ++renum;
            }
        }
        if (!found)
            return false;
    }
    return true;
}

struct CfaRuleResult {
    std::vector<uint8_t> cfi;
};

bool build_cfi_for_encoding(uint32_t enc, const uint8_t *image_mem,
                            uint64_t image_size, uint64_t func_offset,
                            CfaRuleResult &out, std::string &err) {
    const uint32_t mode = enc & kUnwindX86_64ModeMask;
    auto &cfi = out.cfi;

    if (mode == kModeRbpFrame) {
        const uint64_t saved_off_units = (enc >> 16) & 0xff; // 8-byte units below RBP
        const uint32_t rloc = enc & 0x7fff;
        // CFA = RBP + 16.
        emit_def_cfa(cfi, 6, 16);
        // Saved RBP at [RBP] = CFA - 16 -> factor (+2)*(-8) = -16.
        emit_offset_sf(cfi, 6, 2);
        // Return address at CFA - 8 (also in CIE, kept explicit).
        cfi.push_back(0x90); // DW_CFA_offset for RIP (reg 16)
        emit_uleb(cfi, 1);
        for (unsigned i = 0; i < 5; ++i) {
            const uint32_t reg_code = (rloc >> (3 * i)) & 7;
            if (reg_code == 0)
                continue;
            const uint32_t dreg = dwarf_reg_from_compact(reg_code);
            // Compact RBP frames only save RBX, R12..R15 in these 5 slots.
            if (reg_code == 6 || dreg == 0) {
                err = "RBP frame encodes RBP/invalid register in saved slot";
                return false;
            }
            // Slot address = RBP - 8*saved_off_units + 8*i = CFA - 16 - 8*off + 8*i.
            const int64_t factor = static_cast<int64_t>(2 + saved_off_units) -
                                   static_cast<int64_t>(i);
            emit_offset_sf(cfi, dreg, factor);
        }
        return true;
    }

    if (mode == kModeStackImmd || mode == kModeStackInd) {
        uint64_t stack_size = 0;
        const uint64_t encoded_off = (enc >> 16) & 0xff;
        const uint32_t stack_adjust = (enc >> 13) & 7;
        const uint32_t reg_count = (enc >> 10) & 7;
        const uint32_t perm = enc & 0x3ff;
        if (reg_count > 6) {
            err = "frameless compact unwind has invalid register count";
            return false;
        }
        if (mode == kModeStackImmd) {
            stack_size = encoded_off * 8;
        } else {
            // STACK_IND: encoded_off is the byte offset from function start to
            // the imm32 field of `sub rsp, imm32` (48 81 ec <imm32>).
            if (func_offset + encoded_off + 4 > image_size || encoded_off < 3) {
                err = "STACK_IND imm32 offset outside image";
                return false;
            }
            const uint8_t *p = image_mem + func_offset + encoded_off;
            if (p[-3] != 0x48 || p[-2] != 0x81 || p[-1] != 0xec) {
                err = "STACK_IND target is not 'sub rsp, imm32' (48 81 ec)";
                return false;
            }
            int32_t imm32 = 0;
            std::memcpy(&imm32, p, sizeof(imm32));
            if (imm32 < 0) {
                err = "STACK_IND has negative stack adjustment";
                return false;
            }
            stack_size = static_cast<uint64_t>(imm32) + 8ull * stack_adjust;
        }
        if (stack_size == 0 || stack_size > (64ull * 1024 * 1024)) {
            err = "frameless compact unwind stack size out of range";
            return false;
        }
        uint32_t saved_regs[6] = {};
        if (!decode_permutation(reg_count, perm, saved_regs)) {
            err = "invalid frameless register permutation";
            return false;
        }
        // CFA = RSP + stack_size; return address at CFA - 8.
        emit_def_cfa(cfi, 7, stack_size);
        cfi.push_back(0x90);
        emit_uleb(cfi, 1);
        for (uint32_t i = 0; i < reg_count; ++i) {
            const uint32_t dreg = dwarf_reg_from_compact(saved_regs[i]);
            if (dreg == 0) {
                err = "frameless encoding saved unknown register";
                return false;
            }
            // Saved slot i at CFA - 8*(reg_count + 1 - i).
            emit_offset_sf(cfi, dreg, static_cast<int64_t>(reg_count + 1 - i));
        }
        return true;
    }

    if (mode == kModeDwarf) {
        err = "compact unwind MODE_DWARF entry requires non-emitted FDE";
        return false;
    }
    err = "unsupported compact unwind mode in __unwind_info";
    return false;
}

bool build_eh_frame_for_image(guest_macho::Image *image,
                             std::vector<uint8_t> &out_eh, uint64_t &fde_count,
                             std::string &err) {
    const guest_macho::SectionRecord *uw_sec = nullptr;
    for (const auto &s : image->sections) {
        if (s.sectname == "__unwind_info") {
            uw_sec = &s;
            break;
        }
    }
    fde_count = 0;
    if (!uw_sec || uw_sec->size == 0)
        return true; // Nothing in compact unwind; no FDEs to register.

    const uint64_t image_size = image->end - image->base;
    const uint64_t uw_off = uw_sec->addr - image->base;
    if (uw_off > image_size || uw_sec->size > image_size - uw_off) {
        err = "__unwind_info section outside image mapping";
        return false;
    }
    const auto *uw_base = image->memory + uw_off;
    Reader r{uw_base, static_cast<size_t>(uw_sec->size)};

    uint32_t version = 0, ce_off = 0, ce_count = 0, p_off = 0, p_count = 0,
             idx_off = 0, idx_count = 0;
    if (!r.u32(0, version) || !r.u32(4, ce_off) || !r.u32(8, ce_count) ||
        !r.u32(12, p_off) || !r.u32(16, p_count) || !r.u32(20, idx_off) ||
        !r.u32(24, idx_count)) {
        err = "truncated __unwind_info header";
        return false;
    }
    if (version != kUnwindSectionVersion) {
        err = "unsupported __unwind_info version (expected 1)";
        return false;
    }
    if (ce_count > r.size / 4 || ce_off > r.size || ce_count * 4 > r.size - ce_off ||
        p_count > r.size / 4 || p_off > r.size || p_count * 4 > r.size - p_off ||
        idx_count == 0 || idx_count > r.size / 12 || idx_off > r.size ||
        idx_count * 12 > r.size - idx_off) {
        err = "out-of-bounds __unwind_info header array range";
        return false;
    }

    struct TopIdx { uint32_t func_off, page_off, lsda_off; };
    std::vector<TopIdx> top(idx_count);
    for (uint32_t i = 0; i < idx_count; ++i) {
        if (!r.u32(idx_off + 12 * i, top[i].func_off) ||
            !r.u32(idx_off + 12 * i + 4, top[i].page_off) ||
            !r.u32(idx_off + 12 * i + 8, top[i].lsda_off)) {
            err = "truncated __unwind_info index entry";
            return false;
        }
    }

    // Entries collected as (start_off, end_off, encoding, lsda_off, personality, has_pers).
    struct RawEntry {
        uint32_t start_off, end_off, enc, lsda_off;
        uintptr_t personality;
        bool has_pers;
    };
    std::vector<RawEntry> entries;

    for (uint32_t k = 0; k + 1 < idx_count; ++k) {
        const uint32_t next_func_off = top[k + 1].func_off;
        if (top[k].page_off == 0) {
            if (top[k].func_off != next_func_off) {
                err = "index entry has zero page offset with nonempty range";
                return false;
            }
            continue;
        }
        if (top[k].page_off > r.size || r.size - top[k].page_off < 8) {
            err = "second level page header out of bounds";
            return false;
        }
        const size_t pg = top[k].page_off;
        uint32_t kind = 0;
        uint16_t epo = 0, ec = 0;
        if (!r.u32(pg, kind) || !r.u16(pg + 4, epo) || !r.u16(pg + 6, ec)) {
            err = "truncated second level page header";
            return false;
        }
        // LSDA index array for this page runs from top[k].lsda_off to top[k+1].lsda_off.
        if (top[k].lsda_off > top[k + 1].lsda_off ||
            top[k + 1].lsda_off > r.size ||
            (top[k + 1].lsda_off - top[k].lsda_off) % 8 != 0) {
            err = "invalid LSDA index array bounds";
            return false;
        }

        struct PageEnt { uint32_t start_off; uint32_t enc; };
        std::vector<PageEnt> page_ents;
        if (kind == kPageKindRegular) {
            if (size_t(epo) > r.size - pg ||
                size_t(ec) > (r.size - pg - epo) / 8) {
                err = "regular second level entries out of bounds";
                return false;
            }
            page_ents.reserve(ec);
            for (uint16_t j = 0; j < ec; ++j) {
                uint32_t fo = 0, enc = 0;
                const size_t eo = pg + epo + size_t(j) * 8;
                if (!r.u32(eo, fo) || !r.u32(eo + 4, enc)) {
                    err = "truncated regular entry";
                    return false;
                }
                page_ents.push_back({fo, enc});
            }
        } else if (kind == kPageKindCompressed) {
            uint16_t encpo = 0, encc = 0;
            if (!r.u16(pg + 8, encpo) || !r.u16(pg + 10, encc)) {
                err = "truncated compressed page header";
                return false;
            }
            if (size_t(epo) > r.size - pg ||
                size_t(ec) > (r.size - pg - epo) / 4 ||
                size_t(encpo) > r.size - pg ||
                size_t(encc) > (r.size - pg - encpo) / 4) {
                err = "compressed second level arrays out of bounds";
                return false;
            }
            page_ents.reserve(ec);
            for (uint16_t j = 0; j < ec; ++j) {
                uint32_t ent = 0;
                if (!r.u32(pg + epo + size_t(j) * 4, ent)) {
                    err = "truncated compressed entry";
                    return false;
                }
                const uint32_t rel_fo = ent & 0x00ffffffu;
                const uint32_t eidx = (ent >> 24) & 0xff;
                if (rel_fo > 0xffffffffu - top[k].func_off) {
                    err = "compressed function offset overflow";
                    return false;
                }
                uint32_t enc = 0;
                if (eidx < ce_count) {
                    if (!r.u32(ce_off + size_t(eidx) * 4, enc)) {
                        err = "common encoding index out of range";
                        return false;
                    }
                } else {
                    const uint32_t local_idx = eidx - ce_count;
                    if (local_idx >= encc ||
                        !r.u32(pg + encpo + size_t(local_idx) * 4, enc)) {
                        err = "page encoding index out of range";
                        return false;
                    }
                }
                page_ents.push_back({top[k].func_off + rel_fo, enc});
            }
        } else {
            err = "unknown second level page kind in __unwind_info";
            return false;
        }

        // Sanity: page entries must be sorted and cover ascending starts.
        for (size_t j = 0; j < page_ents.size(); ++j) {
            const uint32_t fo = page_ents[j].start_off;
            uint32_t end_fo = 0;
            if (j + 1 < page_ents.size()) {
                end_fo = page_ents[j + 1].start_off;
            } else {
                end_fo = next_func_off;
            }
            if (end_fo <= fo) {
                err = "non-monotonic function offsets in second level page";
                return false;
            }
            const uint32_t enc = page_ents[j].enc;
            uint32_t lsda_off = 0;
            bool has_lsda = (enc & kUnwindHasLsda) != 0;
            if (has_lsda) {
                bool found_lsda = false;
                for (uint32_t q = top[k].lsda_off; q < top[k + 1].lsda_off; q += 8) {
                    uint32_t lfo = 0, loff = 0;
                    if (!r.u32(q, lfo) || !r.u32(q + 4, loff)) {
                        err = "truncated LSDA index entry";
                        return false;
                    }
                    if (lfo == fo) {
                        lsda_off = loff;
                        found_lsda = true;
                        break;
                    }
                }
                if (!found_lsda) {
                    err = "HAS_LSDA set but function missing from LSDA index";
                    return false;
                }
                if (lsda_off >= image_size) {
                    err = "LSDA offset outside image mapping";
                    return false;
                }
            }

            uintptr_t personality = 0;
            bool has_pers = false;
            const uint32_t pidx = (enc & kUnwindPersonalityMask) >> 28;
            if (pidx != 0) {
                const uint32_t zero_based = pidx - 1;
                if (zero_based >= p_count) {
                    err = "personality index exceeds personality array count";
                    return false;
                }
                uint32_t delta_u32 = 0;
                if (!r.u32(p_off + size_t(zero_based) * 4, delta_u32)) {
                    err = "truncated personality array entry";
                    return false;
                }
                const int32_t delta = static_cast<int32_t>(delta_u32);
                const int64_t slot_off = static_cast<int64_t>(delta);
                if (slot_off < 0 || uint64_t(slot_off) + sizeof(uintptr_t) > image_size) {
                    err = "personality slot offset outside image mapping";
                    return false;
                }
                uintptr_t pers_fn = 0;
                std::memcpy(&pers_fn, image->memory + uint64_t(slot_off),
                            sizeof(pers_fn));
                if (pers_fn == 0) {
                    err = "personality function pointer is null (unbound import?)";
                    return false;
                }
                personality = pers_fn;
                has_pers = true;
            }
            entries.push_back({fo, end_fo, enc, lsda_off, personality, has_pers});
        }
    }

    std::vector<FdeSpec> fde_specs;
    for (const auto &e : entries) {
        if (e.enc == 0)
            continue; // Explicit no-unwind-info entry in compact table.
        if (e.end_off <= e.start_off)
            continue;
        const uint64_t func_off64 = e.start_off;
        if (uint64_t(e.end_off) > image_size || func_off64 >= image_size) {
            err = "function range outside mapped image";
            return false;
        }
        const uint64_t start_rt = reinterpret_cast<uintptr_t>(image->memory) + func_off64;
        const uint64_t range = uint64_t(e.end_off) - func_off64;
        if (!image->in_exec_segment(start_rt) ||
            !image->in_exec_segment(start_rt + range - 1)) {
            // Ranges in __unwind_info are limited to __text; reject if outside exec.
            err = "compact unwind function range outside executable segment";
            return false;
        }

        FdeSpec spec;
        spec.key.personality = e.has_pers ? e.personality : 0;
        spec.key.has_lsda = (e.enc & kUnwindHasLsda) != 0;
        spec.start = start_rt;
        spec.range = range;
        spec.lsda = spec.key.has_lsda
                        ? reinterpret_cast<uintptr_t>(image->memory) + e.lsda_off
                        : 0;
        CfaRuleResult res;
        if (!build_cfi_for_encoding(e.enc, image->memory, image_size,
                                    func_off64, res, err)) {
            err = image->rel_path + ": " + err;
            return false;
        }
        spec.cfi = std::move(res.cfi);
        fde_specs.push_back(std::move(spec));
    }

    if (fde_specs.empty())
        return true;

    // Group FDEs by CIE key so CIEs can be placed before FDEs.
    std::set<CieKey> key_set;
    for (const auto &f : fde_specs)
        key_set.insert(f.key);
    std::vector<CieKey> keys(key_set.begin(), key_set.end());

    out_eh.clear();
    std::map<CieKey, size_t> cie_offsets;

    for (const auto &key : keys) {
        const size_t cie_start = out_eh.size();
        std::vector<uint8_t> body; // bytes after CIE_id
        body.push_back(1);         // DWARF CIE version 1
        if (key.personality && key.has_lsda) {
            const char aug[] = "zPLR";
            body.insert(body.end(), aug, aug + sizeof(aug));
        } else if (key.personality) {
            const char aug[] = "zPR";
            body.insert(body.end(), aug, aug + sizeof(aug));
        } else if (key.has_lsda) {
            const char aug[] = "zLR";
            body.insert(body.end(), aug, aug + sizeof(aug));
        } else {
            const char aug[] = "zR";
            body.insert(body.end(), aug, aug + sizeof(aug));
        }
        emit_uleb(body, 1);  // code_alignment_factor = 1
        emit_sleb(body, -8); // data_alignment_factor = -8
        emit_uleb(body, 16); // return_address_register = 16 (RIP)

        std::vector<uint8_t> aug_data;
        if (key.personality) {
            aug_data.push_back(0x00); // 'P' encoding = DW_EH_PE_absptr
            emit_u64(aug_data, static_cast<uint64_t>(key.personality));
        }
        if (key.has_lsda)
            aug_data.push_back(0x00); // 'L' encoding = DW_EH_PE_absptr
        aug_data.push_back(0x00); // 'R' encoding = DW_EH_PE_absptr
        emit_uleb(body, aug_data.size());
        body.insert(body.end(), aug_data.begin(), aug_data.end());

        // Initial CIE rules: CFA = RSP + 8, RIP = [CFA - 8].
        emit_def_cfa(body, 7, 8);
        body.push_back(0x90);
        emit_uleb(body, 1);

        // length field covers CIE_id (4 bytes) + body. Pad entry to 8 bytes.
        const size_t unpadded_total = 4 + 4 + body.size();
        const size_t padded_total = (unpadded_total + 7) & ~size_t(7);
        body.resize(body.size() + (padded_total - unpadded_total), 0x00);

        emit_u32(out_eh, static_cast<uint32_t>(4 + body.size()));
        emit_u32(out_eh, 0); // CIE_id = 0
        out_eh.insert(out_eh.end(), body.begin(), body.end());
        cie_offsets.emplace(key, cie_start);
    }

    for (const auto &f : fde_specs) {
        std::vector<uint8_t> body; // CIE_pointer + header + FDE aug + CFI
        emit_u32(body, 0); // placeholder CIE_pointer
        emit_u64(body, f.start);
        emit_u64(body, f.range);
        if (f.key.has_lsda) {
            emit_uleb(body, 8); // LSDA pointer size for absptr encoding
            emit_u64(body, f.lsda);
        } else {
            emit_uleb(body, 0); // empty FDE augmentation data
        }
        body.insert(body.end(), f.cfi.begin(), f.cfi.end());
        while ((4 + body.size()) % 8 != 0)
            body.push_back(0x00);

        const size_t cie_start = cie_offsets.at(f.key);
        const size_t field_pos = out_eh.size() + 4; // after FDE length u32
        const uint64_t cie_ptr64 = static_cast<uint64_t>(field_pos) - static_cast<uint64_t>(cie_start);
        if (cie_ptr64 == 0 || cie_ptr64 > 0xffffffffull) {
            err = "internal CIE pointer offset overflow";
            return false;
        }
        const uint32_t cie_ptr = static_cast<uint32_t>(cie_ptr64);
        for (unsigned i = 0; i < 4; ++i)
            body[i] = static_cast<uint8_t>((cie_ptr >> (8 * i)) & 0xff);

        emit_u32(out_eh, static_cast<uint32_t>(body.size()));
        out_eh.insert(out_eh.end(), body.begin(), body.end());
    }
    emit_u32(out_eh, 0); // .eh_frame zero-length terminator
    fde_count = fde_specs.size();
    return true;
}

struct ImageRegistration {
    void *eh_block = nullptr; // malloc'd buffer passed to __register_frame
    uint64_t fde_count = 0;
};

std::mutex g_reg_mu;
std::unordered_map<const guest_macho::Image *, ImageRegistration> g_regs;

} // namespace

bool register_image(guest_macho::Image *image, std::string &err) {
    if (!image) {
        err = "null Image";
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(g_reg_mu);
        if (g_regs.find(image) != g_regs.end())
            return true; // Idempotent for already registered images.
    }

    std::vector<uint8_t> eh;
    uint64_t fde_count = 0;
    err.clear();
    if (!build_eh_frame_for_image(image, eh, fde_count, err))
        return false;
    if (fde_count == 0 || eh.empty())
        return true;

    // Allocate 8-byte-aligned, process-lifetime storage for CIE/FDE bytes.
    void *mem = std::malloc(eh.size() + 8);
    if (!mem) {
        err = "out of memory allocating synthesized .eh_frame";
        return false;
    }
    std::memcpy(mem, eh.data(), eh.size());
    std::memset(static_cast<uint8_t *>(mem) + eh.size(), 0, 8);

    // Re-check map under lock in case two threads raced on same Image*.
    std::lock_guard<std::mutex> lock(g_reg_mu);
    if (g_regs.find(image) != g_regs.end()) {
        std::free(mem);
        return true;
    }
    __register_frame(mem);
    g_regs.emplace(image, ImageRegistration{mem, fde_count});
    return true;
}

bool register_images_for_program(const std::vector<guest_macho::Image *> &images,
                                 std::string &err) {
    for (auto *img : images) {
        if (!register_image(img, err))
            return false;
    }
    return true;
}

void unregister_image(guest_macho::Image *image) {
    if (!image)
        return;
    std::lock_guard<std::mutex> lock(g_reg_mu);
    auto it = g_regs.find(image);
    if (it == g_regs.end())
        return;
    void *mem = it->second.eh_block;
    g_regs.erase(it);
    // Deregister while libgcc still owns object struct (uses mem[0] length != 0).
    __deregister_frame(mem);
    std::free(mem);
}

uint64_t registered_fde_count(const guest_macho::Image *image) {
    std::lock_guard<std::mutex> lock(g_reg_mu);
    auto it = g_regs.find(image);
    return it == g_regs.end() ? 0 : it->second.fde_count;
}

namespace abi {

void *cxa_allocate_exception(std::size_t size) {
    using Fn = void *(*)(std::size_t);
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_allocate_exception");
    return fn(size);
}

void cxa_free_exception(void *ptr) {
    using Fn = void (*)(void *);
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_free_exception");
    fn(ptr);
}

void cxa_throw(void *ex, void *tinfo, void (*dest)(void *)) {
    using Fn = void (*)(void *, void *, void (*)(void *));
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_throw");
    fn(ex, tinfo, dest);
    std::abort(); // __cxa_throw never returns.
}

void cxa_rethrow() {
    using Fn = void (*)();
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_rethrow");
    fn();
    std::abort();
}

void *cxa_begin_catch(void *ex) {
    using Fn = void *(*)(void *);
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_begin_catch");
    return fn(ex);
}

void cxa_end_catch() {
    using Fn = void (*)();
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__cxa_end_catch");
    fn();
}

void unwind_resume(void *ex) {
    using Fn = void (*)(void *);
    static Fn fn = load_fn_symbol<Fn>(gcc_handle(), "_Unwind_Resume");
    fn(ex);
    std::abort();
}

int gxx_personality_v0(int version, int actions, std::uint64_t exception_class,
                       void *exception_object, void *context) {
    using Fn = int (*)(int, int, std::uint64_t, void *, void *);
    static Fn fn = load_fn_symbol<Fn>(stdcxx_handle(), "__gxx_personality_v0");
    return fn(version, actions, exception_class, exception_object, context);
}

void std_terminate() {
    std::terminate();
}

} // namespace abi

std::uintptr_t abi_data_address(const char *macho_symbol) {
    if (!macho_symbol || macho_symbol[0] != '_' || macho_symbol[1] != '_')
        return 0;
    static std::mutex mu;
    static std::map<std::string, std::uintptr_t> cache;
    std::lock_guard<std::mutex> lock(mu);
    const auto it = cache.find(macho_symbol);
    if (it != cache.end())
        return it->second;
    std::uintptr_t addr = 0;
    // Strip single Mach-O underscore: "__ZTIi" -> "_ZTIi".
    void *p = stdcxx_handle() ? dlsym(stdcxx_handle(), macho_symbol + 1) : nullptr;
    if (p)
        addr = reinterpret_cast<std::uintptr_t>(p);
    cache.emplace(macho_symbol, addr);
    return addr;
}

} // namespace guest_unwind

namespace guest_unwind {
namespace {
struct HookInstaller {
    HookInstaller() {
        register_images_hook = &register_images_for_program;
        unregister_image_hook = &unregister_image;
    }
    ~HookInstaller() {
        if (register_images_hook == &register_images_for_program)
            register_images_hook = nullptr;
        if (unregister_image_hook == &unregister_image)
            unregister_image_hook = nullptr;
    }
} g_hook_installer;
} // namespace
} // namespace guest_unwind
