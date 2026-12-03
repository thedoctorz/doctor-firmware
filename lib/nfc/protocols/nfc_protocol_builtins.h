/**
 * @file nfc_protocol_builtins.h
 * @brief Which protocol implementations are compiled into the app.
 *
 * A protocol set to 1 is linked into the binary and registers itself at
 * startup. A protocol set to 0 is left out entirely and is expected to arrive
 * at runtime from its own nfc_<protocol>.fal plugin, loaded on first use.
 *
 * Every protocol left in costs heap for the whole lifetime of the app, because
 * a .fap is loaded into RAM in full. Keep the base protocols that scanning has
 * to try in order to identify a card; push the rest out to plugins.
 *
 * @see nfc_protocol_registry.h
 */
#pragma once

#define NFC_PROTOCOL_BUILTIN_ISO14443_3A 1
#define NFC_PROTOCOL_BUILTIN_ISO14443_3B 0
#define NFC_PROTOCOL_BUILTIN_ISO14443_4A 0
#define NFC_PROTOCOL_BUILTIN_ISO14443_4B 0
#define NFC_PROTOCOL_BUILTIN_ISO15693_3 0
#define NFC_PROTOCOL_BUILTIN_FELICA 0
#define NFC_PROTOCOL_BUILTIN_MF_ULTRALIGHT 0
#define NFC_PROTOCOL_BUILTIN_MF_CLASSIC 0
#define NFC_PROTOCOL_BUILTIN_MF_PLUS 0
#define NFC_PROTOCOL_BUILTIN_MF_DESFIRE 0
#define NFC_PROTOCOL_BUILTIN_SLIX 0
#define NFC_PROTOCOL_BUILTIN_ST25TB 0
#define NFC_PROTOCOL_BUILTIN_NTAG4XX 0
#define NFC_PROTOCOL_BUILTIN_TYPE_4_TAG 0
#define NFC_PROTOCOL_BUILTIN_EMV 0
