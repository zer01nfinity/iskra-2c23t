#pragma once

// Multimeter functions, in the order the UI, the settings record and the
// remote protocol use. One list keeps the enum and the protocol names in step.
//   X(id, remote name)
#define DMM_MODE_LIST(X)          \
    X(AUTO, "AUTO")               \
    X(DCV, "DCV")                 \
    X(ACV, "ACV")                 \
    X(RES, "RES")                 \
    X(DIODE, "DIODE")             \
    X(CAP, "CAP")                 \
    X(LIVE, "LIVE")               \
    X(CONT, "CONT")               \
    X(TEMP, "TEMP")               \
    X(AC_HI_CURR, "AC10A")        \
    X(DC_HI_CURR, "DC10A")        \
    X(AC_LO_CURR, "ACMA")         \
    X(DC_LO_CURR, "DCMA")

enum {
#define DMM_MODE_ENUM(id, name) DMM_MODE_##id,
    DMM_MODE_LIST(DMM_MODE_ENUM)
#undef DMM_MODE_ENUM
    DMM_MODE_COUNT,
};
