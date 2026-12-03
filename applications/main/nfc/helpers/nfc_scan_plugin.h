#pragma once

#include <nfc/protocols/nfc_protocol.h>
#include <nfc/protocols/nfc_poller_base.h>

/*
 * nfc_scan.fal: detect-only pollers for every protocol that is not compiled
 * into nfc.fap. Loaded for the length of a scan, then freed before the
 * matching protocol plugin is loaded, so a scan never holds more than
 * nfc.fap + this pack in RAM and never loads anything from the scanner thread.
 */
#define NFC_SCAN_PLUGIN_APP_ID      "NfcScanPlugin"
#define NFC_SCAN_PLUGIN_API_VERSION 1

typedef struct {
    const NfcPollerBase* pollers[NfcProtocolNum];
} NfcScanPlugin;
