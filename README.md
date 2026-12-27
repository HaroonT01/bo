# waw-client

A clean-room, modular community client for **Call of Duty: World at War** (retail v1.7 PC: `CoDWaW.exe` singleplayer/Zombies and `CoDWaWmp.exe` multiplayer), modeled after BOIII's component architecture.

- Contains **zero** game files, assets, or binaries, and never modifies game executables on disk.
- Locates all engine functions and globals at runtime via cross-build byte patterns (never file hashes).
- Designed to pair cleanly with an external closed-source ownership checker via `src/ownership.{hpp,cpp}`.

## Build

Requires 32-bit LLVM/MinGW (`clang++` + `lld`):

```bash
./build.sh        # builds build/waw-client.exe, build/waw-client.dll, build/XINPUT1_3.dll
./build.sh tests  # also builds build/host.exe and build/host_plain.exe
```

## Usage

### Standalone Launcher (recommended)

Starts `CoDWaWmp.exe` or `CoDWaW.exe` suspended, injects `waw-client.dll` before the entry point runs, and resumes the game:

```text
waw-client.exe -mp -dir <game_dir>
waw-client.exe -sp -dir <game_dir>          # or -zm / --zombies
waw-client.exe -mp -dedicated -port 28960 -config dedicated.cfg -dir <game_dir>
```

### Drop-in Proxy

Copy `build/XINPUT1_3.dll` next to `CoDWaW.exe` / `CoDWaWmp.exe`. Controller calls forward transparently to the system's XInput DLL while all client components initialize automatically.

## Implemented Subsystems

- **Loader & Launcher** (`src/launcher/`, `src/loader/`, `src/utils/hook.*`): Suspended process creation + pre-entry injection, priority-ordered component lifecycle (`post_start` -> `load_import` -> `post_load` -> `post_unpack` -> `pre_destroy`), IAT patching, and `E8`/`E9` call/jump hooks.
- **Engine Scanner** (`src/engine.*`): Cross-build pattern scanner resolving WaW's `0x5C`-byte `dvar_t`, global `cmd_args` / `cmd_functions`, `Dvar_RegisterVariant` / `Dvar_FindVar`, `Cmd_ExecuteSingleCommand`, `Cbuf_AddText`, `WinMain` `Com_Frame` call, `Sys_Print` / `Conbuf_AppendText` (`__fastcall`), `DB_FindXAssetHeader` (`RawFile`), `Scr_LoadScript`, `NET_StringToAdr`, `NET_OutOfBandPrint`, `CL_ConnectionlessPacket`, `SVC_ConnectionlessPacket`, and `com_dedicated`.
- **Scheduler, Console, Commands & Dvars** (`src/component/{scheduler,console,command,dvar,patches}.*`): `Com_Frame` main-thread and async pipelines, external console window with live `Sys_Print` mirroring, `WAW_CLIENT_AUTOCMD`, C++ lambda commands (`client_info`, `client_settings`, `client_commands`, `client_set`, `client_unlock`, `client_quit`), and cheat/ROM flag unlocking.
- **Custom GSC / RawFile Loader** (`src/component/gsc.*`): Hooks all `DB_FindXAssetHeader(ASSET_TYPE_RAWFILE=32)` lookup sites and serves plaintext `.gsc`/`.csc` overrides from `<game>/waw-client/scripts/<sp|mp>/` (or `WAW_CLIENT_SCRIPTS_DIR`), with `gsc_list` and `gsc_clear_cache`.
- **Local Demonware Stand-In** (`src/component/demonware.*`, `src/demonware/`): Clean-room MD5, SHA-1, SHA-256, HMAC-SHA1, and 3DES-CBC; split `WSOCK32.dll` / `WS2_32.dll` ordinal IAT routing (handling the `#12` vs `#10` `ioctlsocket` split); virtual loopback Auth (`cod5-pc.auth.mmp3.demonware.net`), Lobby/LSG (`cod5-pc.lsg.mmp3.demonware.net`), STUN (`stun.*.demonware.net`), and local persistence (`bdStorage`, `bdProfiles`, `bdTitleUtilities`, `bdStats`, `bdMatchMaking`, `bdCounter`, `bdMessaging`, `bdBandwidthTest`) under `<game>/waw-client/storage/<sp|mp>/`.
- **Direct Connect & OOB Networking** (`src/component/network.*`): 24-byte `netadr_t` (default UDP port `28960`), `CL_ConnectionlessPacket` / `SVC_ConnectionlessPacket` hooks, `client_connect`, `client_reconnect`, `client_getinfo`, `client_getstatus`, and `client_rcon`.
- **Dedicated Server** (`src/component/dedicated.*`): `-dedicated` / `+set dedicated 2`, `dedicated.cfg` auto-execution, `sv_mapRotation` parsing & `map_rotate` wiring, `getinfo` responses, RCON password enforcement, periodic master heartbeats (`T4MP`/`T4SP`), and `ownership::verify_ticket` connect gate.
- **Server List & Browser** (`src/component/server_list.*`): Master `getservers` / binary `getserversResponse` parser, `infoResponse` probing, persistent favorites, and a Win32 server browser window.
- **Friends & Parties** (`src/component/{friends,party}.*`): Persistent `friends.txt`, OOB presence ping/pong, join-friend, party creation/invites, ready-up gating, follow-the-leader connect, and return-to-lobby.

## Tests

```bash
tests/run.sh                                                            # 4 Wine host checks (no game needed)
WAW_CLIENT_LAUNCH=1 WAW_CLIENT_SELFTEST=1 tests/real.sh CoDWaW.exe 30   # 72 selftests on real SP/ZM exe
WAW_CLIENT_LAUNCH=1 WAW_CLIENT_SELFTEST=1 tests/real.sh CoDWaWmp.exe 30 # 72 selftests on real MP exe
WAW_CLIENT_LAUNCH=1 WAW_CLIENT_NOCONSOLE=1 \
  WAW_CLIENT_AUTOCMD="client_info; client_server_status; client_quit" \
  tests/real.sh CoDWaWmp.exe 30 -dedicated                              # live dedicated-server boot test
```

## License

MIT — see [LICENSE](LICENSE).
