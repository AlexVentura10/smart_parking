#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_camera.h"
#include "img_converters.h" 
#include "mqtt_client.h"
#include "app_camera.h"
#include "app_model.h"
#include "esp_psram.h"
#include "esp_heap_caps.h"

// Credenciais da rede Wi-Fi 
#define WIFI_SSID      "Mary"
#define WIFI_PASS      "mary0912"

#define MQTT_BROKER_URI "mqtt://broker.hivemq.com:1883"  // Configuração do broker MQTT público (HiveMQ)

static const char *TAG = "main";
static httpd_handle_t camera_httpd = NULL;
static esp_mqtt_client_handle_t client = NULL;

// Variável global para controlar se o MQTT já foi iniciado
static bool mqtt_initialized = false;

// Declaração antecipada do mqtt_app_start para o event_handler poder chamá-la
static void mqtt_app_start(void);

// Callback de eventos do Wi-Fi e IP (Versão Única e Consolidada)
static void event_handler(void* arg, esp_event_base_t event_base,
                            int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) 
    {
        esp_wifi_connect();
    } 
    else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) 
    {
        esp_wifi_connect();
        ESP_LOGI(TAG, "A tentar religar ao Wi-Fi...");
    } 
    else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) 
    {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "Ligado com sucesso! Endereço IP: " IPSTR, IP2STR(&event->ip_info.ip));
        
        // Inicia o MQTT apenas após estar com IP garantido para evitar falha de DNS
        if (!mqtt_initialized) {
            mqtt_app_start();
            mqtt_initialized = true;
        }
    }
}

// Inicialização padrão do Wi-Fi Station no ESP-IDF
void wifi_init_sta(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &event_handler,
                                                        NULL,
                                                        &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &event_handler,
                                                        NULL,
                                                        &instance_got_ip));

    wifi_config_t wifi_config = 
    {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "wifi_init_sta concluído.");
}

// Handler para a página HTML principal que carrega a imagem corretamente no navegador.
static esp_err_t index_handler(httpd_req_t *req) {
    const char* resp = "<html><head><title>ESP32 Cam Stream - Smart Parking</title></head>"
                       "<body style='background:#111; text-align:center; color:white; font-family:sans-serif;'>"
                       "<h2>ESP32-S3 Smart Parking - Camera Stream (Grayscale)</h2>"
                       "<div style='margin-top:20px;'>"
                       "<img src='/stream' style='width:640px; max-width:100%%; height:auto; border:2px solid #444; border-radius:8px;'/>"
                       "</div>"
                       "</body></html>";
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, resp, strlen(resp));
}

// Handler responsável por converter o frame GRAYSCALE para JPEG e enviar para o navegador
static esp_err_t stream_handler(httpd_req_t *req) 
{
    camera_fb_t *fb = NULL;
    esp_err_t res = ESP_OK;
    char part_buf[64];
    static const char* _stream_content_type = "multipart/x-mixed-replace;boundary=123456789000000000000987654321";
    static const char* _stream_boundary = "\r\n--123456789000000000000987654321\r\n";
    static const char* _stream_type = "image/jpeg\r\nContent-Length: %u\r\n\r\n";

    res = httpd_resp_set_type(req, _stream_content_type);
    if (res != ESP_OK) return res;

    while (true) 
    {
        fb = esp_camera_fb_get();
        if (!fb) {
            ESP_LOGW(TAG, "Falha ao capturar frame para o stream");
            res = ESP_FAIL;
            break;
        }

        uint8_t *jpg_buf = NULL;
        size_t jpg_len = 0;

        // Converte o buffer GRAYSCALE para JPEG para o navegador conseguir renderizar corretamente
        bool jpeg_converted = fmt2jpg(fb->buf, fb->len, fb->width, fb->height, PIXFORMAT_GRAYSCALE, 80, &jpg_buf, &jpg_len);
        
        // Devolvemos o framebuffer imediatamente para liberar para o modelo de inferência
        esp_camera_fb_return(fb);

        if (!jpeg_converted) 
        {
            ESP_LOGE(TAG, "Falha ao converter GRAYSCALE para JPEG");
            res = ESP_FAIL;
            break;
        }

        size_t hlen = snprintf(part_buf, 64, _stream_type, jpg_len);
        res = httpd_resp_send_chunk(req, _stream_boundary, strlen(_stream_boundary));
        if (res == ESP_OK) {
            res = httpd_resp_send_chunk(req, part_buf, hlen);
        }
        if (res == ESP_OK) {
            res = httpd_resp_send_chunk(req, (const char *)jpg_buf, jpg_len);
        }

        free(jpg_buf); // Liberta o buffer JPEG temporário

        if (res != ESP_OK) break;
    }
    return res;
}

// Inicia o servidor HTTP do ESP-IDF registrando as rotas '/' e '/stream'
void start_camera_server(void) 
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    httpd_uri_t index_uri = 
    {
        .uri       = "/",
        .method    = HTTP_GET,
        .handler   = index_handler,
        .user_ctx  = NULL
    };

    httpd_uri_t stream_uri = 
    {
        .uri       = "/stream",
        .method    = HTTP_GET,
        .handler   = stream_handler,
        .user_ctx  = NULL
    };

    if (httpd_start(&camera_httpd, &config) == ESP_OK) 
    {
        httpd_register_uri_handler(camera_httpd, &index_uri);
        httpd_register_uri_handler(camera_httpd, &stream_uri);
        ESP_LOGI(TAG, "Servidor web de streaming iniciado na porta 80.");
    }
}

// Callback de eventos do MQTT
static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_t *event = event_data; 
    
    switch ((esp_mqtt_event_id_t)event_id) 
    {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "Conectado ao Broker MQTT com sucesso!");
            break;
        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGI(TAG, "Desconectado do MQTT.");
            break;
        case MQTT_EVENT_DATA:
            ESP_LOGI(TAG, "Dados recebidos no tópico: %.*s", event->topic_len, event->topic);
            break;
        default:
            break;
    }
}

static void mqtt_app_start(void) 
{
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = MQTT_BROKER_URI,
    };
    client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(client);
}

void app_main(void)
{
    // 1. Inicializar memória NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NEW_VERSION_FOUND || ret == ESP_ERR_NVS_NO_FREE_PAGES) 
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "PSRAM disponivel: %u bytes", (unsigned int)esp_psram_get_size());

    // 2. Ligar ao Wi-Fi configurado (o MQTT vai arrancar via callback de IP)
    wifi_init_sta();

    // 3. Inicializar câmara 
    ESP_ERROR_CHECK(app_camera_init());

    if (app_model_init() != ESP_OK) {
        ESP_LOGE(TAG, "Falha ao inicializar o modelo. A abortar.");
        return;
    }

    // 4. Iniciar servidor web de streaming para o Grafana/Navegador
    start_camera_server();

    ESP_LOGI(TAG, "Sistema pronto. A iniciar ciclo de inferencia e publicacao MQTT.");

    while (1) 
    {
        camera_fb_t *fb = app_camera_capture(); 
        if (fb == NULL) 
        {
            ESP_LOGW(TAG, "Falha ao capturar frame");
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        int predicted_class = -1;
        float confidence = 0.0f;

        // Captura o estado das memórias SRAM interna e PSRAM antes da inferência
        size_t sram_livre_antes = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t psram_livre_antes = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

        esp_err_t res = app_model_predict(fb, &predicted_class, &confidence); // Executa a inferência no modelo de ML

        // Captura o estado das memórias SRAM interna e PSRAM depois da inferência
        size_t sram_livre_depois = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        size_t psram_livre_depois = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

        // Calcula a variação (uso dinâmico) de SRAM e PSRAM durante a execução
        size_t sram_uso = (sram_livre_antes > sram_livre_depois) ? (sram_livre_antes - sram_livre_depois) : 0;
        size_t psram_uso = (psram_livre_antes > psram_livre_depois) ? (psram_livre_antes - psram_livre_depois) : 0;

        // Exibe detalhadamente as métricas separadas no Serial Monitor
        ESP_LOGI("MEM_TEST", "SRAM Livre: %u B (Uso: %u B) | PSRAM Livre: %u B (Uso: %u B)",  
                 sram_livre_depois, sram_uso, psram_livre_depois, psram_uso); 

        if (res == ESP_OK) 
        {
            int vaga_01_estado = predicted_class; 
            const char *status = (vaga_01_estado == 1) ? "LIVRE" : "OCUPADA";
            
            ESP_LOGI(TAG, "Vaga: %s (estado_mqtt=%d, confianca=%.3f)", 
                     status, vaga_01_estado, confidence);

            if (client != NULL) {
                char payload[128]; // Buffer para a mensagem JSON limitado a 128 bytes, suficiente para o payload atual
                snprintf(payload, sizeof(payload),   // Formata o pacote/payload JSON para envio via MQTT
                         "{\"node_id\":\"esp32_s3_01\",\"vaga_01\":%d,\"confianca\":%.2f}", 
                         vaga_01_estado, confidence);  
                         
                // Imprime o tamanho exato do payload no Serial Monitor
                ESP_LOGI("MQTT_PAYLOAD", "Tamanho do pacote: %d bytes", strlen(payload));

                esp_mqtt_client_publish(client, "smartparking/vagas", payload, 0, 1, 0);  // Publicação de topico MQTT
            }
        }
        else 
        {
            ESP_LOGW(TAG, "Inferencia falhou (0x%x)", res);
        }

        app_camera_return(fb);
        
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}