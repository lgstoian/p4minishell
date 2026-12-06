/*
 * SPDX-FileCopyrightText: 2026 Stoian Alexandru
 * SPDX-License-Identifier: MIT
 */
/**
 * @file display.c
 * @brief Display manager implementation for P4MiniShell.
 *
 * Central display controller owning all display hardware state and operations.
 * Manages rotation, resolution queries, refresh rate, backlight brightness,
 * power state, and display diagnostics. All display-related shell commands
 * route through this module.
 *
 * Thread safety:
 *   - State variables are protected by atomic writes (bool/int on this platform)
 *   - LVGL operations are dispatched via lv_async_call when called from non-LVGL tasks
 *   - Touch handle acquisition is lazy and cached
 *   - UI rebuild is scheduled via registered callback, not performed here
 */

#include "display.h"
#include "board_config.h"
#include "board_bsp.h"
#include "p4minishell_config.h"
#include "esp_lcd_touch.h"
#include "hal/axi_icm_ll.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "bsp/display.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>

/* Backward-compatibility aliases from p4minishell_config.h */
#define DISPLAY_TAG                     P4_CONFIG_SHELL_TAG

/* ========================================================================
 * INTERNAL STATE
 * ======================================================================== */

/** Display manager internal state. All fields protected by atomic access pattern. */
static struct {
    bool initialized;
    lv_display_t *lvgl_display;
    void *touch_handle;                         /* esp_lcd_touch_handle_t */
    display_rotation_t rotation;
    int brightness_percent;
    display_power_state_t power_state;
    void (*ui_rebuild_callback)(void);          /* Called via lv_async_call after rotation */
    portMUX_TYPE lock;                          /* Spinlock for multi-task access */
} s_display = {
    .initialized = false,
    .lvgl_display = NULL,
    .touch_handle = NULL,
    .rotation = DISPLAY_ROTATION_0,
    .brightness_percent = 100,
    .power_state = DISPLAY_POWER_ON,
    .ui_rebuild_callback = NULL,
    .lock = portMUX_INITIALIZER_UNLOCKED,
};

/* Shared HID pointer state (USB/BLE parsers forward samples; the LVGL
 * read callback consumes them). Defined early so display_deinit() can tear
 * the indev down; functions live in the MOUSE section at the end.
 *
 * x/y/pressed are guarded by a BLOCKING mutex, never a spinlock: the LVGL
 * read timer samples them forever, so a portENTER_CRITICAL here deadlocks
 * the moment the worker and the LVGL task overlap on one core (the spinner
 * disables that core's interrupts, freezing the holder). The plain bool
 * switches are single-instruction atomic on this platform and need no
 * lock. */
static struct {
    bool cursor_enabled;
    bool from_touch;              /* last input came from the touchscreen */
    uint32_t last_report_ms;      /* tick of the last HID report */
    bool click_enabled;
    int32_t x;
    int32_t y;
    bool pressed;          /* button-1 currently down */
    bool secondary;        /* button-2 currently down (for edge detection) */
    lv_indev_t *indev;
    lv_obj_t *cursor_obj;
} s_mouse = {
    .cursor_enabled = false,
    .click_enabled = false,
    .x = 0,
    .y = 0,
    .pressed = false,
    .secondary = false,
    .indev = NULL,
    .cursor_obj = NULL,
};

/** Right-click handler (installed by the shell; NULL = ignore). */
static display_mouse_secondary_cb_t s_mouse_secondary_cb;
static void *s_mouse_secondary_ctx;

/** Blocking guard for s_mouse.x/y/pressed (created lazily, like s_bg_lock:
 *  a creation race leaks one mutex at most and never corrupts state). */
static SemaphoreHandle_t s_mouse_mutex = NULL;

/** At most one cursor-move async outstanding (plain bool: set on driver
 *  tasks, cleared on the LVGL task; a duplicate move is harmless). */
static bool s_mouse_move_pending = false;

static void display_mouse_lock_init(void)
{
    if (s_mouse_mutex == NULL) {
        s_mouse_mutex = xSemaphoreCreateMutex();
    }
}

/* ========================================================================
 * FORWARD DECLARATIONS
 * ======================================================================== */

static esp_err_t display_acquire_touch_handle(void);
static void display_update_touch_rotation(display_rotation_t rotation);
static void display_async_rebuild_ui(void *user_data);
static esp_err_t display_mouse_indev_sync(bool want);
static void display_mouse_lock_init(void);
static void display_touch_input_cb(lv_event_t *event);

/* ========================================================================
 * ROTATION CONVERSION HELPERS
 * ======================================================================== */

lv_display_rotation_t display_rotation_to_lvgl(display_rotation_t rotation)
{
    switch (rotation) {
    case DISPLAY_ROTATION_0:   return LV_DISPLAY_ROTATION_0;
    case DISPLAY_ROTATION_90:  return LV_DISPLAY_ROTATION_90;
    case DISPLAY_ROTATION_180: return LV_DISPLAY_ROTATION_180;
    case DISPLAY_ROTATION_270: return LV_DISPLAY_ROTATION_270;
    default:                   return LV_DISPLAY_ROTATION_0;
    }
}

display_rotation_t display_rotation_from_lvgl(lv_display_rotation_t lvgl_rotation)
{
    switch (lvgl_rotation) {
    case LV_DISPLAY_ROTATION_0:   return DISPLAY_ROTATION_0;
    case LV_DISPLAY_ROTATION_90:  return DISPLAY_ROTATION_90;
    case LV_DISPLAY_ROTATION_180: return DISPLAY_ROTATION_180;
    case LV_DISPLAY_ROTATION_270: return DISPLAY_ROTATION_270;
    default:                      return DISPLAY_ROTATION_0;
    }
}

esp_err_t display_rotation_parse(const char *str, display_rotation_t *rotation_out)
{
    if (str == NULL || rotation_out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    if (strcmp(str, "0") == 0) {
        *rotation_out = DISPLAY_ROTATION_0;
    } else if (strcmp(str, "90") == 0) {
        *rotation_out = DISPLAY_ROTATION_90;
    } else if (strcmp(str, "180") == 0) {
        *rotation_out = DISPLAY_ROTATION_180;
    } else if (strcmp(str, "270") == 0) {
        *rotation_out = DISPLAY_ROTATION_270;
    } else {
        return ESP_ERR_INVALID_ARG;
    }

    return ESP_OK;
}

display_rotation_t display_get_rotation(void)
{
    display_rotation_t rotation;
    portENTER_CRITICAL(&s_display.lock);
    rotation = s_display.rotation;
    portEXIT_CRITICAL(&s_display.lock);
    return rotation;
}

const char *display_rotation_to_string(display_rotation_t rotation)
{
    switch (rotation) {
    case DISPLAY_ROTATION_0:   return "0";
    case DISPLAY_ROTATION_90:  return "90";
    case DISPLAY_ROTATION_180: return "180";
    case DISPLAY_ROTATION_270: return "270";
    default:                   return "0";
    }
}

/* ========================================================================
 * ROTATION APPLICATION
 * ======================================================================== */

static esp_err_t display_acquire_touch_handle(void)
{
    lv_indev_t *touch_indev;

    if (s_display.touch_handle != NULL) {
        return ESP_OK;
    }

    if (s_display.lvgl_display == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    touch_indev = bsp_display_get_input_dev();
    if (touch_indev == NULL) {
        return ESP_ERR_NOT_FOUND;
    }

    /* The LVGL port stores the esp_lcd_touch_handle_t in the indev driver data.
     * We use a known struct layout from the esp_lvgl_port component. */
    typedef struct {
        esp_lcd_touch_handle_t handle;
        lv_indev_t *indev;
        struct { float x; float y; } scale;
    } touch_ctx_t;

    touch_ctx_t *touch_ctx = (touch_ctx_t *)lv_indev_get_driver_data(touch_indev);
    if (touch_ctx == NULL || touch_ctx->handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    s_display.touch_handle = touch_ctx->handle;
    return ESP_OK;
}

static void display_update_touch_rotation(display_rotation_t rotation)
{
    /* When LVGL software rotation is enabled (sw_rotate=true), LVGL handles
     * touch coordinate transformation automatically based on the display
     * rotation. The touch controller must stay in native panel orientation.
     * Manually remapping the touch controller would double-transform
     * coordinates, causing mirroring and incorrect rotation.
     *
     * When sw_rotate is false and the panel supports hardware rotation,
     * the touch controller would need manual remapping to match. But neither
     * supported panel exposes hardware rotation here
     * (BOARD_CFG_LCD_PANEL_SUPPORTS_HW_SWAP_XY is 0 on all profiles), so we
     * always use software rotation. */
    (void)rotation;

    if (display_acquire_touch_handle() != ESP_OK || s_display.touch_handle == NULL) {
        return;
    }

    /* Always keep touch in native orientation — LVGL handles the transform */
    (void)esp_lcd_touch_set_swap_xy((esp_lcd_touch_handle_t)s_display.touch_handle, false);
    (void)esp_lcd_touch_set_mirror_x((esp_lcd_touch_handle_t)s_display.touch_handle, false);
    (void)esp_lcd_touch_set_mirror_y((esp_lcd_touch_handle_t)s_display.touch_handle, false);
}

static void display_async_rebuild_ui(void *user_data)
{
    (void)user_data;

    portENTER_CRITICAL(&s_display.lock);
    void (*cb)(void) = s_display.ui_rebuild_callback;
    portEXIT_CRITICAL(&s_display.lock);

    if (cb != NULL) {
        cb();
    }
}

esp_err_t display_set_rotation(display_rotation_t rotation)
{
    lv_display_t *disp;
    display_rotation_t current;

    portENTER_CRITICAL(&s_display.lock);
    disp = s_display.lvgl_display;
    current = s_display.rotation;
    portEXIT_CRITICAL(&s_display.lock);

    if (disp == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    /* No-op if rotation hasn't changed */
    if (rotation == current) {
        return ESP_OK;
    }

    /* Apply LVGL software rotation.
     * With sw_rotate=true in the LVGL port config, the flush callback
     * uses lv_draw_sw_rotate() to rotate pixel data before sending to
     * the panel. LVGL also handles touch coordinate transformation
     * automatically based on the display rotation.
     *
     * The lv_display_set_rotation() call triggers a resolution change
     * event which causes the LVGL port to call lvgl_port_disp_rotation_update()
     * to update its internal rotation tracking.
     *
     * LVGL is not thread-safe: the shell/boot tasks call this routine
     * while the LVGL render task may be mid-frame, so the whole LVGL
     * access (set_rotation plus the synchronous RESOLUTION_CHANGED
     * callback) must run under the LVGL port mutex. The port mutex is
     * recursive, so a call made from the LVGL task itself stays safe. */
    if (!lvgl_port_lock(0)) {
        /* Do not report success (or change the tracked rotation) when the
         * panel was never rotated. */
        return ESP_ERR_INVALID_STATE;
    }
    lv_display_set_rotation(disp, display_rotation_to_lvgl(rotation));

    /* Keep touch controller in native orientation — LVGL handles the
     * coordinate transformation automatically when sw_rotate is enabled. */
    display_update_touch_rotation(rotation);
    lvgl_port_unlock();

    /* Track the current rotation atomically */
    portENTER_CRITICAL(&s_display.lock);
    s_display.rotation = rotation;
    portEXIT_CRITICAL(&s_display.lock);

    /* Schedule UI rebuild via lv_async_call so it runs on the LVGL task
     * with adequate stack, avoiding stack overflow when called from
     * the UART console task or other small-stack contexts. */
    (void)display_schedule_ui_rebuild();

    return ESP_OK;
}

/* ========================================================================
 * RESOLUTION QUERIES
 * ======================================================================== */

display_resolution_t display_get_native_resolution(void)
{
    display_resolution_t res = {
        .native_width = BOARD_CFG_LCD_WIDTH,
        .native_height = BOARD_CFG_LCD_HEIGHT,
        .current_width = BOARD_CFG_LCD_WIDTH,
        .current_height = BOARD_CFG_LCD_HEIGHT,
    };
    return res;
}

display_resolution_t display_get_resolution(void)
{
    display_resolution_t res;
    display_rotation_t rotation;

    portENTER_CRITICAL(&s_display.lock);
    rotation = s_display.rotation;
    portEXIT_CRITICAL(&s_display.lock);

    res.native_width = BOARD_CFG_LCD_WIDTH;
    res.native_height = BOARD_CFG_LCD_HEIGHT;

    /* For 90/270 degree rotations, width and height are swapped */
    if (rotation == DISPLAY_ROTATION_90 || rotation == DISPLAY_ROTATION_270) {
        res.current_width = BOARD_CFG_LCD_HEIGHT;
        res.current_height = BOARD_CFG_LCD_WIDTH;
    } else {
        res.current_width = BOARD_CFG_LCD_WIDTH;
        res.current_height = BOARD_CFG_LCD_HEIGHT;
    }

    return res;
}

int32_t display_get_width(void)
{
    display_resolution_t res = display_get_resolution();
    return res.current_width;
}

int32_t display_get_height(void)
{
    display_resolution_t res = display_get_resolution();
    return res.current_height;
}

/* ========================================================================
 * REFRESH RATE CONTROL
 * ======================================================================== */

display_refresh_config_t display_get_refresh_config(void)
{
    display_refresh_config_t config = {
        .target_hz = 60,
        .current_hz = 60,
        .pixel_clock_mhz = BOARD_CFG_LCD_PIXEL_CLOCK_MHZ,
        .dsi_lane_bitrate_mbps = BOARD_CFG_LCD_DSI_BUS_LANE_BITRATE_MBPS_RUNTIME,
    };

    /* Estimate current refresh rate from timing parameters:
     * Total pixels per frame = hsync * vsync
     * Pixel clock = pixel_clock_mhz * 1,000,000
     * Refresh rate = pixel_clock / total_pixels_per_frame */
    if (config.pixel_clock_mhz > 0 && BOARD_CFG_LCD_HSYNC > 0 && BOARD_CFG_LCD_VSYNC > 0) {
        uint64_t total_pixels = (uint64_t)BOARD_CFG_LCD_HSYNC * BOARD_CFG_LCD_VSYNC;
        uint64_t pixel_clock_hz = (uint64_t)config.pixel_clock_mhz * 1000000ULL;
        if (total_pixels > 0) {
            config.current_hz = (uint32_t)(pixel_clock_hz / total_pixels);
        }
    }

    config.target_hz = config.current_hz;
    return config;
}

esp_err_t display_set_refresh_rate(uint32_t target_hz)
{
    /* Dynamic refresh rate change via DSI bitrate adjustment is not
     * supported on the current panels. Panel timing is fixed per board
     * profile (BOARD_CFG_LCD_PIXEL_CLOCK_MHZ plus the hsync/vsync values).
     *
     * Future panels or board revisions may support this through:
     *   - Reconfiguring the MIPI DSI PHY bitrate
     *   - Adjusting panel timing registers via MIPI DCS commands
     *   - Using VRR (Variable Refresh Rate) capable panels
     *
     * For now, we validate the target and report the limitation. */
    if (target_hz == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    display_refresh_config_t current = display_get_refresh_config();

    if (target_hz == current.current_hz) {
        /* Already at the requested rate */
        return ESP_OK;
    }

    /* The active panel runs at a fixed rate derived from its timing
     * (see display_get_refresh_config()). A lower rate could theoretically
     * be achieved by doubling vertical blanking but that requires
     * panel-specific DCS commands not yet implemented. */
    ESP_LOGW(DISPLAY_TAG, "Dynamic refresh rate change not supported on current panel");
    ESP_LOGW(DISPLAY_TAG, "Current rate: %" PRIu32 " Hz, requested: %" PRIu32 " Hz",
             current.current_hz, target_hz);

    return ESP_ERR_NOT_SUPPORTED;
}

/* ========================================================================
 * BACKLIGHT / BRIGHTNESS
 * ======================================================================== */

int display_get_brightness(void)
{
    int brightness;
    portENTER_CRITICAL(&s_display.lock);
    brightness = s_display.brightness_percent;
    portEXIT_CRITICAL(&s_display.lock);
    return brightness;
}

esp_err_t display_set_brightness(int percent)
{
    esp_err_t error;

    if (percent < 0 || percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    error = bsp_display_brightness_set(percent);
    if (error != ESP_OK) {
        ESP_LOGE(DISPLAY_TAG, "Failed to set brightness to %d%%: %s",
                 percent, esp_err_to_name(error));
        return ESP_FAIL;
    }

    portENTER_CRITICAL(&s_display.lock);
    s_display.brightness_percent = percent;
    portEXIT_CRITICAL(&s_display.lock);

    return ESP_OK;
}

/* ========================================================================
 * POWER MANAGEMENT
 * ======================================================================== */

display_power_state_t display_get_power_state(void)
{
    display_power_state_t state;
    portENTER_CRITICAL(&s_display.lock);
    state = s_display.power_state;
    portEXIT_CRITICAL(&s_display.lock);
    return state;
}

esp_err_t display_set_power_state(display_power_state_t state)
{
    display_power_state_t current;

    portENTER_CRITICAL(&s_display.lock);
    current = s_display.power_state;
    portEXIT_CRITICAL(&s_display.lock);

    if (state == current) {
        return ESP_OK;
    }

    switch (state) {
    case DISPLAY_POWER_ON:
        bsp_display_backlight_on();
        break;
    case DISPLAY_POWER_SLEEP:
    case DISPLAY_POWER_OFF:
        bsp_display_backlight_off();
        break;
    }

    portENTER_CRITICAL(&s_display.lock);
    s_display.power_state = state;
    portEXIT_CRITICAL(&s_display.lock);

    return ESP_OK;
}

esp_err_t display_sleep(void)
{
    return display_set_power_state(DISPLAY_POWER_SLEEP);
}

esp_err_t display_wake(void)
{
    return display_set_power_state(DISPLAY_POWER_ON);
}

/* ========================================================================
 * DISPLAY INFO & DIAGNOSTICS
 * ======================================================================== */

display_info_t display_get_info(void)
{
    display_info_t info;
    memset(&info, 0, sizeof(info));

    info.resolution = display_get_resolution();
    info.rotation = display_get_rotation();
    info.refresh = display_get_refresh_config();
    info.power_state = display_get_power_state();
    info.brightness_percent = display_get_brightness();

    info.panel_driver = P4_BSP_PANEL_DRIVER;
    info.touch_driver = P4_BSP_TOUCH_DRIVER;

    info.draw_buffer_size = BOARD_CFG_LCD_DRAW_BUFFER_SIZE;
    info.double_buffer = (BOARD_CFG_LCD_DRAW_BUFFER_DOUBLE != 0);
    info.buffer_dma = (BOARD_CFG_APP_BUFFER_DMA != 0);
    info.buffer_spiram = (BOARD_CFG_APP_BUFFER_SPIRAM != 0);
    info.sw_rotate = (BOARD_CFG_APP_SW_ROTATE != 0);

    info.hsync = BOARD_CFG_LCD_HSYNC;
    info.hbp = BOARD_CFG_LCD_HBP;
    info.hfp = BOARD_CFG_LCD_HFP;
    info.vsync = BOARD_CFG_LCD_VSYNC;
    info.vbp = BOARD_CFG_LCD_VBP;
    info.vfp = BOARD_CFG_LCD_VFP;
    info.mipi_lane_num = BOARD_CFG_LCD_MIPI_DSI_LANE_NUM;

    return info;
}

void display_print_info(void (*print_fn)(const char *format, ...))
{
    display_info_t info;

    if (print_fn == NULL) {
        return;
    }

    info = display_get_info();

    print_fn("display: %" PRId32 " x %" PRId32 " (native %" PRId32 " x %" PRId32
             "), %s, reset GPIO %d, backlight GPIO %d\n",
             info.resolution.current_width,
             info.resolution.current_height,
             info.resolution.native_width,
             info.resolution.native_height,
             info.panel_driver,
             BOARD_CFG_LCD_RST_GPIO,
             BOARD_CFG_LCD_BACKLIGHT_GPIO);

    print_fn("display.state: brightness=%d%% rotation=%s power=%s refresh=%" PRIu32 "Hz\n",
             info.brightness_percent,
             display_rotation_to_string(info.rotation),
             info.power_state == DISPLAY_POWER_ON ? "on" :
             info.power_state == DISPLAY_POWER_SLEEP ? "sleep" : "off",
             info.refresh.current_hz);

    print_fn("display.timing: pclk=%" PRIu32 "MHz, lanes=%d, bitrate=%" PRIu32
             "Mbps, hsync=%" PRIu32 " hbp=%" PRIu32 " hfp=%" PRIu32
             " vsync=%" PRIu32 " vbp=%" PRIu32 " vfp=%" PRIu32 "\n",
             info.refresh.pixel_clock_mhz,
             info.mipi_lane_num,
             info.refresh.dsi_lane_bitrate_mbps,
             info.hsync, info.hbp, info.hfp,
             info.vsync, info.vbp, info.vfp);

    print_fn("display.buffer: draw=%" PRIu32 ", double=%d, dma=%d, spiram=%d, sw_rotate=%d\n",
             info.draw_buffer_size,
             info.double_buffer ? 1 : 0,
             info.buffer_dma ? 1 : 0,
             info.buffer_spiram ? 1 : 0,
             info.sw_rotate ? 1 : 0);

    print_fn("display.touch: %s on I2C%d, SDA GPIO %d, SCL GPIO %d, %dHz, pullup=%d\n",
             info.touch_driver,
             BOARD_CFG_I2C_PORT,
             BOARD_CFG_I2C_SDA_GPIO,
             BOARD_CFG_I2C_SCL_GPIO,
             BOARD_CFG_I2C_CLK_SPEED_HZ,
             BOARD_CFG_I2C_ENABLE_INTERNAL_PULLUP);
}

/* ========================================================================
 * INITIALIZATION & LIFECYCLE
 * ======================================================================== */

/**
 * Recover a wedged I2C bus before the BSP claims it.
 *
 * bugs.md O5: after many unclean resets the board once hung past ROM entry
 * with the console never coming up, suspected to be an external I2C slave
 * (touch/codec) holding SDA low across resets. A stuck slave that is only
 * released by a power cycle can be freed in firmware with the standard bus
 * recovery: clock SCL up to nine times until SDA releases, then issue a STOP.
 * No-op when the bus is idle (SDA already high), so the normal boot is
 * unaffected.
 */
static void display_i2c_bus_recover(void)
{
    const gpio_num_t sda = (gpio_num_t)BOARD_CFG_I2C_SDA_GPIO;
    const gpio_num_t scl = (gpio_num_t)BOARD_CFG_I2C_SCL_GPIO;
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << sda) | (1ULL << scl),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    if (gpio_config(&cfg) != ESP_OK) {
        return;
    }

    gpio_set_level(sda, 1);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);

    if (gpio_get_level(sda) == 0) {
        int i;
        for (i = 0; i < 9 && gpio_get_level(sda) == 0; i++) {
            gpio_set_level(scl, 0);
            esp_rom_delay_us(5);
            gpio_set_level(scl, 1);
            esp_rom_delay_us(5);
        }
        /* STOP: SDA rises while SCL is high. */
        gpio_set_level(sda, 0);
        esp_rom_delay_us(5);
        gpio_set_level(scl, 1);
        esp_rom_delay_us(5);
        gpio_set_level(sda, 1);
        esp_rom_delay_us(5);
        ESP_LOGW(DISPLAY_TAG, "I2C bus recovery: SDA was held low (O5); released");
    }

    /* Release the pins; the BSP reconfigures them for I2C. */
    gpio_reset_pin(sda);
    gpio_reset_pin(scl);
}

/**
 * Give the MIPI-DSI framebuffer fetch priority on the PSRAM AXI interconnect.
 *
 * The DSI bridge reads the current framebuffer from PSRAM through a DW-GDMA
 * channel. IDF 5.5.5 never programs the AXI-ICM QoS arbiter, so every master
 * (CPU, L2 cache, DMA2D, AXI-GDMA, DW-GDMA, hosted-Wi-Fi SDIO) defaults to
 * priority 0. Under PSRAM load the DSI fetch then loses arbitration and the
 * bridge FIFO underruns; the panel briefly flashes its default blue field
 * (the IDF DSI ISR calls this out: "when an underrun happens, the LCD display
 * may already becomes blue"). Raising the DW-GDMA read priority and its token
 * bucket keeps the display fed during Wi-Fi/boot PSRAM bursts.
 */
static void display_apply_axi_icm_qos(void)
{
#if P4_CONFIG_DISPLAY_ICM_QOS_ENABLE
    axi_icm_ll_set_qos_burstiness(AXI_ICM_MASTER_DW_GDMA_M0,
                                  P4_CONFIG_DISPLAY_ICM_DW_GDMA_BURST,
                                  AXI_ICM_ACCESS_READ);
    axi_icm_ll_set_qos_burstiness(AXI_ICM_MASTER_DW_GDMA_M1,
                                  P4_CONFIG_DISPLAY_ICM_DW_GDMA_BURST,
                                  AXI_ICM_ACCESS_READ);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, P4_CONFIG_DISPLAY_ICM_DW_GDMA_READ_PRIO);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, P4_CONFIG_DISPLAY_ICM_DW_GDMA_READ_PRIO);
    ESP_LOGI(DISPLAY_TAG, "AXI-ICM: DW-GDMA read priority=%d burst=%d (DSI fetch)",
             P4_CONFIG_DISPLAY_ICM_DW_GDMA_READ_PRIO,
             P4_CONFIG_DISPLAY_ICM_DW_GDMA_BURST);
#endif
}

esp_err_t display_init(void)
{
    lv_display_t *display;

    if (s_display.initialized) {
        ESP_LOGW(DISPLAY_TAG, "Display manager already initialized");
        return ESP_OK;
    }

    /* Build the BSP display configuration from board_config.h values.
     * Start from the port defaults (task_priority, task_affinity,
     * task_max_sleep_ms, timer_period_ms, task_stack_caps all included) and
     * only raise the LVGL task stack above the 7168-byte default: a
     * full-screen redraw (transcript span group, input line, keyboard,
     * header) recurses deep enough to overflow the stock stack. */
    bsp_display_cfg_t cfg = {
        .lvgl_port_cfg = ESP_LVGL_PORT_INIT_CONFIG(),
        .buffer_size = BOARD_CFG_LCD_DRAW_BUFFER_SIZE,
        .double_buffer = BOARD_CFG_LCD_DRAW_BUFFER_DOUBLE,
#if P4_BSP_DISPLAY_CFG_HAS_HW_CFG
        /* EV board: the BSP takes the DSI bus/HDMI selection through hw_cfg. */
        .hw_cfg = {
            .hdmi_resolution = BSP_HDMI_RES_NONE,
            .dsi_bus = {
                .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
                .lane_bit_rate_mbps = BOARD_CFG_LCD_DSI_BUS_LANE_BITRATE_MBPS_RUNTIME,
            },
        },
#endif
        .flags = {
            .buff_dma = BOARD_CFG_APP_BUFFER_DMA,
            .buff_spiram = BOARD_CFG_APP_BUFFER_SPIRAM,
            .sw_rotate = BOARD_CFG_APP_SW_ROTATE,
        }
    };
    cfg.lvgl_port_cfg.task_stack = P4_CONFIG_LVGL_TASK_STACK;

    /* Free a stuck touch/codec I2C slave before the BSP initializes the bus
     * (bugs.md O5); no-op when the bus is healthy. */
    display_i2c_bus_recover();

    display = bsp_display_start_with_config(&cfg);
    if (display == NULL) {
        ESP_LOGE(DISPLAY_TAG, "Display initialization failed");
        return ESP_FAIL;
    }

    /* Prioritize the DSI framebuffer fetch against PSRAM contention (the
     * "BSOD" underrun): the DSI DMA is live now, so the DW-GDMA master is up. */
    display_apply_axi_icm_qos();

    /* Automatic input-source switching: a touch press takes the pointer (and
     * releases any stale mouse button), mouse motion/click takes it back. */
    {
        lv_indev_t *touch = bsp_display_get_input_dev();

        if (touch != NULL && lvgl_port_lock(0)) {
            lv_indev_add_event_cb(touch, display_touch_input_cb, LV_EVENT_ALL,
                                  NULL);
            lvgl_port_unlock();
        }
    }

    /* The board profile requests the default orientation. The Tab5 panel is
     * natively portrait and is mounted landscape, so it asks for a 90-degree
     * software rotation; the reference board is already landscape (0). */
#if (BOARD_CFG_DISPLAY_DEFAULT_ROTATION == 90)
#define P4_DISPLAY_DEFAULT_ROTATION DISPLAY_ROTATION_90
#elif (BOARD_CFG_DISPLAY_DEFAULT_ROTATION == 180)
#define P4_DISPLAY_DEFAULT_ROTATION DISPLAY_ROTATION_180
#elif (BOARD_CFG_DISPLAY_DEFAULT_ROTATION == 270)
#define P4_DISPLAY_DEFAULT_ROTATION DISPLAY_ROTATION_270
#else
#define P4_DISPLAY_DEFAULT_ROTATION DISPLAY_ROTATION_0
#endif

    portENTER_CRITICAL(&s_display.lock);
    s_display.lvgl_display = display;
    s_display.initialized = true;
    s_display.rotation = DISPLAY_ROTATION_0;
    s_display.brightness_percent = P4_CONFIG_DISPLAY_DEFAULT_BRIGHTNESS;
    s_display.power_state = DISPLAY_POWER_ON;
    portEXIT_CRITICAL(&s_display.lock);

    /* Apply the board default through the manager (takes the LVGL port lock,
     * updates the touch transform, and schedules the UI rebuild). */
    (void)display_set_rotation(P4_DISPLAY_DEFAULT_ROTATION);

    /* Turn on the backlight by default */
    bsp_display_backlight_on();

    /* Attempt to acquire touch handle (non-fatal if it fails) */
    esp_err_t touch_err = display_acquire_touch_handle();
    if (touch_err != ESP_OK) {
        ESP_LOGW(DISPLAY_TAG, "%s touch handle lookup failed: %s; "
                 "rotation will be display-only", P4_BSP_TOUCH_DRIVER,
                 esp_err_to_name(touch_err));
    }

    ESP_LOGI(DISPLAY_TAG, "Display manager initialized: %" PRId32 "x%" PRId32
             " %s panel, %s touch",
             BOARD_CFG_LCD_WIDTH, BOARD_CFG_LCD_HEIGHT,
             P4_BSP_PANEL_DRIVER,
             touch_err == ESP_OK ? P4_BSP_TOUCH_DRIVER " ready"
                                : P4_BSP_TOUCH_DRIVER " unavailable");

    return ESP_OK;
}

void display_deinit(void)
{
    /* Park the mouse indev first (port lock outer, same order as the
     * enable path): the NULL below must never strand an ENABLED indev
     * against a dead display handle. Flags clear even if the port lock
     * fails — a surviving indev then reports RELEASED forever (harmless). */
    if (lvgl_port_lock(0)) {
        display_mouse_indev_sync(false);
        lvgl_port_unlock();
    }
    s_mouse.cursor_enabled = false;
    s_mouse.click_enabled = false;
    s_mouse.pressed = false;
    s_mouse.x = 0;
    s_mouse.y = 0;
    portENTER_CRITICAL(&s_display.lock);
    s_display.initialized = false;
    s_display.lvgl_display = NULL;
    s_display.touch_handle = NULL;
    s_display.rotation = DISPLAY_ROTATION_0;
    s_display.brightness_percent = P4_CONFIG_DISPLAY_DEFAULT_BRIGHTNESS;
    s_display.power_state = DISPLAY_POWER_ON;
    s_display.ui_rebuild_callback = NULL;
    portEXIT_CRITICAL(&s_display.lock);
}

bool display_is_initialized(void)
{
    bool initialized;
    portENTER_CRITICAL(&s_display.lock);
    initialized = s_display.initialized;
    portEXIT_CRITICAL(&s_display.lock);
    return initialized;
}

lv_display_t *display_get_lvgl_handle(void)
{
    lv_display_t *handle;
    portENTER_CRITICAL(&s_display.lock);
    handle = s_display.lvgl_display;
    portEXIT_CRITICAL(&s_display.lock);
    return handle;
}

void *display_get_touch_handle(void)
{
    void *handle;
    portENTER_CRITICAL(&s_display.lock);
    handle = s_display.touch_handle;
    portEXIT_CRITICAL(&s_display.lock);
    return handle;
}

int display_get_touch_int_gpio(void)
{
    esp_lcd_touch_handle_t handle = (esp_lcd_touch_handle_t)display_get_touch_handle();

    /* The panel driver is the source of truth for whether the interrupt line
     * is a real IRQ on this unit: the Tab5 BSP drives GPIO23 as a strapped
     * output and clears int_gpio_num to NC on ILI9881C+GT911 revisions, and
     * only keeps it as an interrupt on ST7123/ST7121 revisions. Reading the
     * handle (rather than the compile-time BOARD_CFG_* macro) keeps sleep
     * wake reporting honest on every revision. */
    if (handle == NULL) {
        return (int)GPIO_NUM_NC;
    }
    return (int)handle->config.int_gpio_num;
}

void display_register_ui_rebuild_callback(void (*rebuild_fn)(void))
{
    portENTER_CRITICAL(&s_display.lock);
    s_display.ui_rebuild_callback = rebuild_fn;
    portEXIT_CRITICAL(&s_display.lock);
}

void display_schedule_ui_rebuild(void)
{
    bool have_display;

    portENTER_CRITICAL(&s_display.lock);
    have_display = (s_display.lvgl_display != NULL);
    portEXIT_CRITICAL(&s_display.lock);
    if (!have_display) {
        return;
    }
    /* lv_async_call is an LVGL API: run it under the port mutex, exactly like
     * the rotation path does. The mutex is recursive, so an LVGL-task caller
     * stays safe. */
    if (lvgl_port_lock(0)) {
        if (lv_async_call(display_async_rebuild_ui, NULL) != LV_RESULT_OK) {
            ESP_LOGW(DISPLAY_TAG, "async UI rebuild dispatch failed");
        }
        lvgl_port_unlock();
    }
}

/* ========================================================================
 * MOUSE CURSOR + CLICK
 * ========================================================================
 * One shared LVGL pointer indev fed by the USB/BLE HID boot-mouse parsers
 * with native-panel deltas (LVGL rotates pointer coordinates itself, like
 * touch). State lives here alone; the parsers only forward samples, so USB
 * and BLE share one cursor. The read callback runs on the LVGL task, the
 * report path on driver tasks — a blocking mutex guards x/y/pressed (a
 * spinlock deadlocks the moment both sides overlap on one core, measured
 * as a task-watchdog abort). The plain bool switches are atomic on this
 * platform and need no lock. Indev and cursor object lifecycle runs under
 * the LVGL port mutex on the enable/disable (worker-task) side only. */

/** LVGL-task read callback: report the tracked point, pressed only while
 *  click delivery is on (a disabled click releases mid-press cleanly).
 *  Non-blocking take: on the rare contention it replays the previous
 *  sample instead of stalling the render task. */
/** Touchscreen activity: the finger is the pointer until the mouse moves or
 * clicks again. A stale HID button (a lost release report, or the mouse's
 * first report after attach) must never hold LVGL's gesture state against a
 * touch, which is why a finger press also clears the tracked mouse button. */
static void display_touch_input_cb(lv_event_t *event)
{
    lv_event_code_t code = lv_event_get_code(event);

    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) {
        return;
    }
    display_mouse_lock_init();
    if (s_mouse_mutex != NULL &&
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        bool changed = !s_mouse.from_touch;

        s_mouse.from_touch = true;
        s_mouse.pressed = false;
        xSemaphoreGive(s_mouse_mutex);
        if (changed && s_mouse.cursor_obj != NULL) {
            /* Runs on the LVGL task: a plain hide is safe here. */
            lv_obj_set_hidden(s_mouse.cursor_obj, true);
        }
    }
}

static void display_mouse_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    static int32_t last_x = 0;
    static int32_t last_y = 0;
    static bool last_pressed = false;

    (void)indev;
    if (s_mouse_mutex != NULL &&
        xSemaphoreTake(s_mouse_mutex, 0) == pdTRUE) {
        last_x = s_mouse.x;
        last_y = s_mouse.y;
        last_pressed = s_mouse.pressed && s_mouse.click_enabled &&
                       !s_mouse.from_touch;
        if (last_pressed) {
            uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
            /* No report for two seconds means the button-up was lost (a
             * yanked cable, a parser miss): release it so a stale press
             * cannot hold LVGL's gesture state against the touchscreen. */
            if ((uint32_t)(now - s_mouse.last_report_ms) > 2000u) {
                last_pressed = false;
            }
        }
        xSemaphoreGive(s_mouse_mutex);
    }
    data->point.x = last_x;
    data->point.y = last_y;
    data->state = last_pressed ? LV_INDEV_STATE_PRESSED :
                                 LV_INDEV_STATE_RELEASED;
}

/** Async cursor-box mover (runs on the LVGL task): places the shared box
 *  at the tracked native point using LVGL's own rotate transform — the same
 *  mapping the indev path applies to taps, so cursor and click agree on
 *  every rotation. */
static void display_mouse_move_cb(void *user_data)
{
    lv_display_t *disp;
    int32_t x;
    int32_t y;
    lv_point_t point;

    (void)user_data;
    s_mouse_move_pending = false;
    if (s_mouse.cursor_obj == NULL) {
        return;
    }
    disp = lv_display_get_default();
    if (disp == NULL) {
        return;
    }
    display_mouse_lock_init();
    if (s_mouse_mutex != NULL &&
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        x = s_mouse.x;
        y = s_mouse.y;
        xSemaphoreGive(s_mouse_mutex);
    } else {
        return;
    }
    point.x = x;
    point.y = y;
    lv_display_rotate_point(disp, &point);
    lv_obj_set_pos(s_mouse.cursor_obj, point.x, point.y);
}

/** Queue one cursor move (coalesced: at most one pending async).
 *
 * This runs on the USB HID driver task, and lv_async_call() mutates LVGL's
 * async list, which the LVGL task owns. Without the port mutex a 1 kHz mouse
 * stream raced the LVGL task's dispatch; the corrupted input state is what
 * made the touchscreen stop responding as soon as a physical mouse was
 * attached (the synthetic command path never hit the race). */
static void display_mouse_move_async(void)
{
    if (!lvgl_port_lock(10)) {
        return;     /* a dropped motion sample is invisible */
    }
    if (!s_mouse_move_pending) {
        if (lv_async_call(display_mouse_move_cb, NULL) == LV_RESULT_OK) {
            s_mouse_move_pending = true;
        }
    }
    lvgl_port_unlock();
}

/** Place the cursor box now (caller holds the port mutex). */
static void display_mouse_place_now(void)
{
    lv_display_t *disp = s_display.lvgl_display;
    lv_point_t point;
    int32_t x;
    int32_t y;

    if (s_mouse.cursor_obj == NULL || disp == NULL) {
        return;
    }
    display_mouse_lock_init();
    if (s_mouse_mutex == NULL ||
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    x = s_mouse.x;
    y = s_mouse.y;
    xSemaphoreGive(s_mouse_mutex);
    point.x = x;
    point.y = y;
    lv_display_rotate_point(disp, &point);
    lv_obj_set_pos(s_mouse.cursor_obj, point.x, point.y);
}

/** Create the indev (plus cursor box) when the first switch turns on;
 *  park both when the last turns off. Nothing is ever deleted and the
 *  indev cursor API is never used: the box is shown/hidden and moved
 *  explicitly, so no LVGL-internal cursor reference can dangle. One
 *  handle + one box for the boot lifetime. Caller holds the port mutex. */
static esp_err_t display_mouse_indev_sync(bool want)
{
    if (want) {
        if (s_display.lvgl_display == NULL) {
            return ESP_ERR_INVALID_STATE;
        }
        if (s_mouse.indev == NULL) {
            s_mouse.indev = lv_indev_create();
            if (s_mouse.indev == NULL) {
                return ESP_ERR_NO_MEM;
            }
            lv_indev_set_type(s_mouse.indev, LV_INDEV_TYPE_POINTER);
            lv_indev_set_read_cb(s_mouse.indev, display_mouse_read_cb);
            lv_indev_set_display(s_mouse.indev, s_display.lvgl_display);
        }
        lv_indev_enable(s_mouse.indev, true);
        if (s_mouse.cursor_enabled) {
            if (s_mouse.cursor_obj == NULL) {
                /* Small hollow square on the top layer (survives screen
                 * rebuilds, invisible to screenshots which snapshot the
                 * active screen only). Never clickable: it must not eat
                 * the taps it visualizes. */
                s_mouse.cursor_obj = lv_obj_create(lv_layer_top());
                if (s_mouse.cursor_obj == NULL) {
                    return ESP_ERR_NO_MEM;
                }
                lv_obj_set_size(s_mouse.cursor_obj,
                                (int32_t)P4_CONFIG_MOUSE_CURSOR_PX,
                                (int32_t)P4_CONFIG_MOUSE_CURSOR_PX);
                lv_obj_set_style_bg_opa(s_mouse.cursor_obj, LV_OPA_TRANSP, 0);
                lv_obj_set_style_border_width(s_mouse.cursor_obj, 2, 0);
                lv_obj_set_style_border_color(s_mouse.cursor_obj,
                                              lv_color_white(), 0);
                lv_obj_set_floating(s_mouse.cursor_obj, true);
                lv_obj_set_clickable(s_mouse.cursor_obj, false);
            }
            lv_obj_set_hidden(s_mouse.cursor_obj, false);
            display_mouse_place_now();
        } else if (s_mouse.cursor_obj != NULL) {
            lv_obj_set_hidden(s_mouse.cursor_obj, true);
        }
        return ESP_OK;
    }
    if (s_mouse.indev != NULL) {
        lv_indev_enable(s_mouse.indev, false);
    }
    if (s_mouse.cursor_obj != NULL) {
        lv_obj_set_hidden(s_mouse.cursor_obj, true);
    }
    return ESP_OK;
}

/** Flip one switch and reconcile the indev lifecycle. */
static esp_err_t display_mouse_set(bool *flag, bool want)
{
    bool need;
    bool have_display;
    esp_err_t rc = ESP_OK;

    *flag = want;
    /* Center on first enable so the cursor never starts in a corner. */
    if (want) {
        display_resolution_t native = display_get_native_resolution();

        display_mouse_lock_init();
        if (s_mouse_mutex != NULL &&
            xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (s_mouse.x == 0 && s_mouse.y == 0) {
                s_mouse.x = native.native_width / 2;
                s_mouse.y = native.native_height / 2;
            }
            xSemaphoreGive(s_mouse_mutex);
        }
    }
    /* The flag above is already flipped, so either switch on keeps it. */
    need = s_mouse.cursor_enabled || s_mouse.click_enabled;
    portENTER_CRITICAL(&s_display.lock);
    have_display = (s_display.lvgl_display != NULL);
    portEXIT_CRITICAL(&s_display.lock);
    /* indev create/delete touches LVGL: port mutex, recursive-safe. */
    if (!lvgl_port_lock(0)) {
        return ESP_ERR_INVALID_STATE;
    }
    if (need && !have_display) {
        /* Roll the switch back: without a display there is nothing to
         * drive, and a half-on state would confuse the status line. */
        *flag = false;
        lvgl_port_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    rc = display_mouse_indev_sync(need);
    lvgl_port_unlock();
    return rc;
}



esp_err_t display_mouse_cursor_enable(void)
{
    return display_mouse_set(&s_mouse.cursor_enabled, true);
}

esp_err_t display_mouse_cursor_disable(void)
{
    return display_mouse_set(&s_mouse.cursor_enabled, false);
}

bool display_mouse_cursor_enabled(void)
{
    /* Plain bool store: single-instruction atomic on this platform. */
    return s_mouse.cursor_enabled;
}

esp_err_t display_mouse_click_enable(void)
{
    return display_mouse_set(&s_mouse.click_enabled, true);
}

esp_err_t display_mouse_click_disable(void)
{
    return display_mouse_set(&s_mouse.click_enabled, false);
}

bool display_mouse_click_enabled(void)
{
    /* Plain bool store: single-instruction atomic on this platform. */
    return s_mouse.click_enabled;
}

void display_mouse_set_secondary_handler(display_mouse_secondary_cb_t cb, void *ctx)
{
    s_mouse_secondary_cb = cb;
    s_mouse_secondary_ctx = ctx;
}

/** LVGL-task release for a right-click edge (the handler may touch widgets). */
static void display_mouse_secondary_async(void *user_data)
{
    (void)user_data;
    if (s_mouse_secondary_cb != NULL) {
        s_mouse_secondary_cb(s_mouse_secondary_ctx);
    }
}

void display_mouse_report(int dx, int dy, uint8_t buttons)
{
    display_resolution_t native;
    bool right = (buttons & 0x02u) != 0;
    bool fire_secondary = false;

    /* The right button is a deliberate press, not motion: track its edge even
     * with the cursor/click switches off, so a second button is never silently
     * dropped. Nothing else is sampled in that case. */
    if (!s_mouse.cursor_enabled && !s_mouse.click_enabled &&
        !right && !s_mouse.secondary) {
        return;
    }
    display_mouse_lock_init();
    /* Bounded take: a dropped motion sample is invisible, a blocked
     * driver task is not. */
    if (s_mouse_mutex == NULL ||
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    fire_secondary = right && !s_mouse.secondary;
    s_mouse.secondary = right;
    /* Any motion or button switches the source to the mouse and brings the
     * cursor back; a wheel report arrives as motion too. */
    if ((dx != 0 || dy != 0 || buttons != 0) && s_mouse.from_touch) {
        s_mouse.from_touch = false;
        if (s_mouse.cursor_enabled && s_mouse.cursor_obj != NULL &&
            lvgl_port_lock(10)) {
            lv_obj_set_hidden(s_mouse.cursor_obj, false);
            lvgl_port_unlock();
        }
    }
    if (s_mouse.cursor_enabled || s_mouse.click_enabled) {
        native = display_get_native_resolution();
        s_mouse.x += (int32_t)dx;
        if (s_mouse.x < 0) {
            s_mouse.x = 0;
        } else if (s_mouse.x >= native.native_width) {
            s_mouse.x = native.native_width - 1;
        }
        s_mouse.y += (int32_t)dy;
        if (s_mouse.y < 0) {
            s_mouse.y = 0;
        } else if (s_mouse.y >= native.native_height) {
            s_mouse.y = native.native_height - 1;
        }
        s_mouse.pressed = (buttons & 0x01u) != 0;
        s_mouse.last_report_ms = (uint32_t)(xTaskGetTickCount() *
                                            portTICK_PERIOD_MS);
    }
    xSemaphoreGive(s_mouse_mutex);
    if (fire_secondary && lvgl_port_lock(10)) {
        if (lv_async_call(display_mouse_secondary_async, NULL) != LV_RESULT_OK) {
            ESP_LOGW(DISPLAY_TAG, "secondary-click dispatch failed");
        }
        lvgl_port_unlock();
    }
    /* The box follows motion reports; without a mouse nothing moves and
     * nothing is scheduled. */
    if (s_mouse.cursor_enabled) {
        display_mouse_move_async();
    }
}

void display_mouse_position(int32_t *x_out, int32_t *y_out)
{
    /* Status-line snapshot: word-tearing across an update is harmless
     * here, so plain reads (no mutex wait on a query path). */
    if (x_out != NULL) {
        *x_out = s_mouse.x;
    }
    if (y_out != NULL) {
        *y_out = s_mouse.y;
    }
}

/** LVGL-task release for display_mouse_click_pulse (one-shot timer). */
static void display_mouse_release_cb(lv_timer_t *timer)
{
    (void)timer;
    display_mouse_lock_init();
    if (s_mouse_mutex != NULL &&
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_mouse.pressed = false;
        xSemaphoreGive(s_mouse_mutex);
    }
}

esp_err_t display_mouse_place(int32_t x, int32_t y)
{
    display_resolution_t native;

    /* The box is the point: placing an invisible, undelivered cursor would
     * lie to the next click, so placement needs the cursor switch on. */
    if (!s_mouse.cursor_enabled) {
        return ESP_ERR_INVALID_STATE;
    }
    native = display_get_native_resolution();
    display_mouse_lock_init();
    if (s_mouse_mutex == NULL ||
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    if (x < 0) {
        x = 0;
    } else if (x >= native.native_width) {
        x = native.native_width - 1;
    }
    if (y < 0) {
        y = 0;
    } else if (y >= native.native_height) {
        y = native.native_height - 1;
    }
    s_mouse.x = x;
    s_mouse.y = y;
    xSemaphoreGive(s_mouse_mutex);
    display_mouse_move_async();
    return ESP_OK;
}

esp_err_t display_mouse_click_pulse(uint32_t hold_ms)
{
    lv_timer_t *release;
    bool busy = false;

    /* Click delivery owns the press state; pulsing while a real HID button
     * is held would steal (and early-release) that hold. */
    if (!s_mouse.click_enabled) {
        return ESP_ERR_INVALID_STATE;
    }
    if (hold_ms == 0) {
        hold_ms = 80;
    } else if (hold_ms > 2000) {
        hold_ms = 2000;
    }
    display_mouse_lock_init();
    if (s_mouse_mutex == NULL ||
        xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    busy = s_mouse.pressed;
    if (!busy) {
        s_mouse.pressed = true;
    }
    xSemaphoreGive(s_mouse_mutex);
    if (busy) {
        return ESP_ERR_INVALID_STATE;
    }
    /* One-shot release on the LVGL task: the indev read callback samples
     * pressed at the render rate, so the hold must outlive at least one
     * sample. Timer auto-deletes after firing (repeat count 1). */
    if (!lvgl_port_lock(0)) {
        display_mouse_lock_init();
        if (s_mouse_mutex != NULL &&
            xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_mouse.pressed = false;
            xSemaphoreGive(s_mouse_mutex);
        }
        return ESP_ERR_INVALID_STATE;
    }
    release = lv_timer_create(display_mouse_release_cb, hold_ms, NULL);
    if (release == NULL) {
        lvgl_port_unlock();
        display_mouse_lock_init();
        if (s_mouse_mutex != NULL &&
            xSemaphoreTake(s_mouse_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_mouse.pressed = false;
            xSemaphoreGive(s_mouse_mutex);
        }
        return ESP_ERR_NO_MEM;
    }
    lv_timer_set_repeat_count(release, 1);
    lvgl_port_unlock();
    return ESP_OK;
}
