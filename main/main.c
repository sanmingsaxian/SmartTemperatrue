/*
This is a smart thermograph for old-fashioned refrigerators or others
by ChenhaoZhang
2262881823@qq.com
2026.12.3
*/


#include <stdio.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "nvs_flash.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_http_client.h"
#include "ssd1306.h"
#include <string.h>


//config
//        |
//        |
//        |
//   \    |    /
//    \   |   /
//     \  |  /
//      \ | /
//       \|/


#define WIFI_SSID              "your SSID"   //输入你的Wi-Fi ssid
#define WIFI_PASSWORD          "your PASSWD" //和你的Wi-Fi密码
#define ALERT_SERVER_URL       "http://192.168.1.1"
#define ALERT_TEMP_THRESHOLD   (-13.0f)      //set your temperature
#define ALERT_CONSECUTIVE      3             //set error limit

#define SLEEP_INTERVAL_US (10ULL * 60 * 10000000ULL)  //10min
#define DISPLAY_ON_MS 5000                            //lightscreen 5s

#define WAKE_PIN        GPIO_NUM_9                    //wake boot gpio
#define I2C_PORT        I2C_NUM_0
#define I2C_SDA_GPIO    GPIO_NUM_3
#define I2C_SCL_GPIO    GPIO_NUM_4
#define OLED_I2C_ADDR   0x3c


//pt100 just use adc
//need voltage splitting resister
#define PT100_ADC_CHANNEL  ADC_CHANNEL_3     //gpio3
#define R_FIXED            1000.0f           //voltage splitting resister
#define V_REF_MV           3300.0f

static adc_oneshot_unit_handle_t adc_handle;



static const char *TAG = "FRIDGE_MON";

static ssd1306_handle_t display_handle = NULL;
static esp_timer_handle_t screen_off_timer = NULL;

static EventGroupHandle_t wifi_event_group = NULL;

#define WIFI_CONNECTED_BIT BIT0

static bool wifi_inited = false;

//lightSleep  save
static int high_temp_count = 0;


//lightSleep save && RTC_DATA_ATTR
RTC_DATA_ATTR static float
temp_history[24];
RTC_DATA_ATTR static uint8_t
history_index = 0;
RTC_DATA_ATTR static uint32_t
total_samples = 0;


//init sensor && get tm
static void sensor_init(void){
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id =  ADC_UNIT_1,
        .clk_src =  0,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };

    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &adc_handle));

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten =      ADC_ATTEN_DB_12,
        .bitwidth =   ADC_BITWIDTH_12,
    };

    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc_handle,
                PT100_ADC_CHANNEL, &chan_cfg));

}

//get pt100 tempetature
static float read_pt100_temperature(void){
    int raw = 0;
    for (int i = 0; i < 10; i++){
        int tmp = 0;
        adc_oneshot_read(adc_handle, PT100_ADC_CHANNEL, &tmp);
        raw += tmp;
        vTaskDelay(pdMS_TO_TICKS(2));
    }
    raw /= 10;

    float v_mv = (raw / 4095.0f) * V_REF_MV;
    if (v_mv >= V_REF_MV - 10.0f) return -999.0f;

    float r_pt = R_FIXED * v_mv / (V_REF_MV - v_mv);
    float t    = (r_pt - 100.0f) / 0.385f;
    ESP_LOGI(TAG, "ADC:%d  V:%.1fmV  R:%.2fou  T:%.2f", raw, v_mv, r_pt, t);
    return t;
}

//oled
static void oled_init(void){
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port =          I2C_NUM_0,
        .sda_io_num =        I2C_SDA_GPIO,
        .scl_io_num =        I2C_SCL_GPIO,
        .clk_source =        I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus_handle;

    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus_handle));

    ssd1306_config_t cfg = {
        .bus =    SSD1306_I2C,
        .width =  128,
        .height = 64,
        .iface.i2c = {
            .port =     I2C_NUM_0,
            .addr =     OLED_I2C_ADDR,
            .rst_gpio = -1,
        },
    };

    ESP_ERROR_CHECK(ssd1306_new_i2c(&cfg, &display_handle));

    ssd1306_clear(display_handle);
    ssd1306_display(display_handle);
}

//oled show tmp
static void oled_show_temperature(float temp){
    if (!display_handle) return;
    char buf[32];

    ssd1306_clear(display_handle);
    ssd1306_draw_text(display_handle, 0, 0, "Temperature ^_^", true);

    if (temp < -200.0f || temp > 600.0f){
        snprintf(buf, sizeof(buf), "error");
    } else {
        snprintf(buf, sizeof(buf), "%.1f C", temp);
    }

    ssd1306_draw_text(display_handle, 8, 28, buf, true);
    ssd1306_display(display_handle);
}

//clr screen
static void oled_clear_screen(void){
    if (!display_handle) return;
    ssd1306_clear(display_handle);
    ssd1306_display(display_handle);
}

//screen timer
static void screen_off_callback(void *arg){
    (void)arg;
    oled_clear_screen();
    ESP_LOGE(TAG, "oled off");
}

//wifi event
static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id,
        void *data){
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START){
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED){
        ESP_LOGW(TAG, "wifi disconnected");
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP){
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;

        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

//wifi init
static void wifi_init_once(void){
    if (wifi_inited) return;

    wifi_event_group = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());

    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                &wifi_event_handler, NULL));

    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                &wifi_event_handler, NULL));

    wifi_config_t wc = {0};
    strncpy((char *)wc.sta.ssid, WIFI_SSID, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, WIFI_PASSWORD, sizeof(wc.sta.password) - 1);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));

    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    wifi_inited = true;
}

//wifi connect and wait
static bool wifi_connect_and_wait(int timeout_ms){
    wifi_init_once();

    xEventGroupClearBits(wifi_event_group, WIFI_CONNECTED_BIT);

    esp_err_t err =esp_wifi_start();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_STARTED){
        ESP_LOGE(TAG, "wifi error:%s", esp_err_to_name(err));
        return false;
    }

    EventBits_t bits = xEventGroupWaitBits(wifi_event_group,
            WIFI_CONNECTED_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    return (bits & WIFI_CONNECTED_BIT) != 0;
}

//shutdown the wifi
static void wifi_shutdown(void){
    if (!wifi_inited) return;
    esp_err_t err = esp_wifi_stop();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_STARTED){
        ESP_LOGW(TAG, "wifi stop:%s", esp_err_to_name(err));
    }
}

//json
static esp_err_t send_alert_json(float temp) {
    char body[256];
    snprintf(body, sizeof(body),
             "{\"device\":\"esp32c3-fridge\","
             "\"event\":\"fridge_alert\","
             "\"temperature\":%.2f,"
             "\"threshold\":%.1f,"
             "\"consecutive\":%d,"
             "\"uptime_s\":%lu}",
             temp, ALERT_TEMP_THRESHOLD, ALERT_CONSECUTIVE,
             (unsigned long)(esp_timer_get_time() / 1000000ULL));

    ESP_LOGI(TAG, "POST %s\n%s", ALERT_SERVER_URL, body);

    esp_http_client_config_t cfg = {
        .url        = ALERT_SERVER_URL,
        .method     = HTTP_METHOD_POST,
        .timeout_ms = 5000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, strlen(body));

    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int code = esp_http_client_get_status_code(client);
        ESP_LOGI(TAG, "Alert sent, HTTP %d", code);
        if (code >= 400) err = ESP_FAIL;
    } else {
        ESP_LOGE(TAG, "Alert send fail: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    return err;
}

//get temperatrue check err
static void log_temperature_only(void) {
    float temp = read_pt100_temperature();
    if (temp < -200.0f || temp > 600.0f) {
        ESP_LOGW(TAG, "Invalid temperature: %.2f", temp);
        return;
    }

    temp_history[history_index] = temp;
    history_index = (history_index + 1) % 24;
    total_samples++;
    ESP_LOGI(TAG, "Timer wake: %.2f°C (total %lu)",
             temp, (unsigned long)total_samples);

    if (temp > ALERT_TEMP_THRESHOLD) {
        high_temp_count++;
        ESP_LOGW(TAG, "High temp %d/%d (%.2f°C)",
                 high_temp_count, ALERT_CONSECUTIVE, temp);
    } else {
        if (high_temp_count > 0) ESP_LOGI(TAG, "Normal, counter reset");
        high_temp_count = 0;
    }

    if (high_temp_count >= ALERT_CONSECUTIVE) {
        ESP_LOGW(TAG, "ALERT: %d consecutive high temps, connecting WiFi...",
                 high_temp_count);
        if (wifi_connect_and_wait(15000)) {
            if (send_alert_json(temp) == ESP_OK) {
                high_temp_count = 0;
                ESP_LOGI(TAG, "Alert delivered, counter reset");
            } else {
                ESP_LOGE(TAG, "Alert send failed, retry next cycle");
            }
        } else {
            ESP_LOGE(TAG, "WiFi connect timeout, retry next cycle");
        }
        wifi_shutdown();
    }
}

//wakeup cfg
static void setup_wakeup_sources(void) {
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << WAKE_PIN),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    gpio_wakeup_enable(WAKE_PIN, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_sleep_enable_timer_wakeup(SLEEP_INTERVAL_US);
}

//main
void app_main(void) {
    //NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    sensor_init();
    oled_init();

    esp_timer_create_args_t ta = {
        .callback = screen_off_callback,
        .name     = "scr_off",
    };
    ESP_ERROR_CHECK(esp_timer_create(&ta, &screen_off_timer));

    //wakeup while 唤醒处理循环
    while (1) {
        esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
        ESP_LOGI(TAG, "Wakeup cause: %d", cause);

        if (cause == ESP_SLEEP_WAKEUP_TIMER) {
            log_temperature_only();
        } else if (cause == ESP_SLEEP_WAKEUP_GPIO) {
            float temp = read_pt100_temperature();
            oled_show_temperature(temp);
            esp_timer_stop(screen_off_timer);
            esp_timer_start_once(screen_off_timer, DISPLAY_ON_MS * 1000ULL);

            //wait  等按键松开
            while (gpio_get_level(WAKE_PIN) == 0) {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
            //wait close screen timer 等熄屏定时器完成
            vTaskDelay(pdMS_TO_TICKS(DISPLAY_ON_MS + 200));
        } else {
            ESP_LOGI(TAG, "Cold boot, entering monitor loop");
        }

        // wifi off sleep 睡眠前确保射频关闭
        wifi_shutdown();

        //wake up cfg start Light-sleep  配置唤醒源并进入 Light-sleep
        setup_wakeup_sources();
        ESP_LOGI(TAG, "Entering light sleep (10 min or BOOT key)");
        esp_light_sleep_start();
        //wake up continue 唤醒后从此处继续执行 while 循环
    }
}
