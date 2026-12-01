#include <cstdio>
#include <cstring>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ssd1306.h"
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "nvs_flash.h"

#define OLED_SDA_GPIO   21
#define OLED_SCL_GPIO   22
#define OLED_RESET_GPIO -1

static const char *TAG = "tron";

// >>> EDITE AQUI os MACs dos transmissores de cada player. <<<
// O MAC que chega no pacote ESP-NOW é comparado com estas duas variáveis:
// se for igual a MAC_PLAYER_1, a direção vai para p1_direcao;
// se for igual a MAC_PLAYER_2, a direção vai para p2_direcao.
// Use o MAC impresso no log do transmissor (ou do projeto mac_identification).
static const uint8_t MAC_PLAYER_1[ESP_NOW_ETH_ALEN] = {0x8C, 0x94, 0xDF, 0x8F, 0xFA, 0xD0};
static const uint8_t MAC_PLAYER_2[ESP_NOW_ETH_ALEN] = {0xB8, 0x1F, 0x3F, 0xBA, 0xF0, 0x34};

enum CelulaEstado {
    VAZIO,
    PINTADO
};

class Celula {
    public:
        CelulaEstado estado;

        Celula() {
            estado = CelulaEstado::VAZIO;
        }
        
        void pintar() {
            estado = CelulaEstado::PINTADO;
        }
        void limpar() {
            estado = CelulaEstado::VAZIO;
        }
};

enum Direcao {
    CIMA,
    BAIXO,
    DIREITA,
    ESQUERDA
};

class Player {
    public:
        int x;
        int y;

        Player(int x, int y) {
            this->x = x;
            this->y = y;
        }

        void movimentar(Direcao dir) {
            if (dir == Direcao::CIMA) {
                y -= 1;
            }
            else if (dir == Direcao::BAIXO) {
                y += 1;
            }
            else if (dir == Direcao::DIREITA) {
                x += 1;
            }
            else if (dir == Direcao::ESQUERDA) {
                x -= 1;
            }
        }
};

void printar_tabuleiro(Celula tabuleiro[128][64], SSD1306_t *dev) {
    for(int i = 0; i < 128; i++) {
        for(int j = 0; j < 64; j++) {
            bool pintado = (tabuleiro[i][j].estado == CelulaEstado::PINTADO);
            _ssd1306_pixel(dev, i, j, !pintado);
        }
    }
    ssd1306_show_buffer(dev);
}


static Celula tabuleiro[128][64];

// Direções dos players (o que é modificado pela thread de input)
volatile Direcao p1_direcao = Direcao::DIREITA;
volatile Direcao p2_direcao = Direcao::ESQUERDA;

// ---- Estado do jogo -------------------------------------------------------

static const int TABULEIRO_LARGURA = 128;
static const int TABULEIRO_ALTURA  = 64;

// Posições iniciais de cada player (longe das bordas e um do outro).
static const int P1_X_INICIAL = 32;
static const int P1_Y_INICIAL = 32;
static const int P2_X_INICIAL = 95;
static const int P2_Y_INICIAL = 32;

static Player p1(0, 0);
static Player p2(0, 0);

// Marca como PINTADO a célula onde o player está.
static void pintar_posicao(const Player &player)
{
    tabuleiro[player.x][player.y].pintar();
}

static void limpar_tabuleiro(void)
{
    for (int i = 0; i < TABULEIRO_LARGURA; i++) {
        for (int j = 0; j < TABULEIRO_ALTURA; j++) {
            tabuleiro[i][j].limpar();
        }
    }
}

static bool dentro_do_tabuleiro(int x, int y)
{
    return x >= 0 && x < TABULEIRO_LARGURA && y >= 0 && y < TABULEIRO_ALTURA;
}

// Volta tabuleiro, posições e direções ao estado inicial.
static void reiniciar_jogo(void)
{
    limpar_tabuleiro();

    p1.x = P1_X_INICIAL;
    p1.y = P1_Y_INICIAL;
    p2.x = P2_X_INICIAL;
    p2.y = P2_Y_INICIAL;

    p1_direcao = Direcao::DIREITA;
    p2_direcao = Direcao::ESQUERDA;

    pintar_posicao(p1);
    pintar_posicao(p2);

    ESP_LOGI(TAG, "jogo reiniciado: P1=(%d,%d) P2=(%d,%d)", p1.x, p1.y, p2.x, p2.y);
}

static const char *nome_direcao(Direcao dir)
{
    switch (dir) {
        case Direcao::CIMA:     return "CIMA";
        case Direcao::BAIXO:    return "BAIXO";
        case Direcao::DIREITA:  return "DIREITA";
        case Direcao::ESQUERDA: return "ESQUERDA";
    }
    return "DESCONHECIDA";
}

// Converte a palavra recebida (sem diferenciar maiúsculas/minúsculas) em Direcao.
static bool palavra_para_direcao(const char *palavra, Direcao *saida)
{
    if (strcasecmp(palavra, "cima") == 0) {
        *saida = Direcao::CIMA;
        return true;
    }
    if (strcasecmp(palavra, "baixo") == 0) {
        *saida = Direcao::BAIXO;
        return true;
    }
    if (strcasecmp(palavra, "direita") == 0) {
        *saida = Direcao::DIREITA;
        return true;
    }
    if (strcasecmp(palavra, "esquerda") == 0) {
        *saida = Direcao::ESQUERDA;
        return true;
    }
    return false;
}

// Chamado a cada pacote ESP-NOW recebido.
static void ao_receber(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    // O pacote pode vir sem '\0', então copiamos com limite e terminamos à mão.
    char palavra[32];
    int copia = len < (int)sizeof(palavra) - 1 ? len : (int)sizeof(palavra) - 1;
    memcpy(palavra, data, copia);
    palavra[copia] = '\0';

    // Tolera espaços/quebras de linha no fim da mensagem.
    while (copia > 0 && (palavra[copia - 1] == ' ' ||
                         palavra[copia - 1] == '\r' ||
                         palavra[copia - 1] == '\n')) {
        palavra[--copia] = '\0';
    }

    Direcao dir;
    if (!palavra_para_direcao(palavra, &dir)) {
        ESP_LOGW(TAG, "mensagem ignorada (esperava cima/baixo/direita/esquerda): \"%s\"", palavra);
        return;
    }

    if (memcmp(info->src_addr, MAC_PLAYER_1, ESP_NOW_ETH_ALEN) == 0) {
        p1_direcao = dir;
        ESP_LOGI(TAG, "P1 -> %s", nome_direcao(dir));
    }
    else if (memcmp(info->src_addr, MAC_PLAYER_2, ESP_NOW_ETH_ALEN) == 0) {
        p2_direcao = dir;
        ESP_LOGI(TAG, "P2 -> %s", nome_direcao(dir));
    }
    else {
        ESP_LOGW(TAG, "MAC %02x:%02x:%02x:%02x:%02x:%02x não corresponde a nenhum player; \"%s\" ignorado",
                 info->src_addr[0], info->src_addr[1], info->src_addr[2],
                 info->src_addr[3], info->src_addr[4], info->src_addr[5],
                 palavra);
    }
}

static void iniciar_receptor_espnow(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Wi-Fi em modo estação: o rádio precisa estar ligado para o ESP-NOW.
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(ao_receber));

    ESP_LOGI(TAG, "receptor ESP-NOW pronto, esperando mensagens...");
}

extern "C" void app_main(void)
{
    SSD1306_t dev;

    i2c_master_init(&dev, OLED_SDA_GPIO, OLED_SCL_GPIO, OLED_RESET_GPIO);
    ssd1306_init(&dev, 128, 64);

    ssd1306_clear_screen(&dev, false);
    ssd1306_contrast(&dev, 0xff);

    iniciar_receptor_espnow();

    reiniciar_jogo();


    // O display oled nos dá um grid de 16 x 8
    // Usando o desenho por pixel fica 128 x 64 
    while (1) {
        // Um passo por loop: cada player anda na direção recebida por ESP-NOW.
        p1.movimentar(p1_direcao);
        p2.movimentar(p2_direcao);

        // Colisão: saiu do tabuleiro, caiu em célula já pintada ou os dois
        // players ficaram na mesma célula -> reinicia o jogo.
        bool colidiu = false;

        if (!dentro_do_tabuleiro(p1.x, p1.y) || !dentro_do_tabuleiro(p2.x, p2.y)) {
            colidiu = true;
        }
        else if (tabuleiro[p1.x][p1.y].estado == CelulaEstado::PINTADO ||
                 tabuleiro[p2.x][p2.y].estado == CelulaEstado::PINTADO) {
            colidiu = true;
        }
        else if (p1.x == p2.x && p1.y == p2.y) {
            colidiu = true;
        }

        if (colidiu) {
            ESP_LOGI(TAG, "colisão! P1=(%d,%d) P2=(%d,%d)", p1.x, p1.y, p2.x, p2.y);
            reiniciar_jogo();
        }
        else {
            pintar_posicao(p1);
            pintar_posicao(p2);
        }

        printar_tabuleiro(tabuleiro, &dev);

        ESP_LOGI(TAG, "P1=(%d,%d) %s | P2=(%d,%d) %s",
                 p1.x, p1.y, nome_direcao(p1_direcao),
                 p2.x, p2.y, nome_direcao(p2_direcao));

        vTaskDelay(pdMS_TO_TICKS(300));
    }
}
