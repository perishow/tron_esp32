# tron_esp32

### A implementação do jogo TRON utilizando o microcontrolador ESP32

Esse projeto corresponde à entrega final da cadeira de Automação Industrial.

Como atividade acadêmica, o projeto tem como objetivo demonstrar a funcionalidade de comunicação sem fio por meio de ondas de radio das ESP32. Por isso a escolha do jogo, uma vez que podemos mostrar comunicação e latência de forma didática.

O projeto consiste em 2 subprojetos: O console e o controle. O console executa o jogo infinitamente e aguarda por inputs. O controle envia inputs via protocolo ESPNOW endereçado pelo MAC previamente conhecido do console. O console, por sua vez, identifica o jogador pelo endereço MAC dos controles previamente conhecidos também.

A montagem do projeto depende de um display Oled para o console e 4 botões para o controle (8 no total contando com 2 controles), além dos fios jumper.
