// Phone pairing: the device shows a 6-digit one-time code (2 min); the phone
// trades it for a 128-bit random token. NVS keeps only SHA-256(token), at most
// 4 tokens (oldest evicted). 5 wrong codes lock pairing for 60 s.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace sys {

void authBegin();
// Starts (or restarts) a pairing window. Returns false while rate-limited/locked.
bool authStartPairing(uint32_t now_ms);
// Current code for the screen; false if no window is open.
bool authPairingCode(char out[7], uint32_t now_ms, uint32_t *remaining_ms);
void authCancelPairing();
enum class PairResult : uint8_t { Ok, NoWindow, Wrong, Locked };
// On Ok writes the token (32 hex chars + NUL) to token_out.
PairResult authPair(const char *code, char token_out[33], uint32_t now_ms);
bool authCheck(const char *token);   // constant-time compare against stored hashes
// Serial console (physical access): register SHA-256("desk-token:" + token)
// computed by a host tool, so test tokens never appear in device logs.
bool authAddHash(const char *hex64);
void authRevokeAll();
int authTokenCount();

}  // namespace sys
