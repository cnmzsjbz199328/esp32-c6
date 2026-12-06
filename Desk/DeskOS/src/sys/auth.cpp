#include "auth.h"

#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdio.h>
#include <string.h>

#include "../core/sha256.h"
#include "../core/pair_window.h"
#include "settings.h"

namespace sys {

namespace {
constexpr int kTokens = 4;

struct Store {
    uint32_t seq;  // insertion counter for eviction
    uint8_t used[kTokens];
    uint32_t order[kTokens];
    uint8_t hash[kTokens][32];
};

SemaphoreHandle_t s_mu = nullptr;
Store s_store;
char s_code[7] = {};
desk::PairWindow s_window;

struct Lock {
    Lock() { xSemaphoreTake(s_mu, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(s_mu); }
};

void hashToken(const char *tok, uint8_t out[32]) {
    desk::Sha256 h;
    h.update("desk-token:", 11);
    h.update(tok, strlen(tok));
    h.finish(out);
}

}  // namespace

void authBegin() {
    if (!s_mu) s_mu = xSemaphoreCreateMutex();
    Lock l;
    if (!nvsGetBlob("tokens", &s_store, sizeof(s_store))) memset(&s_store, 0, sizeof(s_store));
}

bool authStartPairing(uint32_t now) {
    Lock l;
    const auto start = s_window.start(now);
    if (start == desk::PairWindow::Start::Locked) return false;
    if (start == desk::PairWindow::Start::Existing) return true;
    snprintf(s_code, sizeof(s_code), "%06u", (unsigned)(esp_random() % 1000000u));
    return true;
}

bool authPairingCode(char out[7], uint32_t now, uint32_t *remaining) {
    Lock l;
    if (!s_window.active(now)) return false;
    memcpy(out, s_code, 7);
    if (remaining) *remaining = s_window.remaining(now);
    return true;
}

void authCancelPairing() {
    Lock l;
    s_window.close();
}

PairResult authPair(const char *code, char token_out[33], uint32_t now) {
    Lock l;
    if (s_window.locked(now)) return PairResult::Locked;
    if (!s_window.active(now)) return PairResult::NoWindow;
    uint8_t diff = strlen(code) != 6;
    for (int i = 0; i < 6 && code[i]; ++i) diff |= (uint8_t)(code[i] ^ s_code[i]);
    if (diff) {
        if (s_window.wrong(now)) return PairResult::Locked;
        return PairResult::Wrong;
    }
    s_window.close();
    uint8_t raw[16];
    for (int i = 0; i < 16; i += 4) {
        const uint32_t r = esp_random();
        memcpy(raw + i, &r, 4);
    }
    desk::toHex(raw, 16, token_out);
    int slot = -1;
    for (int i = 0; i < kTokens; ++i)
        if (!s_store.used[i]) {
            slot = i;
            break;
        }
    if (slot < 0) {  // evict the oldest
        slot = 0;
        for (int i = 1; i < kTokens; ++i)
            if (s_store.order[i] < s_store.order[slot]) slot = i;
    }
    s_store.used[slot] = 1;
    s_store.order[slot] = ++s_store.seq;
    hashToken(token_out, s_store.hash[slot]);
    nvsPutBlob("tokens", &s_store, sizeof(s_store));
    return PairResult::Ok;
}

bool authCheck(const char *token) {
    if (!token || strlen(token) != 32) return false;
    uint8_t h[32];
    hashToken(token, h);
    Lock l;
    bool ok = false;
    for (int i = 0; i < kTokens; ++i) {
        uint8_t d = 0;
        for (int k = 0; k < 32; ++k) d |= (uint8_t)(h[k] ^ s_store.hash[i][k]);
        ok |= (s_store.used[i] && d == 0);
    }
    return ok;
}

bool authAddHash(const char *hex64) {
    uint8_t h[32];
    if (!desk::fromHex(hex64, h, 32)) return false;
    Lock l;
    int slot = -1;
    for (int i = 0; i < kTokens; ++i)
        if (!s_store.used[i]) {
            slot = i;
            break;
        }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < kTokens; ++i)
            if (s_store.order[i] < s_store.order[slot]) slot = i;
    }
    s_store.used[slot] = 1;
    s_store.order[slot] = ++s_store.seq;
    memcpy(s_store.hash[slot], h, 32);
    return nvsPutBlob("tokens", &s_store, sizeof(s_store));
}

void authRevokeAll() {
    Lock l;
    memset(&s_store, 0, sizeof(s_store));
    nvsRemove("tokens");
}

int authTokenCount() {
    Lock l;
    int n = 0;
    for (int i = 0; i < kTokens; ++i) n += s_store.used[i];
    return n;
}

}  // namespace sys
