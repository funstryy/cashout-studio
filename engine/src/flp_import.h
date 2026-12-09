// Cashout's interface to the FL Studio project reader.
//
// Plain C so the C++17 engine can include it without seeing the C++20 FLP
// headers (they use std::span). The implementation lives in flp_import.cpp
// and the reused LYNX reader in third_party/lynx_flp.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Parses `flpPath` and writes a neutral JSON description to `outPath`.
// Returns 0 on success. On failure returns non-zero and writes a message into
// `error` (when it is not null).
int cashout_flp_export_json(const char* flpPath, const char* outPath, char* error, int errorSize);

#ifdef __cplusplus
}
#endif
