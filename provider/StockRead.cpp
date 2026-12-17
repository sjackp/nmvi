#include "StockRead.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <cstring>

namespace nmvi_stock {
namespace {
DWORD g_code; void* g_address;
int keep(EXCEPTION_POINTERS* info) noexcept {
    g_code = info->ExceptionRecord->ExceptionCode;
    g_address = info->ExceptionRecord->ExceptionAddress;
    return EXCEPTION_EXECUTE_HANDLER;   // int3 included: the engine uses it for failed asserts
}
__attribute__((noinline)) bool run(void (*fn)(void*), void* user) noexcept {
    __try { fn(user); return true; } __except (keep(GetExceptionInformation())) { return false; }
}
template <class F> bool attempt(F& f) noexcept { return run([](void* p) { (*static_cast<F*>(p))(); }, &f); }
template <class T> T peek(const void* at, size_t offset = 0) noexcept {
    T value; std::memcpy(&value, static_cast<const uint8_t*>(at) + offset, sizeof(value)); return value;
}
struct Code { const char* name; uint32_t rva; uint8_t bytes[16]; uint8_t count; };
#include "ExpectedCode.inc"
enum { kGetCollection, kOpenIndex, kSize, kRead, kClose, kIsLoaded };   // order of kCode
template <class Fn> Fn game(uintptr_t base, int which) { return reinterpret_cast<Fn>(base + kCode[which].rva); }
using GetCollection = void* (*)(void*, uint32_t);
using OpenIndex = void* (*)(void*, uint32_t);
using Size = int32_t (*)(void*, void*);
using Read = int32_t (*)(void*, void*, void*, int32_t);
using Close = int32_t (*)(void*, void*);
using IsLoaded = uint8_t (*)(uint32_t);
constexpr uintptr_t kRegistry = 0x098D4B30u, kArchiveVtable = 0x062FD480u, kFilePool = 0x078F6A30u, kHandles = 0x0ABCC598u;
constexpr uint32_t kMaxEntry = 4u << 20;
}  // namespace

const Menu kShop{"shops/shops_main", 0xab1eae3au, 0x3ad4d5ec6063bad7ULL, 776u, 16105u,
    {0xa7,0xf4,0x7f,0x5b,0x05,0xb2,0xe9,0x74,0x6f,0x35,0x26,0xf1,0x73,0x17,0xce,0xfb,0x02,0x8b,0x6f,0xe8,0xec,0x0b,0x85,0xdc,0x04,0xab,0x1c,0xa8,0x70,0xf9,0x52,0xe0}};
const Menu kPhone{"phone/phone_launcher", 0xad589263u, 0x9645f8a2a96c09f2ULL, 785u, 19678u,
    {0x95,0x26,0xdb,0x41,0xa4,0xfe,0xe8,0x33,0xb5,0xe0,0xcd,0x41,0xf0,0x09,0x27,0xf3,0xb1,0x52,0xc3,0x74,0xf0,0xaa,0x28,0xe6,0x22,0xa7,0x17,0x5e,0x7a,0x19,0x26,0x23}};

bool guarded(void (*fn)(void*), void* user) noexcept { return run(fn, user); }
std::string last_fault() {
    char text[80]; std::snprintf(text, sizeof(text), "exception %08lx at %p", g_code, g_address); return text;
}
bool sha256(const void* data, size_t size, uint8_t (&digest)[32]) noexcept {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (size > 0x7fffffffu || BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    const bool ok = BCryptHash(algorithm, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)), ULONG(size), digest, 32) >= 0;
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

bool Reader::open(uintptr_t base, uint32_t handle, uint32_t slot, const Menu& menu, const Log& log) {
    const auto stop = [&](const std::string& why) { log("stock read stopped: " + why); return false; };
    base_ = base;
    const char* bad = nullptr;
    auto code = [&] {
        for (const auto& c : kCode)
            if (std::memcmp(reinterpret_cast<const void*>(base + c.rva), c.bytes, c.count)) { bad = c.name; return; }
    };
    if (!attempt(code)) return stop("game code unreadable, " + last_fault());
    if (bad) return stop(std::string("unsupported game build, ") + bad + " differs");
    if ((handle & 0xffffu) != menu.row) return stop("the menu is at an unexpected archive row");
    if (slot >= 0x3fffffu) return stop("the game returned no streaming slot");

    uint32_t in_table = 0; bool loaded = true;
    auto state = [&] {
        void* const table = *reinterpret_cast<void**>(base + kHandles);
        if (table) in_table = peek<uint32_t>(table, size_t{4} * slot);
        loaded = game<IsLoaded>(base, kIsLoaded)(slot) != 0;
    };
    if (!attempt(state)) return stop("slot check, " + last_fault());
    if (in_table != handle) return stop("the slot does not hold the stock handle");
    if (loaded) return stop("the stock menu is already loaded");

    void* archive = nullptr; void* vtable = nullptr; void* pool = nullptr; bool listed = false; uint32_t rows = 0;
    auto find = [&] {
        void* const registry = *reinterpret_cast<void**>(base + kRegistry);
        if (!registry) return;
        archive = game<GetCollection>(base, kGetCollection)(registry, handle);
        if (!archive) return;
        vtable = peek<void*>(archive);
        if (reinterpret_cast<uintptr_t>(vtable) != base + kArchiveVtable) return;
        if (void* descriptor = peek<void*>(archive, 8)) listed = peek<void*>(descriptor, 0x58) == archive;
        if (void* list = peek<void*>(archive, 0x30)) rows = peek<uint32_t>(list, 0x24);
        pool = *reinterpret_cast<void**>(base + kFilePool);
    };
    if (!attempt(find)) return stop("archive lookup, " + last_fault());
    if (!archive) return stop("no mounted archive for this menu");
    if (reinterpret_cast<uintptr_t>(vtable) != base + kArchiveVtable) return stop("unknown archive type");
    if (!listed) return stop("the archive is not open yet");
    if (!pool) return stop("the game's file pool is not ready");
    archive_ = archive; rows_ = rows;
    return true;
}

bool Reader::read(uint32_t row, uint32_t size, const uint8_t (&expected)[32], std::string& out, const Log& log) {
    out.clear();
    const auto stop = [&](const std::string& why) {
        out.clear(); log("stock entry " + std::to_string(row) + " not used: " + why); return false;
    };
    if (!archive_ || faulted_) return stop("the archive is unavailable");
    if (row >= rows_ || !size || size > kMaxEntry) return stop("outside the mounted archive");
    const auto crash = [&](const char* stage) { faulted_ = true; return stop(std::string(stage) + ", " + last_fault()); };

    constexpr size_t kGuard = 64;
    std::string buffer(size + kGuard, char(0xCD));
    void* file = nullptr;
    auto open = [&] { file = game<OpenIndex>(base_, kOpenIndex)(archive_, row); };
    if (!attempt(open)) return crash("open");
    if (!file) return stop("the game refused to open it");
    int32_t actual = -1, got = 0; uint32_t total = 0; std::string failed;
    auto measure = [&] { actual = game<Size>(base_, kSize)(archive_, file); };
    if (!attempt(measure)) return crash("size");
    if (actual != int32_t(size)) failed = "unexpected size " + std::to_string(actual);
    while (failed.empty() && total < size) {
        auto next = [&] { got = game<Read>(base_, kRead)(archive_, file, buffer.data() + total, int32_t(size - total)); };
        if (!attempt(next)) return crash("read");
        if (got <= 0 || uint32_t(got) > size - total)
            failed = "read returned " + std::to_string(got) + " after " + std::to_string(total) + " bytes";
        else total += uint32_t(got);
    }
    auto close = [&] { game<Close>(base_, kClose)(archive_, file); };
    if (!attempt(close)) return crash("close");
    if (!failed.empty()) return stop(failed);
    for (size_t i = size; i < buffer.size(); ++i) if (buffer[i] != char(0xCD)) return stop("the read overran its buffer");
    uint8_t digest[32];
    if (!sha256(buffer.data(), size, digest)) return stop("hashing failed");
    if (std::memcmp(digest, expected, 32)) return stop("content differs from the supported game version");
    buffer.resize(size);
    out = std::move(buffer);
    return true;
}
}  // namespace nmvi_stock
