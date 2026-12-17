// Reads stock UI entries through the archive the game itself has mounted, with the game's own reader.
// Never opens an archive file, and never writes to game memory, streaming slots or disk.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
namespace nmvi_stock {
using Log = std::function<void(const std::string&)>;
struct Menu { const char* name; uint32_t hash32; uint64_t hash64; uint32_t row, size; uint8_t sha256[32]; };
inline constexpr uint32_t kMenuType = 11u;
extern const Menu kShop, kPhone;

// Runs fn and returns false if it raised a structured exception. The shipping provider's own __try
// blocks are compiled out on this target, so StockRead.cpp needs -fms-extensions.
bool guarded(void (*fn)(void*), void* user) noexcept;
std::string last_fault();
bool sha256(const void* data, size_t size, uint8_t (&digest)[32]) noexcept;

class Reader {
public:
    // handle and slot are what the game just registered for a stock menu. False = stopped, already logged.
    bool open(uintptr_t game_base, uint32_t handle, uint32_t slot, const Menu& menu, const Log& log);
    // Reads one entry of the same archive and checks its size and SHA-256.
    bool read(uint32_t row, uint32_t size, const uint8_t (&sha256)[32], std::string& out, const Log& log);
private:
    uintptr_t base_ = 0;
    void* archive_ = nullptr;
    uint32_t rows_ = 0;
    bool faulted_ = false;   // after an exception the archive is left alone for the rest of the launch
};
}
