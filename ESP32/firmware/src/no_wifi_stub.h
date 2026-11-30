/* Included only into esp_wifi/src/wifi_default_ap.c.
 *
 * With CONFIG_ESP_WIFI_ENABLED off, ESP-IDF 5.5.3 still compiles that file.
 * esp_wifi_ap_get_sta_list.h defines the fallback types only when the SoC
 * itself has no Wi-Fi (SOC_WIFI_SUPPORTED is n). On the ESP32 that macro is
 * y, so the header #errors. These are the same fallbacks it uses in that
 * branch. The .c file then returns ESP_ERR_NOT_SUPPORTED.
 */
#define ESP_WIFI_MAX_CONN_NUM 15
typedef struct wifi_sta_list_t wifi_sta_list_t;
