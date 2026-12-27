#include "gsc.hpp"

#include "../game.hpp"
#include "../loader/component_loader.hpp"
#include "../log.hpp"
#include "../utils/hook.hpp"
#include "command.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>

namespace gsc {
namespace {
struct cached_rawfile {
  std::string name;
  std::string text;
  engine::raw_file asset{};
};

std::mutex cache_mutex;
std::unordered_map<std::string, std::unique_ptr<cached_rawfile>> asset_cache;

void *(*original_db_find_xasset_header)(int type, const char *name, int error_if_missing, int wait_time) = nullptr;

std::string normalize_path(const std::string_view input) {
  std::string out;
  out.reserve(input.size());
  for (const char c : input) {
    const char norm = (c == '\\') ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (norm == '/' && (out.empty() || out.back() == '/')) {
      continue;
    }
    out.push_back(norm);
  }
  return out;
}

bool is_safe_relative(const std::string_view norm) {
  if (norm.empty() || norm.front() == '/' || norm.find(':') != std::string_view::npos) {
    return false;
  }
  size_t pos = 0;
  while (pos < norm.size()) {
    const size_t slash = norm.find('/', pos);
    const std::string_view seg = (slash == std::string_view::npos) ? norm.substr(pos) : norm.substr(pos, slash - pos);
    if (seg == ".." || seg == ".") {
      return false;
    }
    if (slash == std::string_view::npos) {
      break;
    }
    pos = slash + 1;
  }
  return true;
}

bool ends_with(const std::string_view s, const std::string_view suffix) {
  return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
}

bool is_gsc_or_csc(const std::string_view norm) { return ends_with(norm, ".gsc") || ends_with(norm, ".csc"); }

bool is_override_path(const std::string_view norm) {
  return norm.rfind("maps/", 0) == 0 || norm.rfind("clientscripts/", 0) == 0 || norm.rfind("common_scripts/", 0) == 0 ||
         norm.rfind("animscripts/", 0) == 0 || norm.rfind("codescripts/", 0) == 0;
}

bool read_file_text(const std::filesystem::path &path, std::string &out) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    return false;
  }
  const std::streamoff size = in.tellg();
  if (size <= 0 || size > 4 * 1024 * 1024) {
    return false;
  }
  out.resize(static_cast<size_t>(size));
  in.seekg(0, std::ios::beg);
  if (!in.read(out.data(), size)) {
    return false;
  }
  // Reject binary/null-containing files as plaintext WaW GSC sources.
  return out.find('\0') == std::string::npos;
}

void *db_find_rawfile_stub(const int type, const char *name, const int error_if_missing, const int wait_time) {
  if (type == engine::asset_type_rawfile && name && *name) {
    if (engine::raw_file *custom = resolve_rawfile(name)) {
      return custom;
    }
  }
  return original_db_find_xasset_header ? original_db_find_xasset_header(type, name, error_if_missing, wait_time)
                                        : nullptr;
}

bool text_patches_disabled() { return GetEnvironmentVariableW(L"WAW_CLIENT_NO_TEXT_PATCH", nullptr, 0) != 0; }

class component final : public loader::component_interface {
public:
  loader::priority get_priority() const override { return loader::priority::normal; }
  bool is_supported() const override { return game::identify().which != game::mode::unknown; }

  void post_unpack() override {
    const engine::parts &parts = engine::find();
    if (!parts.gsc_complete() || text_patches_disabled()) {
      return;
    }

    original_db_find_xasset_header = parts.db_find_xasset_header;
    int hooked_lookups = 0;
    for (const uintptr_t site : parts.rawfile_asset_calls) {
      if (hook::call(site, reinterpret_cast<void *>(db_find_rawfile_stub))) {
        ++hooked_lookups;
      }
    }

    logging::write("[gsc] hooked %d/%zu plaintext RawFile lookups", hooked_lookups, parts.rawfile_asset_calls.size());

    command::add("gsc_list", [] {
      const auto root = scripts_root();
      const auto list = discover_scripts();
      logging::write("[gsc] scripts folder: %s (%zu file(s))", root.string().c_str(), list.size());
      for (const auto &s : list) {
        logging::write("[gsc]   %s [%s, %s]", s.asset_name.c_str(), s.is_override ? "override" : "standalone",
                       s.valid_source ? "valid" : "invalid");
      }
    });

    command::add("gsc_clear_cache", [] {
      clear_cache();
      logging::write("[gsc] cleared custom RawFile cache");
    });
  }

  void pre_destroy() override { clear_cache(); }
};
} // namespace

std::filesystem::path scripts_root() {
  wchar_t env_dir[MAX_PATH]{};
  const DWORD env_len = GetEnvironmentVariableW(L"WAW_CLIENT_SCRIPTS_DIR", env_dir, MAX_PATH);
  if (env_len > 0 && env_len < MAX_PATH) {
    return std::filesystem::path(std::wstring(env_dir, env_len));
  }
  wchar_t exe[MAX_PATH]{};
  const DWORD exe_len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (exe_len > 0 && exe_len < MAX_PATH) {
    const char *mode_dir = game::identify().which == game::mode::singleplayer ? "sp" : "mp";
    return std::filesystem::path(exe).parent_path() / "waw-client" / "scripts" / mode_dir;
  }
  return std::filesystem::path("waw-client") / "scripts";
}

std::vector<discovered_script> discover_scripts() {
  std::vector<discovered_script> result;
  const auto root = scripts_root();
  std::error_code ec;
  if (!std::filesystem::is_directory(root, ec)) {
    return result;
  }
  for (auto it = std::filesystem::recursive_directory_iterator(root, ec);
       !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
    if (!it->is_regular_file(ec)) {
      continue;
    }
    const auto rel = std::filesystem::relative(it->path(), root, ec);
    if (ec) {
      continue;
    }
    const std::string norm = normalize_path(rel.generic_string());
    if (!is_safe_relative(norm) || !is_gsc_or_csc(norm)) {
      continue;
    }
    std::string text;
    const bool ok = read_file_text(it->path(), text);
    discovered_script entry;
    entry.asset_name = norm;
    entry.load_name = norm.substr(0, norm.size() - 4);
    entry.file_path = it->path();
    entry.is_override = is_override_path(norm);
    entry.valid_source = ok;
    result.push_back(std::move(entry));
  }
  std::sort(result.begin(), result.end(),
            [](const discovered_script &a, const discovered_script &b) { return a.asset_name < b.asset_name; });
  return result;
}

engine::raw_file *resolve_rawfile(const std::string_view name) {
  std::string norm = normalize_path(name);
  if (!is_safe_relative(norm) || !is_gsc_or_csc(norm)) {
    return nullptr;
  }

  std::lock_guard lock(cache_mutex);
  if (const auto it = asset_cache.find(norm); it != asset_cache.end()) {
    return &it->second->asset;
  }

  const auto file_path = scripts_root() / std::filesystem::path(norm);
  std::error_code ec;
  if (!std::filesystem::is_regular_file(file_path, ec)) {
    return nullptr;
  }

  std::string text;
  if (!read_file_text(file_path, text)) {
    logging::write("[gsc] ignoring %s: invalid or binary script file", norm.c_str());
    return nullptr;
  }

  auto entry = std::make_unique<cached_rawfile>();
  entry->name = norm;
  entry->text = std::move(text);
  entry->asset.name = entry->name.c_str();
  entry->asset.len = static_cast<int>(entry->text.size());
  entry->asset.buffer = entry->text.c_str();

  engine::raw_file *ptr = &entry->asset;
  asset_cache.emplace(norm, std::move(entry));
  logging::write("[gsc] loaded custom RawFile %s (%d source bytes)", norm.c_str(), ptr->len);
  return ptr;
}

void clear_cache() {
  std::lock_guard lock(cache_mutex);
  asset_cache.clear();
}

REGISTER_COMPONENT(component)
} // namespace gsc
