#pragma once
#include <switch.h>
#include "ports.hpp"

// Чи підключені Bluetooth-навушники (значок у рядку статусу меню й панелі): коротка сесія btm:sys, сесії рахує libnx
inline bool btAudioConnected() {
    if (!hosversionAtLeast(13, 0, 0) || !ports::exists("btm:sys") || R_FAILED(btmsysInitialize())) return false;
    BtmAudioDevice list[8]{}; s32 n = 0;
    const bool on = R_SUCCEEDED(btmsysGetConnectedAudioDevices(list, 8, &n)) && n > 0;
    btmsysExit();
    return on;
}
