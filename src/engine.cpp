#include "engine.hpp"

#include <windows.h>

#include <cstddef>
#include <cstring>
#include <string_view>
#include <vector>

namespace engine {
namespace {
struct range {
  const uint8_t *begin{};
  const uint8_t *end{};

  bool contains(const uintptr_t address) const {
    return address >= reinterpret_cast<uintptr_t>(begin) && address < reinterpret_cast<uintptr_t>(end);
  }
};

range section(const char *name) {
  const auto base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
  const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
  const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS32 *>(base + dos->e_lfanew);
  const IMAGE_SECTION_HEADER *header = IMAGE_FIRST_SECTION(nt);
  for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++header) {
    if (std::strncmp(reinterpret_cast<const char *>(header->Name), name, IMAGE_SIZEOF_SHORT_NAME) == 0) {
      const uint8_t *begin = base + header->VirtualAddress;
      return {begin, begin + header->Misc.VirtualSize};
    }
  }
  return {};
}

uint32_t read(const uint8_t *at) {
  uint32_t value;
  std::memcpy(&value, at, sizeof(value));
  return value;
}

template <typename F>
void each_text_unbounded(const range &data, const std::string_view text, F &&visit) {
  for (const uint8_t *at = data.begin; at + text.size() < data.end; ++at) {
    if (*at == static_cast<uint8_t>(text[0]) && at[text.size()] == 0 &&
        std::memcmp(at, text.data(), text.size()) == 0) {
      visit(reinterpret_cast<uintptr_t>(at));
    }
  }
}

const uint8_t *find_bytes(const range &code, const std::string_view pattern) {
  std::vector<int> bytes;
  for (size_t i = 0; i + 1 < pattern.size(); i += 3) {
    const auto digit = [](const char c) { return c <= '9' ? c - '0' : c - 'A' + 10; };
    bytes.push_back(pattern[i] == '?' ? -1 : digit(pattern[i]) * 16 + digit(pattern[i + 1]));
  }
  const uint8_t *found = nullptr;
  for (const uint8_t *at = code.begin; at + bytes.size() <= code.end; ++at) {
    size_t i = 0;
    while (i < bytes.size() && (bytes[i] < 0 || at[i] == bytes[i])) {
      ++i;
    }
    if (i == bytes.size()) {
      if (found) {
        return nullptr;
      }
      found = at;
    }
  }
  return found;
}

uintptr_t walk_back_to_func_start(const range &code, const uint8_t *from, const size_t max_back = 0x2000) {
  for (const uint8_t *p = from; p > code.begin + 2 && static_cast<size_t>(from - p) < max_back; --p) {
    if (p[-2] == 0xCC && p[-1] == 0xCC && p[0] != 0xCC) {
      return reinterpret_cast<uintptr_t>(p);
    }
  }
  return 0;
}

template <typename T>
void set(T &target, const uintptr_t address) {
  target = reinterpret_cast<T>(address);
}

// Raw LTCG entry points resolved during scan, invoked through clean cdecl wrappers below.
uintptr_t raw_cbuf_add_text = 0;
uintptr_t raw_scr_load_script = 0;
uintptr_t raw_net_string_to_adr = 0;
uintptr_t raw_net_out_of_band_print = 0;
setting *(*raw_dvar_register_variant)(const char *, uint8_t, uint16_t, setting_value, setting_limits,
                                      const char *) = nullptr;

setting *register_bool_wrapper(const char *name, const bool value, const uint32_t flags, const char *description) {
  if (!raw_dvar_register_variant) {
    return nullptr;
  }
  setting_value v{};
  v.boolean = value;
  setting_limits d{};
  return raw_dvar_register_variant(name, static_cast<uint8_t>(setting_type::boolean), static_cast<uint16_t>(flags), v,
                                   d, description ? description : "");
}

setting *register_int_wrapper(const char *name, const int value, const int min, const int max, const uint32_t flags,
                              const char *description) {
  if (!raw_dvar_register_variant) {
    return nullptr;
  }
  setting_value v{};
  v.integer = value;
  setting_limits d{};
  d.integer.min = min;
  d.integer.max = max;
  return raw_dvar_register_variant(name, static_cast<uint8_t>(setting_type::integer), static_cast<uint16_t>(flags), v,
                                   d, description ? description : "");
}

setting *register_float_wrapper(const char *name, const float value, const float min, const float max,
                                const uint32_t flags, const char *description) {
  if (!raw_dvar_register_variant) {
    return nullptr;
  }
  setting_value v{};
  v.decimal = value;
  setting_limits d{};
  d.decimal.min = min;
  d.decimal.max = max;
  return raw_dvar_register_variant(name, static_cast<uint8_t>(setting_type::decimal), static_cast<uint16_t>(flags), v,
                                   d, description ? description : "");
}

// WaW Cbuf_AddText: ECX = localClientNum, EAX = text (no stack args).
void cbuf_add_text_wrapper(const int local_client, const char *text) {
  if (!raw_cbuf_add_text || !text) {
    return;
  }
  const uintptr_t fn = raw_cbuf_add_text;
  asm volatile("call *%2"
               : "+c"(const_cast<int &>(local_client)), "+a"(text)
               : "r"(fn)
               : "edx", "memory");
}

// WaW Scr_LoadScript: ECX = filename, EDX = inst (no stack args), returns EAX.
unsigned int scr_load_script_wrapper(const int inst, const char *filename) {
  if (!raw_scr_load_script || !filename) {
    return 0;
  }
  unsigned int result = 0;
  const uintptr_t fn = raw_scr_load_script;
  asm volatile("call *%3"
               : "=a"(result), "+c"(filename), "+d"(const_cast<int &>(inst))
               : "r"(fn)
               : "memory");
  return result;
}

// WaW NET_StringToAdr: EAX = text, stack [esp+4] = netadr_t *out (caller cleans 4 bytes), returns EAX.
int net_string_to_adr_wrapper(const char *text, netadr_t *out) {
  if (!raw_net_string_to_adr || !text || !out) {
    return 0;
  }
  int result = 0;
  const uintptr_t fn = raw_net_string_to_adr;
  asm volatile("pushl %2\n\t"
               "call *%3\n\t"
               "addl $4, %%esp\n\t"
               : "=a"(result)
               : "a"(text), "r"(out), "r"(fn)
               : "ecx", "edx", "memory");
  return result;
}

// WaW NET_OutOfBandPrint: EAX = data, stack = (int sock, netadr_t adr) (caller cleans 28 bytes), returns AL.
bool net_out_of_band_print_wrapper(const int sock, const netadr_t adr, const char *data) {
  if (!raw_net_out_of_band_print || !data) {
    return false;
  }
  uint32_t result = 0;
  const uintptr_t fn = raw_net_out_of_band_print;
  const uint32_t *words = reinterpret_cast<const uint32_t *>(&adr);
  asm volatile("pushl 20(%2)\n\t"
               "pushl 16(%2)\n\t"
               "pushl 12(%2)\n\t"
               "pushl 8(%2)\n\t"
               "pushl 4(%2)\n\t"
               "pushl 0(%2)\n\t"
               "pushl %3\n\t"
               "call *%4\n\t"
               "addl $28, %%esp\n\t"
               : "=a"(result)
               : "a"(data), "r"(words), "r"(sock), "r"(fn)
               : "ecx", "edx", "memory");
  return (result & 0xFF) != 0;
}

parts scan_now() {
  parts found{};
  raw_cbuf_add_text = 0;
  raw_scr_load_script = 0;
  raw_net_string_to_adr = 0;
  raw_net_out_of_band_print = 0;
  raw_dvar_register_variant = nullptr;

  const range code = section(".text");
  const range data = section(".rdata");
  if (!code.begin || !data.begin) {
    return found;
  }

  // Dvar_RegisterVariant (pure cdecl) + Dvar_FindVar called at +12
  if (const uint8_t *at = find_bytes(code, "55 8B EC 83 E4 F8 56 57 8B 7D 08 57 E8 ?? ?? ?? ?? F3 0F 7E 45 14")) {
    set(found.dvar_register_variant, reinterpret_cast<uintptr_t>(at));
    raw_dvar_register_variant = found.dvar_register_variant;
    found.register_bool = register_bool_wrapper;
    found.register_int = register_int_wrapper;
    found.register_float = register_float_wrapper;
    const uintptr_t site = reinterpret_cast<uintptr_t>(at + 12);
    const uintptr_t target = site + 5 + read(at + 13);
    if (code.contains(target)) {
      set(found.dvar_find, target);
    }
  }

  // Dvar_RegisterNew: imul esi, esi, 0x5C; add esi, s_dvarPool; mov [s_sortedDvars + eax*4], esi
  if (const uint8_t *at = find_bytes(code, "6B F6 5C 81 C6 ?? ?? ?? ?? 89 34 85 ?? ?? ?? ??")) {
    set(found.settings, read(at + 12));
    // Walk back slightly inside Dvar_RegisterNew for: mov eax, [s_dvarCount]; cmp eax, 0x1000
    for (const uint8_t *scan = at - 0x45; scan + 10 < at; ++scan) {
      if (scan >= code.begin && scan[0] == 0xA1 && scan[5] == 0x3D && read(scan + 6) == 0x1000) {
        set(found.setting_count, read(scan + 1));
        break;
      }
    }
  }

  // Cmd_Init -> global cmd_args (+0x00) and cmd_functions (+0x84)
  if (const uint8_t *at = find_bytes(code, "33 C0 83 C9 FF 56 BE ?? ?? ?? ?? 89 0D ?? ?? ?? ?? A3")) {
    const uintptr_t cmd_args_addr = read(at + 13);
    set(found.cmd_args, cmd_args_addr);
    set(found.commands, cmd_args_addr + sizeof(command_arguments));
  }

  // Cmd_ExecuteSingleCommand(int localClientNum, int controllerIndex, const char *text) (pure cdecl)
  if (const uint8_t *at =
          find_bytes(code, "B8 04 10 00 00 E8 ?? ?? ?? ?? 8B 84 24 10 10 00 00 55 56 57 8B E8")) {
    set(found.run_command, reinterpret_cast<uintptr_t>(at));
  }

  // Cbuf_AddText (ECX=localClientNum, EAX=text)
  if (const uint8_t *at =
          find_bytes(code, "55 56 57 68 ?? ?? ?? ?? 8B F0 8B F9 FF 15 ?? ?? ?? ?? 8A 06 3C 70")) {
    raw_cbuf_add_text = reinterpret_cast<uintptr_t>(at);
    found.cbuf_add_text = cbuf_add_text_wrapper;
  }

  // WinMain loop: push 5; call esi (Sleep); call Com_Frame
  if (const uint8_t *at = find_bytes(code, "6A 05 FF D6 E8")) {
    const uintptr_t site = reinterpret_cast<uintptr_t>(at + 4);
    const uintptr_t target = site + 5 + read(at + 5);
    if (code.contains(target)) {
      found.com_frame_call = site;
      set(found.com_frame, target);
    }
  }

  // Sys_Print: +0x3B has `cmp eax, [g_mainThreadId]`, +0x46 has `jmp Conbuf_AppendText` (__fastcall)
  if (const uint8_t *at =
          find_bytes(code, "83 3D ?? ?? ?? ?? 00 74 07 57 FF 15 ?? ?? ?? ?? 83 3D ?? ?? ?? ?? 00 74 32")) {
    found.sys_print = reinterpret_cast<uintptr_t>(at);
    if (at + 0x4B <= code.end && at[0x3B] == 0x3B && at[0x3C] == 0x05) {
      set(found.main_thread_id, read(at + 0x3D));
    }
    if (at + 0x4B <= code.end && at[0x46] == 0xE9) {
      found.sys_print_conbuf_jmp = reinterpret_cast<uintptr_t>(at + 0x46);
    }
  }

  // DB_FindXAssetHeader(int type, const char *name, int errorIfMissing, int waitTime) (pure cdecl)
  if (const uint8_t *at = find_bytes(
          code, "55 8B EC 83 E4 F8 83 EC 1C 53 56 57 C7 44 24 0C 00 00 00 00 B8 ?? ?? ?? ?? B9 01 00 00 00 F0 0F C1 08")) {
    set(found.db_find_xasset_header, reinterpret_cast<uintptr_t>(at));
  }
  if (found.db_find_xasset_header) {
    const uintptr_t db_target = reinterpret_cast<uintptr_t>(found.db_find_xasset_header);
    for (const uint8_t *at = code.begin + 2; at + 5 <= code.end; ++at) {
      if (at[0] == 0xE8 && at[-2] == 0x6A && at[-1] == static_cast<uint8_t>(asset_type_rawfile)) {
        const uintptr_t site = reinterpret_cast<uintptr_t>(at);
        if (site + 5 + read(at + 1) == db_target) {
          found.rawfile_asset_calls.push_back(site);
        }
      }
    }
  }

  // Scr_LoadScript (ECX=filename, EDX=inst)
  if (const uint8_t *at = find_bytes(code, "B8 04 20 00 00 E8 ?? ?? ?? ?? 6A 00 8D 44 24 04 50 51 52 E8")) {
    raw_scr_load_script = reinterpret_cast<uintptr_t>(at);
    found.scr_load_script = scr_load_script_wrapper;
  }

  // NET_OutOfBandPrint (SP has leading `51` push ecx; MP starts directly at `53`)
  if (const uint8_t *at = find_bytes(code, "53 55 8B 6C 24 ?? 56 8B F0 B0 FF A2")) {
    const uint8_t *start = (at > code.begin && at[-1] == 0x51) ? (at - 1) : at;
    raw_net_out_of_band_print = reinterpret_cast<uintptr_t>(start);
    found.net_out_of_band_print = net_out_of_band_print_wrapper;
  }

  // NET_StringToAdr (EAX=str, stack=netadr_t*)
  if (const uint8_t *at =
          find_bytes(code, "81 EC 10 04 00 00 53 8B 9C 24 18 04 00 00 55 56 57 BF ?? ?? ?? ?? 8B F0 B9 0A 00 00 00")) {
    raw_net_string_to_adr = reinterpret_cast<uintptr_t>(at);
    found.net_string_to_adr = net_string_to_adr_wrapper;
  }

  // SVC_ConnectionlessPacket(msg_t *msg, netadr_t from) (pure cdecl)
  if (const uint8_t *at = find_bytes(code, "81 EC 38 04 00 00 53 55 8B AC 24 44 04 00 00 33 DB 56 57 8B CD")) {
    set(found.svc_connectionless_packet, reinterpret_cast<uintptr_t>(at));
    const uintptr_t target = reinterpret_cast<uintptr_t>(at);
    for (const uint8_t *scan = code.begin; scan + 5 <= code.end; ++scan) {
      if (scan[0] == 0xE8) {
        const uintptr_t site = reinterpret_cast<uintptr_t>(scan);
        if (site + 5 + read(scan + 1) == target) {
          found.svc_oob_calls.push_back(site);
        }
      }
    }
  }

  // CL_ConnectionlessPacket via unique "infoResponse" string reference
  each_text_unbounded(data, "infoResponse", [&](const uintptr_t str_addr) {
    for (const uint8_t *at = code.begin; at + 5 < code.end && !found.cl_connectionless_packet; ++at) {
      if (*at == 0x68 && read(at + 1) == str_addr) {
        const uintptr_t start = walk_back_to_func_start(code, at);
        if (start) {
          found.cl_connectionless_packet = start;
        }
      }
    }
  });
  if (found.cl_connectionless_packet) {
    for (const uint8_t *scan = code.begin; scan + 5 <= code.end; ++scan) {
      if (scan[0] == 0xE8) {
        const uintptr_t site = reinterpret_cast<uintptr_t>(scan);
        if (site + 5 + read(scan + 1) == found.cl_connectionless_packet) {
          found.cl_oob_calls.push_back(site);
        }
      }
    }
  }

  // CL_Connect_f via "usage: connect [server]\n" (MP)
  each_text_unbounded(data, "usage: connect [server]\n", [&](const uintptr_t str_addr) {
    for (const uint8_t *at = code.begin; at + 5 < code.end && !found.cl_connect_f; ++at) {
      if (*at == 0x68 && read(at + 1) == str_addr) {
        const uintptr_t start = walk_back_to_func_start(code, at, 0x200);
        if (start) {
          set(found.cl_connect_f, start);
        }
      }
    }
  });

  // com_dedicated dvar pointer: push "dedicated"; ... call Dvar_Register*; add esp, N; cmp [eax+0x10], 0; mov [com_dedicated], eax
  each_text_unbounded(data, "dedicated", [&](const uintptr_t str_addr) {
    for (const uint8_t *at = code.begin; at + 40 < code.end && !found.com_dedicated; ++at) {
      if (*at != 0x68 || read(at + 1) != str_addr) {
        continue;
      }
      for (const uint8_t *st = at + 5; st + 9 < at + 36; ++st) {
        if (st[0] == 0x83 && st[1] == 0x78 && st[2] == 0x10 && st[3] == 0x00 && st[4] == 0xA3) {
          set(found.com_dedicated, read(st + 5));
          break;
        }
      }
    }
  });

  return found;
}

parts &storage() {
  static parts instance = scan_now();
  return instance;
}
} // namespace

bool parts::complete() const {
  return dvar_register_variant && dvar_find && register_bool && register_int && register_float && settings &&
         setting_count && run_command && cbuf_add_text && cmd_args && commands && main_thread_id && com_frame_call &&
         com_frame && sys_print && sys_print_conbuf_jmp;
}

bool parts::gsc_complete() const { return db_find_xasset_header && !rawfile_asset_calls.empty() && scr_load_script; }

bool parts::network_complete() const {
  return net_string_to_adr && net_out_of_band_print && cl_connectionless_packet && !cl_oob_calls.empty() &&
         svc_connectionless_packet && !svc_oob_calls.empty();
}

bool parts::dedicated_complete() const { return com_dedicated != nullptr; }

const parts &find() { return storage(); }

const parts &rescan() {
  storage() = scan_now();
  return storage();
}
} // namespace engine
