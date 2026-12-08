// Pairing attempt limits, independent of the random code and persistent tokens.
#pragma once
#include <stdint.h>

namespace desk {
class PairWindow {
public:
    enum class Start { Locked, Existing, New };
    bool locked(uint32_t now) const { return locked_ && (int32_t)(now - until_) < 0; }
    bool active(uint32_t now) const { return open_ && now - opened_ < 120000; }
    Start start(uint32_t now) {
        if (locked(now)) return Start::Locked;
        if (active(now)) return Start::Existing;
        locked_ = false;
        open_ = true;
        opened_ = now;
        wrong_ = 0;
        return Start::New;
    }
    bool wrong(uint32_t now) {
        if (++wrong_ < 5) return false;
        open_ = false;
        locked_ = true;
        until_ = now + 60000;
        return true;
    }
    void close() { open_ = false; }
    uint32_t remaining(uint32_t now) const { return active(now) ? 120000 - (now - opened_) : 0; }
private:
    bool open_ = false, locked_ = false;
    uint32_t opened_ = 0, until_ = 0;
    unsigned wrong_ = 0;
};
}  // namespace desk
