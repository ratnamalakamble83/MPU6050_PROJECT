
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_http_server.h"

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

#include "web_server.h"

static const char *TAG = "web_server";

static SensorJob job = {0};

static portMUX_TYPE job_mux = portMUX_INITIALIZER_UNLOCKED;

static httpd_handle_t server = NULL;


/* Copy shared sensor information safely */
bool WebServer_GetJob(SensorJob *copy)
{
    if (copy == NULL)
    {
        return false;
    }

    portENTER_CRITICAL(&job_mux);
    *copy = job;
    portEXIT_CRITICAL(&job_mux);

    return true;
}


/* Start a new collection */
static bool StartCollection(CollectionMode mode, int count)
{
    bool started = false;

    portENTER_CRITICAL(&job_mux);

    if (!job.active)
    {
        job.requested = count;
        job.completed = 0;

        job.active = true;
        job.error = false;
        job.mode = mode;

        job.sample_count = 0;
        job.sample_next = 0;

        started = true;
    }

    portEXIT_CRITICAL(&job_mux);

    return started;
}


/* Called by main.c after every successful sensor reading */
void WebServer_RecordReading(
    float ax, float ay, float az,
    float gx, float gy, float gz)
{
    portENTER_CRITICAL(&job_mux);

    /* Always update the latest live readings */
    job.ax = ax;
    job.ay = ay;
    job.az = az;

    job.gx = gx;
    job.gy = gy;
    job.gz = gz;

    /* Store a sample only when collection is active */
    if (job.active)
    {
        int index = job.sample_next;

        job.samples[index].ax = ax;
        job.samples[index].ay = ay;
        job.samples[index].az = az;

        job.samples[index].gx = gx;
        job.samples[index].gy = gy;
        job.samples[index].gz = gz;

        /* Move to the next history position */
        job.sample_next =
            (job.sample_next + 1) % WEB_SERVER_HISTORY_SIZE;

        /* Maximum history size is 20 */
        if (job.sample_count < WEB_SERVER_HISTORY_SIZE)
        {
            job.sample_count++;
        }

        job.completed++;

        /* Fixed collection stops automatically */
        if (job.mode == COLLECTION_FIXED &&
            job.completed >= job.requested)
        {
            job.active = false;
        }
    }

    portEXIT_CRITICAL(&job_mux);
}


/* Report a sensor-reading error */
void WebServer_SetError(void)
{
    portENTER_CRITICAL(&job_mux);

    job.error = true;
    job.active = false;

    portEXIT_CRITICAL(&job_mux);
}


/* Fixed-count collection: POST /trigger */
static esp_err_t trigger_handler(httpd_req_t *req)
{
    char body[64] = {0};
    int count = 0;

    if (req->content_len <= 0 ||
        req->content_len >= sizeof(body))
    {
        httpd_resp_send_err(
            req, HTTPD_400_BAD_REQUEST, "Invalid request"
        );
        return ESP_OK;
    }

    int received = 0;

    while (received < req->content_len)
    {
        int ret = httpd_req_recv(
            req,
            body + received,
            req->content_len - received
        );

        if (ret <= 0)
        {
            httpd_resp_send_err(
                req, HTTPD_400_BAD_REQUEST, "Request read failed"
            );
            return ESP_OK;
        }

        received += ret;
    }

    body[received] = '\0';

    if (sscanf(body, "count=%d", &count) != 1 ||
        count < 1 ||
        count > WEB_SERVER_HISTORY_SIZE)
    {
        httpd_resp_send_err(
            req, HTTPD_400_BAD_REQUEST, "Count must be 1 to 20"
        );
        return ESP_OK;
    }

    if (!StartCollection(COLLECTION_FIXED, count))
    {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_sendstr(req, "Collection already running");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Fixed collection started: %d samples", count);

    httpd_resp_sendstr(req, "Fixed collection started");

    return ESP_OK;
}


/* Continuous collection: POST /continuous/start */
static esp_err_t continuous_start_handler(httpd_req_t *req)
{
    if (!StartCollection(COLLECTION_CONTINUOUS, 0))
    {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_sendstr(req, "Collection already running");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Continuous collection started");

    httpd_resp_sendstr(req, "Continuous collection started");

    return ESP_OK;
}


/* Stop continuous collection: POST /continuous/stop */
static esp_err_t continuous_stop_handler(httpd_req_t *req)
{
    bool stopped = false;

    portENTER_CRITICAL(&job_mux);

    if (job.active &&
        job.mode == COLLECTION_CONTINUOUS)
    {
        job.active = false;
        stopped = true;
    }

    portEXIT_CRITICAL(&job_mux);

    if (stopped)
    {
        ESP_LOGI(TAG, "Continuous collection stopped");
        httpd_resp_sendstr(req, "Collection stopped");
    }
    else
    {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_sendstr(req, "No continuous collection running");
    }

    return ESP_OK;
}


/* Send live readings and sample history as JSON */
static esp_err_t status_handler(httpd_req_t *req)
{
    SensorJob copy;

    if (!WebServer_GetJob(&copy))
    {
        httpd_resp_send_err(
            req, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not read status"
        );
        return ESP_OK;
    }

    const char *mode = "idle";

    if (copy.mode == COLLECTION_FIXED)
    {
        mode = "fixed";
    }
    else if (copy.mode == COLLECTION_CONTINUOUS)
    {
        mode = "continuous";
    }

    char json[4096];

    int used = snprintf(
        json,
        sizeof(json),
        "{"
        "\"requested\":%d,"
        "\"completed\":%d,"
        "\"active\":%s,"
        "\"error\":%s,"
        "\"mode\":\"%s\","
        "\"sample_count\":%d,"
        "\"ax\":%.3f,\"ay\":%.3f,\"az\":%.3f,"
        "\"gx\":%.3f,\"gy\":%.3f,\"gz\":%.3f,"
        "\"samples\":[",
        copy.requested,
        copy.completed,
        copy.active ? "true" : "false",
        copy.error ? "true" : "false",
        mode,
        copy.sample_count,
        copy.ax, copy.ay, copy.az,
        copy.gx, copy.gy, copy.gz
    );

    if (used < 0 || used >= sizeof(json))
    {
        httpd_resp_send_err(
            req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON error"
        );
        return ESP_OK;
    }

    /* Send samples in chronological order */
    int first;

    if (copy.sample_count < WEB_SERVER_HISTORY_SIZE)
    {
        first = 0;
    }
    else
    {
        first = copy.sample_next;
    }

    for (int i = 0; i < copy.sample_count; i++)
    {
        int index = (first + i) % WEB_SERVER_HISTORY_SIZE;

        SensorReading *s = &copy.samples[index];

        int written = snprintf(
            json + used,
            sizeof(json) - used,
            "%s{"
            "\"ax\":%.3f,\"ay\":%.3f,\"az\":%.3f,"
            "\"gx\":%.3f,\"gy\":%.3f,\"gz\":%.3f"
            "}",
            i == 0 ? "" : ",",
            s->ax, s->ay, s->az,
            s->gx, s->gy, s->gz
        );

        if (written < 0 || written >= sizeof(json) - used)
        {
            httpd_resp_send_err(
                req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON too large"
            );
            return ESP_OK;
        }

        used += written;
    }

    int written = snprintf(
        json + used,
        sizeof(json) - used,
        "]}"
    );

    if (written < 0 || written >= sizeof(json) - used)
    {
        httpd_resp_send_err(
            req, HTTPD_500_INTERNAL_SERVER_ERROR, "JSON too large"
        );
        return ESP_OK;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);

    return ESP_OK;
}


/* Main webpage */
static esp_err_t root_handler(httpd_req_t *req)
{
    const char *html =
        "<!DOCTYPE html>"
        "<html><head>"
        "<meta name='viewport' content='width=device-width, initial-scale=1'>"
        "<title>MPU6050 Monitor</title>"

        "<style>"
        "body{margin:0;font-family:Arial;background:#f1f6fc;color:#24334a;}"
        ".header{background:#1769aa;color:white;padding:22px;text-align:center;}"
        ".container{max-width:950px;margin:22px auto;padding:12px;}"
        ".card{background:white;padding:18px;margin-bottom:16px;"
        "border-radius:12px;box-shadow:0 3px 12px #0001;}"
        ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(130px,1fr));gap:12px;}"
        ".value{font-size:23px;color:#1475bd;font-weight:bold;margin-top:8px;}"
        ".small{color:#718096;font-size:13px;}"
        "button,select{padding:11px 16px;border:0;border-radius:7px;"
        "font-size:15px;margin:5px;}"
        "button{background:#1976c9;color:white;cursor:pointer;}"
        "button.stop{background:#d9534f;}"
        "button:disabled{opacity:.45;cursor:not-allowed;}"
        "select{background:#eef5fc;border:1px solid #cbd9e8;}"
        ".bar{height:12px;background:#e4edf6;border-radius:10px;overflow:hidden;}"
        ".fill{height:100%;width:0;background:#1684d4;transition:width .3s;}"
        ".status{font-weight:bold;color:#1475bd;}"
        ".tablewrap{overflow-x:auto;}"
        "table{width:100%;border-collapse:collapse;white-space:nowrap;font-size:13px;}"
        "th,td{padding:9px;border-bottom:1px solid #e5edf5;text-align:center;}"
        "th{background:#edf5fc;color:#28577d;}"
        "@media(max-width:600px){.header{padding:15px}.container{padding:8px}}"
        "</style></head><body>"

        "<div class='header'>"
        "<h2>MPU6050 Sensor Monitoring</h2>"
        "<div>ESP32 Accelerometer & Gyroscope Dashboard</div>"
        "</div>"

        "<div class='container'>"

        "<div class='card'>"
        "<h3>Live Sensor Readings</h3>"
        "<div class='grid'>"
        "<div>Accel X<div class='value' id='ax'>0.000</div><div class='small'>g</div></div>"
        "<div>Accel Y<div class='value' id='ay'>0.000</div><div class='small'>g</div></div>"
        "<div>Accel Z<div class='value' id='az'>0.000</div><div class='small'>g</div></div>"
        "<div>Gyro X<div class='value' id='gx'>0.000</div><div class='small'>deg/s</div></div>"
        "<div>Gyro Y<div class='value' id='gy'>0.000</div><div class='small'>deg/s</div></div>"
        "<div>Gyro Z<div class='value' id='gz'>0.000</div><div class='small'>deg/s</div></div>"
        "</div></div>"

        "<div class='card'>"
        "<h3>Fixed-Count Collection</h3>"
        "<p>Select how many readings you want to collect.</p>"
        "<select id='count'>"
        "<option value='1'>1 sample</option>"
        "<option value='2'>2 samples</option>"
        "<option value='5'>5 samples</option>"
        "<option value='10'>10 samples</option>"
        "<option value='20'>20 samples</option>"
        "</select>"
        "<button id='triggerBtn' onclick='triggerFixed()'>Start Fixed Collection</button>"
        "<p>Progress: <span id='progressText'>0 / 0</span></p>"
        "<div class='bar'><div class='fill' id='progress'></div></div>"
        "</div>"

        "<div class='card'>"
        "<h3>Continuous Collection</h3>"
        "<p>Collect readings continuously until you press Stop.</p>"
        "<button id='startBtn' onclick='startContinuous()'>Start Continuous</button>"
        "<button class='stop' id='stopBtn' onclick='stopContinuous()' disabled>Stop</button>"
        "</div>"

        "<div class='card'>"
        "<h3>Collection Status</h3>"
        "<p class='status' id='status'>Waiting for readings...</p>"
        "<p>Mode: <span id='mode'>Idle</span></p>"
        "<p>Total collected: <span id='completed'>0</span></p>"
        "<p>History stored: <span id='stored'>0</span> / 20</p>"
        "</div>"

        "<div class='card'>"
        "<h3>Collected Sample History</h3>"
        "<div class='tablewrap'>"
        "<table><thead><tr>"
        "<th>#</th><th>Accel X</th><th>Accel Y</th><th>Accel Z</th>"
        "<th>Gyro X</th><th>Gyro Y</th><th>Gyro Z</th>"
        "</tr></thead><tbody id='history'></tbody></table>"
        "</div></div>"

        "</div>"

        "<script>"
        "async function triggerFixed(){"
        "let n=document.getElementById('count').value;"
        "try{let r=await fetch('/trigger',{method:'POST',"
        "headers:{'Content-Type':'application/x-www-form-urlencoded'},"
        "body:'count='+n});"
        "let t=await r.text();"
        "if(!r.ok)alert(t);"
        "}catch(e){alert('Connection error');}"
        "}"

        "async function startContinuous(){"
        "try{let r=await fetch('/continuous/start',{method:'POST'});"
        "let t=await r.text();if(!r.ok)alert(t);"
        "}catch(e){alert('Connection error');}"
        "}"

        "async function stopContinuous(){"
        "try{let r=await fetch('/continuous/stop',{method:'POST'});"
        "let t=await r.text();if(!r.ok)alert(t);"
        "}catch(e){alert('Connection error');}"
        "}"

        "async function update(){"
        "try{"
        "let r=await fetch('/status');"
        "let d=await r.json();"

        "['ax','ay','az','gx','gy','gz'].forEach(k=>{"
        "document.getElementById(k).textContent=d[k].toFixed(3);"
        "});"

        "document.getElementById('completed').textContent=d.completed;"
        "document.getElementById('stored').textContent=d.sample_count;"
        "document.getElementById('mode').textContent=d.mode;"

        "let status='Waiting';"
        "if(d.error)status='Sensor Error';"
        "else if(d.active)status='Collecting...';"
        "else if(d.mode==='fixed' && d.completed>=d.requested && d.requested>0)"
        "status='Fixed Collection Completed';"
        "else if(d.mode==='continuous')status='Continuous Collection Stopped';"

        "document.getElementById('status').textContent=status;"

        "let percent=d.requested>0?"
        "Math.min(100,(d.completed/d.requested)*100):0;"
        "document.getElementById('progress').style.width=percent+'%';"
        "document.getElementById('progressText').textContent="
        "d.mode==='fixed'?d.completed+' / '+d.requested:'Continuous mode';"

        "document.getElementById('triggerBtn').disabled=d.active;"
        "document.getElementById('startBtn').disabled=d.active;"
        "document.getElementById('stopBtn').disabled="
        "!(d.active && d.mode==='continuous');"

        "let rows='';"
        "d.samples.forEach((s,i)=>{"
        "rows+='<tr><td>'+(i+1)+'</td>'"
        "+'<td>'+s.ax.toFixed(3)+'</td>'"
        "+'<td>'+s.ay.toFixed(3)+'</td>'"
        "+'<td>'+s.az.toFixed(3)+'</td>'"
        "+'<td>'+s.gx.toFixed(3)+'</td>'"
        "+'<td>'+s.gy.toFixed(3)+'</td>'"
        "+'<td>'+s.gz.toFixed(3)+'</td></tr>';"
        "});"
        "document.getElementById('history').innerHTML=rows;"
        "}catch(e){"
        "document.getElementById('status').textContent='Waiting for ESP32...';"
        "}"
        "}"

        "setInterval(update,1000);"
        "update();"
        "</script></body></html>";

    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr(req, html);

    return ESP_OK;
}


/* Start HTTP server and register webpage/API addresses */
void WebServer_Start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    config.server_port = 80;

    esp_err_t ret = httpd_start(&server, &config);

    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "HTTP server start failed: %s",
                 esp_err_to_name(ret));
        return;
    }

    httpd_uri_t root_uri = {
        .uri = "/",
        .method = HTTP_GET,
        .handler = root_handler
    };

    httpd_uri_t status_uri = {
        .uri = "/status",
        .method = HTTP_GET,
        .handler = status_handler
    };

    httpd_uri_t trigger_uri = {
        .uri = "/trigger",
        .method = HTTP_POST,
        .handler = trigger_handler
    };

    httpd_uri_t start_uri = {
        .uri = "/continuous/start",
        .method = HTTP_POST,
        .handler = continuous_start_handler
    };

    httpd_uri_t stop_uri = {
        .uri = "/continuous/stop",
        .method = HTTP_POST,
        .handler = continuous_stop_handler
    };

    httpd_register_uri_handler(server, &root_uri);
    httpd_register_uri_handler(server, &status_uri);
    httpd_register_uri_handler(server, &trigger_uri);
    httpd_register_uri_handler(server, &start_uri);
    httpd_register_uri_handler(server, &stop_uri);

    ESP_LOGI(TAG, "Web server started on port 80");
}
