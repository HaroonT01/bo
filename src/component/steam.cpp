// Local player identity and post-unpack startup trigger for WaW.
// WaW 1.7 has no steam_api.dll import; hooking KERNEL32.dll!GetCommandLineA runs
// loader::post_unpack() once right after CRT entry (outside DllMain loader lock)
// and before WinMain creates the engine loop or prints its first console line.
#include "steam.hpp"

#include "../game.hpp"
#include "../loader/component_loader.hpp"
#include "../log.hpp"
#include "../utils/hook.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace steam {
namespace {
constexpr uint32_t k_waw_app_id = 10090;
constexpr uint64_t k_default_user_id = 0x110000100001009ULL;

bool equals_ci(const std::string_view a, const std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

uint64_t compute_default_id(const std::string_view name) {
  uint64_t h = 1469598103934665603ULL;
  for (const unsigned char c : name) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return 0x110000100000000ULL | (h & 0xFFFFFFFFULL);
}

const std::string &cached_name() {
  static const std::string value = [] {
    char buf[128]{};
    const DWORD env_len = GetEnvironmentVariableA("WAW_CLIENT_NAME", buf, sizeof(buf));
    if (env_len > 0 && env_len < sizeof(buf)) {
      return std::string(buf, env_len);
    }
    DWORD user_len = sizeof(buf);
    if (GetUserNameA(buf, &user_len) && user_len > 1) {
      return std::string(buf, user_len - 1);
    }
    return std::string("Player");
  }();
  return value;
}

uint64_t cached_user_id() {
  static const uint64_t value = [] {
    char buf[64]{};
    const DWORD env_len = GetEnvironmentVariableA("WAW_CLIENT_XUID", buf, sizeof(buf));
    if (env_len > 0 && env_len < sizeof(buf)) {
      char *end = nullptr;
      const unsigned long long parsed = std::strtoull(buf, &end, 0);
      if (end != buf && parsed != 0) {
        return static_cast<uint64_t>(parsed);
      }
    }
    const uint64_t id = compute_default_id(cached_name());
    return id ? id : k_default_user_id;
  }();
  return value;
}

LPSTR WINAPI hook_GetCommandLineA() {
  if (!loader::unpacked() && GetEnvironmentVariableW(L"WAW_CLIENT_SELFTEST", nullptr, 0) == 0) {
    loader::post_unpack();
  }
  using fn = LPSTR(WINAPI *)();
  if (const auto orig = reinterpret_cast<fn>(hook::original_import("kernel32.dll", "GetCommandLineA"))) {
    return orig();
  }
  return GetCommandLineA();
}

class component final : public loader::component_interface {
public:
  loader::priority get_priority() const override { return loader::priority::steam; }
  bool is_supported() const override { return game::identify().which != game::mode::unknown; }

  void post_start() override {
    logging::write("[identity] player=\"%s\" xuid=%#llx app_id=%u", player_name(),
                   static_cast<unsigned long long>(user_id()), app_id());
  }

  void *load_import(const std::string_view library, const std::string_view function) override {
    if (equals_ci(library, "kernel32.dll") && function == "GetCommandLineA") {
      return reinterpret_cast<void *>(hook_GetCommandLineA);
    }
    return nullptr;
  }
};
} // namespace

uint64_t user_id() { return cached_user_id(); }
const char *player_name() { return cached_name().c_str(); }
uint32_t app_id() { return k_waw_app_id; }
void *friends_interface_ptr() { return nullptr; }

REGISTER_COMPONENT(component)
} // namespace steam
