#include <cstring>

#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// >>> EDITE AQUI o MAC de destino (os 6 bytes do outro ESP). <<<
static const uint8_t MAC_DESTINO[ESP_NOW_ETH_ALEN] = {0x8C, 0x94, 0xDF, 0x48, 0x78, 0x4C};

static const char *TAG = "espnow";

// Cada botão envia a mensagem da sua direção.
// Os botões ligam o pino ao GND, então o aperto é nível BAIXO: o envio acontece
// na borda de descida. Com o pull-up interno ativo, solto = 1, apertado = 0.
static const struct {
    gpio_num_t pino;
    const char *mensagem;
} BOTOES[] = {
    {GPIO_NUM_37,  "esquerda"},  // D5
    {GPIO_NUM_38, "cima"},      // D18
    {GPIO_NUM_39, "baixo"},     // D19
    {GPIO_NUM_40, "direita"},   // D21
};

static const size_t NUM_BOTOES = sizeof(BOTOES) / sizeof(BOTOES[0]);

// Debounce por software: uma leitura a cada 10 ms e 5 leituras consecutivas
// iguais (50 ms) para aceitar a mudança de estado. Com CONFIG_FREERTOS_HZ=100
// cada leitura equivale a 1 tick.
static const uint32_t INTERVALO_LEITURA_MS = 10;
static const int LEITURAS_ESTAVEIS = 5;

// Chamado quando o rádio confirma (ou falha) a transmissão.
static void ao_enviar(const esp_now_send_info_t *info, esp_now_send_status_t status)
{
    (void)info;
    ESP_LOGI(TAG, "envio: %s", status == ESP_NOW_SEND_SUCCESS ? "ok" : "falhou");
}

static void enviar_direcao(const char *mensagem)
{
    // +1 para incluir o '\0', igual ao firmware anterior que mandava "cima".
    size_t tamanho = std::strlen(mensagem) + 1;

    ESP_LOGI(TAG, "botao apertado: %s (%u bytes)", mensagem, (unsigned)tamanho);

    esp_err_t err = esp_now_send(MAC_DESTINO,
                                 reinterpret_cast<const uint8_t *>(mensagem),
                                 tamanho);
    if (err != ESP_OK) {
        // Dentro de uma task não usamos ESP_ERROR_CHECK para não abortar o firmware.
        ESP_LOGE(TAG, "esp_now_send falhou: %s", esp_err_to_name(err));
    }
}

static void task_botoes(void *arg)
{
    (void)arg;

    // Estado inicial = nível atual de cada pino, para não disparar um envio
    // falso na partida (por exemplo, com um botão já pressionado ao ligar).
    bool pressionado[NUM_BOTOES] = {};
    int leituras_iguais[NUM_BOTOES] = {};

    for (size_t i = 0; i < NUM_BOTOES; ++i) {
        pressionado[i] = gpio_get_level(BOTOES[i].pino) == 0;
    }

    while (true) {
        for (size_t i = 0; i < NUM_BOTOES; ++i) {
            bool nivel_baixo = gpio_get_level(BOTOES[i].pino) == 0;

            if (nivel_baixo == pressionado[i]) {
                leituras_iguais[i] = 0;
            } else if (++leituras_iguais[i] >= LEITURAS_ESTAVEIS) {
                pressionado[i] = nivel_baixo;
                leituras_iguais[i] = 0;
                if (pressionado[i]) {
                    enviar_direcao(BOTOES[i].mensagem); // só na borda de descida
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(INTERVALO_LEITURA_MS));
    }
}

extern "C" void app_main(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Todos os botões como entrada com pull-up interno: solto = 1, apertado = 0.
    gpio_config_t io_conf = {};
    io_conf.pin_bit_mask = 0;
    for (size_t i = 0; i < NUM_BOTOES; ++i) {
        io_conf.pin_bit_mask |= 1ULL << BOTOES[i].pino;
    }
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_up_en = GPIO_PULLUP_ENABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.intr_type = GPIO_INTR_DISABLE;
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    // Wi-Fi em modo estação: o rádio precisa estar ligado para o ESP-NOW.
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_send_cb(ao_enviar));

    // Um peer precisa existir para enviar a um MAC específico.
    esp_now_peer_info_t peer = {};
    std::memcpy(peer.peer_addr, MAC_DESTINO, ESP_NOW_ETH_ALEN);
    peer.channel = 0; // 0 = canal atual do Wi-Fi
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    ESP_ERROR_CHECK(esp_now_add_peer(&peer));

    BaseType_t criada = xTaskCreate(task_botoes, "botoes", 3072, nullptr, 10, nullptr);
    ESP_ERROR_CHECK(criada == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
