#include "game.hpp"

#include <windows.h>

namespace game {
namespace {
constexpr build KNOWN[] = {
    // Retail v1.7 DRM-free executables
    {mode::singleplayer, "World at War singleplayer/zombies (1.7)", 0x4aea1f46, 0x4abb000},
    {mode::multiplayer, "World at War multiplayer (1.7)", 0x4aea1f42, 0x11176000},
    // Store-wrapped v1.7 executables (code rescans after unpack)
    {mode::singleplayer, "World at War singleplayer/zombies (1.7 store)", 0x4aea1f46, 0x4b11000},
    {mode::multiplayer, "World at War multiplayer (1.7 store)", 0x4aea1f42, 0x111cc000},
};
} // namespace

const build &identify() {
  static const build result = [] {
    const auto base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(base + dos->e_lfanew);
    const uint32_t timestamp = nt->FileHeader.TimeDateStamp;
    const uint32_t size = nt->OptionalHeader.SizeOfImage;
    for (const build &known : KNOWN) {
      if (known.timestamp == timestamp && known.size_of_image == size) {
        return known;
      }
    }
    return build{mode::unknown, "unknown program", timestamp, size};
  }();
  return result;
}
} // namespace game
