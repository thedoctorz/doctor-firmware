#pragma once
/*
 * Reader-talks-first (RTF) RFID HAL additions for Hitag, ported from
 * ilionel/flipper-hitag2 firmware/rtf-hal.patch. In the upstream project these
 * live in the firmware's furi_hal_rfid.{c,h}; our firmware keeps the RFID HAL in
 * the app, so the implementations are bundled in hitag_hal_rfid.c (a copy of the
 * lfrfid app-side HAL plus these functions) and declared here instead of patching
 * the exported furi_hal_rfid.h. Zero firmware change, zero internal-flash cost.
 */
#include <furi_hal_rfid.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Max captured reply cells held by the self-scope ring (one emulate reply). */
#define FURI_HAL_RFID_RTF_REPLY_CAP_MAX 256

void furi_hal_rfid_rtf_carrier_out_start(
    uint32_t* duration,
    uint32_t* pulse,
    size_t length,
    FuriHalRfidDMACallback callback,
    void* context);

void furi_hal_rfid_rtf_carrier_out_stop(void);

void furi_hal_rfid_rtf_pull_out_dma_start(size_t length);

void furi_hal_rfid_rtf_carrier_in_ETR_mode(uint8_t ext_prescaler);

void furi_hal_rfid_rtf_carrier_in_start(
    void* capture_context,
    uint8_t ext_prescaler,
    uint32_t* duration,
    uint32_t* pulse,
    size_t length,
    FuriHalRfidReadCaptureCallback callback);

void furi_hal_rfid_rtf_carrier_in_stop(void);

uint32_t furi_hal_rfid_rtf_carrier_in_edge_us(void);

size_t furi_hal_rfid_rtf_reply_cap(uint16_t* buf, size_t max);

/** Free the in-app RFID HAL state allocated by furi_hal_rfid_init(). */
void lfrfid_hal_rfid_deinit(void);

#ifdef __cplusplus
}
#endif
