# MedBox ESP32

## Sumário

- [1. Identificação do projeto](#1-identificação-do-projeto)
- [2. Funcionalidades](#2-funcionalidades)
- [3. Arquitetura](#3-arquitetura)
- [4. Modelagem elétrica e hardware](#4-modelagem-elétrica-e-hardware)
- [5. Uso de IA](#5-uso-de-ia)
- [6. Como preparar e testar o projeto](#6-como-preparar-e-testar-o-projeto)
- [7. Como contribuir](#7-como-contribuir)

---

## 1. Identificação do projeto

- **Projeto:** MedBox — dispositivo de Tecnologia Assistiva (TA) para auxílio posológico de idosos em regime de polifarmácia.
- **Disciplina:** Circuitos Elétricos I — Universidade Federal do Pará (UFPA / ITEC / FCT).
- **Orientador:** Prof. Dr. Agostinho Luiz da Silva Castro.
- **Empresa (Startup acadêmica):** Untitled Soluções em Engenharia e Tecnologia Assistiva Ltda.
- **Plataforma:** ESP32 DevKit V1 (30 pinos) — C++ (Arduino Framework).
- **Simulação:** Wokwi.
- **Repositório:** <https://github.com/GUZTOS/medbox-esp32>

### Equipe

| Integrante | Matrícula | Função | E-mail Institucional |
|---|---|---|---|
| Augusto Célio Guimarães Costa Filho | 202507040001 | Software e Lógica de Processamento | augusto.costa@itec.ufpa.br |
| Eduardo Gonçalves Turiel | 202507040010 | Aquisição de Materiais, Pesquisa e Montagem | [inserir-email@itec.ufpa.br] |
| Oseias Monteiro da Rocha Neto | 202507040014 | Pesquisa Científica e Fundamentação Teórica | [inserir-email@itec.ufpa.br] |
| Samuel Alves da Silva Santos | 202507040022 | Hardware, Circuitos e Montagem Física | [inserir-email@itec.ufpa.br] |

---

## 2. Funcionalidades

| Funcionalidade | Situação no repositório |
|---|---|
| Acondicionamento semanal separado (SEG–DOM) | Protótipo físico com 7 compartimentos e 7 LEDs individuais (5 para dias úteis + 2 para fim de semana). |
| Alerta de hora, medicamento e dosagem | Implementado em `medbox_7dias.ino` com sinalização visual (LED piscando 8 s + fixo), sonora (buzzer alternado 0,5 s) e textual no OLED 0,96". |
| Cadastro de prescrição via interface física | Navegação no display OLED 128×64 com 3 botões táteis (`MENU`, `AVANÇAR/+`, `CONFIRMAR`). |
| Cadastro e sincronização via Wi-Fi | Servidor web embarcado no ESP32 em modo Access Point (`MedBox_UFPA` / `http://192.168.4.1`). |
| Alerta de repetição indevida | Bloqueio lógico via botão `CONFIRMAR` fora do horário ou para dose já confirmada no dia. |
| Alerta de esquecimento | Disparo após expiração da janela de tolerância com registro de ocorrências e bipe acelerado. |
| Controle de estoque e fim da rotina | Decremento automático a cada confirmação, com avisos de estoque baixo ($\le 2$), sem estoque e fim do tratamento. |
| Detecção elétrica de abertura (divisor resistivo) | Modelada analiticamente e validada em simulação no Wokwi (`simulation/wokwi-esp32/`); opção de projeto para versão comercial. |

---

## 3. Arquitetura

O sistema é dividido em três camadas principais:

- **HARDWARE (`ESP32 + Periféricos`):** alimentação em 3,3 V, display OLED 0,96" SSD1306 via barramento I2C, 7 LEDs indicadores com resistores limitadores individuais, buzzer ativo e 3 botões em configuração `INPUT_PULLUP` interno.
- **FIRMWARE (`src/medbox_7dias/`):** máquina de estados finitos (FSM) não bloqueante gerenciando os estados `STANDBY`, `MENU_CADASTRO`, `ALERTA_HORA`, `CONFIRMADO`, `REPETICAO` e `ESQUECIMENTO`.
- **INTERFACE WEB (`WebServer`):** página HTML embarcada servida localmente pelo próprio ESP32 em modo Access Point, dispensando acesso à internet para cadastro de medicamentos, testes e sincronização de data/hora pelo celular.

![Arquitetura do MedBox](.github/01-arquitetura-medbox.png)

### Mapeamento de pinos (ESP32 DevKit V1)

| Pino ESP32 | Tipo | Subsistema | Ligação |
|---|---|---|---|
| `3V3` / `GND` | Alimentação | Barramento principal | Alimenta o OLED (`VCC`/`GND`) e referência comum dos LEDs, buzzer e botões |
| `D21` (`SDA`) / `D22` (`SCL`) | I2C | Display OLED 0,96" (`0x3C`) | Comunicação serial síncrona com a IHM |
| `D32`, `D33`, `D25`, `D26`, `D14` | Saída Digital | LEDs `SEG` a `SEX` (5 un.) | Cada LED em série com resistor limitador de `240 Ω` (`237 Ω` medido) |
| `D19`, `D18` | Saída Digital | LEDs `SÁB` e `DOM` (2 un.) | Cada LED em série com resistor limitador de `240 Ω` (`237 Ω` medido) |
| `D27` | Saída Digital | Buzzer ativo 3,3 V | Acionamento intermitente (0,5 s ON / 0,5 s OFF) |
| `D16` | Entrada (`INPUT_PULLUP`) | Botão `MENU / VOLTAR` | Abre e fecha o cadastro pelo OLED |
| `D17` | Entrada (`INPUT_PULLUP`) | Botão `AVANÇAR / +` | Navega pelos dias/campos; segurar 1,5 s dispara alarme de demonstração |
| `D13` | Entrada (`INPUT_PULLUP`) | Botão `CONFIRMAR / PARAR` | Confirma cadastro, silencia o alarme ativo e registra tomada da dose |

---

## 4. Modelagem elétrica e hardware

### Dimensionamento dos LEDs (LMK em $V_{GPIO} = 3{,}30\text{ V}$)

Para LEDs difusos ($V_{LED} \approx 2{,}00\text{ V}$) e resistor comercial de $R_{LED} = 240\ \Omega$ ($237\ \Omega$ aferido em multímetro):

- **Corrente real de condução:** $I_{LED} = \frac{3{,}30 - 2{,}00}{237} \approx 5{,}49\text{ mA}$ (abaixo do limite seguro de 12 mA por GPIO do ESP32).
- **Potência dissipada no resistor:** $P_{R} = R \cdot I_{LED}^2 \approx 7{,}14\text{ mW}$ (ampla margem térmica para resistores de 1/4 W).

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
3. Acesse **`http://192.168.4.1`** no navegador para sincronizar dia/hora, cadastrar medicamentos ou acionar testes de alarme.

---

## 7. Como contribuir

Evite realizar alterações diretamente na branch principal (`main`) sem testar na bancada.

Antes de começar, atualize seu repositório local:

```bash
git checkout main
git pull origin main
```

Crie uma branch específica para sua tarefa:

```bash
git checkout -b tipo/descricao-da-tarefa
```

Recomendamos os seguintes prefixos de commit:

| Prefixo | Utilização |
|---|---|
| `💡 [FEAT]: ` | Implementação de funcionalidades (firmware, interface web, alertas) |
| `🛠️ [FIX]: ` | Correção de bugs de código ou ajustes de pinagem |
| `📚 [DOCS]: ` | Alterações na documentação, README e relatórios |
| `🔍 [REFACTOR]: ` | Refatoração de código sem mudança de comportamento |
| `🚦 [TEST]: ` | Criação ou melhoria de códigos de teste de bancada e simulação |
| `⚙️ [CHORE]: ` | Configurações de repositório, `.gitignore` e manutenção |

Exemplos de branches:

```bash
git checkout -b feat/wifi-web-panel
git checkout -b fix/buzzer-pin-d27
git checkout -b test/oled-leds-bench
git checkout -b docs/readme-and-reports
```

Exemplos de commits:

```bash
git add .
git commit -m "💡 [FEAT]: adds 7-day alarm firmware with OLED and Wi-Fi panel"
```

```bash
git commit -m "🚦 [TEST]: adds bench test for 7 LEDs, OLED SSD1306 and buzzer"
```

```bash
git commit -m "📚 [DOCS]: adds project README and technical reports"
```