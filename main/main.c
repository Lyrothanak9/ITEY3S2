/**
 * Project: Smart Home on ESP32
 * Author: Group 2
 * Members:
 * - Chhun Senghout
 * - Kouy Keomse
 * - Rin Rothvatey
 * - Ly Molika
 * Date: 06-06-2025
 * Hardware platform: Keyestudio ESP32 Development Kit (ESP32 DevKit 38 pins)
 * Software framework: ESP-IDF v5.4.0 (VS Code)
 * Description:
 * This code implements a smart home system using an ESP32 microcontroller.
 * It reads temperature and humidity data from a DHT11 sensor, controls a fan
 * using a relay based on temperature, and sends sensor data to ThingSpeak
 * for remote monitoring. The system connects to a Wi-Fi network.
 */

#include <stdio.h>
#include <string.h>
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/adc.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_system.h"
#include "led_strip.h"
#include "led_strip_rmt.h"

/*------------------------------------------------------------------------------
                                PROGRAM CONSTANTS
------------------------------------------------------------------------------*/

// --- GPIO and Configuration ---
#define TOUCH_PIN GPIO_NUM_21    // GPIO for touch switch
#define DHT_GPIO GPIO_NUM_4      // GPIO for DHT11 sensor
#define POT_PIN ADC_CHANNEL_6    // GPIO34
#define LDR_PIN ADC_CHANNEL_7    // GPIO35
#define RELAY_PIN GPIO_NUM_17    // GPIO for Relay control (fan)
#define WS2812_PIN GPIO_NUM_22   // GPIO for WS2812 RGB LED
#define WS2812_NUM_LEDS 12       // Number of WS2812 LEDs
#define MAX_TIMINGS 85           // Max timings for DHT11 read
#define WIFI_SSID "TGI-STUDENT"
#define WIFI_PASSWORD "tgi@@StuDent2024"
#define API_KEY "9CX0RXIGY3MFKHWF"

// --- Globals  ---
adc_oneshot_unit_handle_t adc_handle;    // ADC handle for reading sensor values
led_strip_handle_t led_strip;             // Handle for WS2812 LED strip
static const char *TAG = "SmartHome";     // Log tag for ESP-IDF logging
static int dht11_data[5];                  // Buffer for DHT11 data
static bool rgb_toggle_state = false;

/*------------------------------------------------------------------------------
                            FUNCTION DECLARATION
------------------------------------------------------------------------------*/

bool dht11_read(gpio_num_t pin, int *humidity, int *temperature);
void wifi_init(void);
void adc_init(void);
void send_to_thingspeak(int temperature, int humidity, int pot_value, int ldr_value);
void control_fan_by_temp(int temperature);
void relay_init(void);
void ws2812_init(void);
void control_ws2812_by_pot(int pot_value, int ldr_value, int touch_state);
void touch_switch_init(void);

/*------------------------------------------------------------------------------
                                MAIN FUNCTION
------------------------------------------------------------------------------*/

void app_main(void) {
    nvs_flash_init();
    wifi_init();
    adc_init();
    relay_init();
    ws2812_init();
    touch_switch_init();

    int pot_value = 0;
    int ldr_value = 0;
    int humidity = 0, temperature = 0;
    int touch_state = gpio_get_level(TOUCH_PIN);
    static int last_touch_state = 0;
    int current_touch_state = gpio_get_level(TOUCH_PIN);

    while (1) {
        current_touch_state = gpio_get_level(TOUCH_PIN);

        // Toggle only on rising edge
        if (current_touch_state == 1 && last_touch_state == 0) {
            rgb_toggle_state = !rgb_toggle_state;
        }
        last_touch_state = current_touch_state;

        if (dht11_read(DHT_GPIO, &humidity, &temperature)) {
            adc_oneshot_read(adc_handle, POT_PIN, &pot_value);
            adc_oneshot_read(adc_handle, LDR_PIN, &ldr_value);
            ESP_LOGI(TAG, "Temp: %dÃ‚Â°C, Humidity: %d%%, Pot: %d, LDR: %d", temperature, humidity, pot_value, ldr_value);
            send_to_thingspeak(temperature, humidity, pot_value, ldr_value);
            control_fan_by_temp(temperature);
            control_ws2812_by_pot(pot_value, ldr_value, rgb_toggle_state);
        } else {
            ESP_LOGW(TAG, "Failed to read from DHT11");
        }
        vTaskDelay(500 / portTICK_PERIOD_MS); // Delay for 500ms
    }
}

/*------------------------------------------------------------------------------
                            FUNCTION DEFINITION
------------------------------------------------------------------------------*/

/**
 * @brief Reads data from the DHT11 sensor.
 */
bool dht11_read(gpio_num_t pin, int *humidity, int *temperature) {
    int last_state = 1;
    int counter = 0, j = 0;

    memset(dht11_data, 0, sizeof(dht11_data));

    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 0);
    vTaskDelay(pdMS_TO_TICKS(20));  // 20ms delay

    gpio_set_level(pin, 1);
    esp_rom_delay_us(30);
    gpio_set_direction(pin, GPIO_MODE_INPUT);

    for (int i = 0; i < MAX_TIMINGS; i++) {
        counter = 0;
        while (gpio_get_level(pin) == last_state) {
            counter++;
            esp_rom_delay_us(1);
            if (counter == 255) break;
        }

        last_state = gpio_get_level(pin);
        if (counter == 255) break;

        if ((i >= 4) && (i % 2 == 0)) {
            dht11_data[j / 8] <<= 1;
            if (counter > 40) dht11_data[j / 8] |= 1;
            j++;
        }
    }

    if ((j >= 40) && (dht11_data[4] == ((dht11_data[0] + dht11_data[1] + dht11_data[2] + dht11_data[3]) & 0xFF))) {
        *humidity = dht11_data[0];
        *temperature = dht11_data[2];
        return true;
    }

    return false;
}

/**
 * @brief WiFi connection function.
 */
void wifi_init(void) {
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&cfg);

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASSWORD,
        },
    };

    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
    esp_wifi_start();
    esp_wifi_connect();
}

/**
 * @brief Sends sensor data to ThingSpeak.
 */
void send_to_thingspeak(int temperature, int humidity, int pot_value, int ldr_value) {
    char url[256];
    snprintf(url, sizeof(url),
             "http://api.thingspeak.com/update?api_key=%s&field1=%d&field2=%d&field3=%d&field4=%d",
             API_KEY, temperature, humidity, pot_value, ldr_value);

    esp_http_client_config_t config = {
        .url = url,
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_http_client_perform(client);
    esp_http_client_cleanup(client);
}

/**
 * @brief Initializes the ADC for reading sensor values.
 */
void adc_init(void) {
    adc_oneshot_unit_init_cfg_t init_cfg = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE
    };
    adc_oneshot_new_unit(&init_cfg, &adc_handle);

    adc_oneshot_chan_cfg_t chan_cfg = {
        .bitwidth = ADC_BITWIDTH_12,
        .atten = ADC_ATTEN_DB_12
    };
    adc_oneshot_config_channel(adc_handle, LDR_PIN, &chan_cfg);
    adc_oneshot_config_channel(adc_handle, POT_PIN, &chan_cfg);
}

/**
 * @brief Initializes the WS2812 RGB LED strip.
 */
void ws2812_init(void) {
    led_strip_config_t strip_config = {
        .strip_gpio_num = WS2812_PIN,
        .max_leds = WS2812_NUM_LEDS,
        .led_pixel_format = LED_PIXEL_FORMAT_GRB,
        .led_model = LED_MODEL_WS2812,
        .flags.invert_out = false
    };

    led_strip_rmt_config_t rmt_config = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 10 * 1000 * 1000,
        .mem_block_symbols = 64,
        .flags.with_dma = false
    };

    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip));
    led_strip_clear(led_strip);
}

/**
 * @brief Linear interpolation function for color blending.
 */
uint8_t lerp(uint8_t start, uint8_t end, float t) {
    return (uint8_t)((1 - t) * start + t * end);
}

/**
 * @brief Controls the WS2812 RGB LED strip based on potentiometer and LDR values.
 */
void control_ws2812_by_pot(int pot_value, int ldr_value, int touch_state) {
    if (ldr_value >= 2000) {
        uint8_t scaled_pot = pot_value / 16;
        float t = (float)scaled_pot / 255.0f;

        uint8_t white_r = 255, white_g = 255, white_b = 255;
        uint8_t warm_r = 255, warm_g = 147, warm_b = 41;

        uint8_t r = lerp(white_r, warm_r, t);
        uint8_t g = lerp(white_g, warm_g, t);
        uint8_t b = lerp(white_b, warm_b, t);

        for (int i = 0; i < WS2812_NUM_LEDS; i++) {
            led_strip_set_pixel(led_strip, i, r, g, b);
        }
        led_strip_refresh(led_strip);
    } else if (touch_state == 1) {
        uint8_t scaled_pot = pot_value / 16;
        float t = (float)scaled_pot / 255.0f;

        uint8_t white_r = 255, white_g = 255, white_b = 255;
        uint8_t warm_r = 255, warm_g = 147, warm_b = 41;

        uint8_t r = lerp(white_r, warm_r, t);
        uint8_t g = lerp(white_g, warm_g, t);
        uint8_t b = lerp(white_b, warm_b, t);

        for (int i = 0; i < WS2812_NUM_LEDS; i++) {
            led_strip_set_pixel(led_strip, i, r, g, b);
        }
        led_strip_refresh(led_strip);
    } else if (touch_state == 0) {
        led_strip_clear(led_strip);
        led_strip_refresh(led_strip);
    } else {
        led_strip_clear(led_strip);
        led_strip_refresh(led_strip);
    }
}

/**
 * @brief Initializes the relay GPIO for fan control.
 */
void relay_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << RELAY_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);
    gpio_set_level(RELAY_PIN, 0); // Fan OFF by default
}

/**
 * @brief Controls the fan by turning relay ON/OFF based on temperature.
 */
void control_fan_by_temp(int temp) {
    if (temp >= 25) {
        gpio_set_level(RELAY_PIN, 1); // Turn ON fan (relay)
    } else {
        gpio_set_level(RELAY_PIN, 0); // Turn OFF fan (relay)
    }
}

/**
 * @brief Initializes the touch switch GPIO.
 */
void touch_switch_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << TOUCH_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    gpio_config(&io_conf);
}
