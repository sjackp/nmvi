// NMVI internal ABI between the startup flow composer (inside the VISE provider)
// and the NMVI runtime ASI. Clients never include this file; they use sdk/nmvi.h.
#pragma once
#include <stdint.h>

#define NMVI_COMPOSITION_ABI 1

typedef struct NMVI_ComposedPage {
    const char* id;        // client id, equal to its folder name and its ASI's NMVI_Client::id
    const char* title;
    const char* resource;  // registered child basename
    const char* route;     // flow link from shops_main to the child
    const char* channels;  // event prefix: <prefix>_FOCUS_n, <prefix>_PICK_n, <prefix>_BACK
    uint32_t hotkey;       // function key number, used with Ctrl+Shift
    uint32_t rows;
} NMVI_ComposedPage;

typedef struct NMVI_Composition {
    uint32_t size;
    uint32_t abi;
    uint32_t count;
    const NMVI_ComposedPage* pages;
} NMVI_Composition;

// Exported by the provider once the flow written at startup is final.
typedef const NMVI_Composition* (*NMVI_GetCompositionFn)(void);
