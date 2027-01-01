#include "preflight.h"
#include "loader.h"
#include <filesystem>
#include <set>
#include <sstream>

namespace guest_macho {
namespace {
std::string json_escape(const std::string &s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                const char *hex = "0123456789abcdef";
                out += "\\u00";
                out += hex[(c >> 4) & 0xf];
                out += hex[c & 0xf];
            } else {
                out += static_cast<char>(c);
            }
        }
    }
    out += '"';
    return out;
}

std::string sanitize_paths(std::string msg, const std::string &exe_path, const std::string &exe_dir) {
    if (!exe_dir.empty()) {
        std::string prefix = exe_dir;
        if (prefix.back() != '/')
            prefix += '/';
        size_t pos = 0;
        while ((pos = msg.find(prefix, pos)) != std::string::npos)
            msg.erase(pos, prefix.size());
    }
    if (!exe_path.empty()) {
        size_t pos = 0;
        while ((pos = msg.find(exe_path, pos)) != std::string::npos)
            msg.replace(pos, exe_path.size(), std::filesystem::path(exe_path).filename().string());
    }
    return msg;
}

const std::vector<std::pair<LoadStage, const char *>> &stage_table() {
    static const std::vector<std::pair<LoadStage, const char *>> table = {
        {LoadStage::ParseId, "parse_id"},
        {LoadStage::PathsBudget, "paths_budget"},
        {LoadStage::DependencyGraph, "dependency_graph"},
        {LoadStage::MapRelocate, "map_relocate"},
        {LoadStage::Bind, "bind"},
        {LoadStage::TablesTls, "tables_tls"},
        {LoadStage::MetadataRuntime, "metadata_runtime"},
    };
    return table;
}

std::string join_strings(const std::vector<std::string> &items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i)
            out += ", ";
        out += json_escape(items[i]);
    }
    out += "]";
    return out;
}
} // namespace

std::string run_preflight_json(const std::string &executable_path, bool &out_ok) {
    LoadStage failed_stage = LoadStage::MetadataRuntime;
    bool ok = true;
    std::string stopped_json = "null";
    std::string root_dir;
    std::vector<Image *> ordered;
    std::set<std::string> builtin_names;
    // Hold the LoadedProgram (and every Image it owns) alive until after JSON
    // serialization below; `ordered` holds raw pointers into it.
    std::unique_ptr<LoadedProgram> prog;

    try {
        prog = std::make_unique<LoadedProgram>(executable_path);
        root_dir = std::filesystem::path(executable_path).parent_path().string();
        prog->discover();
        prog->map_rebase_bind(false); // non-executing: never maps or seals with PROT_EXEC
        prog->validate_tables_and_tls(false);
        ordered = prog->init_order();
        for (auto *img : ordered)
            for (const auto &lib : img->libraries)
                if (lib.builtin)
                    builtin_names.insert(lib.name);
    } catch (const LoadFailure &e) {
        ordered.clear();
        ok = false;
        failed_stage = e.stage;
        std::string img_rel = e.image;
        if (!img_rel.empty()) {
            std::filesystem::path p(img_rel);
            if (p.is_absolute()) {
                std::string exe_dir = std::filesystem::path(executable_path).parent_path().string();
                std::string rel = p.lexically_relative(exe_dir).generic_string();
                img_rel = (!rel.empty() && rel.find("..") != 0) ? rel : p.filename().string();
            }
        }
        std::ostringstream s;
        s << "{\"stage\": " << json_escape(stage_name(e.stage))
          << ", \"code\": " << json_escape(e.code)
          << ", \"category\": " << json_escape(e.code)
          << ", \"message\": " << json_escape(sanitize_paths(e.message, executable_path, root_dir))
          << ", \"image\": " << json_escape(img_rel)
          << ", \"library\": " << json_escape(e.library)
          << ", \"symbol\": " << json_escape(e.symbol)
          << ", \"ordinal\": " << e.ordinal
          << ", \"strength\": " << json_escape(e.strength) << "}";
        stopped_json = s.str();
    }

    std::vector<std::string> completed, unreached;
    bool failed_already = false;
    for (const auto &[st, name] : stage_table()) {
        if (!ok && st == failed_stage)
            failed_already = true;
        if (ok && st == LoadStage::MetadataRuntime)
            failed_already = true;
        if (!failed_already)
            completed.push_back(name);
        else
            unreached.push_back(name);
    }

    uint64_t images_loaded = ordered.size(), images_mapped = 0, strong_edges = 0, weak_edges = 0,
             missing_weak_libs = 0, strong_bound = 0, strong_entries = 0, weak_bound = 0, weak_null = 0,
             weak_exports = 0, init_slots = 0, term_slots = 0, tls_imgs = 0, tls_descs = 0, tls_bytes = 0;
    for (auto *img : ordered) {
        for (const auto &lib : img->libraries) {
            if (lib.builtin)
                continue;
            if (lib.weak) {
                ++weak_edges;
                if (!lib.image)
                    ++missing_weak_libs;
            } else {
                ++strong_edges;
            }
        }
        strong_bound += img->import_stats.strong_bound;
        strong_entries += img->import_stats.strong_import_entries;
        weak_bound += img->import_stats.weak_bound;
        weak_null += img->import_stats.weak_null;
        for (const auto &t : img->initializer_tables) init_slots += t.size / t.stride;
        for (const auto &t : img->terminator_tables) term_slots += t.size / t.stride;
        for (const auto &t : img->tls_descriptor_tables) tls_descs += t.size / t.stride;
        uint64_t tsz = img->tls_template_size();
        if (tsz > 0 || !img->tls_descriptor_tables.empty()) ++tls_imgs;
        tls_bytes += tsz;
        if (img->memory) ++images_mapped;
        for (const auto &[name, def] : img->exports.definitions)
            if (def.weak) ++weak_exports;
    }

    std::ostringstream oss;
    oss << "{\n";
    oss << "  \"schema_version\": 1,\n";
    oss << "  \"evidence_kind\": " << json_escape("当前解析实测") << ",\n";
    oss << "  \"app_version\": " << json_escape("未知") << ",\n";
    oss << "  \"loader_version\": " << json_escape("macho-run-D9") << ",\n";
    oss << "  \"mode\": \"preflight\",\n";
    oss << "  \"entry\": " << json_escape(std::filesystem::path(executable_path).filename().string()) << ",\n";
    oss << "  \"ok\": " << (ok ? "true" : "false") << ",\n";
    oss << "  \"stopped_at\": " << stopped_json << ",\n";
    oss << "  \"stages_completed\": " << join_strings(completed) << ",\n";
    oss << "  \"unreached_stages\": " << join_strings(unreached) << ",\n";
    oss << "  \"counts\": {\n"
        << "    \"images_loaded\": " << images_loaded << ",\n"
        << "    \"images_mapped\": " << images_mapped << ",\n"
        << "    \"strong_edges\": " << strong_edges << ",\n"
        << "    \"weak_edges\": " << weak_edges << ",\n"
        << "    \"missing_weak_libraries\": " << missing_weak_libs << ",\n"
        << "    \"builtin_libraries\": " << builtin_names.size() << ",\n"
        << "    \"imports_strong_entries\": " << strong_entries << ",\n"
        << "    \"imports_strong_bound\": " << strong_bound << ",\n"
        << "    \"imports_weak_bound\": " << weak_bound << ",\n"
        << "    \"imports_weak_null\": " << weak_null << ",\n"
        << "    \"weak_exports\": " << weak_exports << ",\n"
        << "    \"initializer_slots\": " << init_slots << ",\n"
        << "    \"terminator_slots\": " << term_slots << ",\n"
        << "    \"tls_images\": " << tls_imgs << ",\n"
        << "    \"tls_descriptors\": " << tls_descs << ",\n"
        << "    \"tls_template_bytes\": " << tls_bytes << "\n"
        << "  },\n";
    oss << "  \"images\": [\n";
    for (size_t i = 0; i < ordered.size(); ++i) {
        auto *img = ordered[i];
        uint64_t tdes = 0, islot = 0, tslot = 0, wexp = 0;
        for (const auto &t : img->initializer_tables) islot += t.size / t.stride;
        for (const auto &t : img->terminator_tables) tslot += t.size / t.stride;
        for (const auto &t : img->tls_descriptor_tables) tdes += t.size / t.stride;
        for (const auto &[n, d] : img->exports.definitions) if (d.weak) ++wexp;
        oss << "    {\"init_index\": " << i
            << ", \"discover_index\": " << img->index
            << ", \"path\": " << json_escape(img->rel_path)
            << ", \"install_name\": " << json_escape(img->install_name)
            << ", \"mapped_bytes\": " << img->mapping_size()
            << ", \"initializers\": " << islot
            << ", \"terminators\": " << tslot
            << ", \"tls_descriptors\": " << tdes
            << ", \"tls_template_bytes\": " << img->tls_template_size()
            << ", \"weak_exports\": " << wexp
            << ", \"imports_strong_bound\": " << img->import_stats.strong_bound
            << ", \"imports_weak_null\": " << img->import_stats.weak_null
            << "}" << (i + 1 < ordered.size() ? "," : "") << "\n";
    }
    oss << "  ],\n";
    oss << "  \"unchecked\": " << join_strings({
        "metadata_runtime", "guest_code_execution", "initializer_behavior",
        "terminator_behavior", "tls_runtime_execution", "dynamic_dlopen",
        "exception_unwinding", "function_semantics_and_layouts",
        "runtime_objc_registration"}) << ",\n";
    oss << "  \"legacy_d5_unknown_fields\": " << join_strings({
        "app_version", "callback_targets_runtime_validity", "file_side_effects",
        "per_image_runtime_load_order_d5_static_only"}) << "\n";
    oss << "}\n";
    out_ok = ok;
    std::string result = oss.str();
    // Explicitly release mapped images before returning so repeated host calls
    // never accumulate mappings.
    prog.reset();
    return result;
}

} // namespace guest_macho
