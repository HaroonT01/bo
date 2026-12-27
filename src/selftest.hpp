#pragma once

namespace selftest {
// Exercises every waw-client subsystem on the engine's own code before WinMain,
// then ends the program with exit code 43 (pass) or 1 (fail). Only when WAW_CLIENT_SELFTEST is set.
void run_if_asked();
} // namespace selftest
