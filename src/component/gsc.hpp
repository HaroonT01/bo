#pragma once

#include "../engine.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace gsc {
struct discovered_script {
  std::string asset_name;
  std::string load_name;
  std::filesystem::path file_path;
  bool is_override;
  bool valid_source;
};

std::filesystem::path scripts_root();
std::vector<discovered_script> discover_scripts();

// Resolves a custom plaintext .gsc/.csc RawFile override from scripts_root().
engine::raw_file *resolve_rawfile(std::string_view name);
void clear_cache();
} // namespace gsc
