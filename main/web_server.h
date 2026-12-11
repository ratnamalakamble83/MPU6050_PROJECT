#ifndef WEB_SERVER_H
#define WEB_SERVER_H

#include <stdbool.h>

#define WEB_SERVER_HISTORY_SIZE 20

typedef enum
{
    COLLECTION_IDLE = 0,
    COLLECTION_FIXED,
    COLLECTION_CONTINUOUS
} CollectionMode;

typedef struct
{
    float ax;
    float ay;
    float az;
    float gx;
    float gy;
    float gz;
} SensorReading;

typedef struct
{
    int requested;
    int completed;

    bool active;
    bool error;

    CollectionMode mode;

    float ax;
    float ay;
    float az;
    float gx;
    float gy;
    float gz;

    int sample_count;
    int sample_next;

    SensorReading samples[WEB_SERVER_HISTORY_SIZE];

} SensorJob;

void WebServer_Start(void);

bool WebServer_GetJob(SensorJob *copy);

void WebServer_RecordReading(
    float ax, float ay, float az,
    float gx, float gy, float gz
);

void WebServer_SetError(void);

#endif