#pragma once
#include <string>

namespace guest_macho {

// Run non-executing load preflight and return deterministic JSON.
// Never maps PROT_EXEC pages and never calls any guest address.
// out_ok is true only if parse_id..tables_tls all succeeded.
std::string run_preflight_json(const std::string &executable_path, bool &out_ok);

} // namespace guest_macho
