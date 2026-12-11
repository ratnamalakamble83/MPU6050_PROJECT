#ifndef MPU6050_H
#define MPU6050_H

#include "esp_err.h"

esp_err_t MPU6050_Init(void);

esp_err_t MPU6050_Read(float *ax, float *ay, float *az,
                       float *gx, float *gy, float *gz);

#endif