// NMVI runtime: shared session, navigation and event dispatch for independently installed clients.
//
// Pages come from the provider's startup composition (NMVI_GetComposition). Callbacks come from
// any loaded module exporting NMVI_GetClient, matched by id. Both are found by export name, so
// ViceHook load order and file names do not matter. Session logic is unchanged from the live
// two-page harness (examples/stock-shop/StockShop.cpp, tag two-menu-live).
#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "natives.h"
#include <vise/game_ui.hpp>
#include "nmvi.h"
#include "nmvi_composition.h"

namespace {

constexpr uint32_t minHookVersion = 0x000302, gameBuild = 1794606036;
constexpr Hash shop = 0x4ce02008;
constexpr uintptr_t openRva = 0x44d09c0, activeRva = 0x5b7d380;
constexpr uintptr_t linkRva = 0x44d0a50, closeRva = 0x44d0b30;
constexpr uintptr_t missionRva = 0x98f84a8, eventQueueRva = 0x9e249a8;
constexpr ULONGLONG noFocusLimit = 5000, sessionLimit = 12000, bindInterval = 2000;
constexpr unsigned maxRows = 8;

enum class Phase { Idle, Context, Opening, Routing, Open, Closing };
using Event = std::array<uint32_t, 8>;

uintptr_t image;
unsigned attemptNumber;

void log(const char* format, ...) {
    char message[256]{}, line[300]{};
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    std::snprintf(line, sizeof(line), "[NMVI %u] %s", attemptNumber, message);
    logLine(line);
}

template<typename Fn> Fn symbol(HMODULE module, const char* name) {
    const FARPROC address = GetProcAddress(module, name);
    Fn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(address));
    std::memcpy(&fn, &address, sizeof(fn));
    return fn;
}

// ---- Host services offered to clients ---------------------------------------------------------

void hostLog(const char* client, const char* message) {
    log("[%s] %s", client ? client : "?", message ? message : "");
}

int hostToast(const char* text) {
    const HMODULE core = GetModuleHandleW(L"vise_core.dll");
    using GetGameUi = int (VISE_CALL*)(void*, uint32_t);
    const GetGameUi getGameUi = core ? symbol<GetGameUi>(core, "vise_core_get_gameui_api") : nullptr;
    vise_gameui_api_v1 ui{};
    if (!text || !getGameUi || !getGameUi(&ui, sizeof(ui)) ||
        ui.size < offsetof(vise_gameui_api_v1, notice_show) + sizeof(ui.notice_show) ||
        ui.version != VISE_GAMEUI_API_VERSION || !ui.ctx || !ui.notice_show) {
        log("Native toast unavailable: VISE Game UI bridge not ready.");
        return -1;
    }
    char message[96]{};
    std::snprintf(message, sizeof(message), "%s", text);
    uint32_t id = 0;
    const auto status = ui.notice_show(ui.ctx, VISE_GAMEUI_NOTICE_TOAST, message, "", 0, 2.5f, nullptr, 0, &id);
    log("Native toast: status=%d id=%u.", int(status), id);
    return int(status);
}

const NMVI_Host host{sizeof(NMVI_Host), NMVI_ABI_VERSION, hostLog, hostToast};

// ---- Pages and client bindings ----------------------------------------------------------------

struct Page {
    NMVI_ComposedPage decl{};  // strings owned by the provider for the process lifetime
    std::string focus[maxRows], pick[maxRows], back;
    const NMVI_Client* client = nullptr;
    std::string binding;       // last logged binding state
};
std::vector<Page> pages;       // built once; never resized afterwards, so Page* stays valid
bool compositionLoaded = false, compositionWarned = false;
ULONGLONG nextBind = 0, firstBind = 0;
std::set<std::string> warnedUnknown;

using EnumModules = BOOL (WINAPI*)(HANDLE, HMODULE*, DWORD, LPDWORD);

std::vector<HMODULE> modules() {
    static const EnumModules enumModules =
        symbol<EnumModules>(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcessModules");
    std::vector<HMODULE> list(512);
    DWORD needed = 0;
    for (int attempt = 0; enumModules && attempt < 3; ++attempt) {
        if (!enumModules(GetCurrentProcess(), list.data(), DWORD(list.size() * sizeof(HMODULE)), &needed)) break;
        if (needed <= list.size() * sizeof(HMODULE)) {
            list.resize(needed / sizeof(HMODULE));
            return list;
        }
        list.resize(needed / sizeof(HMODULE) + 32);
    }
    return {};
}

std::string moduleName(HMODULE module) {
    char path[MAX_PATH]{};
    GetModuleFileNameA(module, path, MAX_PATH);
    const char* name = path;
    for (const char* c = path; *c; ++c) if (*c == '\\' || *c == '/') name = c + 1;
    return name;
}

void loadComposition(const std::vector<HMODULE>& list, ULONGLONG now) {
    for (HMODULE module : list) {
        const auto get = symbol<NMVI_GetCompositionFn>(module, "NMVI_GetComposition");
        if (!get) continue;
        const NMVI_Composition* composition = get();
        if (!composition) break;  // provider loaded but has not composed (stream overrides off?)
        if (composition->size < sizeof(NMVI_Composition) || composition->abi != NMVI_COMPOSITION_ABI) {
            log("Failure: provider composition ABI %u is not %u.", composition->abi, unsigned(NMVI_COMPOSITION_ABI));
            compositionLoaded = true;
            return;
        }
        pages.resize(composition->count);
        for (uint32_t i = 0; i < composition->count; ++i) {
            Page& page = pages[i];
            page.decl = composition->pages[i];
            page.decl.rows = std::min<uint32_t>(page.decl.rows, maxRows);
            const std::string prefix = page.decl.channels;
            for (unsigned row = 0; row < page.decl.rows; ++row) {
                page.focus[row] = prefix + "_FOCUS_" + std::to_string(row + 1);
                page.pick[row] = prefix + "_PICK_" + std::to_string(row + 1);
            }
            page.back = prefix + "_BACK";
            if (!page.decl.hotkey) {
                log("Composed contextual shop %s: entry=%s route=%s.",page.decl.id,page.decl.resource,page.decl.route);
                continue;
            }
            log("Composed page %s \"%s\": resource=%s route=%s channels=%s rows=%u key=Ctrl+Shift+F%u (%s).",
                page.decl.id, page.decl.title, page.decl.resource, page.decl.route, page.decl.channels,
                page.decl.rows, page.decl.hotkey, moduleName(module).c_str());
        }
        if (pages.empty()) log("Provider composed no pages. Check vise.log for [nmvi] lines.");
        compositionLoaded = true;
        return;
    }
    if (!compositionWarned && now - firstBind >= 30000) {
        log("Waiting: no NMVI provider composition found (vise-vfs.asi with NMVI_GetComposition).");
        compositionWarned = true;
    }
}

// Idle only: a session's Page and client pointers never change while it is open.
extern const NMVI_Shop shopApi;
void refreshBindings(ULONGLONG now) {
    if (!firstBind) firstBind = now;
    const auto list = modules();
    if (!compositionLoaded) loadComposition(list, now);
    std::map<std::string, std::vector<std::pair<HMODULE, const NMVI_Client*>>> offered;
    for (HMODULE module : list) {
        const auto get = symbol<NMVI_GetClientFn>(module, "NMVI_GetClient");
        if (!get) continue;
        const NMVI_Client* client = get();
        if (!client || client->size < sizeof(NMVI_Client) || client->abi != NMVI_ABI_VERSION || !client->id) {
            const std::string key = "abi:" + moduleName(module);
            if (warnedUnknown.insert(key).second)
                log("Ignored %s: NMVI_GetClient returned no ABI %u client.", moduleName(module).c_str(), unsigned(NMVI_ABI_VERSION));
            continue;
        }
        offered[client->id].push_back({module, client});
    }
    for (Page& page : pages) {
        const auto found = offered.find(page.decl.id);
        std::string state;
        page.client = nullptr;
        if (found == offered.end()) {
            state = "unbound";
        } else if (found->second.size() > 1) {
            state = "refused: client id offered by";
            for (const auto& [module, client] : found->second) state += " " + moduleName(module);
        } else {
            page.client = found->second[0].second;
            state = "bound to " + moduleName(found->second[0].first);
            if (!page.decl.hotkey) {
                auto bind = symbol<NMVI_BindShopFn>(found->second[0].first,"NMVI_BindShop");
                if (bind) bind(&shopApi);
                else { page.client=nullptr; state="missing NMVI_BindShop"; }
            }
        }
        if (state != page.binding) {
            log("Client %s %s.", page.decl.id, state.c_str());
            page.binding = state;
        }
    }
    if (!compositionLoaded) return;
    for (const auto& offer : offered) {
        const std::string& id = offer.first;
        const auto& offers = offer.second;
        const bool composed = std::any_of(pages.begin(), pages.end(),
            [&](const Page& p) { return id == p.decl.id; });
        if (!composed && warnedUnknown.insert(id).second)
            log("Client %s (%s) has no composed page: its client.ini is missing or was rejected at startup "
                "(see vise.log), or it was installed after launch. Restart the game after installing clients.",
                id.c_str(), moduleName(offers[0].first).c_str());
    }
}

// ---- Shop session (unchanged behaviour from the live harness) ---------------------------------

struct Session {
    Phase phase = Phase::Idle;
    Page* page = nullptr;
    bool sawHost = false;
    bool sawFocus = false;
    bool routeAttempted = false;
    bool reportedInactive = false;
    bool reportedCloseTimeout = false;
    ULONGLONG started = 0, nextRoute = 0, routedAt = 0, backAt = 0, closeAt = 0, recoveredAt = 0;
    Page* queuedPage = nullptr;
    ULONGLONG queuedAt = 0;
} session;

Page* requestedPage = nullptr;
bool requested = false, backInput = false, acceptInput = false, openedBefore = false;

bool read(uintptr_t address, void* output, size_t size) {
    SIZE_T copied = 0;
    return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(address), output, size, &copied) && copied == size;
}

template<typename T> bool read(uintptr_t address, T& value) { return read(address, &value, sizeof(value)); }

template<typename Fn> Fn engine(uintptr_t offset) { return reinterpret_cast<Fn>(image + offset); }

bool hostActive() { return engine<bool(*)(Hash)>(activeRva)(shop); }

bool compatible() {
    const uint32_t hook = getHookVersion(), build = getGameVersion();
    log("Compatibility: ViceHook=0x%06x build=%u", hook, build);
    if (hook < minHookVersion || build != gameBuild || !image) {
        log("Failure: requires ViceHook 0.3.2 or newer and Xbox build 1794606036.");
        return false;
    }
    struct Guard { uintptr_t rva; const char* entry; };
    const Guard guards[] = {
        {openRva,   "\x31\xd2\xe9\x89\x46\x8e\xfd\xcc\xcc\xcc\xcc\xcc"},
        {0x1db5050, "\x41\x56\x56\x57\x53\x48\x83\xec\x48\x89\xd3\x89"},
        {activeRva, "\x56\x48\x83\xec\x20\x89\xce\xe8\x24\x6a\xd0\xfb"},
        {linkRva,   "\x56\x57\x53\x48\x83\xec\x40\x89\xd6\x89\xcf\xe8"},
        {closeRva,  "\x56\x53\x48\x83\xec\x28\x89\xd3\x89\xce\xe8\x61"},
    };
    for (const auto& guard : guards) {
        char bytes[12]{};
        if (!read(image + guard.rva, bytes) || std::memcmp(bytes, guard.entry, sizeof(bytes))) {
            log("Failure: shop entry bytes differ at image+0x%llx.", static_cast<unsigned long long>(guard.rva));
            return false;
        }
    }
    log("Compatibility: shop entry guards passed.");
    return true;
}

bool foreground() {
    DWORD owner = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &owner);
    return owner == GetCurrentProcessId();
}

const char* interruption() {
    uint8_t mission = 0;
    if (!foreground()) return "game window lost foreground";
    if (!read(image + missionRva, mission)) return "mission state unreadable";
    if (mission) return "mission context entered";
    if (STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()) return "player switch in progress";
    if (!CAM::IS_SCREEN_FADED_IN()) return "screen no longer faded in";
    return nullptr;
}

constexpr Hash hashName(const char* name, bool fold = true) {
    Hash hash = 0;
    for (; *name; ++name) {
        const char c = *name;
        hash += fold && c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}

bool privateEvent(const std::string& name) {
    const Hash ids[] = {hashName(name.c_str()), hashName(name.c_str(), false)};
    for (Hash id : ids) {
        alignas(16) Event data{};
        if (UIEVENTS::EVENTS_UI_PEEK_MESSAGE(id, reinterpret_cast<Any>(data.data()))) {
            UIEVENTS::EVENTS_UI_POP_MESSAGE(id);
            return true;
        }
    }
    return false;
}

#include "PhoneRuntime.hpp"

void begin(Page* page, ULONGLONG now) {
    ++attemptNumber;
    if (!page) return;
    log("Activation requested: %s (%s).", page->decl.title, page->decl.id);
    if (!page->client) {
        log("Refused: no loaded client ASI provides %s.", page->decl.id);
        return;
    }
    if (hostActive()) {
        log("Refused: stock shop already active.");
        return;
    }
    uintptr_t queue = 0;
    if (const char* reason = interruption()) {
        log("Refused: %s.", reason);
        return;
    }
    if (!CAM::IS_GAMEPLAY_CAM_RENDERING() || !read(image + eventQueueRva, queue) || !queue) {
        log("Refused: gameplay camera or UI event queue unavailable.");
        return;
    }
    // Clear only this client's channels before opening.
    for (unsigned row = 0; row < page->decl.rows; ++row) {
        for (int n = 0; n < 8 && privateEvent(page->focus[row]); ++n) {}
        for (int n = 0; n < 8 && privateEvent(page->pick[row]); ++n) {}
    }
    for (int n = 0; n < 8 && privateEvent(page->back); ++n) {}
    if (hostActive()) {
        log("Refused: stock shop became active before open.");
        return;
    }
    if (openedBefore) log("Reopening: requesting a fresh stock-host session.");
    log("Host opening requested: shop=%08x gameplay_camera=1 before open.", shop);
    const int result = engine<int(*)(Hash)>(openRva)(shop);
    log("Host open result=%d.", result);
    if (result != 0 && result != 1) {
        log("Failure: host open request declined.");
        return;
    }
    openedBefore = true;
    session = {};
    session.phase = Phase::Opening;
    session.page = page;
    session.started = now;
}

void closeSession(ULONGLONG now, bool closeHost) {
    if (closeHost) {
        log("Targeted host close requested.");
        engine<void(*)(Hash, bool)>(closeRva)(shop, true);
    }
    session.phase = Phase::Closing;
    session.closeAt = now;
}

bool owns(const NMVI_Client* client) {
    return client && session.phase==Phase::Context && session.page->client==client;
}

int contextOpen(const NMVI_Client* client) {
    if (!client || session.phase!=Phase::Idle || hostActive() || interruption() ||
        !CAM::IS_GAMEPLAY_CAM_RENDERING()) return -1;
    for (auto& page : pages) if (!page.decl.hotkey && page.client==client) {
        uintptr_t queue=0;
        if (!read(image+eventQueueRva,queue) || !queue) return -1;
        const int result=engine<int(*)(Hash)>(openRva)(shop);
        if (result==0 || result==1) {
            session={};
            session.page=&page;
            session.phase=Phase::Context;
            session.started=GetTickCount64();
            openedBefore=true;
            log("Context shop acquired by %s.",client->id);
        }
        return result;
    }
    return -1;
}
int contextActive(const NMVI_Client* client) { return owns(client) && hostActive(); }
int contextLink(const NMVI_Client* client,const char* sibling) {
    if (!contextActive(client)) return 0;
    const auto& page=session.page->decl;
    if (sibling && std::string(sibling).rfind(std::string("to_")+page.id+"_",0)!=0) return 0;
    return engine<bool(*)(Hash,Hash)>(linkRva)(shop,hashName(sibling?sibling:page.route));
}
void contextEnd(const NMVI_Client* client) {
    if (owns(client)) closeSession(GetTickCount64(),hostActive() || !session.sawHost);
}
const NMVI_Shop shopApi{sizeof(NMVI_Shop),NMVI_ABI_VERSION,&host,contextOpen,contextActive,contextLink,contextEnd};

void tick(ULONGLONG now) {
    const bool activation = requested, back = backInput, accept = acceptInput;
    Page* page = requestedPage;
    requestedPage = nullptr;
    requested = backInput = acceptInput = false;

    if (session.phase == Phase::Idle) {
        if (activation) begin(page, now);
        return;
    }
    const bool active = hostActive();
    if (session.phase==Phase::Context) {
        if (active) session.sawHost=true;
        if (interruption() || now-session.started>305000 || (!active && session.sawHost))
            closeSession(now,active || !session.sawHost);
        return;
    }
    if (session.phase == Phase::Closing) {
        if (page) {
            session.queuedPage = page;
            session.queuedAt = now;
            log("Queued %s until shop cleanup.", page->decl.title);
        }
        const bool focused = foreground();
        const bool camera = CAM::IS_GAMEPLAY_CAM_RENDERING() != FALSE;
        const bool fadedIn = CAM::IS_SCREEN_FADED_IN() != FALSE;
        if (!active && !session.reportedInactive) {
            log("Host inactive after exit: gameplay_camera=%d foreground=%d faded_in=%d.", camera, focused, fadedIn);
            session.reportedInactive = true;
        }
        if (active || !focused || !camera || !fadedIn) session.recoveredAt = 0;
        else if (!session.recoveredAt) session.recoveredAt = now;
        if (session.recoveredAt && now - session.recoveredAt >= 350) {
            log("Session cleanup: host inactive and gameplay camera stable. Verify movement and HUD visually.");
            Page* queued = now - session.queuedAt <= 2000 ? session.queuedPage : nullptr;
            session = {};
            if (queued) begin(queued, now);
        } else if (!session.reportedCloseTimeout && now - session.closeAt >= 3000) {
            log("Cleanup pending: host_active=%d gameplay_camera=%d foreground=%d faded_in=%d.",
                active, camera, focused, fadedIn);
            session.reportedCloseTimeout = true;
        }
        return;
    }
    Page* const owner = session.page;
    if (activation) {
        if (page && page != owner) {
            log("Refused %s: %s owns the host.", page->decl.title, owner->decl.id);
        } else {
            log("Activation requested during an owned session. Closing this session.");
            closeSession(now, active || session.phase == Phase::Opening);
            return;
        }
    }
    if (!active && session.phase != Phase::Opening) {
        log("%s: host became inactive.", back || session.backAt ? "Back" : "Interruption");
        closeSession(now, false);
        return;
    }
    if (const char* reason = interruption()) {
        log("Interruption: %s.", reason);
        closeSession(now, true);
        return;
    }
    if (back && !session.backAt) {
        log("Back input observed. Allowing native input before targeted fallback.");
        session.backAt = now;
    }
    if (session.backAt && now - session.backAt >= 350) {
        closeSession(now, true);
        return;
    }
    if (session.phase == Phase::Opening && active) {
        log("Host active before any route: gameplay_camera=%d.", CAM::IS_GAMEPLAY_CAM_RENDERING() != FALSE);
        session.phase = Phase::Routing;
        session.nextRoute = now + 200;
    }
    if (session.phase != Phase::Open && now - session.started >= 6000) {
        log("Timeout: %s.", session.phase == Phase::Opening ? "waiting for host active" : "page route unavailable");
        closeSession(now, true);
        return;
    }
    if (session.phase == Phase::Routing && now >= session.nextRoute && !session.backAt) {
        session.nextRoute = now + 200;
        const Hash route = hashName(owner->decl.route);
        if (!session.routeAttempted) {
            log("Requesting %s route=%08x.", owner->decl.title, route);
            session.routeAttempted = true;
        }
        if (engine<bool(*)(Hash, Hash)>(linkRva)(shop, route)) {
            log("%s route accepted: route=%08x gameplay_camera=%d. Rendering unconfirmed.",
                owner->decl.title, route, CAM::IS_GAMEPLAY_CAM_RENDERING() != FALSE);
            session.phase = Phase::Open;
            session.routedAt = now;
        }
        return;
    }
    if (session.phase != Phase::Open) return;
    if (accept) log("Selection input observed (Enter or XInput A).");
    // Only the owner's channels are read, and only the owner's callbacks are called.
    const NMVI_Client* client = owner->client;
    if (privateEvent(owner->back)) {
        if (client->onBack) client->onBack(&host);
        closeSession(now, true);
        return;
    }
    for (unsigned row = 0; row < owner->decl.rows; ++row) {
        if (privateEvent(owner->focus[row])) {
            if (!session.sawFocus) log("First focus: %s row %u.", owner->decl.title, row + 1);
            if (client->onFocus) client->onFocus(&host, row + 1);
            session.sawFocus = true;
        }
        if (privateEvent(owner->pick[row]) && client->onSelect) client->onSelect(&host, row + 1);
    }
    if (!session.sawFocus && now - session.routedAt >= noFocusLimit) {
        log("Timeout: no focus event after routing. Closing page.");
        closeSession(now, true);
        return;
    }
    const ULONGLONG limit = session.sawFocus ? 60000 : sessionLimit;
    if (now - session.started >= limit) {
        log("Timeout: session limit reached.");
        closeSession(now, true);
    }
}

void keyboard(DWORD key, WORD, BYTE, BOOL, BOOL alt, BOOL held, BOOL up) {
    if (held || up || alt) return;
    if (GetAsyncKeyState(VK_CONTROL) < 0 && GetAsyncKeyState(VK_SHIFT) < 0 && !requested &&
        key >= VK_F1 && key <= VK_F12) {
        for (Page& page : pages) {
            if (page.decl.hotkey && key == VK_F1 + page.decl.hotkey - 1) {
                requestedPage = &page;
                requested = true;
                return;
            }
        }
    }
    if (key == VK_BACK || key == VK_ESCAPE || key == VK_GAMEPAD_B) backInput = true;
    if (key == VK_RETURN || key == VK_GAMEPAD_A) acceptInput = true;
}

void run() {
    log("Framework initialized (NMVI client ABI %u, composition ABI %u).", unsigned(NMVI_ABI_VERSION), unsigned(NMVI_COMPOSITION_ABI));
    image = reinterpret_cast<uintptr_t>(getGameBase());
    if (compatible()) {
        constexpr uint64_t requiredNatives[] = {
            0xAD6886E212DF34E0ull, // IS_PLAYER_SWITCH_IN_PROGRESS
            0x0430B50DC8065BD9ull, // IS_SCREEN_FADED_IN
            0xB7CB1BED799F158Eull, // IS_GAMEPLAY_CAM_RENDERING
            0x0D8086C86FDC8EFCull, // EVENTS_UI_PEEK_MESSAGE
            0x0B7137C67175DC96ull, // EVENTS_UI_POP_MESSAGE (private channels only)
        };
        const bool ready = std::all_of(std::begin(requiredNatives), std::end(requiredNatives),
            [](uint64_t id) { return nativeExists(id) != FALSE; });
        if (ready) {
            keyboardHandlerRegister(keyboard);
            for (;;) {
                const ULONGLONG now = GetTickCount64();
                if (session.phase == Phase::Idle && now >= nextBind) {
                    refreshBindings(now);
                    phone::discover(modules());
                    nextBind = now + bindInterval;
                }
                if(session.phase==Phase::Idle) phone::tick(now);
                tick(now);
                WAIT(0);
            }
        }
        log("Failure: required ViceHook native unavailable.");
    }
    for (;;) WAIT(1000);
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        scriptRegister(module, run);
    } else if (reason == DLL_PROCESS_DETACH && !reserved) {
        keyboardHandlerUnregister(keyboard);
        scriptUnregister(module);
    }
    return TRUE;
}
