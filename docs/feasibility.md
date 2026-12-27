# World at War Client Feasibility & Binary Notes

## Target Executables

Inspected directly from local retail v1.7 executables (read-only):

| Binary | Mode | Timestamp | `SizeOfImage` | Sections |
| --- | --- | --- | --- | --- |
| `CoDWaW.exe` | SP / Zombies (1.7) | `0x4aea1f46` | `0x4abb000` | `.text .rdata .data .tls .rsrc` |
| `CoDWaWmp.exe` | Multiplayer (1.7) | `0x4aea1f42` | `0x11176000` | `.text .rdata .data .tls .rsrc` |

Both retail v1.7 executables are unpacked and have no store API DLL import. Store-wrapped v1.7 build IDs (`0x4b11000` SP / `0x111cc000` MP) are also recognized, and `loader::post_unpack()` re-runs `engine::rescan()` after CRT startup.

## Startup & Post-Unpack Trigger

Because WaW 1.7 does not import a store API DLL, `waw-client` triggers `loader::post_unpack()` via a one-shot IAT hook on `KERNEL32.dll!GetCommandLineA`. This runs safely outside `DllMain`'s loader lock right after CRT startup and before `WinMain` initializes the engine, opens sockets, prints console text, or enters its main loop.

## Verified 32-bit Engine Layouts & Calling Conventions

- **`dvar_t` (`0x5C` bytes)**: `name` (`0x00`), `description` (`0x04`), `flags` (`uint16_t` at `0x08`), `type` (`uint8_t` at `0x0A`: `0=bool, 1=float, 5=int, 7=string`), `modified` (`0x0B`), `current`/`latched`/`initial`/`saved` (`0x10..0x4F`), `range` (`0x50..0x57`), `hash_next` (`0x58`). `Dvar_RegisterVariant` and `Dvar_FindVar` are pure `cdecl` in both SP and MP.
- **Commands (`cmd_args` + `cmd_functions`)**: Unlike BO1/BO2, WaW stores `cmd_args` as a global struct (`nesting` at `+0x00`, `count[8]` at `+0x44`, `values[8]` at `+0x64`), immediately followed at `+0x84` by `cmd_functions` (`engine::command *`). `Cmd_ExecuteSingleCommand` is pure `cdecl`; `Cbuf_AddText` uses LTCG registers (`ECX=localClientNum, EAX=text`).
- **Console output**: `Sys_Print` checks `g_mainThreadId` at `+0x3B` and tail-jumps (`E9` at `+0x46`) to `Conbuf_AppendText`, which uses `__fastcall` (`ECX=text`).
- **RawFile / GSC**: `ASSET_TYPE_RAWFILE = 32 (0x20)`. `DB_FindXAssetHeader(int type, const char *name, int errorIfMissing, int waitTime)` is pure `cdecl`. Unlike BO1's zlib-compressed RawFiles, WaW `RawFile` assets (`{name, len, buffer}`) store plaintext null-terminated source directly.
- **Networking**: `netadr_t` is 24 bytes (`0x18`), default UDP port `28960`. `SVC_ConnectionlessPacket(msg_t *msg, netadr_t from)` is pure `cdecl` in both SP and MP. `CL_ConnectionlessPacket` is pure `cdecl` in both (3 args in SP, 4 args in MP). `NET_StringToAdr` (`EAX=str, stack=out`) and `NET_OutOfBandPrint` (`EAX=data, stack=sock, adr`) are wrapped in `src/engine.cpp`.
- **Split Winsock ordinals**: WaW imports socket functions across both `WSOCK32.dll` and `WS2_32.dll`. Crucially, `ioctlsocket` is ordinal `#12` in `WSOCK32.dll` (`#10=inet_addr, #11=inet_ntoa`) but ordinal `#10` in `WS2_32.dll` (`#11=inet_addr, #12=inet_ntoa`), so the Demonware IAT hook maps them per-DLL.
- **Demonware hosts**: `cod5-pc.auth.mmp3.demonware.net`, `cod5-pc.lsg.mmp3.demonware.net`, `stun.us.demonware.net`, `stun.eu.demonware.net`.

## Verification Summary

- `tests/run.sh`: 4/4 Wine host checks passing (`unknown`, `singleplayer`, `multiplayer`, `launcher`).
- `WAW_CLIENT_SELFTEST=1`: 72/72 selftests passing (`0 failed`) on both real `CoDWaW.exe` and `CoDWaWmp.exe`.
- Live dedicated server boot (`CoDWaWmp.exe -dedicated`): boots cleanly in ~2.3 s under Wine, runs `post_unpack()` across all 13 components, captures real engine `Sys_Print` output (`1361 settings, 266 commands`), executes live `WAW_CLIENT_AUTOCMD` commands, and exits cleanly (`exit_code = 0`).
