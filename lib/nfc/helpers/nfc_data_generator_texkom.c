#include "nfc_data_generator.h"

#include <furi/furi.h>
#include <furi_hal_random.h>
#include <nfc/protocols/texkom/texkom_i.h> // texkom_make_blank(), generator-only

/**
 * @brief Blank key of one Texkom variant, with a random UID.
 *
 * There is nothing else to seed: a Texkom frame is the variant markers, the UID and a checksum
 * over it, and texkom_set_uid() keeps the checksum right.
 */
static void nfc_generate_texkom(NfcDevice* nfc_device, TexkomType type) {
    TexkomData* data = texkom_alloc();

    furi_check(texkom_make_blank(data, type));

    // Only the length is wanted here - the variant decides how long its UID is.
    size_t uid_len = 0;
    texkom_get_uid(data, &uid_len);

    uint8_t uid[TEXKOM_UID_SIZE];
    furi_hal_random_fill_buf(uid, uid_len);
    furi_check(texkom_set_uid(data, uid, uid_len));

    nfc_device_set_data(nfc_device, NfcProtocolTexkom, data);
    texkom_free(data);
}

void nfc_data_generator_fill_texkom(NfcDataGeneratorType type, NfcDevice* nfc_device) {
    furi_check(nfc_device);

    switch(type) {
    case NfcDataGeneratorTypeTexkomTk13:
        nfc_generate_texkom(nfc_device, TexkomTypeTk13);
        break;
    case NfcDataGeneratorTypeTexkomTk17:
        nfc_generate_texkom(nfc_device, TexkomTypeTk17);
        break;
    case NfcDataGeneratorTypeTexkomMmbit:
        nfc_generate_texkom(nfc_device, TexkomTypeMmbit);
        break;
    default:
        furi_crash("Not a Texkom generator type");
    }
}
