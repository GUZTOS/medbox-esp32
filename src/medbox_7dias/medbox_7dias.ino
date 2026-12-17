#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ================= PINAGEM (ESP32 DevKit V1) =================
#define PIN_SDA      21
#define PIN_SCL      22
#define PIN_BUZZER   27

#define PIN_BTN_MENU 16   // Botão 1: MENU / VOLTAR
#define PIN_BTN_NEXT 17   // Botão 2: AVANÇAR / + (Segurar 1,5s = Teste de Alarme)
#define PIN_BTN_OK   13   // Botão 3: CONFIRMAR / PARAR ALARME

const int PIN_LEDS[7] = {32, 33, 25, 26, 14, 19, 18};
const char* DIAS[7]   = {"SEG", "TER", "QUA", "QUI", "SEX", "SAB", "DOM"};

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);
bool oledOk = false;

// ================= DADOS DOS 7 COMPARTIMENTOS =================
struct Gaveta {
  String nome;
  int hora;
  int minuto;
  int dose;             // comprimidos por tomada
  int estoque;          // comprimidos restantes
  int dosesRestantes;   // total de doses ate fim da rotina
  bool tomadoHoje;
  int esquecimentos;
};

Gaveta gavetas[7] = {
  {"Losartana 50mg",  8,  0, 1, 10, 7, false, 0}, // 0: SEG
  {"Losartana 50mg",  8,  0, 1, 10, 7, false, 0}, // 1: TER
  {"Metformina 500", 12,  0, 1,  3, 5, false, 0}, // 2: QUA
  {"Sinvastat. 20",  20,  0, 1,  2, 4, false, 0}, // 3: QUI (estoque baixo)
  {"AAS Infantil",   14,  0, 1,  5, 1, false, 0}, // 4: SEX (ultima dose rotina)
  {"Vitamina D",      9,  0, 1,  8, 4, false, 0}, // 5: SAB (LED amarelo)
  {"Vitamina D",      9,  0, 1,  8, 4, false, 0}  // 6: DOM (LED amarelo)
};

// ================= ESTADOS E TEMPORIZACAO =================
enum Estado { STANDBY, MENU_CADASTRO, ALERTA_HORA, CONFIRMADO, REPETICAO, ESQUECIMENTO };
Estado estadoAtual = STANDBY;

// Relogio interno (sincronizavel pelo celular em 192.168.4.1)
int diaAtual     = 2; // 0=SEG .. 6=DOM (inicia em QUA)
int horaAtual    = 8;
int minutoAtual  = 0;
int segundoAtual = 0;
unsigned long ultimoTickRelogio = 0;
int ultimoMinutoChecado = -1;

// Controle de alertas
int diaAlarme   = 0;
int diaPreview  = 2; // dia exibido na tela Standby
unsigned long inicioEstado   = 0;
unsigned long ultimoBip      = 0;
unsigned long ultimoPiscaLed = 0;
bool estadoBuzzer = false;
bool estadoLed    = false;

const unsigned long DURACAO_PISCA_LED_MS   = 8000;  // LED pisca por 8 segundos
const unsigned long INTERVALO_PISCA_LED_MS = 300;   // Velocidade do pisca do LED
const unsigned long INTERVALO_BIP_MS       = 500;   // Buzzer alternado (0,5s ON / 0,5s OFF)
const unsigned long JANELA_ESQUECIMENTO_MS = 45000; // 45s sem confirmar -> Alerta de esquecimento

// Navegacao do Menu de Cadastro no OLED
int menuDia   = 0;
int menuCampo = 0; // 0=Dia, 1=Hora, 2=Minuto, 3=Dose, 4=Estoque, 5=Salvar

// Mensagens temporarias no OLED
String msg1 = "";
String msg2 = "";

// ================= FUNCOES AUXILIARES =================
void apagarTodosLeds() {
  for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], LOW);
}

void pararAlarme() {
  digitalWrite(PIN_BUZZER, LOW);
  estadoBuzzer = false;
  apagarTodosLeds();
  estadoLed = false;
}

// ================= DESENHO DO OLED =================
void atualizarOLED() {
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  char relogio[10];
  snprintf(relogio, sizeof(relogio), "%02d:%02d:%02d", horaAtual, minutoAtual, segundoAtual);

  if (estadoAtual == STANDBY) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.printf("%s  %s", DIAS[diaAtual], relogio);
    display.drawLine(0, 11, 128, 11, SSD1306_WHITE);

    display.setCursor(0, 16);
    display.printf("Gaveta %s (%02d:%02d)", DIAS[diaPreview],
                   gavetas[diaPreview].hora, gavetas[diaPreview].minuto);
    display.setCursor(0, 29);
    display.println(gavetas[diaPreview].nome);
    display.setCursor(0, 41);
    display.printf("Dose:%d | Est:%d", gavetas[diaPreview].dose, gavetas[diaPreview].estoque);
    display.setCursor(0, 54);
    display.print("WiFi: MedBox_UFPA");
  }
  else if (estadoAtual == MENU_CADASTRO) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("CADASTRO (OK=Prox)");
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setCursor(0, 14);
    display.printf("%sDia: %s  (%s)", menuCampo == 0 ? ">" : " ", DIAS[menuDia],
                   gavetas[menuDia].nome.substring(0, 9).c_str());
    display.setCursor(0, 25);
    display.printf("%sHora: %02d  %sMin: %02d",
                   menuCampo == 1 ? ">" : " ", gavetas[menuDia].hora,
                   menuCampo == 2 ? ">" : " ", gavetas[menuDia].minuto);
    display.setCursor(0, 37);
    display.printf("%sDose: %d   %sEst: %d",
                   menuCampo == 3 ? ">" : " ", gavetas[menuDia].dose,
                   menuCampo == 4 ? ">" : " ", gavetas[menuDia].estoque);
    display.setCursor(0, 52);
    display.printf("%s[ SALVAR E SAIR ]", menuCampo == 5 ? ">" : " ");
  }
  else if (estadoAtual == ALERTA_HORA) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.printf("HORA DO REMEDIO! %s", DIAS[diaAlarme]);
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setTextSize(1);
    display.setCursor(0, 16);
    display.println(gavetas[diaAlarme].nome);
    display.setTextSize(2);
    display.setCursor(0, 30);
    display.printf("ABRIR %s", DIAS[diaAlarme]);
    display.setTextSize(1);
    display.setCursor(0, 53);
    display.printf("Tomar %d comp. [OK]", gavetas[diaAlarme].dose);
  }
  else if (estadoAtual == CONFIRMADO) {
    display.setTextSize(2);
    display.setCursor(6, 4);
    display.println("MUITO BEM!");
    display.setTextSize(1);
    display.setCursor(0, 30);
    display.println(msg1);
    display.setCursor(0, 46);
    display.println(msg2);
  }
  else if (estadoAtual == REPETICAO) {
    display.setTextSize(2);
    display.setCursor(16, 2);
    display.println("ATENCAO!");
    display.setTextSize(1);
    display.setCursor(0, 28);
    display.println(msg1);
    display.setCursor(0, 44);
    display.println(msg2);
  }
  else if (estadoAtual == ESQUECIMENTO) {
    display.setTextSize(1);
    display.setCursor(0, 2);
    display.println("ALERTA ESQUECIMENTO!");
    display.drawLine(0, 13, 128, 13, SSD1306_WHITE);
    display.setCursor(0, 20);
    display.println(gavetas[diaAlarme].nome);
    display.setCursor(0, 34);
    display.printf("Gaveta %s nao tomada", DIAS[diaAlarme]);
    display.setCursor(0, 50);
    display.println("Aperte CONFIRMAR [OK]");
  }

  display.display();
}

// ================= DISPARAR ALARME =================
void iniciarAlarme(int diaIdx) {
  if (diaIdx < 0 || diaIdx > 6) return;
  if (gavetas[diaIdx].dosesRestantes <= 0) {
    estadoAtual = CONFIRMADO;
    msg1 = gavetas[diaIdx].nome;
    msg2 = "FIM DA ROTINA!";
    inicioEstado = millis();
    atualizarOLED();
    return;
  }
  diaAlarme = diaIdx;
  estadoAtual = ALERTA_HORA;
  inicioEstado = millis();
  ultimoBip = inicioEstado;
  ultimoPiscaLed = inicioEstado;

  apagarTodosLeds();
  estadoLed = true;
  digitalWrite(PIN_LEDS[diaAlarme], HIGH);
  estadoBuzzer = true;
  digitalWrite(PIN_BUZZER, HIGH);

  Serial.printf("[ALARME] %s: %s (%d comp.)\n",
                DIAS[diaAlarme], gavetas[diaAlarme].nome.c_str(), gavetas[diaAlarme].dose);
  atualizarOLED();
}

// ================= INTERFACE WEB (WI-FI) =================
void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>MedBox UFPA</title>"
                "<style>body{font-family:system-ui,sans-serif;background:#111318;color:#eceff4;padding:14px;max-width:540px;margin:auto}"
                "h2{margin-bottom:6px}.card{background:#1b1e27;border:1px solid #2b3040;border-radius:10px;padding:12px;margin:10px 0}"
                ".row{display:grid;grid-template-columns:1fr 1fr;gap:8px}label{font-size:12px;color:#aeb6c8}"
                "input{width:100%;padding:7px;margin:3px 0 8px;background:#262a36;color:#fff;border:1px solid #3c4257;border-radius:6px;box-sizing:border-box}"
                "button,a.btn{display:inline-block;padding:8px 12px;margin:4px 4px 0 0;border:none;border-radius:6px;background:#8ab4f8;color:#111;font-weight:600;text-decoration:none;cursor:pointer;font-size:13px}"
                ".ok{background:#81c995}.warn{background:#fdd663}.tag{font-size:11px;padding:2px 6px;border-radius:4px;background:#2a3548;margin-left:6px}</style></head><body>";

  html += "<h2>MedBox - Painel 7 Dias</h2>";
  html += "<div class='card'><b>Hoje:</b> " + String(DIAS[diaAtual]) + " | <b>Hora:</b> " +
          (horaAtual < 10 ? "0" : "") + String(horaAtual) + ":" +
          (minutoAtual < 10 ? "0" : "") + String(minutoAtual) +
          "<br><button class='ok' onclick='sync()'>Sincronizar Hora e Dia</button>"
          "<a class='btn warn' href='/reset'>Resetar Tomadas</a></div>";

  for (int i = 0; i < 7; i++) {
    String corTag = (i < 5) ? "LED Semana" : "LED Fim de Sem.";
    html += "<div class='card'><form action='/save' method='GET'>";
    html += "<input type='hidden' name='id' value='" + String(i) + "'>";
    html += "<b>" + String(DIAS[i]) + "</b><span class='tag'>" + corTag + "</span>";
    html += "<span class='tag'>Esq: " + String(gavetas[i].esquecimentos) + "</span><br>";
    html += "<label>Medicamento</label><input name='n' value='" + gavetas[i].nome + "'>";
    html += "<div class='row'><div><label>Hora</label><input type='number' name='h' min='0' max='23' value='" + String(gavetas[i].hora) + "'></div>";
    html += "<div><label>Minuto</label><input type='number' name='m' min='0' max='59' value='" + String(gavetas[i].minuto) + "'></div></div>";
    html += "<div class='row'><div><label>Dose (comp.)</label><input type='number' name='d' min='1' max='9' value='" + String(gavetas[i].dose) + "'></div>";
    html += "<div><label>Estoque</label><input type='number' name='e' min='0' max='99' value='" + String(gavetas[i].estoque) + "'></div></div>";
    html += "<label>Doses Restantes do Tratamento</label><input type='number' name='r' min='0' max='99' value='" + String(gavetas[i].dosesRestantes) + "'>";
    html += "<button type='submit'>Salvar " + String(DIAS[i]) + "</button>";
    html += "<a class='btn warn' href='/test?id=" + String(i) + "'>Testar Alarme</a></form></div>";
  }

  html += "<script>function sync(){const d=new Date();const dia=(d.getDay()+6)%7;"
          "location.href='/time?dia='+dia+'&h='+d.getHours()+'&m='+d.getMinutes()+'&s='+d.getSeconds();}</script>";
  html += "</body></html>";
  server.send(200, "text/html", html);
}

void handleSave() {
  int i = server.arg("id").toInt();
  if (i >= 0 && i < 7) {
    gavetas[i].nome           = server.arg("n");
    gavetas[i].hora           = constrain(server.arg("h").toInt(), 0, 23);
    gavetas[i].minuto         = constrain(server.arg("m").toInt(), 0, 59);
    gavetas[i].dose           = constrain(server.arg("d").toInt(), 1, 9);
    gavetas[i].estoque        = constrain(server.arg("e").toInt(), 0, 99);
    gavetas[i].dosesRestantes = constrain(server.arg("r").toInt(), 0, 99);
    gavetas[i].tomadoHoje     = false;
    atualizarOLED();
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTest() {
  int i = server.arg("id").toInt();
  iniciarAlarme(i);
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTime() {
  diaAtual     = constrain(server.arg("dia").toInt(), 0, 6);
  diaPreview   = diaAtual;
  horaAtual    = constrain(server.arg("h").toInt(), 0, 23);
  minutoAtual  = constrain(server.arg("m").toInt(), 0, 59);
  segundoAtual = constrain(server.arg("s").toInt(), 0, 59);
  ultimoMinutoChecado = -1;
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleReset() {
  for (int i = 0; i < 7; i++) gavetas[i].tomadoHoje = false;
  pararAlarme();
  estadoAtual = STANDBY;
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

// ================= LEITURA DE BOTOES (COM DEBOUNCE) =================
bool cliqueSimples(int pino, bool &estadoAntes, unsigned long &ultimoDebounce) {
  bool agora = digitalRead(pino);
  if (estadoAntes == HIGH && agora == LOW && (millis() - ultimoDebounce > 220)) {
    ultimoDebounce = millis();
    estadoAntes = LOW;
    return true;
  }
  if (agora == HIGH) estadoAntes = HIGH;
  return false;
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  for (int i = 0; i < 7; i++) {
    pinMode(PIN_LEDS[i], OUTPUT);
    digitalWrite(PIN_LEDS[i], LOW);
  }

  pinMode(PIN_BTN_MENU, INPUT_PULLUP);
  pinMode(PIN_BTN_NEXT, INPUT_PULLUP);
  pinMode(PIN_BTN_OK,   INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledOk = true;
  } else {
    Serial.println("[AVISO] OLED 0x3C nao encontrado.");
  }

  // Rede Wi-Fi propria para cadastro pelo celular
  WiFi.softAP("MedBox_UFPA", "12345678");
  server.on("/",      handleRoot);
  server.on("/save",  handleSave);
  server.on("/test",  handleTest);
  server.on("/time",  handleTime);
  server.on("/reset", handleReset);
  server.begin();

  Serial.println("=== MEDBOX 7 DIAS INICIADO ===");
  Serial.print("WiFi: MedBox_UFPA | IP: ");
  Serial.println(WiFi.softAPIP());
  atualizarOLED();
}

// ================= LOOP PRINCIPAL =================
void loop() {
  server.handleClient();
  unsigned long agora = millis();

  // 1. Relogio interno (1 Hz) + disparo automatico do alarme
  if (agora - ultimoTickRelogio >= 1000) {
    ultimoTickRelogio = agora;
    segundoAtual++;
    if (segundoAtual >= 60) {
      segundoAtual = 0;
      minutoAtual++;
      if (minutoAtual >= 60) {
        minutoAtual = 0;
        horaAtual++;
        if (horaAtual >= 24) {
          horaAtual = 0;
          diaAtual = (diaAtual + 1) % 7;
          diaPreview = diaAtual;
          gavetas[diaAtual].tomadoHoje = false;
        }
      }
    }
    if (estadoAtual == STANDBY) atualizarOLED();

    if (estadoAtual == STANDBY && minutoAtual != ultimoMinutoChecado) {
      if (!gavetas[diaAtual].tomadoHoje &&
          gavetas[diaAtual].dosesRestantes > 0 &&
          gavetas[diaAtual].hora == horaAtual &&
          gavetas[diaAtual].minuto == minutoAtual) {
        ultimoMinutoChecado = minutoAtual;
        iniciarAlarme(diaAtual);
      }
    }
  }

  // 2. Botoes (MENU, AVANCAR, CONFIRMAR)
  static bool stMenu = HIGH, stOk = HIGH;
  static unsigned long dbMenu = 0, dbOk = 0;

  // Botao MENU (D16)
  if (cliqueSimples(PIN_BTN_MENU, stMenu, dbMenu)) {
    if (estadoAtual == STANDBY) {
      menuDia = diaPreview;
      menuCampo = 0;
      estadoAtual = MENU_CADASTRO;
      atualizarOLED();
    } else if (estadoAtual == MENU_CADASTRO) {
      estadoAtual = STANDBY;
      atualizarOLED();
    }
  }

  // Botao AVANCAR / + (D17): clique curto navega | segurar 1,5s dispara alarme demo
  static bool nextPressionado = false;
  static bool nextLongoDisparado = false;
  static unsigned long nextInicio = 0;
  bool nextLeitura = digitalRead(PIN_BTN_NEXT);

  if (nextLeitura == LOW && !nextPressionado) {
    nextPressionado = true;
    nextLongoDisparado = false;
    nextInicio = agora;
  } else if (nextLeitura == LOW && nextPressionado && !nextLongoDisparado) {
    if (estadoAtual == STANDBY && (agora - nextInicio >= 1500)) {
      nextLongoDisparado = true;
      iniciarAlarme(diaPreview); // Atalho de demonstracao na banca
    }
  } else if (nextLeitura == HIGH && nextPressionado) {
    if (!nextLongoDisparado && (agora - nextInicio >= 40)) {
      if (estadoAtual == STANDBY) {
        diaPreview = (diaPreview + 1) % 7;
        atualizarOLED();
      } else if (estadoAtual == MENU_CADASTRO) {
        if (menuCampo == 0) menuDia = (menuDia + 1) % 7;
        else if (menuCampo == 1) gavetas[menuDia].hora    = (gavetas[menuDia].hora + 1) % 24;
        else if (menuCampo == 2) gavetas[menuDia].minuto  = (gavetas[menuDia].minuto + 1) % 60;
        else if (menuCampo == 3) gavetas[menuDia].dose    = (gavetas[menuDia].dose % 5) + 1;
        else if (menuCampo == 4) gavetas[menuDia].estoque = (gavetas[menuDia].estoque + 1) % 31;
        atualizarOLED();
      }
    }
    nextPressionado = false;
  }

  // Botao CONFIRMAR / PARAR (D13)
  if (cliqueSimples(PIN_BTN_OK, stOk, dbOk)) {
    if (estadoAtual == MENU_CADASTRO) {
      menuCampo++;
      if (menuCampo > 5) {
        gavetas[menuDia].tomadoHoje = false;
        estadoAtual = STANDBY;
      }
      atualizarOLED();
    }
    else if (estadoAtual == ALERTA_HORA || estadoAtual == ESQUECIMENTO) {
      pararAlarme();
      gavetas[diaAlarme].tomadoHoje = true;
      gavetas[diaAlarme].estoque = max(0, gavetas[diaAlarme].estoque - gavetas[diaAlarme].dose);
      gavetas[diaAlarme].dosesRestantes = max(0, gavetas[diaAlarme].dosesRestantes - 1);

      msg1 = String(DIAS[diaAlarme]) + ": " + gavetas[diaAlarme].nome;
      if (gavetas[diaAlarme].dosesRestantes == 0) {
        msg2 = "FIM DA ROTINA!";
      } else if (gavetas[diaAlarme].estoque == 0) {
        msg2 = "ALERTA: SEM ESTOQUE!";
      } else if (gavetas[diaAlarme].estoque <= 2) {
        msg2 = "ESTOQUE BAIXO (" + String(gavetas[diaAlarme].estoque) + ")";
      } else {
        msg2 = "Restam " + String(gavetas[diaAlarme].estoque) + " comprim.";
      }
      estadoAtual = CONFIRMADO;
      inicioEstado = agora;
      atualizarOLED();
    }
    else if (estadoAtual == STANDBY) {
      // Alerta de repeticao indevida ou tentativa fora do horario
      estadoAtual = REPETICAO;
      msg1 = gavetas[diaAtual].tomadoHoje ? "DOSE JA TOMADA HOJE!" : "FORA DO HORARIO!";
      msg2 = "Nao tome de novo.";
      inicioEstado = agora;
      digitalWrite(PIN_BUZZER, HIGH); // Aviso sonoro continuo curto
      atualizarOLED();
    }
  }

  // 3. Execucao dos alertas ativos (LED 8s + Buzzer alternado)
  if (estadoAtual == ALERTA_HORA) {
    // LED pisca por 8 segundos; depois fica aceso fixo (troque HIGH por LOW para apagar)
    if (agora - inicioEstado < DURACAO_PISCA_LED_MS) {
      if (agora - ultimoPiscaLed >= INTERVALO_PISCA_LED_MS) {
        ultimoPiscaLed = agora;
        estadoLed = !estadoLed;
        digitalWrite(PIN_LEDS[diaAlarme], estadoLed ? HIGH : LOW);
      }
    } else {
      digitalWrite(PIN_LEDS[diaAlarme], HIGH); // <- Troque para LOW se quiser apagar apos 8s
    }

    // Buzzer alternado (0,5s ligado / 0,5s desligado) ate apertar CONFIRMAR
    if (agora - ultimoBip >= INTERVALO_BIP_MS) {
      ultimoBip = agora;
      estadoBuzzer = !estadoBuzzer;
      digitalWrite(PIN_BUZZER, estadoBuzzer ? HIGH : LOW);
    }

    // Se passar da janela sem confirmar -> Alerta de Esquecimento
    if (agora - inicioEstado >= JANELA_ESQUECIMENTO_MS) {
      gavetas[diaAlarme].esquecimentos++;
      estadoAtual = ESQUECIMENTO;
      atualizarOLED();
    }
  }
  else if (estadoAtual == ESQUECIMENTO) {
    digitalWrite(PIN_LEDS[diaAlarme], HIGH);
    if (agora - ultimoBip >= 250) { // Bip mais rapido de urgencia
      ultimoBip = agora;
      estadoBuzzer = !estadoBuzzer;
      digitalWrite(PIN_BUZZER, estadoBuzzer ? HIGH : LOW);
    }
  }
  else if (estadoAtual == REPETICAO) {
    if (agora - inicioEstado >= 2500) {
      pararAlarme();
      estadoAtual = STANDBY;
      atualizarOLED();
    }
  }
  else if (estadoAtual == CONFIRMADO) {
    if (agora - inicioEstado >= 4500) {
      estadoAtual = STANDBY;
      atualizarOLED();
    }
  }
}