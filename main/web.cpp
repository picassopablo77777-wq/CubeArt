#include "web.h"

#include <stdio.h>
#include <string.h>
#include "config.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "leds.h"
#include "tunables.h"

static const char *TAG = "web";

extern const char index_html_start[] asm("_binary_index_html_start");
extern const char index_html_end[] asm("_binary_index_html_end");

enum Cmd : uint8_t { CMD_TOGGLE, CMD_OFF, CMD_REBOOT };

static QueueHandle_t cmds;
static volatile bool wifi_on = false;
static bool wifi_inited = false;
static httpd_handle_t server = nullptr;
static volatile uint32_t last_activity_ms = 0;

static const char *const *mode_names = nullptr;
static int mode_count = 0;
static volatile int current_mode = 0;
static volatile int mode_request = -1;

// Переживає програмне перезавантаження: після оновлення прошивки Wi‑Fi вмикається сам,
// щоб сторінка могла показати нову версію
static constexpr uint32_t RESUME_MAGIC = 0xC0BEA11u;
static RTC_NOINIT_ATTR uint32_t wifi_resume;

static uint32_t now_ms() { return xTaskGetTickCount() * portTICK_PERIOD_MS; }
static void touch() { last_activity_ms = now_ms(); }

void web_set_modes(const char *const *names, int count) {
    mode_names = names;
    mode_count = count;
}
void web_set_current_mode(int mode) { current_mode = mode; }
int web_take_mode_request() {
    int r = mode_request;
    mode_request = -1;
    return r;
}
bool web_is_on() { return wifi_on; }

static void send_cmd(Cmd c) { xQueueSend(cmds, &c, 0); }
void web_toggle() { send_cmd(CMD_TOGGLE); }

// ======================================================================= HTTP

static esp_err_t send_json(httpd_req_t *req, const char *json) {
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t h_index(httpd_req_t *req) {
    touch();
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, index_html_end - index_html_start);
}

// Рядок JSON: екрануємо лапки і зворотні слеші (підписи — наші ж, але про всяк випадок)
static int json_str(char *out, size_t n, const char *s) {
    size_t i = 0;
    if (i < n) out[i++] = '"';
    for (; *s && i + 2 < n; s++) {
        if (*s == '"' || *s == '\\') out[i++] = '\\';
        out[i++] = *s;
    }
    if (i < n) out[i++] = '"';
    return (int)i;
}

static esp_err_t h_state(httpd_req_t *req) {
    touch();
    const size_t CAP = 8192;
    char *buf = (char *)malloc(CAP);
    if (!buf) return httpd_resp_send_500(req);
    size_t n = 0;
    auto put = [&](const char *fmt, auto... args) {
        if (n < CAP) n += snprintf(buf + n, CAP - n, fmt, args...);
    };
    auto put_str = [&](const char *s) {
        if (n < CAP) n += json_str(buf + n, CAP - n, s);
    };

    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    put("{\"version\":");
    put_str(app->version);
    put(",\"built\":\"%s %s\",\"partition\":", app->date, app->time);
    put_str(running ? running->label : "?");
    put(",\"mode\":%d,\"modes\":[", current_mode);
    for (int i = 0; i < mode_count; i++) {
        if (i) put(",");
        put_str(mode_names[i]);
    }
    put("],\"params\":[");
    int count;
    const TunableInfo *list = tunables_list(&count);
    for (int i = 0; i < count; i++) {
        const TunableInfo &t = list[i];
        if (i) put(",");
        put("{\"key\":\"%s\",\"group\":\"%s\",\"label\":", t.key, t.group);
        put_str(t.label);
        put(",\"unit\":");
        put_str(t.unit);
        put(",\"min\":%g,\"max\":%g,\"step\":%g,\"def\":%g,\"value\":%g}", t.min, t.max, t.step, t.def,
            *t.value);
    }
    put("]}");
    esp_err_t r = (n < CAP) ? send_json(req, buf) : httpd_resp_send_500(req);
    free(buf);
    return r;
}

static bool query(httpd_req_t *req, const char *key, char *out, size_t n) {
    char q[128];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) return false;
    return httpd_query_key_value(q, key, out, n) == ESP_OK;
}

// POST /api/set?k=rb_cycle_s&v=20
static esp_err_t h_set(httpd_req_t *req) {
    touch();
    char k[24], v[24];
    if (!query(req, "k", k, sizeof(k)) || !query(req, "v", v, sizeof(v))) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "k, v");
    }
    if (!tunables_set(k, strtof(v, nullptr))) return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "key");
    return send_json(req, "{\"ok\":true}");
}

// POST /api/mode?i=2
static esp_err_t h_mode(httpd_req_t *req) {
    touch();
    char v[8];
    if (!query(req, "i", v, sizeof(v))) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "i");
    int i = atoi(v);
    if (i < 0 || i >= mode_count) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "range");
    mode_request = i;
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_reset(httpd_req_t *req) {
    touch();
    tunables_reset();
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_wifi_off(httpd_req_t *req) {
    send_json(req, "{\"ok\":true}");
    send_cmd(CMD_OFF);
    return ESP_OK;
}

// POST /api/ota — тіло запиту = файл прошивки (kubeLed.bin)
static esp_err_t h_ota(httpd_req_t *req) {
    touch();
    const esp_partition_t *part = esp_ota_get_next_update_partition(nullptr);
    if (!part) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Немає OTA-розділу");
    if (req->content_len == 0 || req->content_len > part->size) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Невірний розмір файлу");
    }
    ESP_LOGI(TAG, "OTA: %d байт у %s", (int)req->content_len, part->label);

    esp_ota_handle_t ota;
    esp_err_t err;
    {
        FlashGuard guard;   // стирання розділу: стрічка на цей час завмирає, а не «сміттям»
        err = esp_ota_begin(part, req->content_len, &ota);
    }
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));

    static char buf[2048];
    size_t left = req->content_len;
    bool header_checked = false;
    int timeouts = 0;
    while (left > 0) {
        int r = httpd_req_recv(req, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
        if (r <= 0) {
            esp_ota_abort(ota);
            ESP_LOGW(TAG, "OTA: обрив з'єднання");
            return ESP_FAIL;
        }
        timeouts = 0;
        // Перший блок: це взагалі прошивка ESP? (магічний байт образу 0xE9)
        if (!header_checked) {
            header_checked = true;
            if ((uint8_t)buf[0] != 0xE9) {
                esp_ota_abort(ota);
                return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                                           "Це не файл прошивки (потрібен kubeLed.bin)");
            }
        }
        {
            FlashGuard guard;
            err = esp_ota_write(ota, buf, r);
        }
        if (err != ESP_OK) {
            esp_ota_abort(ota);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
        }
        left -= r;
        touch();
    }
    {
        FlashGuard guard;
        err = esp_ota_end(ota);   // тут перевіряється цілісність образу
    }
    if (err != ESP_OK) {
        const char *msg = err == ESP_ERR_OTA_VALIDATE_FAILED ? "Файл пошкоджений або не для ESP32-C3"
                                                              : esp_err_to_name(err);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, msg);
    }
    {
        FlashGuard guard;
        err = esp_ota_set_boot_partition(part);
    }
    if (err != ESP_OK) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));

    ESP_LOGI(TAG, "OTA готово, перезавантаження");
    send_json(req, "{\"ok\":true}");
    send_cmd(CMD_REBOOT);
    return ESP_OK;
}

// Будь-яка невідома адреса → на головну. Так телефон сам показує сторінку
// після підключення до мережі кубика (перевірка «чи є інтернет» отримує редирект).
static esp_err_t h_404(httpd_req_t *req, httpd_err_code_t) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, nullptr, 0);
}

static void server_start() {
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 6144;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "не вдалося запустити веб-сервер");
        server = nullptr;
        return;
    }
    const httpd_uri_t uris[] = {
        {"/", HTTP_GET, h_index, nullptr},
        {"/api/state", HTTP_GET, h_state, nullptr},
        {"/api/set", HTTP_POST, h_set, nullptr},
        {"/api/mode", HTTP_POST, h_mode, nullptr},
        {"/api/reset", HTTP_POST, h_reset, nullptr},
        {"/api/wifi_off", HTTP_POST, h_wifi_off, nullptr},
        {"/api/ota", HTTP_POST, h_ota, nullptr},
    };
    for (const auto &u : uris) httpd_register_uri_handler(server, &u);
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, h_404);
}

// ======================================================================== DNS
// Найпростіший «captive portal»: на будь-яке ім'я відповідаємо 192.168.4.1

static void task_dns(void *) {
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (sock < 0 || bind(sock, (sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "DNS: не вдалося відкрити порт 53");
        if (sock >= 0) close(sock);
        vTaskDelete(nullptr);
        return;
    }
    static uint8_t pkt[512];
    while (true) {
        sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int len = recvfrom(sock, pkt, sizeof(pkt) - 16, 0, (sockaddr *)&from, &from_len);
        if (len < 12) continue;
        if (pkt[2] & 0x80) continue;                    // це відповідь, не запит
        if (pkt[4] != 0 || pkt[5] != 1) continue;       // рівно одне питання
        // Кінець питання: ім'я (мітки) + тип + клас
        int p = 12;
        while (p < len && pkt[p]) p += pkt[p] + 1;
        p += 5;
        if (p > len) continue;
        uint16_t qtype = (pkt[p - 4] << 8) | pkt[p - 3];
        pkt[2] = 0x81;                                  // відповідь, рекурсія бажана
        pkt[3] = 0x80;                                  // рекурсія доступна, без помилок
        pkt[8] = pkt[9] = pkt[10] = pkt[11] = 0;        // без authority / additional
        int out = p;
        if (qtype == 1) {                               // A-запис
            pkt[6] = 0; pkt[7] = 1;
            const uint8_t ans[] = {0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1};
            memcpy(pkt + p, ans, sizeof(ans));
            out += sizeof(ans);
        } else {
            pkt[6] = pkt[7] = 0;                        // інші типи — порожня відповідь
        }
        sendto(sock, pkt, out, 0, (sockaddr *)&from, from_len);
    }
}

// ====================================================================== Wi‑Fi

static void wifi_init_once() {
    if (wifi_inited) return;
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    // Роздаємо телефонам DNS = сам кубик: тоді будь-яка адреса веде на сторінку
    // налаштувань, і телефон сам пропонує її відкрити
    esp_netif_dhcps_stop(ap);
    esp_netif_dns_info_t dns = {};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = ESP_IP4TOADDR(192, 168, 4, 1);
    esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns);
    uint8_t offer_dns = 0x02;   // OFFER_DNS
    esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns));
    esp_netif_dhcps_start(ap);
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    xTaskCreate(task_dns, "dns", 3072, nullptr, 3, nullptr);
    wifi_inited = true;
}

static void wifi_start() {
    if (wifi_on) return;
    FlashGuard guard;   // драйвер Wi‑Fi під час старту читає/пише калібровку у flash
    wifi_init_once();

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    wifi_config_t wc = {};
    int len = snprintf((char *)wc.ap.ssid, sizeof(wc.ap.ssid), "%s%02X%02X", WIFI_AP_SSID_PREFIX, mac[4], mac[5]);
    wc.ap.ssid_len = len;
    strncpy((char *)wc.ap.password, WIFI_AP_PASSWORD, sizeof(wc.ap.password));
    wc.ap.channel = 6;
    wc.ap.max_connection = 4;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    wc.ap.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_max_tx_power(WIFI_TX_POWER);
    server_start();
    wifi_on = true;
    touch();
    ESP_LOGI(TAG, "Wi‑Fi увімкнено: мережа «%s», пароль «%s», http://192.168.4.1", wc.ap.ssid,
             WIFI_AP_PASSWORD);
}

static void wifi_stop() {
    if (!wifi_on) return;
    if (server) {
        httpd_stop(server);
        server = nullptr;
    }
    esp_wifi_stop();
    wifi_on = false;
    ESP_LOGI(TAG, "Wi‑Fi вимкнено");
}

static int clients() {
    wifi_sta_list_t list;
    return esp_wifi_ap_get_sta_list(&list) == ESP_OK ? list.num : 0;
}

static void task_web(void *) {
    while (true) {
        Cmd c;
        if (xQueueReceive(cmds, &c, pdMS_TO_TICKS(1000)) == pdTRUE) {
            switch (c) {
            case CMD_TOGGLE: wifi_on ? wifi_stop() : wifi_start(); break;
            case CMD_OFF: vTaskDelay(pdMS_TO_TICKS(300)); wifi_stop(); break;
            case CMD_REBOOT:
                vTaskDelay(pdMS_TO_TICKS(500));      // дати відповіді дійти до браузера
                tunables_save_if_needed(now_ms() + 60000);
                wifi_resume = RESUME_MAGIC;
                esp_restart();
                break;
            }
        }
        tunables_save_if_needed(now_ms());
        // Автовимкнення: ніхто не підключений і давно не було запитів.
        // last_activity_ms оновлюють і задачі веб-сервера, тому він може бути
        // «новішим» за щойно взятий час: рахуємо різницю зі знаком.
        if (wifi_on) {
            if (clients() > 0) touch();
            int32_t idle = (int32_t)(now_ms() - last_activity_ms);
            if (idle > (int32_t)(tun.wifi_off_min * 60000.0f)) {
                ESP_LOGI(TAG, "ніхто не користується — вимикаю Wi‑Fi");
                wifi_stop();
            }
        }
    }
}

void web_init() {
    cmds = xQueueCreate(4, sizeof(Cmd));
    xTaskCreate(task_web, "web", 4096, nullptr, 4, nullptr);
    if (wifi_resume == RESUME_MAGIC && esp_reset_reason() == ESP_RST_SW) send_cmd(CMD_TOGGLE);
    wifi_resume = 0;
}
