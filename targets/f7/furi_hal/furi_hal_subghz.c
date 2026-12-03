#include <lib/subghz/captured_press.h>
#include <furi_hal_subghz.h>
#include <lib/subghz/devices/cc1101_configs.h>

#include <furi_hal_version.h>
#include <furi_hal_rtc.h>
#include <furi_hal_spi.h>
#include <furi_hal_cortex.h>
#include <furi_hal_interrupt.h>
#include <furi_hal_resources.h>
#include <furi_hal_bus.h>

#include <stm32wbxx_ll_dma.h>

#include <furi.h>
#include <cc1101.h>
#include <cc1101_image.h>
#include <stdio.h>

#define TAG "FuriHalSubGhz"

static uint32_t furi_hal_subghz_debug_gpio_buff[2] = {0};

/* DMA Channels definition */
#define SUBGHZ_DMA             (DMA2)
#define SUBGHZ_DMA_CH1_CHANNEL (LL_DMA_CHANNEL_1)
#define SUBGHZ_DMA_CH2_CHANNEL (LL_DMA_CHANNEL_2)
#define SUBGHZ_DMA_CH1_IRQ     (FuriHalInterruptIdDma2Ch1)
#define SUBGHZ_DMA_CH1_DEF     SUBGHZ_DMA, SUBGHZ_DMA_CH1_CHANNEL
#define SUBGHZ_DMA_CH2_DEF     SUBGHZ_DMA, SUBGHZ_DMA_CH2_CHANNEL

/** SubGhz state */
typedef enum {
    SubGhzStateInit, /**< Init pending */
    SubGhzStateBroken, /**< Chip power-on self test failed */
    SubGhzStateIdle, /**< Idle, energy save mode */

    SubGhzStateAsyncRx, /**< Async RX started */

    SubGhzStateAsyncTx, /**< Async TX started, DMA and timer is on */

} SubGhzState;

/** SubGhz regulation, receive transmission on the current frequency for the
 * region */
typedef enum {
    SubGhzRegulationOnlyRx, /**only Rx*/
    SubGhzRegulationTxRx, /**TxRx*/
} SubGhzRegulation;

typedef struct {
    volatile SubGhzState state;
    volatile SubGhzRegulation regulation;
    const GpioPin* async_mirror_pin;

    int32_t rolling_counter_mult;
    bool ext_leds_and_amp      : 1;
    bool dangerous_frequency_i : 1;
} FuriHalSubGhz;

volatile FuriHalSubGhz furi_hal_subghz = {
    .state = SubGhzStateInit,
    .regulation = SubGhzRegulationTxRx,
    .async_mirror_pin = NULL,
    .rolling_counter_mult = 1,
    .ext_leds_and_amp = true,
    .dangerous_frequency_i = false,
};

static CC1101Image furi_hal_subghz_por;
static CC1101Image furi_hal_subghz_shadow;
static bool furi_hal_subghz_por_valid = false;
static bool furi_hal_subghz_shadow_valid = false;
static FuriHalSubGhzPath furi_hal_subghz_path = FuriHalSubGhzPathIsolate;
static bool furi_hal_subghz_path_valid = false;
static uint32_t furi_hal_subghz_hop_frequency = 0;
static bool furi_hal_subghz_hop_spi_held = false;

#define FURI_HAL_SUBGHZ_FSCAL_CACHE_SIZE 16
#define FURI_HAL_SUBGHZ_FSCAL_TTL_MS     30000

typedef struct {
    uint32_t frequency;
    uint32_t stamp;
    uint8_t fsctrl1, fsctrl0, channr, mdmcfg1, mdmcfg0;
    uint8_t fscal3, fscal2, fscal1;
} FuriHalSubGhzFscalEntry;

static FuriHalSubGhzFscalEntry furi_hal_subghz_fscal[FURI_HAL_SUBGHZ_FSCAL_CACHE_SIZE];

void furi_hal_subghz_shadow_invalidate(void) {
    furi_hal_subghz_shadow_valid = false;
    furi_hal_subghz_path_valid = false;
    furi_hal_subghz_hop_frequency = 0;
}

void furi_hal_subghz_hop_cache_reset(void) {
    memset(furi_hal_subghz_fscal, 0, sizeof(furi_hal_subghz_fscal));
}

static FuriHalSubGhzFscalEntry*
    furi_hal_subghz_fscal_find(uint32_t frequency, const CC1101Image* image) {
    const uint32_t now = furi_get_tick();
    const bool match_mdmcfg = (image->reg[CC1101_CHANNR] != 0);

    for(size_t i = 0; i < FURI_HAL_SUBGHZ_FSCAL_CACHE_SIZE; i++) {
        FuriHalSubGhzFscalEntry* e = &furi_hal_subghz_fscal[i];
        if(e->frequency != frequency) continue;
        if(e->fsctrl1 != image->reg[CC1101_FSCTRL1]) continue;
        if(e->fsctrl0 != image->reg[CC1101_FSCTRL0]) continue;
        if(e->channr != image->reg[CC1101_CHANNR]) continue;

        if(match_mdmcfg) {
            if(e->mdmcfg1 != image->reg[CC1101_MDMCFG1]) continue;
            if(e->mdmcfg0 != image->reg[CC1101_MDMCFG0]) continue;
        }

        if((now - e->stamp) > furi_ms_to_ticks(FURI_HAL_SUBGHZ_FSCAL_TTL_MS)) continue;
        return e;
    }
    return NULL;
}

static FuriHalSubGhzFscalEntry* furi_hal_subghz_fscal_slot(void) {
    FuriHalSubGhzFscalEntry* oldest = &furi_hal_subghz_fscal[0];

    for(size_t i = 0; i < FURI_HAL_SUBGHZ_FSCAL_CACHE_SIZE; i++) {
        FuriHalSubGhzFscalEntry* e = &furi_hal_subghz_fscal[i];
        if(e->frequency == 0) return e;
        if(e->stamp < oldest->stamp) oldest = e;
    }
    return oldest;
}

int32_t furi_hal_subghz_get_rolling_counter_mult(void) {
    return furi_hal_subghz.rolling_counter_mult;
}

void furi_hal_subghz_set_rolling_counter_mult(int32_t mult) {
    furi_hal_subghz.rolling_counter_mult = mult;
}

void furi_hal_subghz_set_dangerous_frequency(bool state_i) {
    furi_hal_subghz.dangerous_frequency_i = state_i;
}

void furi_hal_subghz_set_async_mirror_pin(const GpioPin* pin) {
    furi_hal_subghz.async_mirror_pin = pin;
}

void furi_hal_subghz_set_ext_leds_and_amp(bool enabled) {
    furi_hal_subghz.ext_leds_and_amp = enabled;
}

bool furi_hal_subghz_get_ext_leds_and_amp(void) {
    return furi_hal_subghz.ext_leds_and_amp;
}

const GpioPin* furi_hal_subghz_get_data_gpio(void) {
    return &gpio_cc1101_g0;
}

void furi_hal_subghz_init(void) {
    furi_check(furi_hal_subghz.state == SubGhzStateInit);
    furi_hal_subghz.state = SubGhzStateBroken;

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    do {
#ifdef FURI_HAL_SUBGHZ_TX_GPIO
        furi_hal_gpio_init(
            &FURI_HAL_SUBGHZ_TX_GPIO, GpioModeOutputPushPull, GpioPullNo, GpioSpeedLow);
#endif

#ifdef FURI_HAL_SUBGHZ_ASYNC_MIRROR_GPIO
        furi_hal_subghz_set_async_mirror_pin(&FURI_HAL_SUBGHZ_ASYNC_MIRROR_GPIO);
#endif

        // Reset
        furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
        cc1101_reset(&furi_hal_spi_bus_handle_subghz);

        cc1101_image_read(&furi_hal_spi_bus_handle_subghz, &furi_hal_subghz_por);
        furi_hal_subghz_por_valid = true;

        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHighImpedance);

        // Prepare GD0 for power on self test
        furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeInput, GpioPullNo, GpioSpeedLow);

        // GD0 low
        FuriHalCortexTimer timeout = furi_hal_cortex_timer_get(10000);
        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHW);
        while(furi_hal_gpio_read(&gpio_cc1101_g0) != false &&
              !furi_hal_cortex_timer_is_expired(timeout))
            ;

        if(furi_hal_gpio_read(&gpio_cc1101_g0) != false) {
            break;
        }

        // GD0 high
        timeout = furi_hal_cortex_timer_get(10000);
        cc1101_write_reg(
            &furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHW | CC1101_IOCFG_INV);
        while(furi_hal_gpio_read(&gpio_cc1101_g0) != true &&
              !furi_hal_cortex_timer_is_expired(timeout))
            ;

        if(furi_hal_gpio_read(&gpio_cc1101_g0) != true) {
            break;
        }

        // Reset GD0 to floating state
        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHighImpedance);
        furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);

        // RF switches
        furi_hal_gpio_init(&gpio_rf_sw_0, GpioModeOutputPushPull, GpioPullNo, GpioSpeedLow);
        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG2, CC1101IocfgHW);

        // Go to sleep
        cc1101_shutdown(&furi_hal_spi_bus_handle_subghz);

        furi_hal_subghz.state = SubGhzStateIdle;
    } while(false);

    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    if(furi_hal_subghz.state == SubGhzStateIdle) {
        FURI_LOG_I(TAG, "Init OK");
    } else {
        FURI_LOG_E(TAG, "Init Fail");
    }
}

void furi_hal_subghz_sleep(void) {
    furi_check(furi_hal_subghz.state == SubGhzStateIdle);

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);

    cc1101_switch_to_idle(&furi_hal_spi_bus_handle_subghz);

    cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHighImpedance);
    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);

    cc1101_shutdown(&furi_hal_spi_bus_handle_subghz);

    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    furi_hal_subghz_shadow_invalidate();
}

void furi_hal_subghz_dump_state(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    printf(
        "[furi_hal_subghz] cc1101 chip %d, version %d\r\n",
        cc1101_get_partnumber(&furi_hal_spi_bus_handle_subghz),
        cc1101_get_version(&furi_hal_spi_bus_handle_subghz));
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_load_custom_preset(const uint8_t* preset_data) {
    furi_check(preset_data);

    //load config
    furi_hal_subghz_reset();
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint32_t i = 0;
    uint8_t pa[8] = {0};
    while(preset_data[i]) {
        if((preset_data[i] & 0xC0) == 0) {
            cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, preset_data[i], preset_data[i + 1]);
        }
        i += 2;
    }
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    if(furi_hal_subghz_por_valid) {
        furi_hal_subghz_shadow = furi_hal_subghz_por;
        furi_hal_subghz_shadow.reg[CC1101_IOCFG0] = CC1101IocfgHighImpedance;
        cc1101_image_apply_preset(&furi_hal_subghz_shadow, preset_data, &furi_hal_subghz_shadow);
        furi_hal_subghz_shadow_valid = true;
    }

    //load pa table
    memcpy(&pa[0], &preset_data[i + 2], 8);
    furi_hal_subghz_load_patable(pa);

    //show debug
    if(furi_hal_rtc_is_flag_set(FuriHalRtcFlagDebug)) {
        i = 0;
        FURI_LOG_D(TAG, "Loading custom preset");
        while(preset_data[i]) {
            FURI_LOG_D(TAG, "Reg[%lu]: %02X=%02X", i, preset_data[i], preset_data[i + 1]);
            i += 2;
        }
        for(uint8_t y = i; y < i + 10; y++) {
            FURI_LOG_D(TAG, "PA[%u]:  %02X", y, preset_data[y]);
        }
    }
}

void furi_hal_subghz_load_registers(const uint8_t* data) {
    furi_check(data);

    furi_hal_subghz_reset();
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint32_t i = 0;
    while(data[i]) {
        if((data[i] & 0xC0) == 0) {
            cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, data[i], data[i + 1]);
        }
        i += 2;
    }
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    if(furi_hal_subghz_por_valid) {
        furi_hal_subghz_shadow = furi_hal_subghz_por;
        furi_hal_subghz_shadow.reg[CC1101_IOCFG0] = CC1101IocfgHighImpedance;
        cc1101_image_apply_preset(&furi_hal_subghz_shadow, data, &furi_hal_subghz_shadow);
        furi_hal_subghz_shadow_valid = true;
    }
}

void furi_hal_subghz_load_patable(const uint8_t data[8]) {
    furi_check(data);

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_set_pa_table(&furi_hal_spi_bus_handle_subghz, data);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_write_packet(const uint8_t* data, uint8_t size) {
    furi_check(data);
    furi_check(size);

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_flush_tx(&furi_hal_spi_bus_handle_subghz);
    cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FIFO, size);
    cc1101_write_fifo(&furi_hal_spi_bus_handle_subghz, data, size);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_flush_rx(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_flush_rx(&furi_hal_spi_bus_handle_subghz);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_flush_tx(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_flush_tx(&furi_hal_spi_bus_handle_subghz);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

bool furi_hal_subghz_rx_pipe_not_empty(void) {
    CC1101RxBytes status[1];
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_read_reg(
        &furi_hal_spi_bus_handle_subghz, (CC1101_STATUS_RXBYTES) | CC1101_BURST, (uint8_t*)status);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    // TODO: Find reason why RXFIFO_OVERFLOW doesnt work correctly
    if(status->NUM_RXBYTES > 0) {
        return true;
    } else {
        return false;
    }
}

bool furi_hal_subghz_is_rx_data_crc_valid(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint8_t data[1];
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_STATUS_LQI | CC1101_BURST, data);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    if((data[0] >> 7) & 0x01) {
        return true;
    } else {
        return false;
    }
}

void furi_hal_subghz_read_packet(uint8_t* data, uint8_t* size) {
    furi_check(data);
    furi_check(size);

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_read_fifo(&furi_hal_spi_bus_handle_subghz, data, size);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_shutdown(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    // Reset and shutdown
    cc1101_shutdown(&furi_hal_spi_bus_handle_subghz);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    furi_hal_subghz_shadow_invalidate();
}

void furi_hal_subghz_reset(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
    cc1101_switch_to_idle(&furi_hal_spi_bus_handle_subghz);
    cc1101_reset(&furi_hal_spi_bus_handle_subghz);
    // Warning: push pull cc1101 clock output on GD0
    cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG0, CC1101IocfgHighImpedance);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    if(furi_hal_subghz_por_valid) {
        furi_hal_subghz_shadow = furi_hal_subghz_por;
        furi_hal_subghz_shadow.reg[CC1101_IOCFG0] = CC1101IocfgHighImpedance;
        furi_hal_subghz_shadow_valid = true;
    } else {
        furi_hal_subghz_shadow_valid = false;
    }
    furi_hal_subghz_path_valid = false;
    furi_hal_subghz_hop_frequency = 0;
}

void furi_hal_subghz_idle(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_switch_to_idle(&furi_hal_spi_bus_handle_subghz);
    //waiting for the chip to switch to IDLE mode
    furi_check(cc1101_wait_status_state(&furi_hal_spi_bus_handle_subghz, CC1101StateIDLE, 10000));
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

void furi_hal_subghz_rx(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_switch_to_rx(&furi_hal_spi_bus_handle_subghz);
    //waiting for the chip to switch to Rx mode
    furi_check(cc1101_wait_status_state(&furi_hal_spi_bus_handle_subghz, CC1101StateRX, 10000));
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

bool furi_hal_subghz_tx(void) {
    if(furi_hal_subghz.regulation != SubGhzRegulationTxRx) return false;
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_switch_to_tx(&furi_hal_spi_bus_handle_subghz);
    //waiting for the chip to switch to Tx mode
    furi_check(cc1101_wait_status_state(&furi_hal_spi_bus_handle_subghz, CC1101StateTX, 10000));
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    return true;
}

float furi_hal_subghz_get_rssi(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    int32_t rssi_dec = cc1101_get_rssi(&furi_hal_spi_bus_handle_subghz);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    float rssi = rssi_dec;
    if(rssi_dec >= 128) {
        rssi = ((rssi - 256.0f) / 2.0f) - 74.0f;
    } else {
        rssi = (rssi / 2.0f) - 74.0f;
    }

    return rssi;
}

uint8_t furi_hal_subghz_get_lqi(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint8_t data[1];
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_STATUS_LQI | CC1101_BURST, data);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    return data[0] & 0x7F;
}

int8_t furi_hal_subghz_get_freq_est(void) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint8_t data[1];
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_STATUS_FREQEST | CC1101_BURST, data);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    return (int8_t)data[0];
}

static inline uint8_t furi_hal_subghz_rssi_raw(void) {
    uint8_t tx[2] = {CC1101_STATUS_RSSI | CC1101_BURST | CC1101_READ, 0};
    uint8_t rx[2] = {0};
    furi_hal_spi_bus_trx(&furi_hal_spi_bus_handle_subghz, tx, rx, 2, CC1101_TIMEOUT);
    return rx[1];
}

uint32_t furi_hal_subghz_rssi_burst(uint8_t* out, size_t count, uint32_t period_us) {
    furi_check(out);
    if(count == 0) return 0;

    const uint32_t cycles_per_us = furi_hal_cortex_instructions_per_microsecond();
    const uint32_t period_cycles = period_us * cycles_per_us;

    const bool spi_owned = furi_hal_subghz_hop_spi_held;
    if(!spi_owned) furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    const uint32_t t0 = DWT->CYCCNT;
    for(size_t i = 0; i < count; i++) {
        const uint32_t deadline = t0 + (uint32_t)i * period_cycles;
        while((int32_t)(DWT->CYCCNT - deadline) < 0) {
        }
        out[i] = furi_hal_subghz_rssi_raw();
    }
    const uint32_t span = DWT->CYCCNT - t0;
    if(!spi_owned) furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    return span / cycles_per_us;
}

/* 
 Modified by @tkerby & MX to the full YARD Stick One extended range of 281-361 MHz, 378-481 MHz, and 749-962 MHz. 
 These changes are at your own risk. The PLL may not lock and FZ devs have warned of possible damage!
 */

bool furi_hal_subghz_is_frequency_valid(uint32_t value) {
    if(!(value >= 281000000 && value <= 361000000) &&
       !(value >= 378000000 && value <= 481000000) &&
       !(value >= 749000000 && value <= 962000000)) {
        return false;
    }

    return true;
}

static FuriHalSubGhzPath furi_hal_subghz_path_for_frequency(uint32_t value) {
    if(value >= 281000000 && value <= 361000000) {
        return FuriHalSubGhzPath315;
    } else if(value >= 378000000 && value <= 481000000) {
        return FuriHalSubGhzPath433;
    } else if(value >= 749000000 && value <= 962000000) {
        return FuriHalSubGhzPath868;
    }
    return FuriHalSubGhzPathIsolate;
}

uint32_t furi_hal_subghz_set_frequency_and_path(uint32_t value) {
    value = furi_hal_subghz_set_frequency(value);
    FuriHalSubGhzPath path = furi_hal_subghz_path_for_frequency(value);
    if(path == FuriHalSubGhzPathIsolate) {
        furi_crash("SubGhz: Incorrect frequency during set.");
    }
    furi_hal_subghz_set_path(path);
    return value;
}

bool furi_hal_subghz_is_tx_allowed(uint32_t value) {
    bool allow_extended_for_int = furi_hal_subghz.dangerous_frequency_i;

    if(!(allow_extended_for_int) &&
       !(value >= 299999755 && value <= 350000335) && // was increased from 348 to 350
       !(value >= 386999938 && value <= 467750000) && // was increased from 464 to 467.75
       !(value >= 778999847 && value <= 928000000)) {
        FURI_LOG_I(TAG, "Frequency blocked - outside default range");
        return false;
    } else if(
        (allow_extended_for_int) && //
        !furi_hal_subghz_is_frequency_valid(value)) {
        FURI_LOG_I(TAG, "Frequency blocked - outside dangerous range");
        return false;
    }

    return true;
}

static void furi_hal_subghz_update_regulation(uint32_t value) {
    if(furi_hal_subghz_is_tx_allowed(value)) {
        furi_hal_subghz.regulation = SubGhzRegulationTxRx;
    } else {
        furi_hal_subghz.regulation = SubGhzRegulationOnlyRx;
    }
}

uint32_t furi_hal_subghz_set_frequency(uint32_t value) {
    furi_hal_subghz_update_regulation(value);

    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    uint32_t real_frequency = cc1101_set_frequency(&furi_hal_spi_bus_handle_subghz, value);
    cc1101_calibrate(&furi_hal_spi_bus_handle_subghz);

    furi_check(cc1101_wait_status_state(&furi_hal_spi_bus_handle_subghz, CC1101StateIDLE, 10000));

    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);

    furi_hal_subghz_hop_frequency = value;
    return real_frequency;
}

static void furi_hal_subghz_set_path_locked(FuriHalSubGhzPath path) {
    if(path == FuriHalSubGhzPath433) {
        furi_hal_gpio_write(&gpio_rf_sw_0, 0);
        cc1101_write_reg(
            &furi_hal_spi_bus_handle_subghz, CC1101_IOCFG2, CC1101IocfgHW | CC1101_IOCFG_INV);
    } else if(path == FuriHalSubGhzPath315) {
        furi_hal_gpio_write(&gpio_rf_sw_0, 1);
        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG2, CC1101IocfgHW);
    } else if(path == FuriHalSubGhzPath868) {
        furi_hal_gpio_write(&gpio_rf_sw_0, 1);
        cc1101_write_reg(
            &furi_hal_spi_bus_handle_subghz, CC1101_IOCFG2, CC1101IocfgHW | CC1101_IOCFG_INV);
    } else if(path == FuriHalSubGhzPathIsolate) {
        furi_hal_gpio_write(&gpio_rf_sw_0, 0);
        cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_IOCFG2, CC1101IocfgHW);
    } else {
        furi_crash("SubGhz: Incorrect path during set.");
    }

    furi_hal_subghz_path = path;
    furi_hal_subghz_path_valid = true;
    furi_hal_subghz_shadow.reg[CC1101_IOCFG2] =
        (path == FuriHalSubGhzPath315 || path == FuriHalSubGhzPathIsolate) ?
            CC1101IocfgHW :
            (CC1101IocfgHW | CC1101_IOCFG_INV);
}

void furi_hal_subghz_set_path(FuriHalSubGhzPath path) {
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    furi_hal_subghz_set_path_locked(path);
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

static bool furi_hal_subghz_start_debug(void) {
    bool ret = false;
    if(furi_hal_subghz.async_mirror_pin != NULL) {
        furi_hal_gpio_write(furi_hal_subghz.async_mirror_pin, false);
        furi_hal_gpio_init(
            furi_hal_subghz.async_mirror_pin,
            GpioModeOutputPushPull,
            GpioPullNo,
            GpioSpeedVeryHigh);
        ret = true;
    }
    return ret;
}

static bool furi_hal_subghz_stop_debug(void) {
    bool ret = false;
    if(furi_hal_subghz.async_mirror_pin != NULL) {
        furi_hal_gpio_init(
            furi_hal_subghz.async_mirror_pin, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
        ret = true;
    }
    return ret;
}

volatile uint32_t furi_hal_subghz_capture_delta_duration = 0;
volatile FuriHalSubGhzCaptureCallback furi_hal_subghz_capture_callback = NULL;
volatile void* furi_hal_subghz_capture_callback_context = NULL;

/* GD0 passes through one input filter (TI2, IC2F) and drives both captures, so
 * the filtered edges TIM2 sees strictly alternate. A rising edge latches the
 * rising-to-rising period into CCR2 and resets the counter; a falling edge
 * latches the high time since that reset into CCR1. Knowing which edge was
 * processed last therefore fixes the order of any pending captures. */
typedef enum {
    FuriHalSubGhzCaptureEdgeNone, /* Unsynchronised: wait for a lone rising edge */
    FuriHalSubGhzCaptureEdgeRising,
    FuriHalSubGhzCaptureEdgeFalling,
} FuriHalSubGhzCaptureEdge;

static volatile FuriHalSubGhzCaptureEdge furi_hal_subghz_capture_edge =
    FuriHalSubGhzCaptureEdgeNone;

static void furi_hal_subghz_capture_emit(bool level, uint32_t duration) {
    /* A zero-width interval is demodulator chatter, not a capture-loss marker. */
    if(!duration || !furi_hal_subghz_capture_callback) return;
    if(furi_hal_subghz.async_mirror_pin)
        furi_hal_gpio_write(furi_hal_subghz.async_mirror_pin, !level);
    furi_hal_subghz_capture_callback(
        level, duration, (void*)furi_hal_subghz_capture_callback_context);
}

/* Edges were lost: report a discontinuity and wait for a known boundary.
 * A capture that arrived after the flags were sampled may predate the lost
 * edge, so both are discarded before the overcapture flags are cleared. From
 * here on, a lone pending capture is the only edge since the loss. */
static void furi_hal_subghz_capture_resync(void) {
    (void)LL_TIM_IC_GetCaptureCH1(TIM2);
    (void)LL_TIM_IC_GetCaptureCH2(TIM2);
    LL_TIM_ClearFlag_CC1OVR(TIM2);
    LL_TIM_ClearFlag_CC2OVR(TIM2);
    furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeNone;
    if(furi_hal_subghz_capture_callback)
        furi_hal_subghz_capture_callback(
            false, 0, (void*)furi_hal_subghz_capture_callback_context);
}

static void furi_hal_subghz_capture_high(uint32_t high) {
    furi_hal_subghz_capture_delta_duration = high;
    furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeFalling;
    furi_hal_subghz_capture_emit(true, high);
}

static bool furi_hal_subghz_capture_low(uint32_t period) {
    if(period <= furi_hal_subghz_capture_delta_duration) return false;
    furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeRising;
    furi_hal_subghz_capture_emit(false, period - furi_hal_subghz_capture_delta_duration);
    return true;
}

static void furi_hal_subghz_capture_ISR(void* context) {
    UNUSED(context);
    const bool falling = LL_TIM_IsActiveFlag_CC1(TIM2);
    const bool rising = LL_TIM_IsActiveFlag_CC2(TIM2);
    /* Reading CCRx acknowledges CCxIF. Never clear CCxIF through SR: an edge
     * captured after the read would be erased without an overcapture flag.
     * Both values are read before any callback runs; newer edges stay pending
     * and re-enter the ISR. */
    const uint32_t high = falling ? LL_TIM_IC_GetCaptureCH1(TIM2) : 0;
    const uint32_t period = rising ? LL_TIM_IC_GetCaptureCH2(TIM2) : 0;
    /* Checked after the reads, so a capture overwritten before it was read is caught. */
    if(LL_TIM_IsActiveFlag_CC1OVR(TIM2) || LL_TIM_IsActiveFlag_CC2OVR(TIM2)) {
        furi_hal_subghz_capture_resync();
        return;
    }
    if(!falling && !rising) return;

    switch(furi_hal_subghz_capture_edge) {
    case FuriHalSubGhzCaptureEdgeNone:
        /* The order of two pending captures is unknown here, and so is the
         * start of a falling capture's period. A lone rising capture is the
         * only edge since sync was lost, so it is a known boundary. */
        if(rising && !falling) furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeRising;
        break;
    case FuriHalSubGhzCaptureEdgeRising:
        /* Falling comes next; a pending rising edge followed it. */
        if(!falling) {
            furi_hal_subghz_capture_resync();
        } else {
            furi_hal_subghz_capture_high(high);
            if(rising && !furi_hal_subghz_capture_low(period)) furi_hal_subghz_capture_resync();
        }
        break;
    case FuriHalSubGhzCaptureEdgeFalling:
        /* Rising comes next; a pending falling edge followed it. */
        if(!rising || !furi_hal_subghz_capture_low(period)) {
            furi_hal_subghz_capture_resync();
        } else if(falling) {
            furi_hal_subghz_capture_high(high);
        }
        break;
    }
}

static void furi_hal_subghz_capture_raw_ISR(void* context) {
    UNUSED(context);
    const bool falling = LL_TIM_IsActiveFlag_CC1(TIM2);
    const bool rising = LL_TIM_IsActiveFlag_CC2(TIM2);
    const uint32_t high = falling ? LL_TIM_IC_GetCaptureCH1(TIM2) : 0;
    const uint32_t period = rising ? LL_TIM_IC_GetCaptureCH2(TIM2) : 0;
    if(LL_TIM_IsActiveFlag_CC1OVR(TIM2) || LL_TIM_IsActiveFlag_CC2OVR(TIM2)) {
        furi_hal_subghz_capture_resync();
        furi_hal_subghz_capture_delta_duration = 0;
        return;
    }

    if(falling) {
        furi_hal_subghz_capture_delta_duration = high;
        furi_hal_subghz_capture_emit(true, high);
    }
    if(rising && period >= furi_hal_subghz_capture_delta_duration) {
        furi_hal_subghz_capture_emit(false, period - furi_hal_subghz_capture_delta_duration);
    }
}

static void furi_hal_subghz_start_async_rx_impl(
    FuriHalSubGhzCaptureCallback callback,
    void* context,
    bool raw) {
    furi_check(furi_hal_subghz.state == SubGhzStateIdle);
    furi_check(callback);

    furi_hal_subghz.state = SubGhzStateAsyncRx;

    furi_hal_subghz_capture_callback = callback;
    furi_hal_subghz_capture_callback_context = context;

    furi_hal_gpio_init_ex(
        &gpio_cc1101_g0, GpioModeAltFunctionPushPull, GpioPullNo, GpioSpeedLow, GpioAltFn1TIM2);

    furi_hal_bus_enable(FuriHalBusTIM2);

    // Timer: base
    LL_TIM_InitTypeDef TIM_InitStruct = {0};
    TIM_InitStruct.Prescaler = 64 - 1;
    TIM_InitStruct.CounterMode = LL_TIM_COUNTERMODE_UP;
    TIM_InitStruct.Autoreload = 0x7FFFFFFE;
    // Clock division for capture filter
    TIM_InitStruct.ClockDivision = LL_TIM_CLOCKDIVISION_DIV4;
    LL_TIM_Init(TIM2, &TIM_InitStruct);

    // Timer: advanced
    LL_TIM_SetClockSource(TIM2, LL_TIM_CLOCKSOURCE_INTERNAL);
    LL_TIM_DisableARRPreload(TIM2);
    LL_TIM_SetTriggerInput(TIM2, LL_TIM_TS_TI2FP2);
    LL_TIM_SetSlaveMode(TIM2, LL_TIM_SLAVEMODE_RESET);
    LL_TIM_SetTriggerOutput(TIM2, LL_TIM_TRGO_RESET);
    LL_TIM_EnableMasterSlaveMode(TIM2);
    LL_TIM_DisableDMAReq_TRIG(TIM2);
    LL_TIM_DisableIT_TRIG(TIM2);

    // Timer: channel 1 indirect
    LL_TIM_IC_SetActiveInput(TIM2, LL_TIM_CHANNEL_CH1, LL_TIM_ACTIVEINPUT_INDIRECTTI);
    LL_TIM_IC_SetPrescaler(TIM2, LL_TIM_CHANNEL_CH1, LL_TIM_ICPSC_DIV1);
    LL_TIM_IC_SetPolarity(TIM2, LL_TIM_CHANNEL_CH1, LL_TIM_IC_POLARITY_FALLING);
    // No CH1 filter: indirect mode captures TI2FP1, which is TI2 after the CH2
    // filter below, so both edges share the same 16us qualification delay.

    // Timer: channel 2 direct
    LL_TIM_IC_SetActiveInput(TIM2, LL_TIM_CHANNEL_CH2, LL_TIM_ACTIVEINPUT_DIRECTTI);
    LL_TIM_IC_SetPrescaler(TIM2, LL_TIM_CHANNEL_CH2, LL_TIM_ICPSC_DIV1);
    LL_TIM_IC_SetPolarity(TIM2, LL_TIM_CHANNEL_CH2, LL_TIM_IC_POLARITY_RISING);
    LL_TIM_IC_SetFilter(
        TIM2,
        LL_TIM_CHANNEL_CH2,
        LL_TIM_IC_FILTER_FDIV32_N8); // Capture filter: 1/(64000000/64/4/32*8) = 16us

    // Capture state must be clean before the first edge can interrupt
    furi_hal_subghz_capture_delta_duration = 0;
    furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeNone;

    // ISR setup
    furi_hal_interrupt_set_isr(
        FuriHalInterruptIdTIM2,
        raw ? furi_hal_subghz_capture_raw_ISR : furi_hal_subghz_capture_ISR,
        NULL);

    // Interrupts and channels
    LL_TIM_EnableIT_CC1(TIM2);
    LL_TIM_EnableIT_CC2(TIM2);
    LL_TIM_CC_EnableChannel(TIM2, LL_TIM_CHANNEL_CH1);
    LL_TIM_CC_EnableChannel(TIM2, LL_TIM_CHANNEL_CH2);

    // Start timer
    LL_TIM_SetCounter(TIM2, 0);
    LL_TIM_EnableCounter(TIM2);

    // Start debug
    furi_hal_subghz_start_debug();

    // Switch to RX
    furi_hal_subghz_rx();
}

void furi_hal_subghz_start_async_rx(FuriHalSubGhzCaptureCallback callback, void* context) {
    furi_hal_subghz_start_async_rx_impl(callback, context, false);
}

void furi_hal_subghz_start_async_rx_raw(FuriHalSubGhzCaptureCallback callback, void* context) {
    furi_hal_subghz_start_async_rx_impl(callback, context, true);
}

void furi_hal_subghz_stop_async_rx(void) {
    furi_check(furi_hal_subghz.state == SubGhzStateAsyncRx);
    furi_hal_subghz.state = SubGhzStateIdle;

    // Shutdown radio
    furi_hal_subghz_idle();

    FURI_CRITICAL_ENTER();
    furi_hal_bus_disable(FuriHalBusTIM2);

    // Stop debug
    furi_hal_subghz_stop_debug();

    FURI_CRITICAL_EXIT();
    furi_hal_interrupt_set_isr(FuriHalInterruptIdTIM2, NULL, NULL);

    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
}

#define FURI_HAL_SUBGHZ_FS_AUTOCAL_MASK 0x30

#define FURI_HAL_SUBGHZ_FSCAL1_UNLOCKED 0x3F

#define FURI_HAL_SUBGHZ_HOP_STATE_TIMEOUT_US 10000

#define FURI_HAL_SUBGHZ_HOP_CAL_TIMEOUT_US 20000

bool furi_hal_subghz_hop_begin(void) {
    if(furi_hal_subghz.state != SubGhzStateAsyncRx) return false;
    if(!furi_hal_subghz_por_valid || !furi_hal_subghz_shadow_valid) return false;
    if(!furi_hal_subghz_hop_spi_held) {
        furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
        furi_hal_subghz_hop_spi_held = true;
    }
    return true;
}

bool furi_hal_subghz_hop_prepare(uint32_t frequency) {
    return furi_hal_subghz_is_frequency_valid(frequency);
}

void furi_hal_subghz_hop_end(void) {
    if(!furi_hal_subghz_hop_spi_held) return;
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    furi_hal_subghz_hop_spi_held = false;
}

static bool furi_hal_subghz_hop_calibrate(uint32_t frequency, const CC1101Image* image) {
    cc1101_calibrate(&furi_hal_spi_bus_handle_subghz);
    if(!cc1101_wait_status_state(
           &furi_hal_spi_bus_handle_subghz, CC1101StateIDLE, FURI_HAL_SUBGHZ_HOP_CAL_TIMEOUT_US)) {
        return false;
    }

    uint8_t fscal3 = 0, fscal2 = 0, fscal1 = 0;
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL3, &fscal3);
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL2, &fscal2);
    cc1101_read_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL1, &fscal1);

    if(fscal1 == FURI_HAL_SUBGHZ_FSCAL1_UNLOCKED) {
        FURI_LOG_W(TAG, "PLL not locked at %lu Hz", frequency);
        return false;
    }

    FuriHalSubGhzFscalEntry* e = furi_hal_subghz_fscal_slot();
    e->frequency = frequency;
    e->stamp = furi_get_tick();
    e->fsctrl1 = image->reg[CC1101_FSCTRL1];
    e->fsctrl0 = image->reg[CC1101_FSCTRL0];
    e->channr = image->reg[CC1101_CHANNR];
    e->mdmcfg1 = image->reg[CC1101_MDMCFG1];
    e->mdmcfg0 = image->reg[CC1101_MDMCFG0];
    e->fscal3 = fscal3;
    e->fscal2 = fscal2;
    e->fscal1 = fscal1;
    return true;
}

bool furi_hal_subghz_hop_goto(uint32_t frequency, const uint8_t* preset_data) {
    furi_check(preset_data);

    if(furi_hal_subghz.state != SubGhzStateAsyncRx) return false;
    if(!furi_hal_subghz_por_valid || !furi_hal_subghz_shadow_valid) return false;

    const FuriHalSubGhzPath path = furi_hal_subghz_path_for_frequency(frequency);
    if(path == FuriHalSubGhzPathIsolate) return false;

    CC1101Image target;
    cc1101_image_apply_preset(&furi_hal_subghz_por, preset_data, &target);

    target.reg[CC1101_MCSM0] &= (uint8_t)~FURI_HAL_SUBGHZ_FS_AUTOCAL_MASK;

    uint8_t prog[CC1101_IMAGE_PROG_MAX];
    const size_t prog_len =
        cc1101_image_diff(&furi_hal_subghz_shadow, &target, prog, sizeof(prog));

    const bool retune = (frequency != furi_hal_subghz_hop_frequency);
    const bool repath = (!furi_hal_subghz_path_valid || path != furi_hal_subghz_path);
    const FuriHalSubGhzFscalEntry* cached = furi_hal_subghz_fscal_find(frequency, &target);

    LL_TIM_CC_DisableChannel(TIM2, LL_TIM_CHANNEL_CH1);
    LL_TIM_CC_DisableChannel(TIM2, LL_TIM_CHANNEL_CH2);

    const bool spi_owned = furi_hal_subghz_hop_spi_held;
    if(!spi_owned) {
        furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    }

    cc1101_switch_to_idle(&furi_hal_spi_bus_handle_subghz);
    bool ok = cc1101_wait_status_state(
        &furi_hal_spi_bus_handle_subghz, CC1101StateIDLE, FURI_HAL_SUBGHZ_HOP_STATE_TIMEOUT_US);

    if(ok) {
        cc1101_image_write_prog(&furi_hal_spi_bus_handle_subghz, prog, prog_len);

        if(retune) {
            cc1101_set_frequency(&furi_hal_spi_bus_handle_subghz, frequency);
            furi_hal_subghz_update_regulation(frequency);
        }
        if(repath) {
            furi_hal_subghz_set_path_locked(path);
        }

        if(cached) {
            cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL3, cached->fscal3);
            cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL2, cached->fscal2);
            cc1101_write_reg(&furi_hal_spi_bus_handle_subghz, CC1101_FSCAL1, cached->fscal1);
        } else {
            ok = furi_hal_subghz_hop_calibrate(frequency, &target);
        }
    }

    if(ok) {
        cc1101_switch_to_rx(&furi_hal_spi_bus_handle_subghz);
        ok = cc1101_wait_status_state(
            &furi_hal_spi_bus_handle_subghz, CC1101StateRX, FURI_HAL_SUBGHZ_HOP_STATE_TIMEOUT_US);
    }

    if(!spi_owned) {
        furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    }

    if(ok) {
        target.reg[CC1101_IOCFG2] = furi_hal_subghz_shadow.reg[CC1101_IOCFG2];
        furi_hal_subghz_shadow = target;
        furi_hal_subghz_hop_frequency = frequency;
    } else {
        furi_hal_subghz_shadow_invalidate();
        FURI_LOG_W(TAG, "Hop failed, shadow invalidated");
    }

    return ok;
}

void furi_hal_subghz_hop_resume(void) {
    if(furi_hal_subghz.state != SubGhzStateAsyncRx) return;

    LL_TIM_SetCounter(TIM2, 0);
    LL_TIM_ClearFlag_CC1(TIM2);
    LL_TIM_ClearFlag_CC2(TIM2);
    LL_TIM_ClearFlag_CC1OVR(TIM2);
    LL_TIM_ClearFlag_CC2OVR(TIM2);
    // Channels are off and no capture is pending, so the ISR cannot race this.
    // The counter reset ends the current period; wait for the next rising edge.
    furi_hal_subghz_capture_edge = FuriHalSubGhzCaptureEdgeNone;
    LL_TIM_CC_EnableChannel(TIM2, LL_TIM_CHANNEL_CH1);
    LL_TIM_CC_EnableChannel(TIM2, LL_TIM_CHANNEL_CH2);
}

bool furi_hal_subghz_hop_read_image(uint8_t* out) {
    furi_check(out);

    const bool spi_owned = furi_hal_subghz_hop_spi_held;
    if(!spi_owned) {
        furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    }
    cc1101_image_read(&furi_hal_spi_bus_handle_subghz, (CC1101Image*)out);
    if(!spi_owned) {
        furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
    }
    return true;
}

bool furi_hal_subghz_hop_get_shadow(uint8_t* out) {
    furi_check(out);
    if(!furi_hal_subghz_shadow_valid) return false;
    memcpy(out, furi_hal_subghz_shadow.reg, CC1101_IMAGE_REG_COUNT);
    return true;
}

typedef enum {
    FuriHalSubGhzAsyncTxMiddlewareStateIdle,
    FuriHalSubGhzAsyncTxMiddlewareStateReset,
    FuriHalSubGhzAsyncTxMiddlewareStateRun,
} FuriHalSubGhzAsyncTxMiddlewareState;

typedef struct {
    FuriHalSubGhzAsyncTxMiddlewareState state;
    bool is_odd_level;
    uint32_t adder_duration;
} FuriHalSubGhzAsyncTxMiddleware;

typedef struct {
    uint32_t* buffer;
    FuriHalSubGhzAsyncTxCallback callback;
    void* callback_context;
    uint64_t duty_high;
    uint64_t duty_low;
    FuriHalSubGhzAsyncTxMiddleware middleware;
} FuriHalSubGhzAsyncTx;

static FuriHalSubGhzAsyncTx furi_hal_subghz_async_tx = {0};

void furi_hal_subghz_async_tx_middleware_idle(FuriHalSubGhzAsyncTxMiddleware* middleware) {
    middleware->state = FuriHalSubGhzAsyncTxMiddlewareStateIdle;
    middleware->is_odd_level = false;
    middleware->adder_duration = 0;
}

static inline uint32_t furi_hal_subghz_async_tx_middleware_get_duration(
    FuriHalSubGhzAsyncTxMiddleware* middleware,
    FuriHalSubGhzAsyncTxCallback callback) {
    uint32_t ret = 0;
    bool is_level = false;

    if(middleware->state == FuriHalSubGhzAsyncTxMiddlewareStateReset) return 0;

    while(1) {
        LevelDuration ld = callback(furi_hal_subghz_async_tx.callback_context);
        if(level_duration_is_reset(ld)) {
            middleware->state = FuriHalSubGhzAsyncTxMiddlewareStateReset;
            if(!middleware->is_odd_level) {
                return 0;
            } else {
                return middleware->adder_duration;
            }
        } else if(level_duration_is_wait(ld)) {
            middleware->is_odd_level = !middleware->is_odd_level;
            ret = middleware->adder_duration + FURI_HAL_SUBGHZ_ASYNC_TX_GUARD_TIME;
            middleware->adder_duration = 0;
            return ret;
        }

        is_level = level_duration_get_level(ld);

        if(middleware->state == FuriHalSubGhzAsyncTxMiddlewareStateIdle) {
            if(is_level != middleware->is_odd_level) {
                middleware->state = FuriHalSubGhzAsyncTxMiddlewareStateRun;
                middleware->is_odd_level = is_level;
                middleware->adder_duration = 0;
            } else {
                continue;
            }
        }

        if(middleware->state == FuriHalSubGhzAsyncTxMiddlewareStateRun) {
            if(is_level == middleware->is_odd_level) {
                middleware->adder_duration += level_duration_get_duration(ld);
                continue;
            } else {
                middleware->is_odd_level = is_level;
                ret = middleware->adder_duration;
                middleware->adder_duration = level_duration_get_duration(ld);
                return ret;
            }
        }
    }
}
// here we fill DMA buffer by signal durations until we recieve duration=0 (that mean protocol give as full data = signal_size*repeats)
// or until we reach the end of required samples count
static void furi_hal_subghz_async_tx_refill(uint32_t* buffer, size_t samples) {
    furi_check(furi_hal_subghz.state == SubGhzStateAsyncTx);
    // furi_hal_subghz_async_tx.callback - linked to protocols "_yield" function
    // and return one current LevelDuration from protocol upload buffer.
    while(samples > 0) {
        volatile uint32_t duration = furi_hal_subghz_async_tx_middleware_get_duration(
            &furi_hal_subghz_async_tx.middleware, furi_hal_subghz_async_tx.callback);
        // if duration == 0 then we stop DMA interrupt(that used to refill buffer) and write to buffer 0 as last element.
        // later DMA write this 0 to ARR and timer TIM2 will be stopped.
        if(duration == 0) {
            *buffer = 0;
            buffer++;
            samples--;
            LL_DMA_DisableIT_HT(SUBGHZ_DMA_CH1_DEF);
            LL_DMA_DisableIT_TC(SUBGHZ_DMA_CH1_DEF);
            if(LL_DMA_IsActiveFlag_HT1(SUBGHZ_DMA)) {
                LL_DMA_ClearFlag_HT1(SUBGHZ_DMA);
            }
            if(LL_DMA_IsActiveFlag_TC1(SUBGHZ_DMA)) {
                LL_DMA_ClearFlag_TC1(SUBGHZ_DMA);
            }
            break;
        } else {
            // Lowest possible value is 2us
            if(duration > 2) {
                // Subtract 1 since we counting from 0
                *buffer = duration - 1;
            } else {
                *buffer = 1;
            }
            buffer++;
            samples--;
        }

        if(samples % 2) {
            furi_hal_subghz_async_tx.duty_high += duration;
        } else {
            furi_hal_subghz_async_tx.duty_low += duration;
        }
    }
}

static void furi_hal_subghz_async_tx_dma_isr(void* context) {
    UNUSED(context);
    furi_check(furi_hal_subghz.state == SubGhzStateAsyncTx);

#if SUBGHZ_DMA_CH1_CHANNEL == LL_DMA_CHANNEL_1
    if(LL_DMA_IsActiveFlag_HT1(SUBGHZ_DMA)) {
        LL_DMA_ClearFlag_HT1(SUBGHZ_DMA);
        furi_hal_subghz_async_tx_refill(
            furi_hal_subghz_async_tx.buffer, FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF);
    }
    if(LL_DMA_IsActiveFlag_TC1(SUBGHZ_DMA)) {
        LL_DMA_ClearFlag_TC1(SUBGHZ_DMA);
        furi_hal_subghz_async_tx_refill(
            furi_hal_subghz_async_tx.buffer + FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF,
            FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_HALF);
    }
#else
#error Update this code. Would you kindly?
#endif
}

static void furi_hal_subghz_press_off(void) {
    furi_hal_subghz_idle();
    furi_hal_spi_acquire(&furi_hal_spi_bus_handle_subghz);
    cc1101_strobe(&furi_hal_spi_bus_handle_subghz, CC1101_STROBE_SFSTXON);
    furi_check(
        cc1101_wait_status_state(&furi_hal_spi_bus_handle_subghz, CC1101StateFSTXON, 10000));
    furi_hal_spi_release(&furi_hal_spi_bus_handle_subghz);
}

static bool furi_hal_subghz_dma_start(
    FuriHalSubGhzAsyncTxCallback callback,
    void* context,
    uint32_t deadline);
static bool furi_hal_subghz_dma_complete(void);
static void furi_hal_subghz_dma_stop(void);

bool furi_hal_subghz_start_async_tx(FuriHalSubGhzAsyncTxCallback callback, void* context) {
    if(furi_hal_subghz.regulation != SubGhzRegulationTxRx) return false;
    if(subghz_captured_press_start(
           callback,
           context,
           furi_hal_subghz_dma_start,
           furi_hal_subghz_dma_complete,
           furi_hal_subghz_dma_stop,
           furi_hal_subghz_press_off))
        return true;
    return furi_hal_subghz_dma_start(callback, context, 0);
}

static bool furi_hal_subghz_dma_start(
    FuriHalSubGhzAsyncTxCallback callback,
    void* context,
    uint32_t deadline) {
    furi_check(furi_hal_subghz.state == SubGhzStateIdle);
    furi_check(callback);

    //If transmission is prohibited by regional settings
    if(furi_hal_subghz.regulation != SubGhzRegulationTxRx) return false;

    furi_hal_subghz_async_tx.callback = callback;
    furi_hal_subghz_async_tx.callback_context = context;

    furi_hal_subghz.state = SubGhzStateAsyncTx;

    furi_hal_subghz_async_tx.duty_low = 0;
    furi_hal_subghz_async_tx.duty_high = 0;

    if(!furi_hal_subghz_async_tx.buffer)
        furi_hal_subghz_async_tx.buffer =
            malloc(FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL * sizeof(uint32_t));

    // Here we use TIM2_CH2 (Timer 2 Channel 2) to generate HI/LOW signals for C1101 with current durations.
    // DMA update/rewrite TIM2 settings (ARR) with new duration each time TIM2 completes.
    // Every time when timer counter exeed current TIM2-ARR (AutoReload Register) value timer generate event that call DMA
    // DMA load next new value from buffer to TIM2-ARR and timer start count up from 0 to new value again
    // Totally we have timer that generate events and update they settings with new durations by DMA action.
    // When duration = 0 then DMA wirte 0 to ARR. So when we set ARR=0 - thats mean TIM2 stop counting.

    // Connect CC1101_GD0 to TIM2 as output (Pin B3 - GpioAltFn1TIM2 - TIM2, CH2)
    furi_hal_gpio_init_ex(
        &gpio_cc1101_g0, GpioModeAltFunctionPushPull, GpioPullNo, GpioSpeedLow, GpioAltFn1TIM2);

    // Configure DMA to update TIM2->ARR
    LL_DMA_InitTypeDef dma_config = {0}; // DMA settings structure
    dma_config.PeriphOrM2MSrcAddress = (uint32_t) & (TIM2->ARR); // DMA destination TIM2->ARR
    dma_config.MemoryOrM2MDstAddress =
        (uint32_t)furi_hal_subghz_async_tx.buffer; // DMA buffer with signals durations
    dma_config.Direction =
        LL_DMA_DIRECTION_MEMORY_TO_PERIPH; // DMA direction from memory to periperhal
    dma_config.Mode = LL_DMA_MODE_CIRCULAR; // DMA mode
    dma_config.PeriphOrM2MSrcIncMode =
        LL_DMA_PERIPH_NOINCREMENT; // DMA destination not changed - allways stay on ARR (AutoReload Register)
    dma_config.MemoryOrM2MDstIncMode =
        LL_DMA_MEMORY_INCREMENT; // DMA source increment - step by step on durations buffer
    dma_config.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD; // DMA source packet size
    dma_config.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_WORD; // DMA destination packet size
    dma_config.NbData = FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL; // DMA buffer size
    dma_config.PeriphRequest = LL_DMAMUX_REQ_TIM2_UP; // DMA start by TIM2 event
    dma_config.Priority =
        LL_DMA_PRIORITY_VERYHIGH; // Ensure that ARR is updated before anyone else try to check it
    LL_DMA_Init(SUBGHZ_DMA_CH1_DEF, &dma_config); // Setup DMA with settings structure
    // setup interrupt for DMA. When DMA generate interrupt event we call furi_hal_subghz_async_tx_dma_isr
    furi_hal_interrupt_set_isr(SUBGHZ_DMA_CH1_IRQ, furi_hal_subghz_async_tx_dma_isr, NULL);
    LL_DMA_EnableIT_TC(SUBGHZ_DMA_CH1_DEF); // interrupt for full buffer sent
    LL_DMA_EnableIT_HT(SUBGHZ_DMA_CH1_DEF); // interrupt for half buffer sent
    LL_DMA_EnableChannel(SUBGHZ_DMA_CH1_DEF); // Enable

    furi_hal_bus_enable(FuriHalBusTIM2); // Enable TIM2

    // Configure TIM2
    LL_TIM_SetCounterMode(TIM2, LL_TIM_COUNTERMODE_UP); // TIM2 set counter mode UP
    // Set the division ratio between the timer clock and the sampling clock 1:1
    LL_TIM_SetClockDivision(TIM2, LL_TIM_CLOCKDIVISION_DIV1);
    LL_TIM_SetPrescaler(TIM2, 64 - 1); // Perscaler 64 Mghz/64 = 1 Mghz (1 000 000 tick/sec)
    // AutoReload Register (ARR) 1000 ticks = 1/1000 Mghz = 1 millisecond, will be changed by DMA by new durations
    LL_TIM_SetAutoReload(TIM2, 1000);
    LL_TIM_SetClockSource(TIM2, LL_TIM_CLOCKSOURCE_INTERNAL); // ClockSource for TIM2
    LL_TIM_DisableARRPreload(
        TIM2); // Change TIM2 setting immediately (dont wait when counter will be overload)

    // Configure TIM2 CH2
    LL_TIM_OC_InitTypeDef TIM_OC_InitStruct = {0}; //Settings structure
    // CH2 working mode - TOGGLE (swith between HI and LOW levels)
    TIM_OC_InitStruct.OCMode = LL_TIM_OCMODE_TOGGLE;
    TIM_OC_InitStruct.OCState = LL_TIM_OCSTATE_DISABLE;
    TIM_OC_InitStruct.OCNState = LL_TIM_OCSTATE_DISABLE;
    TIM_OC_InitStruct.CompareValue = 0; // Counter value to generate events and TOGGLE output

    TIM_OC_InitStruct.OCPolarity = subghz_captured_press_active() &&
                                           !subghz_captured_press_inverted() ?
                                       LL_TIM_OCPOLARITY_LOW :
                                       LL_TIM_OCPOLARITY_HIGH; // Initial CH2 state - HIGH level
    LL_TIM_OC_Init(TIM2, LL_TIM_CHANNEL_CH2, &TIM_OC_InitStruct); // Apply settings to CH2
    LL_TIM_OC_DisableFast(TIM2, LL_TIM_CHANNEL_CH2);
    LL_TIM_DisableMasterSlaveMode(TIM2);

    furi_hal_subghz_async_tx_middleware_idle(&furi_hal_subghz_async_tx.middleware);
    furi_hal_subghz_async_tx_refill(
        furi_hal_subghz_async_tx.buffer, FURI_HAL_SUBGHZ_ASYNC_TX_BUFFER_FULL);

    LL_TIM_EnableDMAReq_UPDATE(TIM2); // Setup calling DMA by TIM2 events
    LL_TIM_CC_EnableChannel(TIM2, LL_TIM_CHANNEL_CH2); //Enable TIM2 CH2

    // Start debug
    if(furi_hal_subghz_start_debug()) {
        const GpioPin* gpio = furi_hal_subghz.async_mirror_pin;
        // //Preparing bit mask
        // //Debug pin is may be only PORTB! (PB0, PB1, .., PB15)
        // furi_hal_subghz_debug_gpio_buff[0] = 0;
        // furi_hal_subghz_debug_gpio_buff[1] = 0;

        furi_hal_subghz_debug_gpio_buff[0] = gpio->pin;
        furi_hal_subghz_debug_gpio_buff[1] = (uint32_t)gpio->pin << GPIO_NUMBER;

        dma_config.MemoryOrM2MDstAddress = (uint32_t)furi_hal_subghz_debug_gpio_buff;
        dma_config.PeriphOrM2MSrcAddress = (uint32_t) & (gpio->port->BSRR);
        dma_config.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
        dma_config.Mode = LL_DMA_MODE_CIRCULAR;
        dma_config.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
        dma_config.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
        dma_config.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD;
        dma_config.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_WORD;
        dma_config.NbData = 2;
        dma_config.PeriphRequest = LL_DMAMUX_REQ_TIM2_UP;
        dma_config.Priority = LL_DMA_PRIORITY_HIGH; // Ensure that it's updated after ARR
        LL_DMA_Init(SUBGHZ_DMA_CH2_DEF, &dma_config);
        LL_DMA_SetDataLength(SUBGHZ_DMA_CH2_DEF, 2);
        LL_DMA_EnableChannel(SUBGHZ_DMA_CH2_DEF);
    }

    // Start counter
#ifdef FURI_HAL_SUBGHZ_TX_GPIO
    furi_hal_gpio_write(&FURI_HAL_SUBGHZ_TX_GPIO, true);
#endif
    if(subghz_captured_press_active()) LL_TIM_GenerateEvent_UPDATE(TIM2);
    if(deadline)
        while((int32_t)(DWT->CYCCNT - deadline) < 0) {
        }
    furi_hal_subghz_tx();

    LL_TIM_SetCounter(TIM2, 0); // Reset TIM2
    LL_TIM_EnableCounter(TIM2); // Start TIM2 counting.

    return true;
}

bool furi_hal_subghz_is_async_tx_complete(void) {
    if(subghz_captured_press_active()) return subghz_captured_press_complete();
    return furi_hal_subghz_dma_complete();
}

static bool furi_hal_subghz_dma_complete(void) {
    return (furi_hal_subghz.state == SubGhzStateAsyncTx) && (LL_TIM_GetAutoReload(TIM2) == 0);
}

void furi_hal_subghz_stop_async_tx(void) {
    if(subghz_captured_press_active()) {
        subghz_captured_press_stop();
        free(furi_hal_subghz_async_tx.buffer);
        furi_hal_subghz_async_tx.buffer = NULL;
        furi_hal_subghz_idle();
        furi_hal_subghz.state = SubGhzStateIdle;
        return;
    }
    furi_hal_subghz_dma_stop();
}

static void furi_hal_subghz_dma_stop(void) {
    furi_check(furi_hal_subghz.state == SubGhzStateAsyncTx);

    // Shutdown radio
    furi_hal_subghz_idle();

    // Deinitialize GPIO
    furi_hal_gpio_init(&gpio_cc1101_g0, GpioModeAnalog, GpioPullNo, GpioSpeedLow);
#ifdef FURI_HAL_SUBGHZ_TX_GPIO
    furi_hal_gpio_write(&FURI_HAL_SUBGHZ_TX_GPIO, false);
#endif

    // Deinitialize Timer
    furi_hal_bus_disable(FuriHalBusTIM2);
    furi_hal_interrupt_set_isr(FuriHalInterruptIdTIM2, NULL, NULL);

    // Deinitialize DMA
    LL_DMA_DeInit(SUBGHZ_DMA_CH1_DEF);

    furi_hal_interrupt_set_isr(SUBGHZ_DMA_CH1_IRQ, NULL, NULL);

    // Stop debug
    if(furi_hal_subghz_stop_debug()) {
        LL_DMA_DisableChannel(SUBGHZ_DMA_CH2_DEF);
    }

    if(!subghz_captured_press_active()) {
        free(furi_hal_subghz_async_tx.buffer);
        furi_hal_subghz_async_tx.buffer = NULL;
    }

#ifndef LOGS_RELEASE_BUILD
    float duty_cycle =
        100.0f * (float)furi_hal_subghz_async_tx.duty_high /
        ((float)furi_hal_subghz_async_tx.duty_low + (float)furi_hal_subghz_async_tx.duty_high);
    FURI_LOG_D(
        TAG,
        "Async TX Radio stats: on %0.0fus, off %0.0fus, DutyCycle: %0.0f%%",
        (double)furi_hal_subghz_async_tx.duty_high,
        (double)furi_hal_subghz_async_tx.duty_low,
        (double)duty_cycle);
#endif

    furi_hal_subghz.state = SubGhzStateIdle;
}
