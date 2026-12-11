// SPDX-License-Identifier: GPL-2.0-or-later
//
// Hearthlight is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 2 of the License, or (at your option) any later
// version. Hearthlight is distributed WITHOUT ANY WARRANTY. See the GNU General
// Public License for more details.
//
// A stand-in for the kaiHEN session functions the About screen asks for the
// HEN's status with. Without a HEN there is no session to get.

#pragma once

#include "switch.h"

typedef struct {
    u64 process_id;
    u32 protocol_version;
    Result initialization_result;
} HenStatus;

inline Result kaihenGetRoSession(Service *out) {
    *out = {};
    if (!hlmock::console().hen_present)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    out->session = 0x10;
    return 0;
}

inline Result kaihenOpenHomebrewSession(Service *ro, Service *out) {
    *out = {};
    if (!ro->session)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    out->session = 0x11;
    return 0;
}

inline Result henGetStatus(Service *session, HenStatus *out) {
    *out = HenStatus{};
    if (!session->session)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    out->process_id = 0x2f1ull;
    out->protocol_version = 14;
    return 0;
}
