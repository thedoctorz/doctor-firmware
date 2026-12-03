#include "ford_v1_jlr.h"
#include "ford_v1.h"
#include "aes_common.h"

#include <lib/subghz/types.h>
#include <lib/subghz/registry.h>

#include <furi.h>
#include <storage/storage.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG "FordV1Jlr"

#define FORD_V1_JLR_KEY_DB_TMP  EXT_PATH("subghz/assets/jlr_keys.txt.tmp")
#define FORD_V1_JLR_KEY_DB_LINE 96U

static const char ford_v1_jlr_key_db_header[] =
    "# Flipper JLR car keys\n"
    "# 8-hex X (stored as X|~X|~X|X) or 32-hex KEY, optional :NAME\n";

static const uint8_t ford_v1_jlr_unconfigured_key[FORD_V1_JLR_KEY_BYTES] = {0};

uint16_t ford_v1_jlr_fold_id(uint32_t id) {
    return (uint16_t)((id >> 16) ^ (uint16_t)id);
}

void ford_v1_jlr_plain_bytes(const FordV1JlrPress* press, uint8_t out[8]) {
    furi_check(press && out);
    out[0] = press->button;
    out[1] = (uint8_t)((press->counter >> 16) & 0xFFU);
    out[2] = (uint8_t)((press->counter >> 8) & 0xFFU);
    out[3] = (uint8_t)(press->counter & 0xFFU);
    out[4] = (uint8_t)((press->id >> 24) & 0xFFU);
    out[5] = (uint8_t)((press->id >> 16) & 0xFFU);
    out[6] = (uint8_t)((press->id >> 8) & 0xFFU);
    out[7] = (uint8_t)(press->id & 0xFFU);
}

static void ford_v1_jlr_parse_plain(const uint8_t plain[8], FordV1JlrPress* out) {
    out->button = plain[0];
    out->counter = ((uint32_t)plain[1] << 16) | ((uint32_t)plain[2] << 8) | plain[3];
    out->id = ((uint32_t)plain[4] << 24) | ((uint32_t)plain[5] << 16) | ((uint32_t)plain[6] << 8) |
              plain[7];
}

const char* ford_v1_jlr_button_name(uint8_t button) {
    switch(button) {
    case 0x01:
        return "Lock";
    case 0x02:
        return "Unlock";
    case 0x04:
        return "Trunk";
    case 0x08:
        return "Light";
    case 0x10:
        return "Panic";
    default:
        return NULL;
    }
}

static void ford_v1_jlr_xor4(const uint8_t a[4], const uint8_t b[4], uint8_t out[4]) {
    out[0] = (uint8_t)(a[0] ^ b[0]);
    out[1] = (uint8_t)(a[1] ^ b[1]);
    out[2] = (uint8_t)(a[2] ^ b[2]);
    out[3] = (uint8_t)(a[3] ^ b[3]);
}

/* F_i(x) = AES-128(K, 0^12 ‖ x)[4i .. 4i+3] for i = 1, 2, 3. */
static void
    ford_v1_jlr_round_f(const uint8_t rk[176], const uint8_t half[4], size_t i, uint8_t out[4]) {
    uint8_t block[16] = {0};
    memcpy(&block[12], half, 4);
    aes128_encrypt(rk, block);
    memcpy(out, &block[4U * i], 4);
}

void ford_v1_jlr_decipher(const uint8_t payload[8], const uint8_t key[16], uint8_t plain[8]) {
    uint8_t rk[176];
    aes_key_expansion(key, rk);

    uint8_t l[4], r[4], m1[4], m2[4], m3[4], f[4];
    memcpy(l, payload, 4);
    memcpy(r, payload + 4, 4);

    ford_v1_jlr_round_f(rk, r, 1, f);
    ford_v1_jlr_xor4(l, f, m1);
    ford_v1_jlr_round_f(rk, m1, 2, f);
    ford_v1_jlr_xor4(r, f, m2);
    ford_v1_jlr_round_f(rk, m2, 3, f);
    ford_v1_jlr_xor4(m1, f, m3);

    memcpy(plain, m3, 4);
    memcpy(plain + 4, m2, 4);
}

void ford_v1_jlr_encipher(const uint8_t plain[8], const uint8_t key[16], uint8_t payload[8]) {
    uint8_t rk[176];
    aes_key_expansion(key, rk);

    uint8_t m3[4], m2[4], m1[4], r[4], l[4], f[4];
    memcpy(m3, plain, 4);
    memcpy(m2, plain + 4, 4);

    ford_v1_jlr_round_f(rk, m2, 3, f);
    ford_v1_jlr_xor4(m3, f, m1);
    ford_v1_jlr_round_f(rk, m1, 2, f);
    ford_v1_jlr_xor4(m2, f, r);
    ford_v1_jlr_round_f(rk, r, 1, f);
    ford_v1_jlr_xor4(m1, f, l);

    memcpy(payload, l, 4);
    memcpy(payload + 4, r, 4);
}

bool ford_v1_jlr_try_decipher(
    const uint8_t payload[8],
    uint16_t folded,
    const uint8_t key[16],
    FordV1JlrPress* out) {
    if(!payload || !key || !out) return false;
    uint8_t plain[8];
    ford_v1_jlr_decipher(payload, key, plain);
    FordV1JlrPress press;
    ford_v1_jlr_parse_plain(plain, &press);
    if(ford_v1_jlr_fold_id(press.id) != folded) return false;
    *out = press;
    return true;
}

// ============================================================================
// KEY DATABASE (one key per line: 8-hex X or 32-hex key, optional :NAME)
// ============================================================================

static int ford_v1_jlr_hex_nibble(char c) {
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void ford_v1_jlr_key_from_x(uint32_t x, uint8_t key[16]) {
    for(size_t i = 0; i < 4U; i++) {
        const uint8_t b = (uint8_t)((x >> (24U - 8U * i)) & 0xFFU);
        key[i] = b;
        key[4U + i] = (uint8_t)~b;
        key[8U + i] = (uint8_t)~b;
        key[12U + i] = b;
    }
}

static bool ford_v1_jlr_parse_key_hex(const char* text, uint8_t key[16]) {
    if(!text || !key) return false;

    char compact[33];
    size_t n = 0;
    bool prefixed = false;
    for(size_t i = 0; text[i] != '\0'; i++) {
        const char c = text[i];
        if(c == '\r' || c == '\n' || c == ':' || c == '#') break;
        if(c == ' ' || c == '\t') {
            size_t j = i;
            while(text[j] == ' ' || text[j] == '\t')
                j++;
            const char next = text[j];
            if(next == '\0' || next == ':' || next == '#' || next == '\r' || next == '\n') break;
            if(ford_v1_jlr_hex_nibble(next) < 0 && next != '-') break;
            continue;
        }
        if(c == '-') continue;
        if(ford_v1_jlr_hex_nibble(c) < 0) {
            if(!prefixed && n == 1U && compact[0] == '0' && (c == 'x' || c == 'X')) {
                n = 0;
                prefixed = true;
                continue;
            }
            return false;
        }
        if(n >= 32U) return false;
        compact[n++] = c;
    }

    if(n == 8U) {
        uint32_t x = 0;
        for(size_t i = 0; i < 8U; i++) {
            x = (x << 4) | (uint32_t)ford_v1_jlr_hex_nibble(compact[i]);
        }
        ford_v1_jlr_key_from_x(x, key);
        return true;
    }
    if(n != 32U) return false;
    for(size_t i = 0; i < 16U; i++) {
        const int hi = ford_v1_jlr_hex_nibble(compact[i * 2U]);
        const int lo = ford_v1_jlr_hex_nibble(compact[i * 2U + 1U]);
        key[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool ford_v1_jlr_read_line(File* file, char* buffer, size_t cap) {
    size_t used = 0U;
    bool any = false;
    while(used + 1U < cap) {
        char ch = 0;
        if(storage_file_read(file, &ch, 1) != 1) break;
        any = true;
        if(ch == '\n') break;
        if(ch != '\r') buffer[used++] = ch;
    }
    buffer[used] = '\0';
    if(used + 1U >= cap) {
        char ch = 0;
        while(storage_file_read(file, &ch, 1) == 1 && ch != '\n') {
        }
    }
    return any;
}

static bool ford_v1_jlr_keys_equal(const uint8_t a[16], const uint8_t b[16]) {
    return memcmp(a, b, 16) == 0;
}

bool ford_v1_jlr_key_db_save(const uint8_t key[16]) {
    if(!key) return false;

    Storage* storage = furi_record_open(RECORD_STORAGE);
    storage_simply_mkdir(storage, EXT_PATH("subghz"));
    storage_simply_mkdir(storage, EXT_PATH("subghz/assets"));

    File* in_file = storage_file_alloc(storage);
    File* out_file = storage_file_alloc(storage);
    bool ok = false;
    bool already = false;
    bool failed = false;

    const bool have_in =
        storage_file_open(in_file, SUBGHZ_JLR_KEYS_FILE, FSAM_READ, FSOM_OPEN_EXISTING);
    if(!storage_file_open(out_file, FORD_V1_JLR_KEY_DB_TMP, FSAM_WRITE, FSOM_CREATE_ALWAYS)) {
        if(have_in) storage_file_close(in_file);
        storage_file_free(in_file);
        storage_file_free(out_file);
        furi_record_close(RECORD_STORAGE);
        return false;
    }

    if(!have_in) {
        const size_t header_len = strlen(ford_v1_jlr_key_db_header);
        failed = storage_file_write(out_file, ford_v1_jlr_key_db_header, header_len) != header_len;
    }

    if(have_in) {
        char line[FORD_V1_JLR_KEY_DB_LINE];
        while(!failed && ford_v1_jlr_read_line(in_file, line, sizeof(line))) {
            uint8_t existing[16];
            if(ford_v1_jlr_parse_key_hex(line, existing) &&
               ford_v1_jlr_keys_equal(existing, key)) {
                already = true;
            }
            const size_t line_len = strlen(line);
            char written[FORD_V1_JLR_KEY_DB_LINE];
            if(line_len + 2U > sizeof(written)) {
                failed = true;
                break;
            }
            memcpy(written, line, line_len);
            written[line_len] = '\n';
            written[line_len + 1U] = '\0';
            const size_t len = strlen(written);
            if(storage_file_write(out_file, written, len) != len) failed = true;
        }
        storage_file_close(in_file);
    }

    if(!already && !failed) {
        char written[FORD_V1_JLR_KEY_DB_LINE];
        snprintf(
            written,
            sizeof(written),
            "%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X\n",
            key[0],
            key[1],
            key[2],
            key[3],
            key[4],
            key[5],
            key[6],
            key[7],
            key[8],
            key[9],
            key[10],
            key[11],
            key[12],
            key[13],
            key[14],
            key[15]);
        const size_t len = strlen(written);
        if(storage_file_write(out_file, written, len) != len) failed = true;
    }

    storage_file_close(out_file);
    storage_file_free(in_file);
    storage_file_free(out_file);

    if(!failed) {
        storage_common_remove(storage, SUBGHZ_JLR_KEYS_FILE);
        ok = storage_common_rename(storage, FORD_V1_JLR_KEY_DB_TMP, SUBGHZ_JLR_KEYS_FILE) ==
             FSE_OK;
    }
    if(!ok) {
        storage_common_remove(storage, FORD_V1_JLR_KEY_DB_TMP);
        FURI_LOG_W(TAG, "Failed to update %s", SUBGHZ_JLR_KEYS_FILE);
    }
    furi_record_close(RECORD_STORAGE);
    return ok;
}

static bool ford_v1_jlr_try_key_db(
    const uint8_t payload[8],
    uint16_t folded,
    FordV1JlrPress* out,
    uint8_t key_out[16]) {
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    bool found = false;
    if(storage_file_open(file, SUBGHZ_JLR_KEYS_FILE, FSAM_READ, FSOM_OPEN_EXISTING)) {
        char line[FORD_V1_JLR_KEY_DB_LINE];
        while(ford_v1_jlr_read_line(file, line, sizeof(line))) {
            uint8_t key[16];
            if(!ford_v1_jlr_parse_key_hex(line, key)) continue;
            if(ford_v1_jlr_try_decipher(payload, folded, key, out)) {
                if(key_out) memcpy(key_out, key, 16);
                found = true;
                break;
            }
        }
        storage_file_close(file);
    }
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);
    return found;
}

static bool ford_v1_jlr_flipper_is_protocol(FlipperFormat* ff) {
    if(!ff) return false;
    FuriString* protocol = furi_string_alloc();
    flipper_format_rewind(ff);
    bool matches = flipper_format_read_string(ff, "Protocol", protocol) &&
                   (furi_string_equal_str(protocol, SUBGHZ_PROTOCOL_FORD_V1_NAME) ||
                    furi_string_equal_str(protocol, SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME));
    if(!matches) {
        flipper_format_rewind(ff);
        FuriString* disp = furi_string_alloc();
        if(flipper_format_read_string(ff, "Disp", disp)) {
            matches = furi_string_start_with_str(disp, SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME) ||
                      furi_string_equal_str(disp, SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME);
        }
        furi_string_free(disp);
    }
    furi_string_free(protocol);
    return matches;
}

static bool
    ford_v1_jlr_read_payload_from_ff(FlipperFormat* ff, uint8_t payload[8], uint16_t* folded_out) {
    if(!ff || !payload || !folded_out) return false;

    uint8_t key1[8] = {0};
    uint8_t key2[8] = {0};
    flipper_format_rewind(ff);
    if(!flipper_format_read_hex(ff, "Key", key1, sizeof(key1))) return false;
    flipper_format_rewind(ff);
    if(!flipper_format_read_hex(ff, "Key_2", key2, sizeof(key2))) {
        flipper_format_rewind(ff);
        if(!flipper_format_read_hex(ff, "Key2", key2, sizeof(key2))) return false;
    }

    *folded_out = (uint16_t)(((uint16_t)key1[6] << 8) | key1[7]);
    memcpy(payload, key2, 8);
    return true;
}

bool ford_v1_jlr_resolve(
    FlipperFormat* ff,
    const uint8_t payload[8],
    uint16_t folded,
    FordV1JlrPress* out,
    uint8_t key_out[16]) {
    if(!payload || !out) return false;

    if(ff) {
        uint8_t key[16] = {0};
        flipper_format_rewind(ff);
        if(flipper_format_read_hex(ff, FORD_V1_JLR_KEY_FIELD, key, sizeof(key))) {
            if(ford_v1_jlr_try_decipher(payload, folded, key, out)) {
                if(key_out) memcpy(key_out, key, 16);
                return true;
            }
        }
    }

    if(ford_v1_jlr_try_key_db(payload, folded, out, key_out)) return true;

    if(ford_v1_jlr_try_decipher(payload, folded, ford_v1_jlr_unconfigured_key, out)) {
        if(key_out) memcpy(key_out, ford_v1_jlr_unconfigured_key, FORD_V1_JLR_KEY_BYTES);
        return true;
    }
    return false;
}

bool ford_v1_jlr_flipper_needs_key(FlipperFormat* flipper_format) {
    if(!flipper_format) return false;
    if(!ford_v1_jlr_flipper_is_protocol(flipper_format)) return false;

    bool is_jlr = false;
    uint32_t jlr_flag = 0;
    flipper_format_rewind(flipper_format);
    if(flipper_format_read_uint32(flipper_format, "JLR", &jlr_flag, 1) && jlr_flag != 0) {
        is_jlr = true;
    } else {
        flipper_format_rewind(flipper_format);
        FuriString* disp = furi_string_alloc();
        if(flipper_format_read_string(flipper_format, "Disp", disp)) {
            is_jlr = furi_string_start_with_str(disp, SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME) ||
                     (furi_string_search_str(disp, "(JLR)") != FURI_STRING_FAILURE);
        }
        furi_string_free(disp);
    }
    if(!is_jlr) return false;

    uint8_t payload[8];
    uint16_t folded = 0;
    if(!ford_v1_jlr_read_payload_from_ff(flipper_format, payload, &folded)) return true;

    FordV1JlrPress press;
    uint8_t key[16];
    return !ford_v1_jlr_resolve(flipper_format, payload, folded, &press, key);
}

bool ford_v1_jlr_flipper_parse_key_text(const char* text, uint8_t key[16]) {
    return ford_v1_jlr_parse_key_hex(text, key);
}

bool ford_v1_jlr_flipper_accept_key(FlipperFormat* flipper_format, const uint8_t key[16]) {
    if(!flipper_format || !key) return false;
    if(!ford_v1_jlr_flipper_is_protocol(flipper_format)) return false;

    uint8_t payload[8];
    uint16_t folded = 0;
    if(!ford_v1_jlr_read_payload_from_ff(flipper_format, payload, &folded)) return false;

    FordV1JlrPress press;
    if(!ford_v1_jlr_try_decipher(payload, folded, key, &press)) return false;

    flipper_format_rewind(flipper_format);
    if(!flipper_format_insert_or_update_hex(
           flipper_format, FORD_V1_JLR_KEY_FIELD, key, FORD_V1_JLR_KEY_BYTES)) {
        return false;
    }
    uint32_t jlr_flag = 1U;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "JLR", &jlr_flag, 1);

    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Serial", &press.id, 1);
    uint32_t btn = press.button;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Btn", &btn, 1);
    uint32_t cnt = press.counter;
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_uint32(flipper_format, "Cnt", &cnt, 1);

    FuriString* display = furi_string_alloc();
    const char* btn_name = ford_v1_jlr_button_name(press.button);
    if(btn_name) {
        furi_string_printf(display, "%s - %s", SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME, btn_name);
    } else {
        furi_string_printf(
            display, "%s - Btn %02X", SUBGHZ_PROTOCOL_FORD_V1_JLR_NAME, press.button);
    }
    flipper_format_rewind(flipper_format);
    flipper_format_insert_or_update_string_cstr(
        flipper_format, "Disp", furi_string_get_cstr(display));
    furi_string_free(display);

    ford_v1_jlr_key_db_save(key);
    return true;
}
