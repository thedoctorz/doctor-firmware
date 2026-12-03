#include "nfc_data_generator.h"

#include <furi/furi.h>

static const char* const nfc_data_generator_names[NfcDataGeneratorTypeNum] = {
    [NfcDataGeneratorTypeMfUltralight] = "Mifare Ultralight",
    [NfcDataGeneratorTypeMfUltralightEV1_11] = "Mifare Ultralight EV1 11",
    [NfcDataGeneratorTypeMfUltralightEV1_H11] = "Mifare Ultralight EV1 H11",
    [NfcDataGeneratorTypeMfUltralightEV1_21] = "Mifare Ultralight EV1 21",
    [NfcDataGeneratorTypeMfUltralightEV1_H21] = "Mifare Ultralight EV1 H21",
    [NfcDataGeneratorTypeMfUltralightC] = "Mifare Ultralight C",
    [NfcDataGeneratorTypeMfUltralightAES] = "Mifare Ultralight AES",
    [NfcDataGeneratorTypeNTAG203] = "NTAG203",
    [NfcDataGeneratorTypeNTAG213] = "NTAG213",
    [NfcDataGeneratorTypeNTAG215] = "NTAG215",
    [NfcDataGeneratorTypeNTAG216] = "NTAG216",
    [NfcDataGeneratorTypeNTAGI2C1k] = "NTAG I2C 1k",
    [NfcDataGeneratorTypeNTAGI2C2k] = "NTAG I2C 2k",
    [NfcDataGeneratorTypeNTAGI2CPlus1k] = "NTAG I2C Plus 1k",
    [NfcDataGeneratorTypeNTAGI2CPlus2k] = "NTAG I2C Plus 2k",
    [NfcDataGeneratorTypeMfClassicMini] = "Mifare Mini",
    [NfcDataGeneratorTypeMfClassic1k_4b] = "Mifare Classic 1k 4byte UID",
    [NfcDataGeneratorTypeMfClassic1k_7b] = "Mifare Classic 1k 7byte UID",
    [NfcDataGeneratorTypeMfClassic4k_4b] = "Mifare Classic 4k 4byte UID",
    [NfcDataGeneratorTypeMfClassic4k_7b] = "Mifare Classic 4k 7byte UID",
    [NfcDataGeneratorTypeMfPlusSE_4b] = "Mifare Plus SE 4byte UID",
    [NfcDataGeneratorTypeMfPlusSE_7b] = "Mifare Plus SE 7byte UID",
    [NfcDataGeneratorTypeMfPlusS2k_4b] = "Mifare Plus S 2K 4byte UID",
    [NfcDataGeneratorTypeMfPlusS2k_7b] = "Mifare Plus S 2K 7byte UID",
    [NfcDataGeneratorTypeMfPlusS4k_4b] = "Mifare Plus S 4K 4byte UID",
    [NfcDataGeneratorTypeMfPlusS4k_7b] = "Mifare Plus S 4K 7byte UID",
    [NfcDataGeneratorTypeMfPlusX2k_4b] = "Mifare Plus X 2K 4byte UID",
    [NfcDataGeneratorTypeMfPlusX2k_7b] = "Mifare Plus X 2K 7byte UID",
    [NfcDataGeneratorTypeMfPlusX4k_4b] = "Mifare Plus X 4K 4byte UID",
    [NfcDataGeneratorTypeMfPlusX4k_7b] = "Mifare Plus X 4K 7byte UID",
    [NfcDataGeneratorTypeMfPlusEV1_2k_4b] = "Mifare Plus EV1 2K 4b. UID",
    [NfcDataGeneratorTypeMfPlusEV1_2k_7b] = "Mifare Plus EV1 2K 7b. UID",
    [NfcDataGeneratorTypeMfPlusEV1_4k_4b] = "Mifare Plus EV1 4K 4b. UID",
    [NfcDataGeneratorTypeMfPlusEV1_4k_7b] = "Mifare Plus EV1 4K 7b. UID",
    [NfcDataGeneratorTypeMfPlusEV2_2k_4b] = "Mifare Plus EV2 2K 4b. UID",
    [NfcDataGeneratorTypeMfPlusEV2_2k_7b] = "Mifare Plus EV2 2K 7b. UID",
    [NfcDataGeneratorTypeMfPlusEV2_4k_4b] = "Mifare Plus EV2 4K 4b. UID",
    [NfcDataGeneratorTypeMfPlusEV2_4k_7b] = "Mifare Plus EV2 4K 7b. UID",
    [NfcDataGeneratorTypeTexkomTk13] = "Texkom TK13",
    [NfcDataGeneratorTypeTexkomTk17] = "Texkom TK17",
    [NfcDataGeneratorTypeTexkomMmbit] = "Texkom MMBIT",
};

const char* nfc_data_generator_get_name(NfcDataGeneratorType type) {
    furi_check(type < NfcDataGeneratorTypeNum);
    return nfc_data_generator_names[type];
}
