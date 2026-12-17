#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ============================================================
// CONFIGURACAO: true = Wokwi (buzzer piezo) | false = ESP32 fisico (buzzer ativo)
// ============================================================
#define MODO_WOKWI true

// Pinos (conforme serigrafia do ESP32 DevKit V1)
#define PIN_SDA      21
#define PIN_SCL      22
#define PIN_GAVETAS  34   // Entrada ADC1 (divisor de tensao)
#define PIN_BUZZER   27
#define PIN_BTN_DEMO 13   // Botao demo/teste (INPUT_PULLUP interno)

const int PIN_LEDS[4] = {32, 33, 25, 26}; // G1 Verm, G2 Amar, G3 Verd, G4 Azul
const char* CORES[4]  = {"VERMELHO", "AMARELO", "VERDE", "AZUL"};

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);

// Estrutura dos 4 medicamentos
struct Medicamento {
  String nome;
  int hora;
  int minuto;
  int dose;             // comprimidos por tomada
  int estoque;          // comprimidos restantes
  int dosesRestantes;   // total de tomadas ate o fim da rotina
  bool tomadoNoCiclo;
  int esquecimentos;
};

Medicamento meds[4] = {
  {"Losartana 50mg",  8,  0, 1, 10, 5, false, 0},
  {"Metformina 500", 12,  0, 1,  3, 4, false, 0},
  {"Sinvastat. 20mg", 20, 0, 1,  2, 3, false, 0}, // ja perto do fim de estoque
  {"AAS Infantil",   22,  0, 1,  5, 1, false, 0}  // ultima dose da rotina
};

// Maquina de Estados (FSM)
enum Estado { STANDBY, ALERTA_HORA, CONFIRMADO, ERRO_REPETICAO, ESQUECIMENTO };
Estado estadoAtual = STANDBY;

// Relogio interno (sem RTC externo - sincronizavel pelo navegador em 192.168.4.1)
int horaAtual = 8;
int minutoAtual = 0;
int segundoAtual = 0;
unsigned long ultimoTickRelogio = 0;

// Controle de alertas e debounce
int gavetaAlvo = -1;
int proximoDemo = 0;
unsigned long inicioEstado = 0;
unsigned long ultimoBip = 0;
bool estadoBuzzer = false;
int ultimaGavetaLida = 0;
int ultimoMinutoVerificado = -1;
String msgLinha1 = "";
String msgLinha2 = "";

// Constantes da malha divisora (Vcc = 3.30V, R0 = 1000 ohms)
const float VCC = 3.30;
const float R0  = 1000.0;
const unsigned long JANELA_ESQUECIMENTO_MS = 25000; // 25s para facilitar testes/banca

// ---------------- CONTROLE DO BUZZER ----------------
void tocarBuzzer(bool ligar, int freq = 2000) {
  if (MODO_WOKWI) {
    if (ligar) tone(PIN_BUZZER, freq);
    else noTone(PIN_BUZZER);
  } else {
    digitalWrite(PIN_BUZZER, ligar ? HIGH : LOW);
  }
}

void apagarLeds() {
  for (int i = 0; i < 4; i++) digitalWrite(PIN_LEDS[i], LOW);
}

// ---------------- LEITURA DO DIVISOR DE TENSAO (A0 -> D34) ----------------
// Retorna: 0 = repouso | 1..4 = gaveta | 99 = abertura simultanea
int lerGavetas(float &vOut, int &adcBruto) {
  long soma = 0;
  for (int i = 0; i < 8; i++) soma += analogRead(PIN_GAVETAS);
  adcBruto = soma / 8;

  // No Wokwi e no ESP32 real, analogReadMilliVolts ja compensa a curva do ADC
  vOut = analogReadMilliVolts(PIN_GAVETAS) / 1000.0;
  if (MODO_WOKWI) vOut = (adcBruto / 4095.0) * VCC;

  if (vOut < 0.15) return 0;
  if (vOut < 0.48) return 4;   // 0.30V (R4 = 10k)
  if (vOut < 0.88) return 3;   // 0.66V (R3 = 4k)
  if (vOut < 1.38) return 2;   // 1.10V (R2 = 2k)
  if (vOut < 1.82) return 1;   // 1.65V (R1 = 1k)
  return 99;                   // >= 1.82V (S1 || S2 = 1.98V -> simultaneo)
}

// ---------------- EXIBICAO NO OLED 128x64 ----------------
void atualizarOLED() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  char relogio[10];
  snprintf(relogio, sizeof(relogio), "%02d:%02d:%02d", horaAtual, minutoAtual, segundoAtual);

  if (estadoAtual == STANDBY) {
    display.setTextSize(2);
    display.setCursor(16, 4);
    display.print(relogio);
    display.drawLine(0, 24, 128, 24, SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 32);
    display.println("MedBox: Tudo certo :)");
    display.setCursor(0, 48);
    display.println("WiFi: MedBox_UFPA");
  }
  else if (estadoAtual == ALERTA_HORA) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("HORA DO REMEDIO! ");
    display.println(relogio);
    display.drawLine(0, 11, 128, 11, SSD1306_WHITE);

    display.setTextSize(1);
    display.setCursor(0, 18);
    display.println(meds[gavetaAlvo].nome);
    display.setCursor(0, 32);
    display.printf("Tomar: %d comprim.", meds[gavetaAlvo].dose);

    display.setTextSize(2);
    display.setCursor(0, 47);
    display.print(CORES[gavetaAlvo]);
  }
  else if (estadoAtual == CONFIRMADO) {
    display.setTextSize(2);
    display.setCursor(6, 4);
    display.println("MUITO BEM!");
    display.setTextSize(1);
    display.setCursor(0, 28);
    display.println(msgLinha1);
    display.setCursor(0, 44);
    display.println(msgLinha2);
  }
  else if (estadoAtual == ERRO_REPETICAO) {
    display.setTextSize(2);
    display.setCursor(18, 2);
    display.println("PERIGO!");
    display.setTextSize(1);
    display.setCursor(0, 26);
    display.println(msgLinha1);
    display.setCursor(0, 42);
    display.println(msgLinha2);
  }
  else if (estadoAtual == ESQUECIMENTO) {
    display.setTextSize(1);
    display.setCursor(0, 4);
    display.println("ALERTA ESQUECIMENTO!");
    display.drawLine(0, 16, 128, 16, SSD1306_WHITE);
    display.setCursor(0, 24);
    display.println(meds[gavetaAlvo].nome);
    display.setCursor(0, 40);
    display.println("Dose nao tomada!");
    display.setCursor(0, 52);
    display.printf("Aperte %s", CORES[gavetaAlvo]);
  }

  display.display();
}

// ---------------- DISPARAR ALERTA ----------------
void iniciarAlerta(int idx) {
  if (idx < 0 || idx > 3) return;
  if (meds[idx].dosesRestantes <= 0) {
    estadoAtual = CONFIRMADO;
    msgLinha1 = meds[idx].nome;
    msgLinha2 = "FIM DA ROTINA!";
    inicioEstado = millis();
    atualizarOLED();
    return;
  }
  gavetaAlvo = idx;
  estadoAtual = ALERTA_HORA;
  inicioEstado = millis();
  apagarLeds();
  digitalWrite(PIN_LEDS[idx], HIGH);
  atualizarOLED();
  Serial.printf("[ALERTA] Hora de tomar G%d: %s (%d comp.)\n",
                idx + 1, meds[idx].nome.c_str(), meds[idx].dose);
}

// ---------------- PAGINA WEB LOCAL (CADASTRO + CONTROLE) ----------------
void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>MedBox UFPA</title>"
                "<style>body{font-family:sans-serif;background:#121318;color:#eaeaf0;padding:14px;max-width:520px;margin:auto}"
                ".card{background:#1c1e26;border-radius:10px;padding:12px;margin:10px 0}"
                "input{width:100%;padding:6px;margin:4px 0;background:#2a2d3a;color:#fff;border:1px solid #444;border-radius:6px;box-sizing:border-box}"
                "button,a.btn{display:inline-block;padding:8px 12px;margin:4px 2px;border:none;border-radius:6px;background:#7c9ef8;color:#111;font-weight:bold;text-decoration:none;cursor:pointer}"
                ".warn{background:#f5b971}.ok{background:#8be9a8}</style></head><body>";
  html += "<h2>MedBox - Painel de Cadastro</h2>";
  html += "<div class='card'><b>Relogio:</b> " + String(horaAtual) + ":" + (minutoAtual < 10 ? "0" : "") + String(minutoAtual);
  html += "<br><button class='ok' onclick='syncHora()'>Sincronizar Hora do Celular</button>";
  html += "<a class='btn warn' href='/reset'>Resetar Ciclo do Dia</a></div>";

  for (int i = 0; i < 4; i++) {
    html += "<div class='card'><form action='/save' method='GET'>";
    html += "<input type='hidden' name='id' value='" + String(i) + "'>";
    html += "<b>Gaveta " + String(i + 1) + " (" + String(CORES[i]) + ")</b>";
    html += " | Esq.: " + String(meds[i].esquecimentos);
    html += "<input name='nome' value='" + meds[i].nome + "' placeholder='Medicamento'>";
    html += "Hora:<input type='number' name='h' min='0' max='23' value='" + String(meds[i].hora) + "'>";
    html += "Min:<input type='number' name='m' min='0' max='59' value='" + String(meds[i].minuto) + "'>";
    html += "Dose:<input type='number' name='d' min='1' max='5' value='" + String(meds[i].dose) + "'>";
    html += "Estoque:<input type='number' name='e' min='0' max='99' value='" + String(meds[i].estoque) + "'>";
    html += "Doses Tratamento:<input type='number' name='r' min='0' max='99' value='" + String(meds[i].dosesRestantes) + "'>";
    html += "<button type='submit'>Salvar G" + String(i + 1) + "</button>";
    html += "<a class='btn warn' href='/test?id=" + String(i) + "'>Testar Alarme</a></form></div>";
  }
  html += "<script>function syncHora(){const d=new Date();location.href='/time?h='+d.getHours()+'&m='+d.getMinutes()+'&s='+d.getSeconds();}</script>";
  html += "</body></html>";
  server.send(200, "text/html", html);
}

void handleSave() {
  int i = server.arg("id").toInt();
  if (i >= 0 && i < 4) {
    meds[i].nome           = server.arg("nome");
    meds[i].hora           = server.arg("h").toInt();
    meds[i].minuto         = server.arg("m").toInt();
    meds[i].dose           = server.arg("d").toInt();
    meds[i].estoque        = server.arg("e").toInt();
    meds[i].dosesRestantes = server.arg("r").toInt();
    meds[i].tomadoNoCiclo  = false;
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTest() {
  int i = server.arg("id").toInt();
  iniciarAlerta(i);
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTime() {
  horaAtual    = server.arg("h").toInt();
  minutoAtual  = server.arg("m").toInt();
  segundoAtual = server.arg("s").toInt();
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleReset() {
  for (int i = 0; i < 4; i++) meds[i].tomadoNoCiclo = false;
  estadoAtual = STANDBY;
  apagarLeds();
  tocarBuzzer(false);
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

// ---------------- SETUP ----------------
void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  for (int i = 0; i < 4; i++) {
    pinMode(PIN_LEDS[i], OUTPUT);
    digitalWrite(PIN_LEDS[i], LOW);
  }
  pinMode(PIN_BUZZER, OUTPUT);
  tocarBuzzer(false);
  pinMode(PIN_BTN_DEMO, INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  if (!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    Serial.println("Erro ao iniciar OLED SSD1306 (0x3C)!");
  }

  // Cria rede Wi-Fi propria (dispensa internet na apresentacao)
  WiFi.softAP("MedBox_UFPA", "12345678");
  server.on("/", handleRoot);
  server.on("/save", handleSave);
  server.on("/test", handleTest);
  server.on("/time", handleTime);
  server.on("/reset", handleReset);
  server.begin();

  Serial.println("=== MEDBOX ESP32 INICIADO ===");
  Serial.print("Acesse no celular -> WiFi: MedBox_UFPA | IP: ");
  Serial.println(WiFi.softAPIP());
  atualizarOLED();
}

// ---------------- LOOP PRINCIPAL (NAO BLOQUEANTE) ----------------
void loop() {
  server.handleClient();
  unsigned long agora = millis();

  // 1. Atualiza relogio interno (1 Hz)
  if (agora - ultimoTickRelogio >= 1000) {
    ultimoTickRelogio = agora;
    segundoAtual++;
    if (segundoAtual >= 60) {
      segundoAtual = 0;
      minutoAtual++;
      if (minutoAtual >= 60) {
        minutoAtual = 0;
        horaAtual = (horaAtual + 1) % 24;
        if (horaAtual == 0) {
          for (int i = 0; i < 4; i++) meds[i].tomadoNoCiclo = false;
        }
      }
    }
    if (estadoAtual == STANDBY) atualizarOLED();

    // Verifica agendamento automatico
    if (estadoAtual == STANDBY && minutoAtual != ultimoMinutoVerificado) {
      for (int i = 0; i < 4; i++) {
        if (!meds[i].tomadoNoCiclo && meds[i].dosesRestantes > 0 &&
            meds[i].hora == horaAtual && meds[i].minuto == minutoAtual) {
          ultimoMinutoVerificado = minutoAtual;
          iniciarAlerta(i);
          break;
        }
      }
    }
  }

  // 2. Botao DEMO (D13): clique rapido dispara proximo alarme para demonstracao
  static bool demoAntes = HIGH;
  bool demoAgora = digitalRead(PIN_BTN_DEMO);
  if (demoAntes == HIGH && demoAgora == LOW) {
    delay(40);
    if (digitalRead(PIN_BTN_DEMO) == LOW) {
      iniciarAlerta(proximoDemo);
      proximoDemo = (proximoDemo + 1) % 4;
    }
  }
  demoAntes = demoAgora;

  // 3. Leitura continua do Divisor de Tensao (D34)
  float vOut = 0;
  int adcVal = 0;
  int gaveta = lerGavetas(vOut, adcVal);

  if (gaveta != 0 && ultimaGavetaLida == 0) {
    // Telemetria eletrica no Serial Monitor (para tabelas do Relatorio 3)
    float i_mA = (vOut / R0) * 1000.0;
    float p_mW = vOut * i_mA;
    Serial.printf("[ADC D34] Gaveta=%d | ADC=%d | Vout=%.2fV | Ik=%.2fmA | P_R0=%.2fmW\n",
                  gaveta, adcVal, vOut, i_mA, p_mW);

    if (gaveta == 99) {
      // Abertura simultanea (S1 || S2)
      estadoAtual = ERRO_REPETICAO;
      msgLinha1 = "2 GAVETAS ABERTAS!";
      msgLinha2 = "Vout=" + String(vOut, 2) + "V (Erro)";
      inicioEstado = agora;
      atualizarOLED();
    }
    else if (estadoAtual == ALERTA_HORA || estadoAtual == ESQUECIMENTO) {
      int idx = gaveta - 1;
      if (idx == gavetaAlvo) {
        // Confirmacao valida da retirada
        apagarLeds();
        tocarBuzzer(false);
        meds[idx].tomadoNoCiclo = true;
        meds[idx].estoque = max(0, meds[idx].estoque - meds[idx].dose);
        meds[idx].dosesRestantes = max(0, meds[idx].dosesRestantes - 1);

        msgLinha1 = "Vout=" + String(vOut, 2) + "V | Est:" + String(meds[idx].estoque);
        if (meds[idx].dosesRestantes == 0) {
          msgLinha2 = "FIM DA ROTINA!";
        } else if (meds[idx].estoque == 0) {
          msgLinha2 = "ALERTA: SEM ESTOQUE!";
        } else if (meds[idx].estoque <= 2) {
          msgLinha2 = "ESTOQUE BAIXO! (" + String(meds[idx].estoque) + ")";
        } else {
          msgLinha2 = "Tomou " + String(meds[idx].dose) + " comprim.";
        }
        estadoAtual = CONFIRMADO;
        inicioEstado = agora;
        atualizarOLED();
      } else {
        // Gaveta errada durante alarme
        estadoAtual = ERRO_REPETICAO;
        msgLinha1 = "GAVETA ERRADA!";
        msgLinha2 = "Abra " + String(CORES[gavetaAlvo]);
        inicioEstado = agora;
        atualizarOLED();
      }
    }
    else if (estadoAtual == STANDBY) {
      // Abertura fora do horario ou repeticao indevida
      int idx = gaveta - 1;
      estadoAtual = ERRO_REPETICAO;
      msgLinha1 = meds[idx].tomadoNoCiclo ? "DOSE JA TOMADA!" : "FORA DO HORARIO!";
      msgLinha2 = meds[idx].nome + " (" + String(vOut, 2) + "V)";
      inicioEstado = agora;
      atualizarOLED();
    }
  }
  ultimaGavetaLida = gaveta;

  // 4. Padroes sonoros e timeouts de cada estado
  if (estadoAtual == ALERTA_HORA) {
    if (agora - ultimoBip >= 500) {
      ultimoBip = agora;
      estadoBuzzer = !estadoBuzzer;
      tocarBuzzer(estadoBuzzer, 2000);
    }
    if (agora - inicioEstado >= JANELA_ESQUECIMENTO_MS) {
      meds[gavetaAlvo].esquecimentos++;
      estadoAtual = ESQUECIMENTO;
      atualizarOLED();
      Serial.printf("[ESQUECIMENTO] G%d nao tomada! Total=%d\n",
                    gavetaAlvo + 1, meds[gavetaAlvo].esquecimentos);
    }
  }
  else if (estadoAtual == ESQUECIMENTO) {
    if (agora - ultimoBip >= 200) { // Bip rapido de urgencia
      ultimoBip = agora;
      estadoBuzzer = !estadoBuzzer;
      tocarBuzzer(estadoBuzzer, 2800);
    }
  }
  else if (estadoAtual == ERRO_REPETICAO) {
    tocarBuzzer(true, 1000); // Som continuo de advertencia
    if (agora - inicioEstado >= 3500) {
      tocarBuzzer(false);
      estadoAtual = (gavetaAlvo != -1 && !meds[gavetaAlvo].tomadoNoCiclo) ? ALERTA_HORA : STANDBY;
      atualizarOLED();
    }
  }
  else if (estadoAtual == CONFIRMADO) {
    tocarBuzzer(false);
    if (agora - inicioEstado >= 4500) {
      gavetaAlvo = -1;
      estadoAtual = STANDBY;
      atualizarOLED();
    }
  }
}