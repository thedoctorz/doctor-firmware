#include "../subghz_i.h"
extern "C" {
#include "../helpers/subghz_txrx_i.h"
}

static constexpr auto subghz_app_api_table = sort(create_array_t<sym_entry>(
    API_METHOD(subghz_txrx_get_setting, SubGhzSetting*, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_radio_device_is_frequency_valid, bool, (SubGhzTxRx*, uint32_t)),
    API_METHOD(subghz_last_settings_save, bool, (SubGhzLastSettings*)),
    API_METHOD(subghz_txrx_radio_device_get, SubGhzRadioDeviceType, (SubGhzTxRx*)),
    API_METHOD(subghz_file_name_clear, void, (SubGhz*)),
    API_METHOD(subghz_txrx_set_preset, void, (SubGhzTxRx*, const char*, uint32_t, uint8_t*, size_t)),
    API_METHOD(subghz_txrx_release_decoder_result, void, (SubGhzTxRx*)),
    API_METHOD(subghz_key_load, bool, (SubGhz*, const char*, bool)),
    API_METHOD(subghz_save_to_file, void, (void*)),
    API_METHOD(subghz_tx_start, bool, (SubGhz*, FlipperFormat*)),
    API_METHOD(subghz_txrx_stop, void, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_get_fff_data, FlipperFormat*, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_get_decoder, SubGhzProtocolDecoderBase*, (SubGhzTxRx*)),
    API_METHOD(
        subghz_txrx_radio_device_set,
        SubGhzRadioDeviceType,
        (SubGhzTxRx*, SubGhzRadioDeviceType)),
    API_METHOD(subghz_txrx_radio_device_get_name, const char*, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_radio_device_detect_external, const char*, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_preset_make_valid, uint8_t, (SubGhzTxRx*, uint8_t)),
    API_METHOD(subghz_txrx_frequency_make_valid, uint32_t, (SubGhzTxRx*, uint32_t)),
    API_METHOD(subghz_txrx_get_frequency_hz, uint32_t, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_set_frequency, void, (SubGhzTxRx*, uint32_t)),
    API_METHOD(subghz_txrx_get_debug_pin_state, bool, (SubGhzTxRx*)),
    API_METHOD(subghz_txrx_set_debug_pin_state, void, (SubGhzTxRx*, bool)),
    API_METHOD(subghz_ext_radio_notice, void, (SubGhz*))));
