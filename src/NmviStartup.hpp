// Startup hand-over between the VFS plugin, the stream hook and the menu composers.
#pragma once
#include "../provider/StockRead.hpp"
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace nmvi_startup {
using ReadEntry = std::function<bool(uint32_t row, uint32_t size, const uint8_t (&sha256)[32], std::string& out)>;
struct Generated {
    std::vector<std::filesystem::path> shopPages, phonePages;   // relative to the stream folder
    bool shopFlow = false, phoneFlow = false;
};
inline constexpr const char* kShopFlow = "nui_vi_flow.zmt";
inline constexpr const char* kPhoneFlow = "nmvi_phone_flow.zmt";

// Plugin start. Deletes what the last launch generated. True if an installed client needs composing.
bool prepare(const std::filesystem::path& streamDir, const nmvi_stock::Log& log) noexcept;
bool wanted() noexcept;                         // prepared and not yet started
bool claim() noexcept;                          // one caller gets true
// Builds client screens from their recipes, then both flows. A failure only drops what depends on it.
void generate(const ReadEntry& read, const nmvi_stock::Log& log, Generated& out) noexcept;
void abandon(bool shop, bool phone) noexcept;   // a flow will not be used: delete it and tell NMVI.asi
void installed(uint32_t hash32) noexcept;       // the game's slot now points at the composed flow
void never_seen(const nmvi_stock::Log& log) noexcept;
}
