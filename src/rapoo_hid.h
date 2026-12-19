#ifndef RAPOO_HID_H
#define RAPOO_HID_H

/*
 * Rapoo VT Gen-2 / Gen-3 (VT_nrf54L) passive HID status protocol.
 *
 * Interface:
 *   VID       : 0x24AE (Rapoo)
 *   UsagePage : 0xFF00 (Vendor-defined)
 *   Usage     : 0x0002 (Configuration / Status Input pipe)
 *   Report ID : 0x07   (19+ bytes including Report ID)
 *
 * Safety exclusions:
 *   - MI_02 / 513-byte report length (firmware upgrade pipe, never opened)
 *   - PID 0x4827 (P5 Plus charging dock, Telink_Base)
 *
 * Report 0x07 byte layout (Windows ReadFile includes Report ID at index 0):
 *   [0]      : 0x07 Report ID
 *   [1]      : low nibble = connection protocol (2 = BT), high nibble = sensor
 *   [2]      : CPI level index
 *   [3..4]   : X CPI (uint16 LE)
 *   [5..6]   : Y CPI (uint16 LE)
 *   [7]      : Battery status (0 = unready/invalid, 1 = discharging, 2/3 = charging)
 *   [8]      : Battery percentage (0..100)
 *   [18]     : bit 7 = RF connected, bits 0..6 = RF RSSI magnitude (dBm)
 *
 * PID convention across VT_nrf54L retail devices:
 *   0x14xx / 0x1Bxx : 2.4G wireless dongle
 *   0x46xx / 0x4Bxx : USB wired interface
 */

#define RAPOO_VID               0x24AE
#define RAPOO_PID_P5_PLUS_DOCK  0x4827
#define RAPOO_WIRED_PID_MIN     0x4000

#define RAPOO_USAGE_PAGE        0xFF00
#define RAPOO_BATTERY_USAGE     0x0002
#define RAPOO_REPORT_ID         0x07
#define RAPOO_MIN_REPORT_LEN    19
#define RAPOO_MAX_REPORT_LEN    64
#define RAPOO_FW_REPORT_LEN     513

/* Report 0x07 byte offsets (with leading Report ID byte at offset 0) */
#define RAPOO_OFF_REPORT_ID     0
#define RAPOO_OFF_PROTO         1
#define RAPOO_OFF_XCPI          3
#define RAPOO_OFF_YCPI          5
#define RAPOO_OFF_BAT_STATUS    7
#define RAPOO_OFF_BAT_PCT       8
#define RAPOO_OFF_RF_STATE      18

enum RapooBatStatus {
    RAPOO_BAT_INVALID      = 0,
    RAPOO_BAT_DISCHARGING  = 1,
    RAPOO_BAT_CHARGING     = 2,
    RAPOO_BAT_CHARGING_ALT = 3
};

enum RapooConnMode {
    CONN_UNKNOWN   = 0,
    CONN_24G       = 1,
    CONN_WIRED     = 2,
    CONN_BLUETOOTH = 3
};

#endif /* RAPOO_HID_H */
