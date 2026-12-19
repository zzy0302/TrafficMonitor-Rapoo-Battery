#ifndef TM_PLUGIN_ABI_H
#define TM_PLUGIN_ABI_H

/*
 * TrafficMonitor PluginInterface.h C ABI definitions (API Version 8, x64).
 * Compatible with MSVC x64, MinGW-w64 x64, and MSYS2 x64 GCC.
 */

#include <stdint.h>
#include <windows.h>

#ifdef _MSC_VER
#  define TM_ABI
#  define WSTR_IMPL(s) L##s
#else
#  define TM_ABI __attribute__((ms_abi))
#  define WSTR_IMPL(s) ((const WCHAR*)u##s)
#endif
#define WSTR(s) WSTR_IMPL(s)

_Static_assert(sizeof(WCHAR) == 2, "WCHAR must be 16-bit UTF-16");

enum PluginInfoIndex {
    TMI_NAME = 0,
    TMI_DESCRIPTION,
    TMI_AUTHOR,
    TMI_COPYRIGHT,
    TMI_VERSION,
    TMI_URL,
    TMI_MAX
};

enum OptionReturn {
    OR_OPTION_CHANGED = 0,
    OR_OPTION_UNCHANGED = 1,
    OR_OPTION_NOT_PROVIDED = 2
};

enum ExtendedInfoIndex {
    EI_LABEL_TEXT_COLOR = 0,
    EI_VALUE_TEXT_COLOR,
    EI_DRAW_TASKBAR_WND,
    EI_MAIN_WND_NET_SPEED_SHORT_MODE,
    EI_MAIN_WND_SEPARATE_WITH_SPACE,
    EI_MAIN_WND_UNIT_BYTE,
    EI_MAIN_WND_UNIT_SELECT,
    EI_MAIN_WND_NOT_SHOW_UNIT,
    EI_MAIN_WND_NOT_SHOW_PERCENT,
    EI_TASKBAR_WND_NET_SPEED_SHORT_MODE,
    EI_TASKBAR_WND_SEPARATE_WITH_SPACE,
    EI_TASKBAR_WND_VALUE_RIGHT_ALIGN,
    EI_TASKBAR_WND_NET_SPEED_WIDTH,
    EI_TASKBAR_WND_UNIT_BYTE,
    EI_TASKBAR_WND_UNIT_SELECT,
    EI_TASKBAR_WND_NOT_SHOW_UNIT,
    EI_TASKBAR_WND_NOT_SHOW_PERCENT,
    EI_CONFIG_DIR
};

typedef struct IPluginItemVtbl {
    const WCHAR* (TM_ABI *GetItemName)(const void* self);
    const WCHAR* (TM_ABI *GetItemId)(const void* self);
    const WCHAR* (TM_ABI *GetItemLabelText)(const void* self);
    const WCHAR* (TM_ABI *GetItemValueText)(const void* self);
    const WCHAR* (TM_ABI *GetItemValueSampleText)(const void* self);
    uint8_t      (TM_ABI *IsCustomDraw)(const void* self);
    int32_t      (TM_ABI *GetItemWidth)(const void* self);
    void         (TM_ABI *DrawItem)(void* self, void* hDC, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t dark_mode);
    int32_t      (TM_ABI *GetItemWidthEx)(const void* self, void* hDC);
    int32_t      (TM_ABI *OnMouseEvent)(void* self, int32_t type, int32_t x, int32_t y, void* hWnd, int32_t flag);
    int32_t      (TM_ABI *OnKeyboardEvent)(void* self, int32_t key, uint8_t ctrl, uint8_t shift, uint8_t alt, void* hWnd, int32_t flag);
    void*        (TM_ABI *OnItemInfo)(void* self, int32_t type, void* para1, void* para2);
    int32_t      (TM_ABI *IsDrawResourceUsageGraph)(const void* self);
    float        (TM_ABI *GetResourceUsageGraphValue)(const void* self);
    uint8_t      (TM_ABI *DrawItemEx)(void* self, void* pDrawer, int32_t x, int32_t y, int32_t w, int32_t h, uint8_t dark_mode);
    int32_t      (TM_ABI *IsDoubleLineExclusive)(const void* self);
} IPluginItemVtbl;

typedef struct PluginItemObj {
    const IPluginItemVtbl* lpVtbl;
} PluginItemObj;

typedef struct ITMPluginVtbl {
    int32_t      (TM_ABI *GetAPIVersion)(const void* self);
    void*        (TM_ABI *GetItem)(void* self, int32_t index);
    void         (TM_ABI *DataRequired)(void* self);
    int32_t      (TM_ABI *ShowOptionsDialog)(void* self, void* hParent);
    const WCHAR* (TM_ABI *GetInfo)(void* self, int32_t index);
    void         (TM_ABI *OnMonitorInfo)(void* self, const void* monitor_info);
    const WCHAR* (TM_ABI *GetTooltipInfo)(void* self);
    void         (TM_ABI *OnExtendedInfo)(void* self, int32_t index, const WCHAR* data);
    void*        (TM_ABI *GetPluginIcon)(void* self);
    int32_t      (TM_ABI *GetCommandCount)(void* self);
    const WCHAR* (TM_ABI *GetCommandName)(void* self, int32_t command_index);
    void*        (TM_ABI *GetCommandIcon)(void* self, int32_t command_index);
    void         (TM_ABI *OnPluginCommand)(void* self, int32_t command_index, void* hWnd, void* para);
    int32_t      (TM_ABI *IsCommandChecked)(void* self, int32_t command_index);
    void         (TM_ABI *OnInitialize)(void* self, void* pApp);
} ITMPluginVtbl;

typedef struct TMPluginObj {
    const ITMPluginVtbl* lpVtbl;
} TMPluginObj;

#endif /* TM_PLUGIN_ABI_H */
