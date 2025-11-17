#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "driver/gpio.h"

// --- CONFIGURACIÓN ---
#define WIFI_SSID    "ESP32_Server"
#define WIFI_PASS    "12345678"
#define MAX_CLIENTS  4
#define BLINK_GPIO   2

// TAG para logging
static const char *TAG = "web_ap_led";

// Estado del LED y modo de parpadeo
static int led_state = 0;           // 0 = apagado, 1 = encendido
static bool blink_enabled = true;   // true = parpadea automáticamente

// ---------- Funciones auxiliares ----------
static void led_init(void)
{
    gpio_reset_pin(BLINK_GPIO);
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(BLINK_GPIO, 0);
    led_state = 0;
}

static void led_set(int on)
{
    gpio_set_level(BLINK_GPIO, on ? 1 : 0);
    led_state = on ? 1 : 0;
}

static int led_get(void)
{
    return led_state;
}

// ---------- Tarea de parpadeo ----------
void led_blink_task(void *arg)
{
    while (1) {
        if (blink_enabled) {
            led_set(1);
            ESP_LOGI(TAG, "LED ON (blink)");
            vTaskDelay(pdMS_TO_TICKS(1000));
            led_set(0);
            ESP_LOGI(TAG, "LED OFF (blink)");
            vTaskDelay(pdMS_TO_TICKS(1000));
        } else {
            vTaskDelay(pdMS_TO_TICKS(100)); // Sleep corto si no se parpadea
        }
    }
}

// ---------- HTML principal ----------
static const char index_html[] =
"<!DOCTYPE html>"
"<html><head><meta charset='utf-8'/>"
"<meta name='viewport' content='width=device-width, initial-scale=1'/>"
"<title>ESP32 Web LED</title></head><body>"
"<h1>ESP32 - Control LED (AP mode)</h1>"
"<p>Conectado al AP: <strong>" WIFI_SSID "</strong></p>"
"<button onclick=\"fetch('/led/on').then(()=>updateStatus())\">ON</button>"
"<button onclick=\"fetch('/led/off').then(()=>updateStatus())\">OFF</button>"
"<p>Estado: <span id='status'>?</span></p>"
"<script>"
"function updateStatus() {"
"fetch('/led/status').then(r=>r.text()).then(t=>{"
"document.getElementById('status').innerText = t; });"
"} window.onload = updateStatus;"
"</script></body></html>";

// ---------- Handlers HTTP ----------
static esp_err_t index_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, index_html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t led_on_handler(httpd_req_t *req)
{
    blink_enabled = false;   // Detener parpadeo
    led_set(1);              // Encender LED
    ESP_LOGI(TAG, "LED ON (desde web)");
    httpd_resp_send(req, "LED encendido manual", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t led_off_handler(httpd_req_t *req)
{
    blink_enabled = false;   // Detener parpadeo
    led_set(0);              // Apagar LED
    ESP_LOGI(TAG, "LED OFF (desde web)");
    httpd_resp_send(req, "LED apagado manual", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t led_status_handler(httpd_req_t *req)
{
    const char *msg = led_get() ? "ON" : "OFF";
    httpd_resp_send(req, msg, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

// ---------- Servidor web ----------
static httpd_handle_t start_webserver(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    httpd_handle_t server = NULL;

    ESP_LOGI(TAG, "Iniciando servidor web...");
    if (httpd_start(&server, &config) == ESP_OK) {
        httpd_uri_t uri_index = { .uri = "/", .method = HTTP_GET, .handler = index_get_handler };
        httpd_uri_t uri_on =    { .uri = "/led/on", .method = HTTP_GET, .handler = led_on_handler };
        httpd_uri_t uri_off =   { .uri = "/led/off", .method = HTTP_GET, .handler = led_off_handler };
        httpd_uri_t uri_status ={ .uri = "/led/status", .method = HTTP_GET, .handler = led_status_handler };

        httpd_register_uri_handler(server, &uri_index);
        httpd_register_uri_handler(server, &uri_on);
        httpd_register_uri_handler(server, &uri_off);
        httpd_register_uri_handler(server, &uri_status);

        ESP_LOGI(TAG, "Rutas registradas");
    } else {
        ESP_LOGE(TAG, "Error al iniciar servidor");
    }

    return server;
}

// ---------- Wi-Fi modo AP ----------
static void wifi_init_softap(void)
{
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    wifi_config_t wifi_config = {
        .ap = {
            .ssid = WIFI_SSID,
            .ssid_len = strlen(WIFI_SSID),
            .channel = 1,
            .password = WIFI_PASS,
            .max_connection = MAX_CLIENTS,
            .authmode = WIFI_AUTH_WPA_WPA2_PSK
        },
    };

    if (strlen(WIFI_PASS) == 0) {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "AP iniciado. SSID: %s, PASS: %s", WIFI_SSID, WIFI_PASS);
    ESP_LOGI(TAG, "IP por defecto: 192.168.4.1");
}

// ---------- app_main ----------
void app_main(void)
{
    // Inicializar NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // Inicializaciones de red
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Inicializar LED
    led_init();

    // Crear tarea de parpadeo
    xTaskCreate(led_blink_task, "led_blink_task", 2048, NULL, 5, NULL);

    // Iniciar Wi-Fi y servidor web
    wifi_init_softap();
    start_webserver();

    // Bucle opcional
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}