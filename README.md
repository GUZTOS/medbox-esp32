# MedBox ESP32

## Sumário

- [1. Identificação do projeto](#1-identificação-do-projeto)
- [2. Funcionalidades](#2-funcionalidades)
- [3. Arquitetura](#3-arquitetura)
- [4. Modelagem elétrica, hardware e eficiência energética](#4-modelagem-elétrica-hardware-e-eficiência-energética)
- [5. Uso de IA](#5-uso-de-ia)
- [6. Como preparar e testar o projeto](#6-como-preparar-e-testar-o-projeto)
- [7. Como contribuir](#7-como-contribuir)

---

## 1. Identificação do projeto

- **Projeto:** MedBox — dispositivo de Tecnologia Assistiva (TA) para auxílio posológico de idosos em regime de polifarmácia.
- **Contexto:** Protótipo da disciplina de Circuitos Elétricos I (UFPA).
- **Plataforma:** ESP32 DevKit V1 (30 pinos) — C++ (Arduino Framework).
- **Simulação:** Wokwi.
- **Repositório:** <https://github.com/GUZTOS/medbox-esp32>

---

## 2. Funcionalidades

| Funcionalidade | Situação no repositório |
|---|---|
| Acondicionamento semanal / por horário | Protótipo físico com 7 compartimentos e 7 LEDs individuais (5 verdes para dias úteis / CX 1–5 e 2 amarelos para fim de semana / CX 6–7). |
| Alerta em duas fases (visual + sonoro) | LED pisca por 6 s sincronizado com o buzzer; após 6 s, o LED fica aceso fixo e o buzzer alterna para lembrete suave (`bip-bip` a cada 4,5 s) até confirmação. |
| Botão único `OK` com dupla conferência | 1º clique em `D13` silencia o buzzer mantendo o LED aceso para conferência visual; 2º clique apaga o LED e registra a dose (estratégia Poka-Yoke sem sensores de tampa). |
| Painel Wi-Fi local com login | Servidor embarcado em Access Point (`MedBox_UFPA` / `http://192.168.4.1`, login `admin` / `1234`) com sincronização de dia/hora em 1 clique. |
| Dois modos de operação | Alternância pelo site entre **Modo Semanal (`SEG–DOM`)** e **Modo Horários Personalizados (`CX 1–CX 7`)**. |
| Recomendação de capacidade por tamanho | Validação dinâmica no site indicando o limite recomendado por caixa: Pequeno (até 10), Médio (até 6) e Grande/Cápsula (até 3). |
| Modo Suspensão (Eco) e gestão térmica | Desliga OLED e rádio Wi-Fi e reduz CPU para 40 MHz (manual pelo site ou automático após 3 min), mantendo relógio e alarmes 100% ativos; acorda no alarme ou com 1 clique em `OK`. |
| Alertas de segurança e estoque | Controle de repetição indevida, esquecimento (após 60 s), estoque baixo (≤ 2), sem estoque e fim da rotina. |
| Detecção elétrica de abertura (simulação) | Malha de divisor de tensão resistivo modelada e validada no Wokwi (`simulation/wokwi-esp32/`). |

---

## 3. Arquitetura

O sistema é dividido em três camadas principais:

- **HARDWARE (`ESP32 + Periféricos`):** alimentação em 3,3 V, display OLED 0,96" SSD1306 via barramento I2C, 7 LEDs indicadores com resistores limitadores individuais, buzzer ativo e 1 botão tátil (`OK`) em configuração `INPUT_PULLUP` interno.
- **FIRMWARE (`src/medbox_7dias/`):** máquina de estados finitos (FSM) não bloqueante gerenciando os estados `STANDBY`, `SUSPENSAO`, `ALERTA_HORA`, `CONFERENCIA_VISUAL`, `CONFIRMADO`, `REPETICAO` e `ESQUECIMENTO`.
- **INTERFACE WEB (`WebServer`):** painel HTML embarcado com autenticação servido localmente pelo ESP32 em modo Access Point, dispensando acesso à internet para cadastro, escolha de modo, testes, suspensão e sincronização de relógio.

![Arquitetura do MedBox](.github/01-arquitetura-medbox.png)

### Mapeamento de pinos (ESP32 DevKit V1)

| Pino ESP32 | Tipo | Subsistema | Ligação |
|---|---|---|---|
| `3V3` / `GND` | Alimentação | Barramento principal | Alimenta o OLED (`VCC`/`GND`) e referência comum dos LEDs, buzzer e botão |
| `D21` (`SDA`) / `D22` (`SCL`) | I2C | Display OLED 0,96" (`0x3C`) | Comunicação serial síncrona com a IHM |
| `D32`, `D33`, `D25`, `D26`, `D14` | Saída Digital | 5 LEDs verdes (`SEG–SEX` / `CX 1–5`) | Cada LED em série com resistor limitador de 240 Ω (237 Ω medido) |
| `D19`, `D18` | Saída Digital | 2 LEDs amarelos (`SÁB–DOM` / `CX 6–7`) | Cada LED em série com resistor limitador de 240 Ω (237 Ω medido) |
| `D27` | Saída Digital | Buzzer ativo 3,3 V | Alarme sincronizado (6 s) + lembrete suave intermitente |
| `D13` | Entrada (`INPUT_PULLUP`) | Botão único `OK` | Clique curto acorda/confirma dose; segurar 2 s dispara alarme de demonstração |

---

## 4. Modelagem elétrica, hardware e eficiência energética

### Dimensionamento dos LEDs (LMK em $V_{GPIO} = 3{,}30\text{ V}$)

Para LEDs difusos ($V_{LED} \approx 2{,}00\text{ V}$) e resistor comercial de $R_{LED} = 240\ \Omega$ ($237\ \Omega$ aferido em multímetro):

- **Corrente real de condução:** $I_{LED} = \frac{3{,}30 - 2{,}00}{237} \approx 5{,}49\text{ mA}$ (abaixo do limite seguro de 12 mA por GPIO do ESP32).
- **Potência dissipada no resistor:** $P_{R} = R \cdot I_{LED}^2 \approx 7{,}14\text{ mW}$ (ampla margem térmica para resistores de 1/4 W).

### Otimização térmica e Modo Suspensão (Eco)

Para reduzir a corrente total e o aquecimento do regulador linear de 3,3 V da placa:

- **Operação normal (acordado):** clock da CPU reduzido de 240 MHz para 80 MHz, potência de transmissão Wi-Fi limitada a 8,5 dBm e pausas de escalonamento (`delay(10)`) no loop principal.
- **Modo Suspensão (Eco):** corte físico do painel OLED (`SSD1306_DISPLAYOFF`), desligamento do rádio Wi-Fi (`WIFI_OFF`) e redução da CPU para 40 MHz, preservando integralmente o relógio interno e o disparo automático dos 7 alarmes.

### Simulação de detecção de compartimentos (`simulation/wokwi-esp32/`)

A malha de divisor de tensão resistivo em entrada analógica foi validada no simulador Wokwi para identificação elétrica de abertura individual e simultânea de compartimentos, mantendo concordância com os valores analíticos obtidos pelas Leis de Ohm e Kirchhoff.

![Simulação no Wokwi](.github/02-simulacao-wokwi.png)
![Protótipo em bancada](.github/03-prototipo-bancada.png)

---

## 5. Uso de IA

Ferramentas de IA foram utilizadas como apoio na refatoração do firmware em C++ para o ESP32 e correção dos scripts de teste de bancada.

---

## 6. Como preparar e testar o projeto

### 6.1. Pré-requisitos

Instale:

- **Arduino IDE 2.x** (ou VS Code + PlatformIO);
- Pacote de placas **esp32 by Espressif Systems** no Gerenciador de Placas;
- Bibliotecas no Gerenciador de Bibliotecas:
  - `Adafruit GFX Library`
  - `Adafruit SSD1306`
- **Git**.

### 6.2. Clonar o repositório

```bash
git clone [https://github.com/GUZTOS/medbox-esp32.git](https://github.com/GUZTOS/medbox-esp32.git)
cd medbox-esp32
```

### 6.3. Executar os testes de bancada (etapas incrementais)

Antes de subir o firmware completo, valide o hardware na ordem abaixo em **Ferramentas → Placa → `ESP32 Dev Module`** e **Monitor Serial em `115200` baud**:

1. **Teste de LEDs e Buzzer:** abra e grave `tests/teste_leds_buzzer/teste_leds_buzzer.ino`.
2. **Teste de OLED + LEDs + Buzzer:** abra e grave `tests/teste_oled_leds_buzzer/teste_oled_leds_buzzer.ino`.

### 6.4. Gravar e operar o firmware completo

1. Abra `src/medbox_7dias/medbox_7dias.ino` na Arduino IDE e clique em **Carregar**.
2. Conecte um celular ou notebook à rede Wi-Fi gerada pelo ESP32:
   - **SSID:** `MedBox_UFPA`
   - **Senha:** `12345678`
3. Acesse **`http://192.168.4.1`** no navegador e faça login:
   - **Usuário:** `admin`
   - **Senha:** `1234`
4. Sincronize dia/hora, escolha entre **Modo Semanal** ou **Horários Personalizados**, cadastre os medicamentos e utilize o botão **Modo Suspensão (Eco)** sempre que quiser desligar tela e Wi-Fi mantendo os alarmes ativos.

---

## 7. Como contribuir

Repositório voltado à organização interna do firmware, testes de bancada, simulação e documentos do projeto.

### Onde organizar cada arquivo

- `src/medbox_7dias/` — código principal que vai gravado no ESP32.
- `tests/` — códigos isolados para validar componentes na bancada (LEDs, buzzer, OLED, botão) antes de levar para o firmware principal.
- `simulation/wokwi-esp32/` — arquivos do circuito e código da simulação no Wokwi.
- `docs/` — relatórios em PDF e materiais de apresentação.
- `.github/` — prints do Wokwi e fotos da montagem usados no README.

### Fluxo rápido de atualização

1. Antes de começar a editar, sincronize a pasta local:

```bash
git pull origin main
```

2. Faça as alterações, salve os arquivos e teste na bancada (quando mexer em código).
3. Envie o commit usando um dos prefixos abaixo para manter o histórico legível:

| Prefixo | Uso |
|---|---|
| `💡 [FEAT]:` | Nova função no firmware ou no painel Wi-Fi |
| `🛠️ [FIX]:` | Correção de bug ou ajuste de pinagem |
| `🚦 [TEST]:` | Novos testes de bancada ou ajustes no Wokwi |
| `📚 [DOCS]:` | Atualização do README, fotos ou relatórios |
| `⚙️ [CHORE]:` | Organização de pastas e arquivos de configuração |

```bash
git add .
git commit -m "💡 [FEAT]: descrição curta da alteração"
git push
```