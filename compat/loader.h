#pragma once
#include "macho_exports.h"
#include "macho_path.h"
#include <llvm/ADT/ArrayRef.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/ADT/Twine.h>
#include <llvm/Object/MachO.h>
#include <llvm/Object/ObjectFile.h>
#include <llvm/Support/Error.h>
#include <llvm/Support/FileSystem/UniqueID.h>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace guest_macho {

enum class LoadStage {
    ParseId = 0,
    PathsBudget = 1,
    DependencyGraph = 2,
    MapRelocate = 3,
    Bind = 4,
    TablesTls = 5,
    MetadataRuntime = 6,
};
const char *stage_name(LoadStage stage);

// Exception thrown by loader code on rejection. macho-run converts it to
// "macho-run: <message>\n" and exit status 126 (matching D8 CLI behavior).
class LoadFailure : public std::exception {
public:
    LoadFailure(LoadStage stage, std::string code, std::string message,
                std::string image = {}, std::string library = {},
                std::string symbol = {}, int ordinal = 0,
                std::string strength = "strong");
    const char *what() const noexcept override { return message.c_str(); }
    LoadStage stage;
    std::string code;
    std::string message; // single line, without "macho-run: " prefix
    std::string image;   // relative path of failing image when known
    std::string library; // install name when applicable
    std::string symbol;  // import/export symbol when applicable
    int ordinal;         // 1-based library ordinal when applicable, else 0
    std::string strength; // "strong", "weak", "unknown"
};

using Initializer = void (*)(int, char **, char **, char **);
using WeakDefinitions = std::map<std::string, uintptr_t>;

struct SectionRecord {
    uint64_t addr = 0, size = 0, offset = 0;
    uint64_t seg_vmaddr = 0, seg_vmsize = 0, seg_filesize = 0, seg_fileoff = 0;
    uint32_t flags = 0, align = 0;
    int initprot = 0;
    size_t seg_index = 0;
    std::string sectname, segname;
    uint32_t type() const { return flags & llvm::MachO::SECTION_TYPE; }
};

struct InitializerTable {
    uint64_t offset = 0, size = 0, stride = 0; // offset relative to preferred base
};

struct ImportStats {
    uint64_t strong_bound = 0;
    uint64_t weak_bound = 0;
    uint64_t weak_null = 0;
    uint64_t strong_import_entries = 0; // strong import slots attempted (before failure count)
};

struct Image {
    struct Dependency {
        std::string name;
        bool weak = false, builtin = false, reexport = false;
        Image *image = nullptr;
    };

    // The object and its backing buffer own all load-command StringRefs.
    llvm::object::OwningBinary<llvm::object::ObjectFile> file;
    llvm::object::MachOObjectFile &obj;
    std::vector<llvm::MachO::segment_command_64> segments;
    std::vector<SectionRecord> sections;
    std::vector<InitializerTable> initializer_tables;
    std::vector<InitializerTable> terminator_tables;
    std::vector<InitializerTable> tls_descriptor_tables; // S_THREAD_LOCAL_VARIABLES (stride 24)
    std::vector<Dependency> libraries;
    std::vector<std::string> rpaths;
    std::string install_name;
    guest_macho::Exports exports;
    uint64_t base = 0, end = 0, entry = 0;
    uint64_t text_offset = 0, text_size = 0;
    uint8_t *memory = nullptr;
    size_t index = 0, low = 0;
    bool on_stack = false;
    bool tls_flag = false;
    std::string resolved_path; // real path on disk
    std::string rel_path;      // path relative to main executable directory (deterministic)
    ImportStats import_stats;

    explicit Image(llvm::StringRef path, llvm::StringRef id = {});
    ~Image();
    Image(const Image &) = delete;
    Image &operator=(const Image &) = delete;

    void parse(llvm::StringRef id);
    bool in_text(uint64_t offset) const;
    bool in_exec_segment(uint64_t addr) const; // absolute runtime address inside executable segment
    uint64_t mapping_size() const;
    bool mapped(uint64_t offset) const;
    uint8_t *slot(unsigned index, uint64_t offset);
    uintptr_t address_of(const guest_macho::Export &def) const;

    void map_and_rebase(bool allow_execution);
    void seal(bool allow_execution);
    // Snapshot and validate targets against __text before any constructor runs.
    std::vector<Initializer> collect_initializers() const;
    std::vector<uintptr_t> collect_terminators() const;

    std::vector<uint64_t> initializer_offsets() const; // relative to preferred base (file offsets table value)
    uint64_t tls_template_size() const; // [min_addr, max_end) span of REGULAR+ZEROFILL sections, 0 if none
    uint64_t tls_min_addr() const;

private:
    struct WeakFixup {
        std::string symbol;
        int64_t addend;
    };
    using WeakSlots = std::map<uint8_t *, WeakFixup>;
    void add_segment(const llvm::object::MachOObjectFile::LoadCommandInfo &lc);
    static uintptr_t lookup(const Dependency &start, llvm::StringRef symbol, const WeakDefinitions &weak);
    void bind_imports(bool lazy, const WeakDefinitions &weak, WeakSlots &pending);
    void bind(const WeakDefinitions &weak);
    static void write_bind(uint8_t *target, uintptr_t address, llvm::StringRef symbol, int64_t addend);
    friend struct DependencyGraph;
};

struct DependencyGraph {
    guest_macho::LibraryPaths paths;
    std::map<llvm::sys::fs::UniqueID, std::unique_ptr<Image>> dylibs;
    std::vector<Image *> load_order, stack, images;
    uint64_t remaining = 0;
    std::string executable_dir;
    std::string root_name; // display name of root (install-name-like / relative path)

    explicit DependencyGraph(llvm::StringRef executable);
    void discover(Image &image, llvm::StringRef name, llvm::ArrayRef<std::string> inherited = {});
    void bind();
    size_t builtin_edge_count() const;
    size_t weak_edge_count() const;
};

// Look up owning image's load base / executable range (populated at map time).
uintptr_t image_base_for_address(uintptr_t addr);
bool is_guest_exec_address(uintptr_t addr);

// dyld-style loaded image view (index 0 is the main executable). Strings stay
// valid for process lifetime. Populated before guest initializers run.
uint32_t loaded_dyld_image_count();
const void *loaded_dyld_image_header(uint32_t index); // NULL if out of range
intptr_t loaded_dyld_image_slide(uint32_t index);     // 0 if out of range (check count)
const char *loaded_dyld_image_name(uint32_t index);   // NULL if out of range
const void *loaded_dyld_header_containing(uintptr_t addr);
void register_dyld_add_callback(void (*fn)(const void *, intptr_t));
void register_dyld_remove_callback(void (*fn)(const void *, intptr_t));

class LoadedProgram {
public:
    explicit LoadedProgram(const std::string &executable_path);
    ~LoadedProgram();
    LoadedProgram(const LoadedProgram &) = delete;
    LoadedProgram &operator=(const LoadedProgram &) = delete;

    void discover();                                // parse_id, paths_budget, dependency_graph
    void map_rebase_bind(bool allow_execution);     // map_relocate, bind (never PROT_EXEC when !allow_execution)
    void validate_tables_and_tls(bool allow_execution); // tables_tls (seals only when allow_execution == true, non-exec seal in preflight)
    void run_initializers(int argc, char **argv, char **envp, char **apple); // requires allow_execution
    int call_main(int argc, char **argv, char **envp, char **apple);         // requires allow_execution

    Image *root() const { return root_.get(); }
    DependencyGraph &graph() { return *graph_; }
    const DependencyGraph &graph() const { return *graph_; }
    const std::vector<Image *> &init_order() const { return graph_->images; }
    bool loaded_non_exec() const { return !mapped_exec_; }

    std::string display_path(const Image &image) const; // deterministic relative path from exe dir

private:
    std::string executable_path_; // real path
    std::string executable_dir_;
    std::unique_ptr<Image> root_;
    std::unique_ptr<DependencyGraph> graph_;
    bool discovered_ = false, mapped_ = false, mapped_exec_ = false, validated_ = false;
    std::vector<Initializer> init_calls_; // per-image initializers flat
    std::vector<std::vector<Initializer>> image_inits_;
};

} // namespace guest_macho
