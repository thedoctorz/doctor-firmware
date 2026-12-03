#pragma once

/** Which build of a protocol plugin is loaded (nfc_<name>[_read|_emu|_sync].fal). */
typedef enum {
    NfcProtocolBuildFull, /**< Everything: poller, listener and all scenes. */
    NfcProtocolBuildRead, /**< Poller and the read/info scenes, no listener. */
    NfcProtocolBuildEmulate, /**< Listener and the emulate/info scenes only. */
    /**
     * Poller and the card parser API only, no scenes: resident while card
     * parsers read a card (MIFARE Classic only), so their synchronous reads
     * have the memory the read build's scenes would otherwise take.
     */
    NfcProtocolBuildSync,
} NfcProtocolBuild;
