#include <stdbool.h>

extern bool SteamAPI_InitSafe(void);

bool SteamAPI_Init(void) {
    return SteamAPI_InitSafe();
}
