// NMVI client ABI v1.
//
// A client is one ASI plus one folder of resources:
//   mods/<Name>.asi                                    exports NMVI_GetClient
//   NativeUIVI-probe/stream/clients/<id>/client.ini    declares title, resource, route, channels, hotkey, rows
//   NativeUIVI-probe/stream/clients/<id>/<resource>.zmt   the child screen built from client.ini
//
// Resources are composed into the shop flow once, at game startup, before the engine caches it.
// A client installed or removed while the game runs takes effect at the next launch.
// The ASI needs no ViceHook import: NMVI finds it by its export and calls it on the game's script thread.
#pragma once
#include <stdint.h>

#define NMVI_ABI_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NMVI_Host {
    uint32_t size;
    uint32_t abi;
    // Writes "[NMVI <client>] <message>" to ViceHook.log.
    void (*log)(const char* client, const char* message);
    // Shows a native HUD toast. Returns 0 when the game accepted it.
    int (*toast)(const char* message);
} NMVI_Host;

typedef struct NMVI_Client {
    uint32_t size;      // sizeof(NMVI_Client)
    uint32_t abi;       // NMVI_ABI_VERSION
    const char* id;     // must equal the id in client.ini
    // Rows are one-based. Called only while this client owns the shop session.
    void (*onFocus)(const NMVI_Host* host, unsigned row);
    void (*onSelect)(const NMVI_Host* host, unsigned row);
    void (*onBack)(const NMVI_Host* host);
} NMVI_Client;

typedef const NMVI_Client* (*NMVI_GetClientFn)(void);

#ifdef __cplusplus
}
#define NMVI_CLIENT_EXPORT extern "C" __declspec(dllexport)
#else
#define NMVI_CLIENT_EXPORT __declspec(dllexport)
#endif

// Optional contextual client extension. Export NMVI_BindShop with this signature.
// The bound client invokes these operations on its ViceHook script thread.
// Its own tick handles private events, camera, preview and timeouts. End even
// after an external close. NMVI serializes ownership with hotkey clients.
typedef struct NMVI_Shop {
    uint32_t size, abi;
    const NMVI_Host* host;
    int (*open)(const NMVI_Client* client); // 0 or 1 accepted
    int (*active)(const NMVI_Client* client);
    int (*link)(const NMVI_Client* client, const char* sibling); // NULL for entry
    void (*end)(const NMVI_Client* client);
} NMVI_Shop;
typedef void (*NMVI_BindShopFn)(const NMVI_Shop*);

// Optional phone screen: stream/phone/<id>/nmvi_app_<id>.zmt and
// scripts/nmvi_app_<id>.png. Back uses to_settings_main on this child only.
// publish() refreshes the client's datastore before routing. Rows are 1-based.
typedef struct NMVI_Phone {
    uint32_t size, abi;
    const char* id;
    const char* title;
    const char* channelPrefix;
    unsigned rows;
    void (*publish)(void);
    void (*select)(unsigned row);
} NMVI_Phone;
typedef const NMVI_Phone* (*NMVI_GetPhoneFn)(void);
