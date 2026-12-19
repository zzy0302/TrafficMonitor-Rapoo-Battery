/*
 * RapooBattery.dll - TrafficMonitor Native x64 Plugin (ITMPlugin API v8)
 *
 * Read-only passive HID battery monitor for Rapoo VT Gen-2 / Gen-3 (VT_nrf54L)
 * wireless gaming mice (VID 0x24AE, UsagePage 0xFF00, Usage 0x0002, Report 0x07).
 *
 * Zero-write safety:
 *   - Never calls WriteFile, HidD_SetFeature, HidD_SetOutputReport, or HidD_GetInputReport.
 *   - Explicitly skips MI_02 / 513-byte firmware upgrade interfaces and P5 Plus dock (0x4827).
 *   - Passively listens using overlapped ReadFile (0% idle CPU, never wakes sleeping mice).
 *   - Throttles taskbar UI updates to every 120 seconds by default, with immediate refresh
 *     on first valid reading or charging state change.
 */

#define WIN32_LEAN_AND_MEAN
#include <stddef.h>
#include <stdint.h>
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>

#include "tm_plugin_abi.h"
#include "rapoo_hid.h"
#include "rapoo_models.h"

#ifndef HIDP_STATUS_SUCCESS
#define HIDP_STATUS_SUCCESS ((NTSTATUS)0x00110000L)
#endif

#define PLUGIN_VERSION          "1.2.0"
#define PLUGIN_REPO_URL         "https://github.com/zzy0302/TrafficMonitor-Rapoo-Battery"
#define PLUGIN_INI_NAME         "RapooBattery.ini"

#define IDC_EDIT_REFRESH        1001

#define DEFAULT_REFRESH_SEC     120
#define MIN_REFRESH_SEC         5
#define MAX_REFRESH_SEC         3600
#define RESCAN_INTERVAL_MS      8000ULL
#define SAVE_THROTTLE_MS        30000ULL
#define MAX_HID_SLOTS           4
#define MEDIAN_WINDOW           5

/* =========================================================================
 * Minimal freestanding memory & UTF-16 string helpers (no CRT dependency)
 * ========================================================================= */

#ifdef RAPOO_NO_CRT
void* memset(void* dst, int val, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    while (n--) {
        *p++ = (uint8_t)val;
    }
    return dst;
}

void* memcpy(void* dst, const void* src, size_t n) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}
#endif

static void mem_zero(void* dst, size_t n) {
    uint8_t* p = (uint8_t*)dst;
    while (n--) {
        *p++ = 0;
    }
}

static size_t wstr_len(const WCHAR* s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static void wstr_copy(WCHAR* dst, size_t cap, const WCHAR* src) {
    size_t i = 0;
    if (!dst || cap == 0) return;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static void wstr_cat(WCHAR* dst, size_t cap, const WCHAR* src) {
    size_t len = wstr_len(dst);
    if (len + 1 >= cap) return;
    wstr_copy(dst + len, cap - len, src);
}

static void wstr_cat_ascii(WCHAR* dst, size_t cap, const char* src) {
    size_t pos;
    if (!dst || !src || cap == 0) return;
    pos = wstr_len(dst);
    while (*src && pos + 1 < cap) {
        dst[pos++] = (WCHAR)(uint8_t)(*src++);
    }
    dst[pos] = 0;
}

static void wstr_append_int(WCHAR* dst, size_t cap, int32_t val) {
    WCHAR tmp[16];
    int i = 0;
    uint32_t u;
    if (val < 0) {
        wstr_cat(dst, cap, WSTR("-"));
        u = (uint32_t)(-(int64_t)val);
    } else {
        u = (uint32_t)val;
    }
    if (u == 0) {
        tmp[i++] = '0';
    } else {
        while (u > 0 && i < 14) {
            tmp[i++] = (WCHAR)('0' + (u % 10));
            u /= 10;
        }
    }
    size_t pos = wstr_len(dst);
    while (i > 0 && pos + 1 < cap) {
        dst[pos++] = tmp[--i];
    }
    if (cap > 0) dst[pos] = 0;
}

static void wstr_append_hex16(WCHAR* dst, size_t cap, uint16_t val) {
    static const char hex[] = "0123456789ABCDEF";
    WCHAR tmp[5];
    tmp[0] = (WCHAR)hex[(val >> 12) & 0xF];
    tmp[1] = (WCHAR)hex[(val >> 8) & 0xF];
    tmp[2] = (WCHAR)hex[(val >> 4) & 0xF];
    tmp[3] = (WCHAR)hex[val & 0xF];
    tmp[4] = 0;
    wstr_cat(dst, cap, tmp);
}

static WCHAR ascii_lower(WCHAR c) {
    if (c >= 'A' && c <= 'Z') return (WCHAR)(c + ('a' - 'A'));
    return c;
}

static int wstr_equals_icase(const WCHAR* a, const WCHAR* b) {
    size_t i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return 0;
        i++;
    }
    return a[i] == 0 && b[i] == 0;
}

static int wstr_icontains_ascii(const WCHAR* hay, const char* needle) {
    size_t i, j;
    if (!hay || !needle || !needle[0]) return 0;
    for (i = 0; hay[i]; i++) {
        for (j = 0; needle[j]; j++) {
            WCHAR hc = ascii_lower(hay[i + j]);
            WCHAR nc = ascii_lower((WCHAR)(uint8_t)needle[j]);
            if (!hc || hc != nc) break;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

/* =========================================================================
 * Shared Battery State & INI Persistence
 * ========================================================================= */

typedef struct MouseSharedState {
    int32_t  percent;             /* 0..100, or -1 if unknown */
    int32_t  has_percent;         /* 1 if valid reading exists (live or cached) */
    int32_t  live_percent_seen;   /* 1 if at least one live valid frame arrived */
    int32_t  charging;            /* 1 if charging */
    int32_t  receiver_online;     /* 1 if at least one FF00:0002 interface is open */
    int32_t  conn_mode;           /* enum RapooConnMode */
    int32_t  rf_connected;        /* 1 if RF link bit is set */
    int32_t  rf_rssi;             /* positive dBm magnitude, e.g. 58 => -58 dBm */
    int32_t  x_cpi;               /* e.g. 800 */
    int32_t  last_raw_bat_status; /* -1=none, 0=invalid, 1=discharging, 2/3=charging */
    uint16_t usb_pid;             /* last active USB ProductID */
    uint64_t last_frame_tick;     /* GetTickCount64() of any valid Report 0x07 */
    uint64_t last_battery_tick;   /* GetTickCount64() of last valid battery report */
    WCHAR    product_name[64];    /* optional HID product string */
} MouseSharedState;

static HINSTANCE        g_hModule = NULL;
static volatile LONG    g_init_state = 0; /* 0=uninit, 1=initializing, 2=ready */
static CRITICAL_SECTION g_lock;
static HANDLE           g_stop_event = NULL;
static HANDLE           g_worker_thread = NULL;

static MouseSharedState g_state = {
    -1, 0, 0, 0, 0, CONN_UNKNOWN, 0, 0, 0, -1, 0, 0, 0, { 0 }
};

static int32_t          g_recent_pct[MEDIAN_WINDOW];
static int32_t          g_recent_count = 0;
static int32_t          g_recent_idx = 0;
static volatile LONG    g_state_dirty = 0;

static WCHAR            g_ini_path[MAX_PATH] = { 0 };
static uint32_t         g_refresh_seconds = DEFAULT_REFRESH_SEC;
static int32_t          g_sep_with_space = 1;
static int32_t          g_hide_percent = 0;

/* UI-owned display buffers (only written inside DataRequired / OnPluginCommand) */
static WCHAR            g_value_text[32] = { '-', '-', ' ', '%', 0 };
static WCHAR            g_tooltip_text[256] = { 0 };
static int32_t          g_disp_percent = -1;
static int32_t          g_disp_has_percent = 0;
static int32_t          g_disp_charging = 0;
static int32_t          g_first_ui_sync_done = 0;
static volatile LONG    g_force_ui_sync = 1;
static uint64_t         g_last_ui_sync_tick = 0;

static void BuildDefaultIniPath(void) {
    WCHAR modPath[MAX_PATH];
    DWORD len;
    if (g_ini_path[0] != 0) return;
    len = GetModuleFileNameW(g_hModule, modPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return;
    while (len > 0 && modPath[len - 1] != '\\' && modPath[len - 1] != '/') {
        len--;
    }
    modPath[len] = 0;
    wstr_copy(g_ini_path, MAX_PATH, modPath);
    wstr_cat(g_ini_path, MAX_PATH, WSTR(PLUGIN_INI_NAME));
}

static void LoadStateFromIniLocked(void) {
    int32_t pct, chg, dpi, rssi, ref_sec;
    if (g_ini_path[0] == 0) {
        BuildDefaultIniPath();
    }
    if (g_ini_path[0] == 0) return;

    ref_sec = (int32_t)GetPrivateProfileIntW(
        WSTR("settings"), WSTR("refresh_seconds"), DEFAULT_REFRESH_SEC, g_ini_path);
    if (ref_sec < MIN_REFRESH_SEC) ref_sec = MIN_REFRESH_SEC;
    if (ref_sec > MAX_REFRESH_SEC) ref_sec = MAX_REFRESH_SEC;
    g_refresh_seconds = (uint32_t)ref_sec;

    if (!g_state.live_percent_seen) {
        pct  = (int32_t)GetPrivateProfileIntW(WSTR("state"), WSTR("percent"), -1, g_ini_path);
        chg  = (int32_t)GetPrivateProfileIntW(WSTR("state"), WSTR("charging"), 0, g_ini_path);
        dpi  = (int32_t)GetPrivateProfileIntW(WSTR("state"), WSTR("dpi"), 0, g_ini_path);
        rssi = (int32_t)GetPrivateProfileIntW(WSTR("state"), WSTR("rssi"), 0, g_ini_path);
        if (pct >= 0 && pct <= 100) {
            g_state.percent = pct;
            g_state.has_percent = 1;
            g_state.charging = (chg != 0) ? 1 : 0;
            if (dpi > 0 && g_state.x_cpi == 0) g_state.x_cpi = dpi;
            if (rssi > 0 && g_state.rf_rssi == 0) g_state.rf_rssi = rssi;
            InterlockedExchange(&g_force_ui_sync, 1);
        }
    }
}

static void WriteIniInt(const WCHAR* section, const WCHAR* key, int32_t val, const WCHAR* path) {
    WCHAR numBuf[32];
    numBuf[0] = 0;
    wstr_append_int(numBuf, 32, val);
    WritePrivateProfileStringW(section, key, numBuf, path);
}

static void SaveSettingsToIni(void) {
    WCHAR iniPath[MAX_PATH];
    uint32_t ref_sec;

    EnterCriticalSection(&g_lock);
    if (g_ini_path[0] == 0) BuildDefaultIniPath();
    wstr_copy(iniPath, MAX_PATH, g_ini_path);
    ref_sec = g_refresh_seconds;
    LeaveCriticalSection(&g_lock);

    if (iniPath[0] == 0) return;
    WriteIniInt(WSTR("settings"), WSTR("refresh_seconds"), (int32_t)ref_sec, iniPath);
}

static void SaveStateToIni(void) {
    WCHAR iniPath[MAX_PATH];
    int32_t pct, has_pct, chg, dpi, rssi;
    uint32_t ref_sec;

    EnterCriticalSection(&g_lock);
    if (g_ini_path[0] == 0) BuildDefaultIniPath();
    wstr_copy(iniPath, MAX_PATH, g_ini_path);
    pct = g_state.percent;
    has_pct = g_state.has_percent;
    chg = g_state.charging;
    dpi = g_state.x_cpi;
    rssi = g_state.rf_rssi;
    ref_sec = g_refresh_seconds;
    LeaveCriticalSection(&g_lock);

    if (!has_pct || pct < 0 || pct > 100 || iniPath[0] == 0) return;

    WriteIniInt(WSTR("state"), WSTR("percent"), pct, iniPath);
    WriteIniInt(WSTR("state"), WSTR("charging"), chg, iniPath);
    WriteIniInt(WSTR("state"), WSTR("dpi"), dpi, iniPath);
    WriteIniInt(WSTR("state"), WSTR("rssi"), rssi, iniPath);
    WriteIniInt(WSTR("settings"), WSTR("refresh_seconds"), (int32_t)ref_sec, iniPath);
}

/* Smooth out single-frame ADC jitter using a small sliding median window. */
static int32_t PushAndGetMedianPercent(int32_t sample) {
    int32_t sorted[MEDIAN_WINDOW];
    int32_t n, i, j;

    g_recent_pct[g_recent_idx] = sample;
    g_recent_idx = (g_recent_idx + 1) % MEDIAN_WINDOW;
    if (g_recent_count < MEDIAN_WINDOW) g_recent_count++;

    if (g_recent_count < 3) {
        return sample;
    }

    n = g_recent_count;
    for (i = 0; i < n; i++) sorted[i] = g_recent_pct[i];
    for (i = 1; i < n; i++) {
        int32_t key = sorted[i];
        j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }
    return sorted[n / 2];
}

/* =========================================================================
 * HID Passive Listener Worker Thread
 * ========================================================================= */

typedef struct HidSlot {
    HANDLE     hDev;
    HANDLE     hEvent;
    OVERLAPPED ov;
    uint8_t    buf[RAPOO_MAX_REPORT_LEN];
    DWORD      report_len;
    USHORT     pid;
    BOOL       pending;
    WCHAR      product_name[64];
    WCHAR      path[384];
} HidSlot;

static int CountActiveSlots(const HidSlot* slots) {
    int i, count = 0;
    for (i = 0; i < MAX_HID_SLOTS; i++) {
        if (slots[i].hDev != INVALID_HANDLE_VALUE) count++;
    }
    return count;
}

static void CloseHidSlot(HidSlot* slots, int idx) {
    HidSlot* s = &slots[idx];
    if (s->hDev != INVALID_HANDLE_VALUE) {
        if (s->pending) {
            DWORD dummy = 0;
            CancelIo(s->hDev);
            GetOverlappedResult(s->hDev, &s->ov, &dummy, FALSE);
            s->pending = FALSE;
        }
        CloseHandle(s->hDev);
        s->hDev = INVALID_HANDLE_VALUE;
    }
    s->path[0] = 0;
    s->product_name[0] = 0;
    s->pid = 0;
    s->report_len = 0;

    if (CountActiveSlots(slots) == 0) {
        EnterCriticalSection(&g_lock);
        g_state.receiver_online = 0;
        LeaveCriticalSection(&g_lock);
    }
}

static void ProcessHidReport(const HidSlot* slot, const uint8_t* buf, DWORD len) {
    uint16_t x_cpi, y_cpi;
    uint8_t bat_status, bat_pct, conn_proto, rf_byte, rf_conn, rf_rssi;
    int32_t is_wired_if;
    uint64_t now;
    int32_t first_live = 0;

    if (len < RAPOO_MIN_REPORT_LEN || buf[RAPOO_OFF_REPORT_ID] != RAPOO_REPORT_ID) {
        return;
    }

    x_cpi = (uint16_t)((uint16_t)buf[RAPOO_OFF_XCPI] | ((uint16_t)buf[RAPOO_OFF_XCPI + 1] << 8));
    y_cpi = (uint16_t)((uint16_t)buf[RAPOO_OFF_YCPI] | ((uint16_t)buf[RAPOO_OFF_YCPI + 1] << 8));
    if (x_cpi == 0 && y_cpi == 0) {
        return;
    }

    conn_proto  = (uint8_t)(buf[RAPOO_OFF_PROTO] & 0x0F);
    bat_status  = buf[RAPOO_OFF_BAT_STATUS];
    bat_pct     = buf[RAPOO_OFF_BAT_PCT];
    rf_byte     = buf[RAPOO_OFF_RF_STATE];
    rf_conn     = (uint8_t)((rf_byte >> 7) & 1);
    rf_rssi     = (uint8_t)(rf_byte & 0x7F);
    is_wired_if = (slot->pid >= RAPOO_WIRED_PID_MIN) ? 1 : 0;
    now         = GetTickCount64();

    EnterCriticalSection(&g_lock);
    g_state.receiver_online = 1;
    g_state.last_frame_tick = now;
    g_state.usb_pid = slot->pid;
    if (slot->product_name[0]) {
        wstr_copy(g_state.product_name, 64, slot->product_name);
    }
    g_state.x_cpi = (int32_t)x_cpi;
    g_state.rf_connected = (int32_t)rf_conn;
    if (rf_conn && rf_rssi > 0 && rf_rssi < 127) {
        g_state.rf_rssi = (int32_t)rf_rssi;
    }
    g_state.last_raw_bat_status = (int32_t)bat_status;

    if (is_wired_if) {
        g_state.conn_mode = CONN_WIRED;
    } else if (rf_conn) {
        g_state.conn_mode = CONN_24G;
    } else if (conn_proto == 2) {
        g_state.conn_mode = CONN_BLUETOOTH;
    }

    /*
     * Strict Rapoo Hub validation:
     *   - status 0: unready/placeholder (ignore)
     *   - status 1: valid discharging percentage (0..100)
     *   - status 2/3: charging
     */
    if (bat_status == RAPOO_BAT_DISCHARGING && bat_pct <= 100) {
        if (!g_state.live_percent_seen) first_live = 1;
        g_state.percent = PushAndGetMedianPercent((int32_t)bat_pct);
        g_state.has_percent = 1;
        g_state.live_percent_seen = 1;
        g_state.charging = is_wired_if ? 1 : 0;
        g_state.last_battery_tick = now;
        InterlockedExchange(&g_state_dirty, 1);
    } else if (bat_status == RAPOO_BAT_CHARGING || bat_status == RAPOO_BAT_CHARGING_ALT) {
        int valid_pct = (bat_pct <= 100 && (bat_pct > 0 || bat_status == RAPOO_BAT_CHARGING_ALT));
        if (!g_state.live_percent_seen && valid_pct) {
            first_live = 1;
        }
        g_state.charging = 1;
        if (valid_pct) {
            g_state.percent = PushAndGetMedianPercent((int32_t)bat_pct);
            g_state.has_percent = 1;
            g_state.live_percent_seen = 1;
        }
        g_state.last_battery_tick = now;
        InterlockedExchange(&g_state_dirty, 1);
    }
    LeaveCriticalSection(&g_lock);

    if (first_live) {
        InterlockedExchange(&g_force_ui_sync, 1);
    }
}

static void ScanRapooInterfaces(HidSlot* slots, uint8_t* detailBuf, DWORD detailBufCap) {
    GUID hidGuid;
    HDEVINFO devInfo;
    SP_DEVICE_INTERFACE_DATA ifData;
    DWORD idx = 0;
    int i;

    HidD_GetHidGuid(&hidGuid);
    devInfo = SetupDiGetClassDevsW(&hidGuid, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devInfo == INVALID_HANDLE_VALUE) return;

    mem_zero(&ifData, sizeof(ifData));
    ifData.cbSize = sizeof(SP_DEVICE_INTERFACE_DATA);

    while (SetupDiEnumDeviceInterfaces(devInfo, NULL, &hidGuid, idx++, &ifData)) {
        DWORD reqSize = 0;
        SP_DEVICE_INTERFACE_DETAIL_DATA_W* detail;
        const WCHAR* devPath;
        int alreadyOpen = 0;
        int freeIdx = -1;
        HANDLE hProbe;
        HIDD_ATTRIBUTES attr;
        PHIDP_PREPARSED_DATA prep = NULL;
        HIDP_CAPS caps;
        NTSTATUS rc;
        WCHAR prodName[64];
        HANDLE hRead;

        SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, NULL, 0, &reqSize, NULL);
        if (reqSize == 0 || reqSize > detailBufCap) continue;

        detail = (SP_DEVICE_INTERFACE_DETAIL_DATA_W*)detailBuf;
        mem_zero(detail, reqSize);
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devInfo, &ifData, detail, reqSize, NULL, NULL)) {
            continue;
        }

        devPath = detail->DevicePath;
        if (!wstr_icontains_ascii(devPath, "vid_24ae")) continue;
        /* Never open MI_02 (513-byte firmware upgrade pipe) */
        if (wstr_icontains_ascii(devPath, "mi_02")) continue;
        if (wstr_len(devPath) >= 380) continue;

        for (i = 0; i < MAX_HID_SLOTS; i++) {
            if (slots[i].hDev != INVALID_HANDLE_VALUE) {
                if (wstr_equals_icase(slots[i].path, devPath)) {
                    alreadyOpen = 1;
                    break;
                }
            } else if (freeIdx < 0) {
                freeIdx = i;
            }
        }
        if (alreadyOpen || freeIdx < 0) continue;

        /* Metadata-only query handle (dwDesiredAccess = 0) */
        hProbe = CreateFileW(devPath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (hProbe == INVALID_HANDLE_VALUE) continue;

        mem_zero(&attr, sizeof(attr));
        attr.Size = sizeof(HIDD_ATTRIBUTES);
        if (!HidD_GetAttributes(hProbe, &attr) ||
            attr.VendorID != RAPOO_VID ||
            attr.ProductID == RAPOO_PID_P5_PLUS_DOCK) {
            CloseHandle(hProbe);
            continue;
        }

        if (!HidD_GetPreparsedData(hProbe, &prep) || !prep) {
            CloseHandle(hProbe);
            continue;
        }
        mem_zero(&caps, sizeof(caps));
        rc = HidP_GetCaps(prep, &caps);
        HidD_FreePreparsedData(prep);

        prodName[0] = 0;
        if (rc == HIDP_STATUS_SUCCESS) {
            if (HidD_GetProductString(hProbe, prodName, sizeof(prodName))) {
                prodName[63] = 0;
            }
        }
        CloseHandle(hProbe);

        if (rc != HIDP_STATUS_SUCCESS) continue;
        if (caps.UsagePage != RAPOO_USAGE_PAGE || caps.Usage != RAPOO_BATTERY_USAGE) continue;
        if (caps.InputReportByteLength < RAPOO_MIN_REPORT_LEN ||
            caps.InputReportByteLength > RAPOO_MAX_REPORT_LEN ||
            caps.InputReportByteLength == RAPOO_FW_REPORT_LEN) {
            continue;
        }

        /* Read-only overlapped handle for passive Report 0x07 listening */
        hRead = CreateFileW(
            devPath,
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL,
            OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED,
            NULL
        );
        if (hRead == INVALID_HANDLE_VALUE) continue;

        slots[freeIdx].hDev = hRead;
        slots[freeIdx].report_len = caps.InputReportByteLength;
        slots[freeIdx].pid = attr.ProductID;
        slots[freeIdx].pending = FALSE;
        wstr_copy(slots[freeIdx].product_name, 64, prodName);
        wstr_copy(slots[freeIdx].path, 384, devPath);

        EnterCriticalSection(&g_lock);
        if (g_state.usb_pid == 0) {
            g_state.usb_pid = attr.ProductID;
            if (prodName[0]) {
                wstr_copy(g_state.product_name, 64, prodName);
            }
        }
        LeaveCriticalSection(&g_lock);
    }

    SetupDiDestroyDeviceInfoList(devInfo);
}

static DWORD TM_ABI HidWorkerThread(LPVOID param) {
    HANDLE heap = GetProcessHeap();
    DWORD detailCap = 1024;
    HidSlot* slots;
    uint8_t* detailBuf;
    uint64_t lastScanTick = 0;
    uint64_t lastSaveTick = 0;
    int i;
    (void)param;

    slots = (HidSlot*)HeapAlloc(heap, HEAP_ZERO_MEMORY, sizeof(HidSlot) * MAX_HID_SLOTS);
    detailBuf = (uint8_t*)HeapAlloc(heap, HEAP_ZERO_MEMORY, detailCap);
    if (!slots || !detailBuf) {
        if (slots) HeapFree(heap, 0, slots);
        if (detailBuf) HeapFree(heap, 0, detailBuf);
        return 0;
    }

    for (i = 0; i < MAX_HID_SLOTS; i++) {
        slots[i].hDev = INVALID_HANDLE_VALUE;
        slots[i].hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    }

    for (;;) {
        uint64_t now;
        int activeCount;
        HANDLE waitHandles[1 + MAX_HID_SLOTS];
        int waitSlotIdx[1 + MAX_HID_SLOTS];
        DWORD waitCount;
        DWORD waitMs;
        DWORD wr;

        if (WaitForSingleObject(g_stop_event, 0) == WAIT_OBJECT_0) {
            break;
        }

        now = GetTickCount64();
        activeCount = CountActiveSlots(slots);

        if (lastScanTick == 0 || (now - lastScanTick) >= RESCAN_INTERVAL_MS || activeCount == 0) {
            ScanRapooInterfaces(slots, detailBuf, detailCap);
            lastScanTick = now;
            activeCount = CountActiveSlots(slots);
            EnterCriticalSection(&g_lock);
            g_state.receiver_online = (activeCount > 0) ? 1 : 0;
            LeaveCriticalSection(&g_lock);
        }

        /* Issue overlapped ReadFile on all open slots */
        for (i = 0; i < MAX_HID_SLOTS; i++) {
            int burst = 0;
            while (slots[i].hDev != INVALID_HANDLE_VALUE && !slots[i].pending && burst < 8) {
                DWORD bytesRead = 0;
                BOOL ok;
                burst++;
                ResetEvent(slots[i].hEvent);
                mem_zero(&slots[i].ov, sizeof(OVERLAPPED));
                slots[i].ov.hEvent = slots[i].hEvent;
                ok = ReadFile(slots[i].hDev, slots[i].buf, slots[i].report_len, &bytesRead, &slots[i].ov);
                if (ok) {
                    if (bytesRead > 0) {
                        ProcessHidReport(&slots[i], slots[i].buf, bytesRead);
                    }
                } else {
                    DWORD err = GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        slots[i].pending = TRUE;
                    } else {
                        CloseHidSlot(slots, i);
                    }
                }
            }
        }

        /* Persist dirty battery state at most once per SAVE_THROTTLE_MS */
        now = GetTickCount64();
        if (g_state_dirty && (lastSaveTick == 0 || (now - lastSaveTick) >= SAVE_THROTTLE_MS)) {
            if (InterlockedCompareExchange(&g_state_dirty, 0, 1) == 1) {
                SaveStateToIni();
                lastSaveTick = now;
            }
        }

        waitHandles[0] = g_stop_event;
        waitSlotIdx[0] = -1;
        waitCount = 1;
        for (i = 0; i < MAX_HID_SLOTS; i++) {
            if (slots[i].hDev != INVALID_HANDLE_VALUE && slots[i].pending && slots[i].hEvent != NULL) {
                waitHandles[waitCount] = slots[i].hEvent;
                waitSlotIdx[waitCount] = i;
                waitCount++;
            }
        }

        if (now - lastScanTick < RESCAN_INTERVAL_MS) {
            uint64_t rem = RESCAN_INTERVAL_MS - (now - lastScanTick);
            waitMs = (rem > 5000ULL) ? 5000 : (DWORD)rem;
            if (waitMs < 100) waitMs = 100;
        } else {
            waitMs = 500;
        }

        wr = WaitForMultipleObjects(waitCount, waitHandles, FALSE, waitMs);
        if (wr == WAIT_OBJECT_0) {
            break;
        }
        if (wr > WAIT_OBJECT_0 && wr < WAIT_OBJECT_0 + waitCount) {
            int sIdx = waitSlotIdx[wr - WAIT_OBJECT_0];
            if (sIdx >= 0 && sIdx < MAX_HID_SLOTS && slots[sIdx].pending) {
                DWORD bytesRead = 0;
                BOOL ok = GetOverlappedResult(slots[sIdx].hDev, &slots[sIdx].ov, &bytesRead, FALSE);
                slots[sIdx].pending = FALSE;
                if (ok && bytesRead > 0) {
                    ProcessHidReport(&slots[sIdx], slots[sIdx].buf, bytesRead);
                } else if (!ok) {
                    CloseHidSlot(slots, sIdx);
                }
            }
        }
    }

    if (InterlockedCompareExchange(&g_state_dirty, 0, 1) == 1) {
        SaveStateToIni();
    }

    for (i = 0; i < MAX_HID_SLOTS; i++) {
        CloseHidSlot(slots, i);
        if (slots[i].hEvent) {
            CloseHandle(slots[i].hEvent);
            slots[i].hEvent = NULL;
        }
    }
    HeapFree(heap, 0, slots);
    HeapFree(heap, 0, detailBuf);
    return 0;
}

static void EnsurePluginStarted(void) {
    LONG prev = InterlockedCompareExchange(&g_init_state, 1, 0);
    if (prev == 0) {
        InitializeCriticalSection(&g_lock);
        EnterCriticalSection(&g_lock);
        LoadStateFromIniLocked();
        LeaveCriticalSection(&g_lock);

        g_stop_event = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (g_stop_event != NULL) {
            g_worker_thread = CreateThread(NULL, 0, HidWorkerThread, NULL, 0, NULL);
        }
        InterlockedExchange(&g_init_state, 2);
    } else {
        while (g_init_state != 2) {
            Sleep(1);
        }
    }
}

/* =========================================================================
 * UI Formatting Helpers
 * ========================================================================= */

static void FormatTooltipText(const MouseSharedState* snap) {
    const char* model = LookupRapooModel(snap->usb_pid);
    g_tooltip_text[0] = 0;
    if (model) {
        wstr_cat(g_tooltip_text, 256, WSTR("雷柏 "));
        wstr_cat_ascii(g_tooltip_text, 256, model);
        wstr_cat(g_tooltip_text, 256, WSTR(": "));
    } else {
        wstr_cat(g_tooltip_text, 256, WSTR("雷柏鼠标: "));
    }

    if (g_disp_has_percent && g_disp_percent >= 0 && g_disp_percent <= 100) {
        wstr_append_int(g_tooltip_text, 256, g_disp_percent);
        wstr_cat(g_tooltip_text, 256, WSTR("%"));
        if (g_disp_charging) {
            wstr_cat(g_tooltip_text, 256, WSTR(" [充电中]"));
        }
        if (!snap->receiver_online) {
            wstr_cat(g_tooltip_text, 256, WSTR(" (离线缓存)"));
            return;
        }

        wstr_cat(g_tooltip_text, 256, WSTR(" ("));
        if (snap->conn_mode == CONN_WIRED) {
            wstr_cat(g_tooltip_text, 256, WSTR("有线"));
        } else if (snap->conn_mode == CONN_BLUETOOTH) {
            wstr_cat(g_tooltip_text, 256, WSTR("蓝牙"));
        } else {
            wstr_cat(g_tooltip_text, 256, WSTR("2.4G"));
            if (snap->rf_connected && snap->rf_rssi > 0) {
                wstr_cat(g_tooltip_text, 256, WSTR(" -"));
                wstr_append_int(g_tooltip_text, 256, snap->rf_rssi);
                wstr_cat(g_tooltip_text, 256, WSTR("dBm"));
            }
        }
        if (snap->x_cpi > 0) {
            wstr_cat(g_tooltip_text, 256, WSTR(", "));
            wstr_append_int(g_tooltip_text, 256, snap->x_cpi);
            wstr_cat(g_tooltip_text, 256, WSTR(" DPI"));
        }
        if (!snap->live_percent_seen) {
            wstr_cat(g_tooltip_text, 256, WSTR(", 缓存"));
        }
        if (snap->last_raw_bat_status == RAPOO_BAT_INVALID) {
            wstr_cat(g_tooltip_text, 256, WSTR(", status=0"));
        }
        wstr_cat(g_tooltip_text, 256, WSTR(")"));
    } else if (snap->receiver_online) {
        if (snap->last_raw_bat_status == RAPOO_BAT_INVALID) {
            wstr_cat(g_tooltip_text, 256, WSTR("电量未就绪 (status=0，可开关重启鼠标)"));
        } else {
            wstr_cat(g_tooltip_text, 256, WSTR("等待鼠标唤醒上报"));
        }
    } else {
        wstr_cat(g_tooltip_text, 256, WSTR("未检测到接收器"));
    }
}

static void SyncUiStrings(int forceNow) {
    MouseSharedState snap;
    uint32_t refreshSec;
    uint64_t now = GetTickCount64();
    int shouldUpdateValue = 0;
    LONG forced;

    EnsurePluginStarted();

    EnterCriticalSection(&g_lock);
    snap = g_state;
    refreshSec = g_refresh_seconds;
    LeaveCriticalSection(&g_lock);

    forced = InterlockedExchange(&g_force_ui_sync, 0);

    if (forceNow || forced || !g_first_ui_sync_done) {
        shouldUpdateValue = 1;
    } else if (!g_disp_has_percent && snap.has_percent) {
        shouldUpdateValue = 1;
    } else if (snap.has_percent && g_disp_charging != snap.charging) {
        shouldUpdateValue = 1;
    } else if ((now - g_last_ui_sync_tick) >= (uint64_t)refreshSec * 1000ULL) {
        shouldUpdateValue = 1;
    }

    if (shouldUpdateValue) {
        g_first_ui_sync_done = 1;
        g_last_ui_sync_tick = now;
        g_disp_has_percent = snap.has_percent;
        g_disp_percent = snap.percent;
        g_disp_charging = snap.charging;

        if (snap.has_percent && snap.percent >= 0 && snap.percent <= 100) {
            g_value_text[0] = 0;
            wstr_append_int(g_value_text, 32, snap.percent);
            if (!g_hide_percent) {
                wstr_cat(g_value_text, 32, g_sep_with_space ? WSTR(" %") : WSTR("%"));
            }
            if (snap.charging) {
                wstr_cat(g_value_text, 32, WSTR("+"));
            }
        } else {
            wstr_copy(g_value_text, 32, g_sep_with_space ? WSTR("-- %") : WSTR("--%"));
        }
    }

    FormatTooltipText(&snap);
}

static void FormatDetailMessage(WCHAR* msg, size_t cap, const MouseSharedState* snap, uint32_t refreshSec, uint64_t now) {
    const char* model = LookupRapooModel(snap->usb_pid);

    msg[0] = 0;
    if (model) {
        wstr_cat(msg, cap, WSTR("鼠标型号: 雷柏 "));
        wstr_cat_ascii(msg, cap, model);
        wstr_cat(msg, cap, WSTR("\r\n"));
    }

    wstr_cat(msg, cap, WSTR("设备状态: "));
    wstr_cat(msg, cap, snap->receiver_online ? WSTR("已连接\r\n") : WSTR("未检测到接收器\r\n"));

    if (snap->usb_pid != 0) {
        wstr_cat(msg, cap, WSTR("连接方式: "));
        wstr_cat(msg, cap, (snap->usb_pid >= RAPOO_WIRED_PID_MIN) ? WSTR("USB 有线 (24AE:") : WSTR("2.4G 接收器 (24AE:"));
        wstr_append_hex16(msg, cap, snap->usb_pid);
        wstr_cat(msg, cap, WSTR(")\r\n"));
    }

    wstr_cat(msg, cap, WSTR("当前电量: "));
    if (snap->has_percent && snap->percent >= 0) {
        wstr_append_int(msg, cap, snap->percent);
        wstr_cat(msg, cap, snap->charging ? WSTR("% (充电中)\r\n") : WSTR("% (放电中)\r\n"));
    } else {
        wstr_cat(msg, cap, WSTR("等待鼠标唤醒上报\r\n"));
    }

    if (snap->x_cpi > 0) {
        wstr_cat(msg, cap, WSTR("当前 DPI: "));
        wstr_append_int(msg, cap, snap->x_cpi);
        wstr_cat(msg, cap, WSTR("\r\n"));
    }
    if (snap->rf_connected && snap->rf_rssi > 0) {
        wstr_cat(msg, cap, WSTR("2.4G 信号: -"));
        wstr_append_int(msg, cap, snap->rf_rssi);
        wstr_cat(msg, cap, WSTR(" dBm\r\n"));
    }
    if (snap->last_raw_bat_status >= 0) {
        wstr_cat(msg, cap, WSTR("电池状态码: "));
        wstr_append_int(msg, cap, snap->last_raw_bat_status);
        if (snap->last_raw_bat_status == RAPOO_BAT_INVALID) {
            wstr_cat(msg, cap, WSTR(" (未就绪)\r\n"));
        } else if (snap->last_raw_bat_status == RAPOO_BAT_DISCHARGING) {
            wstr_cat(msg, cap, WSTR(" (放电)\r\n"));
        } else {
            wstr_cat(msg, cap, WSTR(" (充电)\r\n"));
        }
    }
    if (snap->last_battery_tick > 0 && now >= snap->last_battery_tick) {
        int32_t ageSec = (int32_t)((now - snap->last_battery_tick) / 1000ULL);
        wstr_cat(msg, cap, WSTR("最近有效帧: "));
        wstr_append_int(msg, cap, ageSec);
        wstr_cat(msg, cap, WSTR(" 秒前\r\n"));
    }
    wstr_cat(msg, cap, WSTR("刷新周期: "));
    wstr_append_int(msg, cap, (int32_t)refreshSec);
    wstr_cat(msg, cap, WSTR(" 秒"));
}

/* =========================================================================
 * IPluginItem virtual method implementations
 * ========================================================================= */

static const WCHAR* TM_ABI Item_GetItemName(const void* self) {
    (void)self;
    return WSTR("雷柏鼠标电量");
}

static const WCHAR* TM_ABI Item_GetItemId(const void* self) {
    (void)self;
    return WSTR("RapooBattery");
}

static const WCHAR* TM_ABI Item_GetItemLabelText(const void* self) {
    (void)self;
    return WSTR("鼠标: ");
}

static const WCHAR* TM_ABI Item_GetItemValueText(const void* self) {
    (void)self;
    return g_value_text;
}

static const WCHAR* TM_ABI Item_GetItemValueSampleText(const void* self) {
    (void)self;
    return WSTR("100 %+");
}

static uint8_t TM_ABI Item_IsCustomDraw(const void* self) {
    (void)self;
    return 0;
}

static int32_t TM_ABI Item_GetItemWidth(const void* self) {
    (void)self;
    return 0;
}

static void TM_ABI Item_DrawItem(void* self, void* hDC, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t dark_mode) {
    (void)self; (void)hDC; (void)x; (void)y; (void)w; (void)h; (void)dark_mode;
}

static int32_t TM_ABI Item_GetItemWidthEx(const void* self, void* hDC) {
    (void)self; (void)hDC;
    return 0;
}

static int32_t TM_ABI Item_OnMouseEvent(void* self, int32_t type, int32_t x, int32_t y, void* hWnd, int32_t flag) {
    (void)self; (void)type; (void)x; (void)y; (void)hWnd; (void)flag;
    return 0;
}

static int32_t TM_ABI Item_OnKeyboardEvent(void* self, int32_t key, uint8_t ctrl, uint8_t shift, uint8_t alt, void* hWnd, int32_t flag) {
    (void)self; (void)key; (void)ctrl; (void)shift; (void)alt; (void)hWnd; (void)flag;
    return 0;
}

static void* TM_ABI Item_OnItemInfo(void* self, int32_t type, void* para1, void* para2) {
    (void)self; (void)type; (void)para1; (void)para2;
    return NULL;
}

static int32_t TM_ABI Item_IsDrawResourceUsageGraph(const void* self) {
    (void)self;
    return 1;
}

static float TM_ABI Item_GetResourceUsageGraphValue(const void* self) {
    (void)self;
    if (g_disp_has_percent && g_disp_percent >= 0 && g_disp_percent <= 100) {
        return (float)g_disp_percent * 0.01f;
    }
    return 0.0f;
}

static uint8_t TM_ABI Item_DrawItemEx(void* self, void* pDrawer, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t dark_mode) {
    (void)self; (void)pDrawer; (void)x; (void)y; (void)w; (void)h; (void)dark_mode;
    return 0;
}

static int32_t TM_ABI Item_IsDoubleLineExclusive(const void* self) {
    (void)self;
    return 0;
}

static const IPluginItemVtbl g_item_vtbl = {
    Item_GetItemName,
    Item_GetItemId,
    Item_GetItemLabelText,
    Item_GetItemValueText,
    Item_GetItemValueSampleText,
    Item_IsCustomDraw,
    Item_GetItemWidth,
    Item_DrawItem,
    Item_GetItemWidthEx,
    Item_OnMouseEvent,
    Item_OnKeyboardEvent,
    Item_OnItemInfo,
    Item_IsDrawResourceUsageGraph,
    Item_GetResourceUsageGraphValue,
    Item_DrawItemEx,
    Item_IsDoubleLineExclusive
};

static PluginItemObj g_battery_item = { &g_item_vtbl };

/* =========================================================================
 * ITMPlugin virtual method implementations
 * ========================================================================= */

static int32_t TM_ABI Plugin_GetAPIVersion(const void* self) {
    (void)self;
    return 8;
}

static void* TM_ABI Plugin_GetItem(void* self, int32_t index) {
    (void)self;
    return (index == 0) ? &g_battery_item : NULL;
}

static void TM_ABI Plugin_DataRequired(void* self) {
    (void)self;
    SyncUiStrings(0);
}

/* =========================================================================
 * Native Win32 Options Dialog (in-memory DLGTEMPLATE, zero .rc dependency)
 * ========================================================================= */

typedef struct OptionsDialogCtx {
    HFONT    hFont;
    uint32_t refresh_sec;
    int32_t  changed;
} OptionsDialogCtx;

static HWND CreateDlgCtrlDlu(
    HWND hDlg,
    HFONT hFont,
    const WCHAR* cls,
    const WCHAR* text,
    DWORD style,
    DWORD exStyle,
    int x, int y, int w, int h,
    int id
) {
    RECT rc;
    HWND hCtrl;
    rc.left = x;
    rc.top = y;
    rc.right = x + w;
    rc.bottom = y + h;
    MapDialogRect(hDlg, &rc);
    hCtrl = CreateWindowExW(
        exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        hDlg, (HMENU)(intptr_t)id, g_hModule, NULL
    );
    if (hCtrl && hFont) {
        SendMessageW(hCtrl, WM_SETFONT, (WPARAM)hFont, FALSE);
    }
    return hCtrl;
}

static void FormatOptionsDeviceLines(WCHAR* modelBuf, size_t modelCap, WCHAR* stateBuf, size_t stateCap) {
    MouseSharedState snap;
    const char* model;
    EnterCriticalSection(&g_lock);
    snap = g_state;
    LeaveCriticalSection(&g_lock);

    modelBuf[0] = 0;
    stateBuf[0] = 0;
    model = LookupRapooModel(snap.usb_pid);

    if (model) {
        wstr_cat(modelBuf, modelCap, WSTR("雷柏 "));
        wstr_cat_ascii(modelBuf, modelCap, model);
    } else if (snap.product_name[0]) {
        wstr_copy(modelBuf, modelCap, snap.product_name);
    } else if (snap.receiver_online) {
        wstr_cat(modelBuf, modelCap, WSTR("雷柏鼠标"));
    } else {
        wstr_cat(modelBuf, modelCap, WSTR("未检测到接收器"));
    }
    if (snap.usb_pid != 0) {
        wstr_cat(modelBuf, modelCap, WSTR(" (24AE:"));
        wstr_append_hex16(modelBuf, modelCap, snap.usb_pid);
        wstr_cat(modelBuf, modelCap, (snap.usb_pid >= RAPOO_WIRED_PID_MIN) ? WSTR(" · 有线)") : WSTR(" · 2.4G)"));
    }

    if (snap.has_percent && snap.percent >= 0) {
        wstr_append_int(stateBuf, stateCap, snap.percent);
        wstr_cat(stateBuf, stateCap, snap.charging ? WSTR("% 充电中") : WSTR("%"));
        if (snap.x_cpi > 0) {
            wstr_cat(stateBuf, stateCap, WSTR("  ·  "));
            wstr_append_int(stateBuf, stateCap, snap.x_cpi);
            wstr_cat(stateBuf, stateCap, WSTR(" DPI"));
        }
        if (snap.rf_rssi > 0 && snap.conn_mode != CONN_WIRED) {
            wstr_cat(stateBuf, stateCap, WSTR("  ·  -"));
            wstr_append_int(stateBuf, stateCap, snap.rf_rssi);
            wstr_cat(stateBuf, stateCap, WSTR(" dBm"));
        }
    } else if (snap.receiver_online) {
        wstr_cat(stateBuf, stateCap, WSTR("等待鼠标唤醒上报"));
    } else {
        wstr_cat(stateBuf, stateCap, WSTR("--"));
    }
}

static INT_PTR TM_ABI OptionsDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    OptionsDialogCtx* ctx = (OptionsDialogCtx*)GetWindowLongPtrW(hDlg, GWLP_USERDATA);

    if (msg == WM_SETFONT) {
        SetPropW(hDlg, WSTR("RBFont"), (HANDLE)wParam);
        return TRUE;
    }

    if (msg == WM_INITDIALOG) {
        WCHAR numBuf[16];
        WCHAR modelBuf[128];
        WCHAR stateBuf[128];
        HWND hEdit;

        ctx = (OptionsDialogCtx*)lParam;
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, (LONG_PTR)ctx);
        ctx->hFont = (HFONT)GetPropW(hDlg, WSTR("RBFont"));

        numBuf[0] = 0;
        wstr_append_int(numBuf, 16, (int32_t)ctx->refresh_sec);
        FormatOptionsDeviceLines(modelBuf, 128, stateBuf, 128);

        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), WSTR("刷新间隔 (秒):"),
            SS_LEFT, 0, 12, 15, 58, 12, -1);
        hEdit = CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("EDIT"), numBuf,
            ES_NUMBER | ES_AUTOHSCROLL | WS_TABSTOP, WS_EX_CLIENTEDGE,
            74, 12, 52, 14, IDC_EDIT_REFRESH);
        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), WSTR("5 - 3600"),
            SS_LEFT, 0, 132, 15, 48, 12, -1);

        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), WSTR("鼠标型号:"),
            SS_LEFT, 0, 12, 36, 58, 12, -1);
        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), modelBuf,
            SS_LEFT, 0, 74, 36, 154, 12, -1);

        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), WSTR("当前状态:"),
            SS_LEFT, 0, 12, 54, 58, 12, -1);
        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("STATIC"), stateBuf,
            SS_LEFT, 0, 74, 54, 154, 12, -1);

        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("BUTTON"), WSTR("确定"),
            BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 124, 78, 48, 16, IDOK);
        CreateDlgCtrlDlu(hDlg, ctx->hFont, WSTR("BUTTON"), WSTR("取消"),
            BS_PUSHBUTTON | WS_TABSTOP, 0, 178, 78, 48, 16, IDCANCEL);

        if (hEdit) {
            SendMessageW(hEdit, EM_SETLIMITTEXT, 4, 0);
            SetFocus(hEdit);
            SendMessageW(hEdit, EM_SETSEL, 0, -1);
            return FALSE;
        }
        return TRUE;
    }

    if (msg == WM_COMMAND) {
        WORD id = LOWORD(wParam);
        if (id == IDOK && ctx) {
            BOOL ok = FALSE;
            UINT val = GetDlgItemInt(hDlg, IDC_EDIT_REFRESH, &ok, FALSE);
            if (!ok || val < MIN_REFRESH_SEC || val > MAX_REFRESH_SEC) {
                MessageBoxW(hDlg, WSTR("刷新间隔需在 5 到 3600 秒之间。"),
                    WSTR("雷柏鼠标电量设置"), MB_OK | MB_ICONWARNING);
                return TRUE;
            }
            if (val != ctx->refresh_sec) {
                ctx->refresh_sec = val;
                ctx->changed = 1;
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
    }

    if (msg == WM_CLOSE) {
        EndDialog(hDlg, IDCANCEL);
        return TRUE;
    }

    if (msg == WM_DESTROY) {
        RemovePropW(hDlg, WSTR("RBFont"));
        return TRUE;
    }

    return FALSE;
}

static size_t AppendDlgWstr(uint8_t* buf, size_t pos, const WCHAR* s) {
    while (*s) {
        *(WCHAR*)(buf + pos) = *s++;
        pos += sizeof(WCHAR);
    }
    *(WCHAR*)(buf + pos) = 0;
    return pos + sizeof(WCHAR);
}

static int32_t TM_ABI Plugin_ShowOptionsDialog(void* self, void* hParent) {
    uint8_t tmplBuf[256];
    DLGTEMPLATE* dt;
    size_t pos;
    OptionsDialogCtx ctx;
    INT_PTR res;
    (void)self;

    EnsurePluginStarted();
    mem_zero(&ctx, sizeof(ctx));
    EnterCriticalSection(&g_lock);
    ctx.refresh_sec = g_refresh_seconds;
    LeaveCriticalSection(&g_lock);

    mem_zero(tmplBuf, sizeof(tmplBuf));
    dt = (DLGTEMPLATE*)tmplBuf;
    dt->style = DS_SETFONT | DS_MODALFRAME | DS_CENTER | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dt->cdit = 0;
    dt->x = 0;
    dt->y = 0;
    dt->cx = 238;
    dt->cy = 104;

    pos = sizeof(DLGTEMPLATE);
    *(WORD*)(tmplBuf + pos) = 0; pos += sizeof(WORD); /* no menu */
    *(WORD*)(tmplBuf + pos) = 0; pos += sizeof(WORD); /* default dialog class */
    pos = AppendDlgWstr(tmplBuf, pos, WSTR("雷柏鼠标电量设置"));
    *(WORD*)(tmplBuf + pos) = 9; pos += sizeof(WORD); /* 9pt font */
    pos = AppendDlgWstr(tmplBuf, pos, WSTR("Microsoft YaHei UI"));

    res = DialogBoxIndirectParamW(
        g_hModule, dt, (HWND)hParent, (DLGPROC)OptionsDlgProc, (LPARAM)&ctx);
    if (res == IDOK && ctx.changed) {
        EnterCriticalSection(&g_lock);
        g_refresh_seconds = ctx.refresh_sec;
        LeaveCriticalSection(&g_lock);
        SaveSettingsToIni();
        SyncUiStrings(1);
        return OR_OPTION_CHANGED;
    }
    return OR_OPTION_UNCHANGED;
}

static const WCHAR* TM_ABI Plugin_GetInfo(void* self, int32_t index) {
    (void)self;
    switch (index) {
    case TMI_NAME:
        return WSTR("雷柏鼠标电量 (Rapoo Battery)");
    case TMI_DESCRIPTION:
        return WSTR("只读被动监听雷柏 VT 二代/三代 (nRF54L) 无线鼠标电量，零写入低功耗。");
    case TMI_AUTHOR:
        return WSTR("zzy0302");
    case TMI_COPYRIGHT:
        return WSTR("MIT License");
    case TMI_VERSION:
        return WSTR(PLUGIN_VERSION);
    case TMI_URL:
        return WSTR(PLUGIN_REPO_URL);
    default:
        return WSTR("");
    }
}

static void TM_ABI Plugin_OnMonitorInfo(void* self, const void* monitor_info) {
    (void)self; (void)monitor_info;
}

static const WCHAR* TM_ABI Plugin_GetTooltipInfo(void* self) {
    (void)self;
    return g_tooltip_text;
}

static void TM_ABI Plugin_OnExtendedInfo(void* self, int32_t index, const WCHAR* data) {
    (void)self;
    if (!data) return;

    if (index == EI_TASKBAR_WND_SEPARATE_WITH_SPACE) {
        int32_t v = (data[0] == '0') ? 0 : 1;
        if (g_sep_with_space != v) {
            g_sep_with_space = v;
            InterlockedExchange(&g_force_ui_sync, 1);
        }
    } else if (index == EI_TASKBAR_WND_NOT_SHOW_PERCENT) {
        int32_t v = (data[0] != 0 && data[0] != '0') ? 1 : 0;
        if (g_hide_percent != v) {
            g_hide_percent = v;
            InterlockedExchange(&g_force_ui_sync, 1);
        }
    } else if (index == EI_CONFIG_DIR && data[0]) {
        EnsurePluginStarted();
        EnterCriticalSection(&g_lock);
        wstr_copy(g_ini_path, MAX_PATH, data);
        size_t len = wstr_len(g_ini_path);
        if (len > 0 && g_ini_path[len - 1] != '\\' && g_ini_path[len - 1] != '/') {
            wstr_cat(g_ini_path, MAX_PATH, WSTR("\\"));
        }
        wstr_cat(g_ini_path, MAX_PATH, WSTR(PLUGIN_INI_NAME));
        LoadStateFromIniLocked();
        LeaveCriticalSection(&g_lock);
        SyncUiStrings(1);
    }
}

static void* TM_ABI Plugin_GetPluginIcon(void* self) {
    (void)self;
    return NULL;
}

static int32_t TM_ABI Plugin_GetCommandCount(void* self) {
    (void)self;
    return 2;
}

static const WCHAR* TM_ABI Plugin_GetCommandName(void* self, int32_t command_index) {
    (void)self;
    if (command_index == 0) return WSTR("立即刷新鼠标电量");
    if (command_index == 1) return WSTR("查看雷柏鼠标连接详情");
    return NULL;
}

static void* TM_ABI Plugin_GetCommandIcon(void* self, int32_t command_index) {
    (void)self; (void)command_index;
    return NULL;
}

static void TM_ABI Plugin_OnPluginCommand(void* self, int32_t command_index, void* hWnd, void* para) {
    (void)self; (void)para;
    if (command_index == 0) {
        SyncUiStrings(1);
    } else if (command_index == 1) {
        WCHAR msg[512];
        MouseSharedState snap;
        uint32_t refreshSec;

        SyncUiStrings(1);
        EnterCriticalSection(&g_lock);
        snap = g_state;
        refreshSec = g_refresh_seconds;
        LeaveCriticalSection(&g_lock);

        FormatDetailMessage(msg, 512, &snap, refreshSec, GetTickCount64());
        MessageBoxW((HWND)hWnd, msg, WSTR("雷柏鼠标电量监控"), MB_OK | MB_ICONINFORMATION);
    }
}

static int32_t TM_ABI Plugin_IsCommandChecked(void* self, int32_t command_index) {
    (void)self; (void)command_index;
    return 0;
}

static void TM_ABI Plugin_OnInitialize(void* self, void* pApp) {
    (void)self; (void)pApp;
    EnsurePluginStarted();
}

static const ITMPluginVtbl g_plugin_vtbl = {
    Plugin_GetAPIVersion,
    Plugin_GetItem,
    Plugin_DataRequired,
    Plugin_ShowOptionsDialog,
    Plugin_GetInfo,
    Plugin_OnMonitorInfo,
    Plugin_GetTooltipInfo,
    Plugin_OnExtendedInfo,
    Plugin_GetPluginIcon,
    Plugin_GetCommandCount,
    Plugin_GetCommandName,
    Plugin_GetCommandIcon,
    Plugin_OnPluginCommand,
    Plugin_IsCommandChecked,
    Plugin_OnInitialize
};

static TMPluginObj g_plugin_instance = { &g_plugin_vtbl };

__declspec(dllexport) void* TM_ABI TMPluginGetInstance(void) {
    return &g_plugin_instance;
}

BOOL TM_ABI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        g_hModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        /* Signal worker to stop without blocking under the OS loader lock. */
        if (g_init_state == 2 && g_stop_event != NULL) {
            SetEvent(g_stop_event);
        }
    }
    return TRUE;
}
