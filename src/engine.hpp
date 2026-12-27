#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace engine {
// Layouts verified directly from CoDWaW.exe (SP/ZM) and CoDWaWmp.exe (MP) (32-bit v1.7).
constexpr int asset_type_rawfile = 32; // 0x20 in WaW

struct raw_file {
  const char *name;
  int len;
  const char *buffer; // plaintext null-terminated source in WaW
};
static_assert(offsetof(raw_file, len) == 0x04);
static_assert(offsetof(raw_file, buffer) == 0x08);
static_assert(sizeof(raw_file) == 0x0C);

enum class netadr_type : int32_t {
  bot = 0,
  bad = 1,
  loopback = 2,
  broadcast = 3,
  ip = 4,
};

constexpr int netsrc_client1 = 0;
constexpr int netsrc_server = 1;
constexpr uint16_t default_server_port = 28960;

struct netadr_t {
  netadr_type type;
  uint8_t ip[4];
  uint16_t port; // network byte order (big-endian)
  uint16_t pad;
  int32_t local_net_id;
  uint32_t extra[2];
};
static_assert(offsetof(netadr_t, type) == 0x00);
static_assert(offsetof(netadr_t, ip) == 0x04);
static_assert(offsetof(netadr_t, port) == 0x08);
static_assert(sizeof(netadr_t) == 0x18);

struct command {
  command *next;
  const char *name;
  const char *auto_complete_dir;
  const char *auto_complete_ext;
  void (*function)();
  uint32_t console_access;
};
static_assert(offsetof(command, name) == 0x04);
static_assert(offsetof(command, function) == 0x10);

struct command_arguments {
  int nesting; // -1 when no command is running
  int local_client[8];
  int controller[8];
  int count[8];
  const char **values[8];
};
static_assert(offsetof(command_arguments, count) == 0x44);
static_assert(offsetof(command_arguments, values) == 0x64);
static_assert(sizeof(command_arguments) == 0x84);

// WaW dvarType_t values verified from Dvar_RegisterBool/Float/Int/String.
enum class setting_type : uint8_t { boolean = 0, decimal = 1, integer = 5, string = 7 };

union setting_value {
  bool boolean;
  int integer;
  float decimal;
  const char *string;
  uint8_t size[16];
};

union setting_limits {
  struct {
    int min;
    int max;
  } integer;
  struct {
    float min;
    float max;
  } decimal;
  uint8_t size[8];
};

struct setting {
  const char *name;
  const char *description;
  uint16_t flags;
  setting_type type;
  bool modified;
  uint32_t pad;
  setting_value current;
  setting_value latched;
  setting_value initial;
  setting_value saved;
  setting_limits range;
  setting *hash_next;
};
static_assert(offsetof(setting, flags) == 0x08);
static_assert(offsetof(setting, type) == 0x0A);
static_assert(offsetof(setting, modified) == 0x0B);
static_assert(offsetof(setting, current) == 0x10);
static_assert(offsetof(setting, range) == 0x50);
static_assert(offsetof(setting, hash_next) == 0x58);
static_assert(sizeof(setting) == 0x5C);

// Engine parts found in the running game by cross-build patterns (never file hashes).
struct parts {
  setting *(*dvar_register_variant)(const char *name, uint8_t type, uint16_t flags, setting_value value,
                                    setting_limits domain, const char *description);
  setting *(*dvar_find)(const char *name);
  setting *(*register_bool)(const char *name, bool value, uint32_t flags, const char *description);
  setting *(*register_int)(const char *name, int value, int min, int max, uint32_t flags, const char *description);
  setting *(*register_float)(const char *name, float value, float min, float max, uint32_t flags,
                             const char *description);
  setting **settings;
  const int *setting_count;

  void (*run_command)(int local_client, int controller, const char *text);
  void (*cbuf_add_text)(int local_client, const char *text);
  command_arguments *cmd_args;
  command **commands;
  uint32_t *main_thread_id;

  uintptr_t com_frame_call; // E8 call site inside WinMain's main loop
  void (*com_frame)();
  uintptr_t sys_print;
  uintptr_t sys_print_conbuf_jmp; // E9 tail-jump to Conbuf_AppendText (__fastcall) inside Sys_Print

  // Asset & GSC scripting engine functions (WaW plaintext RawFile GSC)
  void *(*db_find_xasset_header)(int type, const char *name, int error_if_missing, int wait_time);
  std::vector<uintptr_t> rawfile_asset_calls; // All E8 calls to DB_FindXAssetHeader(ASSET_TYPE_RAWFILE)
  unsigned int (*scr_load_script)(int inst, const char *filename);

  // Networking & direct-connect engine functions
  void (*cl_connect_f)();
  int (*net_string_to_adr)(const char *text, netadr_t *out);
  bool (*net_out_of_band_print)(int sock, netadr_t adr, const char *data);
  uintptr_t cl_connectionless_packet;
  std::vector<uintptr_t> cl_oob_calls;
  void (*svc_connectionless_packet)(void *msg, netadr_t from);
  std::vector<uintptr_t> svc_oob_calls;

  // Dedicated server dvar pointer
  setting **com_dedicated;

  bool complete() const;
  bool gsc_complete() const;
  bool network_complete() const;
  bool dedicated_complete() const;
};

const parts &find();
const parts &rescan();
} // namespace engine
