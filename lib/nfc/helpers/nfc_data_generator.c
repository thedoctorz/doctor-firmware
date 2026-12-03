#include "nfc_data_generator.h"

#include <furi/furi.h>

void nfc_data_generator_fill_data(NfcDataGeneratorType type, NfcDevice* nfc_device) {
    furi_check(type < NfcDataGeneratorTypeNum);
    furi_check(nfc_device);

    if(type <= NfcDataGeneratorTypeNTAGI2CPlus2k) {
        nfc_data_generator_fill_mf_ultralight(type, nfc_device);
    } else if(type <= NfcDataGeneratorTypeMfClassic4k_7b) {
        nfc_data_generator_fill_mf_classic(type, nfc_device);
    } else if(type <= NfcDataGeneratorTypeMfPlusEV2_4k_7b) {
        nfc_data_generator_fill_mf_plus(type, nfc_device);
    } else {
        nfc_data_generator_fill_texkom(type, nfc_device);
    }
}
