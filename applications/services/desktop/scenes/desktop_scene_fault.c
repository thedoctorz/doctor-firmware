#include <furi_hal.h>
#include <string.h>

#include "../desktop_i.h"

#define DesktopFaultEventExit 0x00FF00FF

void desktop_scene_fault_callback(void* context) {
    Desktop* desktop = (Desktop*)context;
    view_dispatcher_send_custom_event(desktop->view_dispatcher, DesktopFaultEventExit);
}

void desktop_scene_fault_on_enter(void* context) {
    Desktop* desktop = (Desktop*)context;

    Popup* popup = desktop->popup;
    popup_set_context(popup, desktop);
    popup_set_header(
        popup, "Crashed, rebooted", 64, 2 + STATUS_BAR_Y_SHIFT, AlignCenter, AlignTop);

    static char message[FURI_HAL_RTC_FAULT_TEXT_WORDS * sizeof(uint32_t) + 1];
    const uint32_t fault = furi_hal_rtc_get_fault_data();
    if(fault == FURI_HAL_RTC_FAULT_DATA_TEXT) {
        for(size_t i = 0; i < FURI_HAL_RTC_FAULT_TEXT_WORDS; i++) {
            const uint32_t word = furi_hal_rtc_get_register(FuriHalRtcRegisterFaultText + i);
            memcpy(&message[i * sizeof(uint32_t)], &word, sizeof(word));
        }
        message[sizeof(message) - 1] = '\0';
        size_t line_start = 0, last_space = 0;
        for(size_t i = 0; message[i] && message[i] != '\n'; i++) {
            if(message[i] == ' ') last_space = i;
            if(i - line_start >= 24 && last_space > line_start) {
                message[last_space] = '\n';
                line_start = last_space + 1;
            }
        }
    } else if(fault >= FLASH_BASE && fault < FLASH_BASE + FLASH_SIZE) {
        strlcpy(message, (const char*)fault, sizeof(message));
    } else if(fault != 0) {
        strlcpy(message, "Check serial logs", sizeof(message));
    }
    popup_set_text(popup, message, 64, 32 + STATUS_BAR_Y_SHIFT, AlignCenter, AlignCenter);
    popup_set_callback(popup, desktop_scene_fault_callback);

    view_dispatcher_switch_to_view(desktop->view_dispatcher, DesktopViewIdPopup);
}

bool desktop_scene_fault_on_event(void* context, SceneManagerEvent event) {
    Desktop* desktop = (Desktop*)context;
    bool consumed = false;

    if(event.type == SceneManagerEventTypeCustom) {
        switch(event.event) {
        case DesktopFaultEventExit:
            scene_manager_previous_scene(desktop->scene_manager);
            consumed = true;
            break;
        default:
            break;
        }
    }

    return consumed;
}

void desktop_scene_fault_on_exit(void* context) {
    Desktop* desktop = (Desktop*)context;
    furi_assert(desktop);

    Popup* popup = desktop->popup;
    popup_reset(popup);

    furi_hal_rtc_set_fault_data(0);
}
