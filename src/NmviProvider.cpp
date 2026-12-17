// Compiled into the patched VISE vise-vfs.asi. The stream hook calls generate() once, when the game
// registers its first stock menu; NMVI.asi reads the result through NMVI_GetComposition.
#include "ClientRecipe.hpp"
#include "PhoneComposer.hpp"
#include "nmvi_composition.h"

#include <atomic>

namespace {
namespace fs = std::filesystem;
fs::path g_stream;
std::atomic<int> g_state{0};          // 0 idle, 1 prepared, 2 started
std::set<std::string> g_phoneIds;     // written before g_phoneReady is set, then read only
std::atomic<bool> g_phoneReady{false};
std::vector<nmvi::Client> g_clients;
std::vector<NMVI_ComposedPage> g_pages;
NMVI_Composition g_composition{sizeof(NMVI_Composition), NMVI_COMPOSITION_ABI, 0, nullptr};
std::atomic<const NMVI_Composition*> g_published{nullptr};

struct Folder { std::string id; fs::path path; };
std::vector<Folder> clientFolders() {
    std::vector<Folder> out;
    std::error_code ec;
    for (fs::directory_iterator it(g_stream / "clients", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type;
        if (it->is_directory(type)) out.push_back({nmvi::utf8(it->path().filename()), it->path()});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    return out;
}
void publish(bool withClients) {
    if (g_published.load(std::memory_order_acquire)) return;
    g_pages.clear();
    if (withClients) for (const auto& c : g_clients)
        g_pages.push_back({c.id.c_str(), c.title.c_str(), c.resource.c_str(), c.route.c_str(),
                           c.channels.c_str(), c.hotkey, c.rows});
    g_composition.count = uint32_t(g_pages.size());
    g_composition.pages = g_pages.empty() ? nullptr : g_pages.data();
    g_published.store(&g_composition, std::memory_order_release);
}
bool discard(const fs::path& file) {
    std::error_code ec;
    fs::remove(file, ec);
    return !ec;
}
}  // namespace

extern "C" __declspec(dllexport) const NMVI_Composition* NMVI_GetComposition(void) {
    return g_published.load(std::memory_order_acquire);
}
extern "C" __declspec(dllexport) int NMVI_HasPhone(const char* id) {
    return id && g_phoneReady.load(std::memory_order_acquire) && g_phoneIds.count(id);
}

namespace nmvi_startup {
bool prepare(const fs::path& streamDir, const nmvi_stock::Log& log) noexcept {
    try {
        g_stream = streamDir;
        bool clean = discard(streamDir / kShopFlow);
        clean &= discard(streamDir / kPhoneFlow);
        bool any = false;
        for (const auto& c : clientFolders()) {
            std::error_code ec;
            any |= fs::exists(c.path / "client.ini", ec);
            if (!fs::exists(c.path / "recipe.txt", ec)) continue;
            any = true;
            try {
                for (const auto& o : nmvi::loadRecipe(c.path / "recipe.txt", c.id).outputs) clean &= discard(streamDir / o.path);
            } catch (const std::exception& e) {
                log("[nmvi] client " + c.id + " recipe rejected: " + e.what());
            }
        }
        std::error_code ec;
        any |= fs::is_directory(streamDir / "phone", ec);
        if (!any) { log("[nmvi] no clients installed; stock menus stay in use"); publish(false); return false; }
        // The stream hook recognises the two flows by this location.
        if (nmvi::utf8(streamDir.filename()) != "stream" ||
            nmvi::utf8(streamDir.parent_path().filename()) != "NativeUIVI-probe") {
            log("[nmvi] stream_dir in vise-vfs.ini must be NativeUIVI-probe/stream; stock menus stay in use");
            publish(false); return false;
        }
        if (!clean) {
            log("[nmvi] files from the last launch are locked or read-only; stock menus stay in use");
            publish(false); return false;
        }
        g_state.store(1, std::memory_order_release);
        log("[nmvi] client menus will be built when the game loads its stock menus");
        return true;
    } catch (...) {
        publish(false);
        return false;
    }
}
bool wanted() noexcept { return g_state.load(std::memory_order_acquire) == 1; }
bool claim() noexcept { int expected = 1; return g_state.compare_exchange_strong(expected, 2); }

void generate(const ReadEntry& read, const nmvi_stock::Log& log, Generated& out) noexcept {
    try {
        std::set<std::string> taken;
        for (const auto& c : clientFolders()) {
            std::error_code ec;
            if (!fs::exists(c.path / "recipe.txt", ec)) continue;
            nmvi::Recipe recipe;
            bool mine = false;
            try {
                recipe = nmvi::loadRecipe(c.path / "recipe.txt", c.id);
                for (const auto& o : recipe.outputs)
                    if (taken.count(o.path)) throw std::runtime_error(o.path + " belongs to another client");
                mine = true;
                nmvi::RecipeBuilder builder(recipe, read);
                std::vector<std::string> screens;
                for (const auto& o : recipe.outputs) screens.push_back(builder.build(o));
                // Written only once every screen is verified.
                for (size_t i = 0; i < screens.size(); ++i) {
                    const auto target = g_stream / recipe.outputs[i].path;
                    bool wrote = false;
                    fs::create_directories(target.parent_path());
                    nmvi::writeIfChanged(target, g_stream.parent_path() / "nmvi_screen.tmp", screens[i], wrote);
                }
                for (const auto& o : recipe.outputs) {
                    taken.insert(o.path);
                    const bool phone = o.path.compare(0, 6, "phone/") == 0;
                    (phone ? out.phonePages : out.shopPages).push_back(fs::path(o.path));
                }
                log("[nmvi] client " + c.id + ": built " + std::to_string(screens.size()) + " screens from " +
                    std::to_string(recipe.sources.size()) + " stock entries, all hashes match");
            } catch (const std::exception& e) {
                if (mine) for (const auto& o : recipe.outputs) discard(g_stream / o.path);
                log("[nmvi] client " + c.id + " screens not built: " + e.what());
            }
        }
        const auto stock = [&](const nmvi_stock::Menu& m, std::string& bytes) {
            if (read(m.row, m.size, m.sha256, bytes)) return true;
            log(std::string("[nmvi] ") + m.name + " unavailable; the stock menu stays in use");
            return false;
        };
        std::string shop, phone;
        if (stock(nmvi_stock::kPhone, phone)) g_phoneIds = nmvi::composePhone(g_stream, phone, log);
        out.phoneFlow = !g_phoneIds.empty();
        if (stock(nmvi_stock::kShop, shop)) g_clients = nmvi::compose(g_stream, shop, log).accepted;
        out.shopFlow = !g_clients.empty();
    } catch (const std::exception& e) {
        try { log(std::string("[nmvi] menu build failed: ") + e.what()); } catch (...) {}
    } catch (...) {
    }
}
void abandon(bool shop, bool phone) noexcept {
    try {
        if (shop) { discard(g_stream / kShopFlow); publish(false); }
        if (phone) discard(g_stream / kPhoneFlow);
    } catch (...) {}
}
void installed(uint32_t hash32) noexcept {
    try {
        if (hash32 == nmvi_stock::kShop.hash32) publish(true);
        if (hash32 == nmvi_stock::kPhone.hash32) g_phoneReady.store(true, std::memory_order_release);
    } catch (...) {}
}
void never_seen(const nmvi_stock::Log& log) noexcept {
    if (!claim()) return;
    try { log("[nmvi] the game's stock menus were not seen loading; client menus are off for this launch"); } catch (...) {}
    abandon(true, true);
}
}  // namespace nmvi_startup
