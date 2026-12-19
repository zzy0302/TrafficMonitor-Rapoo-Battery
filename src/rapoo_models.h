#ifndef RAPOO_MODELS_H
#define RAPOO_MODELS_H

/*
 * USB PID -> model name mapping for Rapoo VT Gen-2 / Gen-3 (VT_nrf54L) mice.
 * Source: Rapoo A-Hub (hub.rapoo.cn) VT_nrf54L device manifests.
 */

#include <stddef.h>
#include <stdint.h>

typedef struct RapooModelEntry {
    uint16_t    wired_pid;
    uint16_t    dongle_pid;
    const char* name;
} RapooModelEntry;

static const RapooModelEntry g_rapoo_models[] = {
    /* VT0 series */
    { 0x4610, 0x1410, "VT0" },
    { 0x4620, 0x1420, "VT0 MAX" },
    { 0x464A, 0x144A, "VT0 MAX MASTER" },
    { 0x46A1, 0x14A1, "VT0 Air MAX" },

    /* VT1 series */
    { 0x4615, 0x1415, "VT1" },
    { 0x4644, 0x1444, "VT1 MAX" },
    { 0x466A, 0x146A, "VT1S V2" },
    { 0x4B0A, 0x1B0A, "VT1S MAX V2" },

    /* VT2 series */
    { 0x4622, 0x1422, "VT2" },
    { 0x4668, 0x1468, "VT2 V2" },
    { 0x4623, 0x1423, "VT2 MAX" },
    { 0x4B09, 0x1B09, "VT2 MAX V2" },
    { 0x4675, 0x1475, "VT2 MAX MASTER V2" },
    { 0x4B12, 0x1B12, "VT2 Air MAX V2" },
    { 0x4B17, 0x1B17, "VT2 MAX GEN-3" },
    { 0x46A4, 0x14A4, "VT2K MAX" },
    { 0x465D, 0x145D, "VT2S V2" },
    { 0x4B04, 0x1B04, "VT2S MAX V2" },
    { 0x4676, 0x1476, "VT2S MAX MASTER V2" },
    { 0x4B13, 0x1B13, "VT2S Air MAX V2" },

    /* VT3 / VT3S series */
    { 0x4612, 0x1412, "VT3" },
    { 0x4662, 0x1462, "VT3 V2" },
    { 0x46A5, 0x14A5, "VT3 PRO V2" },
    { 0x4617, 0x1417, "VT3 MAX" },
    { 0x4B06, 0x1B06, "VT3 MAX V2" },
    { 0x466D, 0x146D, "VT3 MAX MASTER V2" },
    { 0x4B0C, 0x1B0C, "VT3 Air MAX V2" },
    { 0x4B18, 0x1B18, "VT3 MAX GEN-3" },
    { 0x4611, 0x1411, "VT3S" },
    { 0x4664, 0x1464, "VT3S V2" },
    { 0x46A6, 0x14A6, "VT3S PRO V2" },
    { 0x4621, 0x1421, "VT3S MAX" },
    { 0x4B07, 0x1B07, "VT3S MAX V2" },
    { 0x464B, 0x144B, "VT3S MAX MASTER" },
    { 0x466E, 0x146E, "VT3S MAX MASTER V2" },
    { 0x46A2, 0x14A2, "VT3S Air Max" },
    { 0x4B0D, 0x1B0D, "VT3S Air MAX V2" },

    /* VT4 series */
    { 0x465B, 0x145B, "VT4 V2" },
    { 0x4B03, 0x1B03, "VT4 MAX V2" },
    { 0x4677, 0x1477, "VT4 MAX MASTER V2" },
    { 0x4B14, 0x1B14, "VT4 Air MAX V2" },

    /* VT6 series */
    { 0x4651, 0x1451, "VT6" },
    { 0x4652, 0x1452, "VT6 MAX" },

    /* VT7 / VT7S series */
    { 0x4613, 0x1413, "VT7" },
    { 0x4660, 0x1460, "VT7 V2" },
    { 0x46A7, 0x14A7, "VT7 PRO V2" },
    { 0x4616, 0x1416, "VT7 MAX" },
    { 0x4B05, 0x1B05, "VT7 MAX V2" },
    { 0x4670, 0x1470, "VT7 MAX MASTER V2" },
    { 0x4B0E, 0x1B0E, "VT7 Air MAX V2" },
    { 0x4B19, 0x1B19, "VT7 MAX GEN-3" },
    { 0x4659, 0x1459, "VT7S V2" },
    { 0x46A8, 0x14A8, "VT7S PRO V2" },
    { 0x4B02, 0x1B02, "VT7S MAX V2" },
    { 0x4671, 0x1471, "VT7S MAX MASTER V2" },
    { 0x4B0F, 0x1B0F, "VT7S Air MAX V2" },

    /* VT8 series */
    { 0x466C, 0x146C, "VT8 V2" },
    { 0x4B0B, 0x1B0B, "VT8 MAX V2" },
    { 0x4678, 0x1478, "VT8 MAX MASTER V2" },
    { 0x4B15, 0x1B15, "VT8 Air MAX V2" },

    /* VT9 / VT9S series */
    { 0x4614, 0x1414, "VT9" },
    { 0x4666, 0x1466, "VT9 V2" },
    { 0x46A9, 0x14A9, "VT9 PRO V2" },
    { 0x4618, 0x1418, "VT9 MAX" },
    { 0x4B08, 0x1B08, "VT9 MAX V2" },
    { 0x4673, 0x1473, "VT9 MAX MASTER V2" },
    { 0x4B10, 0x1B10, "VT9 Air MAX V2" },
    { 0x4653, 0x1453, "VT9S V2" },
    { 0x46AA, 0x14AA, "VT9S PRO V2" },
    { 0x4B01, 0x1B01, "VT9S MAX V2" },
    { 0x4674, 0x1474, "VT9S MAX MASTER V2" },
    { 0x4B11, 0x1B11, "VT9S Air MAX V2" }
};

static const char* LookupRapooModel(uint16_t pid) {
    size_t i;
    if (pid == 0) return NULL;
    for (i = 0; i < sizeof(g_rapoo_models) / sizeof(g_rapoo_models[0]); i++) {
        if (g_rapoo_models[i].dongle_pid == pid || g_rapoo_models[i].wired_pid == pid) {
            return g_rapoo_models[i].name;
        }
    }
    return NULL;
}

#endif /* RAPOO_MODELS_H */
