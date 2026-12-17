// Compiled into the patched VISE vise-vfs.asi. plugin_entry.cpp calls nmvi_compose_flow()
// right before its one stream scan; NMVI.asi reads the result through NMVI_GetComposition.
#include "PhoneComposer.hpp"
#include "nmvi_composition.h"

#include <atomic>

namespace {
std::set<std::string> phoneIds;
std::vector<nmvi::Client> g_clients;
std::vector<NMVI_ComposedPage> g_pages;
NMVI_Composition g_composition{sizeof(NMVI_Composition), NMVI_COMPOSITION_ABI, 0, nullptr};
std::atomic<const NMVI_Composition*> g_published{nullptr};
}  // namespace

extern "C" __declspec(dllexport) const NMVI_Composition* NMVI_GetComposition(void) {
    return g_published.load(std::memory_order_acquire);
}

void nmvi_compose_flow(const std::filesystem::path& stream_dir, void (*log)(void*, const char*), void* user) noexcept {
    if (g_published.load(std::memory_order_acquire)) return;  // flows are cached by the engine: compose once
    try {
        phoneIds = nmvi::composePhone(stream_dir,[&](const std::string& line){log(user,line.c_str());});
        auto result = nmvi::compose(stream_dir, [&](const std::string& line) { log(user, line.c_str()); });
        g_clients = std::move(result.accepted);
        g_pages.clear();
        for (const auto& c : g_clients)
            g_pages.push_back({c.id.c_str(), c.title.c_str(), c.resource.c_str(), c.route.c_str(),
                               c.channels.c_str(), c.hotkey, c.rows});
        g_composition.count = uint32_t(g_pages.size());
        g_composition.pages = g_pages.empty() ? nullptr : g_pages.data();
        g_published.store(&g_composition, std::memory_order_release);
    } catch (...) {
        log(user, "[nmvi] composition publish failed");
    }
}

extern "C" __declspec(dllexport) int NMVI_HasPhone(const char* id) {
    return id && g_published.load(std::memory_order_acquire) && phoneIds.count(id);
}
