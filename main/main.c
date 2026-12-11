
#include <stdio.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_err.h"
#include "esp_log.h"

#include "wifi_ap.h"
#include "web_server.h"
#include "mpu6050.h"

static const char *TAG = "main";

void app_main(void)
{
    ESP_LOGI(TAG, "ESP32 Starting...");

    // Step 1: Initialize NVS
    esp_err_t ret = nvs_flash_init();

    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }

    ESP_ERROR_CHECK(ret);

    // Step 2: Start Wi-Fi Access Point
    WiFi_AP_Init();

    // Step 3: Initialize MPU6050
    ret = MPU6050_Init();

    bool mpu_ready = (ret == ESP_OK);

    if (mpu_ready)
    {
        ESP_LOGI(TAG, "MPU6050 Initialized Successfully!");
    }
    else
    {
        ESP_LOGE(TAG, "MPU6050 Initialization Failed: %s",
                 esp_err_to_name(ret));
    }

    // Step 4: Start Web Server
    WebServer_Start();

    ESP_LOGI(TAG, "System Ready! Connect to MPU6050_AP");

    // Step 5: Read sensor and update webpage
    while (1)
    {
        if (mpu_ready)
        {
            float ax, ay, az;
            float gx, gy, gz;

            ret = MPU6050_Read(&ax, &ay, &az, &gx, &gy, &gz);

            if (ret == ESP_OK)
            {
                // Print sensor values in terminal
                ESP_LOGI(TAG,
                         "ACC: X=%.2f Y=%.2f Z=%.2f | GYRO: X=%.2f Y=%.2f Z=%.2f",
                         ax, ay, az, gx, gy, gz);

                // IMPORTANT: Update webpage sensor values
                WebServer_RecordReading(ax, ay, az, gx, gy, gz);
            }
            else
            {
                ESP_LOGE(TAG, "MPU6050 Read Failed: %s",
                         esp_err_to_name(ret));

                WebServer_SetError();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
