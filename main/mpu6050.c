#include <stdint.h>

#include "driver/i2c_master.h"
#include "mpu6050.h"

#define MPU_ADDR       0x68
#define REG_PWR_MGMT   0x6B
#define REG_WHO_AM_I   0x75
#define REG_DATA_START 0x3B

#define SDA_PIN 21
#define SCL_PIN 22

static i2c_master_dev_handle_t mpu_handle;

esp_err_t MPU6050_Init(void)
{
    i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = SDA_PIN,
        .scl_io_num = SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };

    i2c_master_bus_handle_t bus_handle;
    esp_err_t ret = i2c_new_master_bus(&bus_config, &bus_handle);
    if (ret != ESP_OK)
    {
        return ret;
    }

    i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = MPU_ADDR,
        .scl_speed_hz = 100000
    };

    ret = i2c_master_bus_add_device(bus_handle, &dev_config, &mpu_handle);
    if (ret != ESP_OK)
    {
        return ret;
    }

    uint8_t reg = REG_WHO_AM_I;
    uint8_t id = 0;
    ret = i2c_master_transmit_receive(mpu_handle, &reg, 1, &id, 1, 100);
    if (ret != ESP_OK)
    {
        return ret;
    }

    if (id != 0x68)
    {
        return ESP_FAIL;
    }

    uint8_t wake[] = { REG_PWR_MGMT, 0x00 };
    return i2c_master_transmit(mpu_handle, wake, sizeof(wake), 100);
}

esp_err_t MPU6050_Read(
    float *ax,
    float *ay,
    float *az,
    float *gx,
    float *gy,
    float *gz
)
{
    if (!ax || !ay || !az || !gx || !gy || !gz)
    {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t reg = REG_DATA_START;
    uint8_t data[14];

    esp_err_t ret = i2c_master_transmit_receive(
        mpu_handle,
        &reg, 1,
        data, sizeof(data),
        100
    );
    if (ret != ESP_OK)
    {
        return ret;
    }

    int16_t raw_ax = (int16_t)(((uint16_t)data[0] << 8) | data[1]);
    int16_t raw_ay = (int16_t)(((uint16_t)data[2] << 8) | data[3]);
    int16_t raw_az = (int16_t)(((uint16_t)data[4] << 8) | data[5]);

    int16_t raw_gx = (int16_t)(((uint16_t)data[8] << 8) | data[9]);
    int16_t raw_gy = (int16_t)(((uint16_t)data[10] << 8) | data[11]);
    int16_t raw_gz = (int16_t)(((uint16_t)data[12] << 8) | data[13]);

    *ax = raw_ax / 16384.0f;
    *ay = raw_ay / 16384.0f;
    *az = raw_az / 16384.0f;

    *gx = raw_gx / 131.0f;
    *gy = raw_gy / 131.0f;
    *gz = raw_gz / 131.0f;

    return ESP_OK;
}