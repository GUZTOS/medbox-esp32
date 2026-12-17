#include <Wire.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// ================= CONFIGURACOES RAPIDAS =================
// true  = 1o clique em OK silencia o buzzer e pede conferencia visual; 2o clique apaga o LED e confirma
// false = 1o clique em OK ja apaga o LED, silencia o buzzer e confirma direto
#define CONFIRMACAO_DUPLA true

// Minutos sem uso para entrar sozinho no Modo Suspensao (0 = desativa automatico, usa so pelo site)
#define AUTO_SUSPENSAO_MIN 3

// Credenciais de login do painel web local
const char* LOGIN_USER = "admin";
const char* LOGIN_PASS = "1234";

// ================= PINAGEM (ESP32 DevKit V1) =================
#define PIN_SDA    21
#define PIN_SCL    22
#define PIN_BUZZER 27
#define PIN_BTN_OK 13   // Unico botao fisico (INPUT_PULLUP -> ligar no GND)

// 5 Verdes (SEG-SEX / Cx 1-5) + 2 Amarelos (SAB-DOM / Cx 6-7)
const int PIN_LEDS[7] = {32, 33, 25, 26, 14, 19, 18};
const char* DIAS[7]   = {"SEG", "TER", "QUA", "QUI", "SEX", "SAB", "DOM"};
const char* COR_LED[7]= {"VERDE", "VERDE", "VERDE", "VERDE", "VERDE", "AMARELO", "AMARELO"};

// Limite fisico recomendado por caixa conforme tamanho do comprimido
const int CAPACIDADE_TAM[3] = {10, 6, 3};
const char* NOME_TAM[3]     = {"Pequeno", "Medio", "Grande/Caps."};

Adafruit_SSD1306 display(128, 64, &Wire, -1);
WebServer server(80);
bool oledOk      = false;
bool sessaoAtiva = false;
bool wifiAtivo   = false;

// ================= MODOS DE OPERACAO =================
// 0 = Modo Semanal | 1 = Modo Horarios Personalizados
int modoOperacao = 0;

struct Caixa {
  String nome;
  int hora;
  int minuto;
  int dose;             // comprimidos por tomada
  int estoque;          // comprimidos colocados na caixa
  int tamanho;          // 0=Pequeno, 1=Medio, 2=Grande
  int dosesRestantes;   // total de tomadas ate fim da rotina
  bool tomadoNoCiclo;
  int esquecimentos;
};

Caixa caixas[7] = {
  {"Losartana 50mg",  8,  0, 1, 8, 0, 7, false, 0}, // Cx 1 / SEG (Verde)
  {"Losartana 50mg",  8,  0, 1, 8, 0, 7, false, 0}, // Cx 2 / TER (Verde)
  {"Metformina 500", 12,  0, 1, 5, 1, 5, false, 0}, // Cx 3 / QUA (Verde)
  {"Sinvastat. 20",  20,  0, 1, 2, 0, 4, false, 0}, // Cx 4 / QUI (Verde - estoque baixo)
  {"AAS Infantil",   14,  0, 1, 5, 0, 1, false, 0}, // Cx 5 / SEX (Verde - ultima dose)
  {"Vitamina D",      9,  0, 1, 3, 2, 4, false, 0}, // Cx 6 / SAB (Amarelo - capsula)
  {"Vitamina D",      9,  0, 1, 3, 2, 4, false, 0}  // Cx 7 / DOM (Amarelo - capsula)
};

// ================= MAQUINA DE ESTADOS =================
enum Estado { STANDBY, SUSPENSAO, ALERTA_HORA, CONFERENCIA_VISUAL, CONFIRMADO, REPETICAO, ESQUECIMENTO };
Estado estadoAtual = STANDBY;

// Relogio interno (continua rodando mesmo em SUSPENSAO)
int diaAtual     = 3; // 0=SEG .. 6=DOM
int horaAtual    = 8;
int minutoAtual  = 0;
int segundoAtual = 0;
unsigned long ultimoTickRelogio = 0;
int ultimoMinutoVerificado = -1;

// Controle dos alertas e energia
int caixaAlvo = 0;
int proxDemo  = 0;
unsigned long inicioEstado     = 0;
unsigned long ultimoPisca      = 0;
unsigned long ultimaAtividade  = 0;
unsigned long tempoAgendarSusp = 0;
bool estadoPisca               = false;
bool agendarSuspensao          = false;

// Temporizacoes (ms)
const unsigned long DURACAO_PISCA_MS       = 6000;  // 6 segundos piscando + buzzer sincronizado
const unsigned long INTERVALO_PISCA_MS     = 300;   // Ritmo sincronizado nos 6 primeiros segundos
const unsigned long CICLO_LEMBRETE_SUAVE   = 4500;  // Apos 6s: bip-bip suave a cada 4,5 segundos
const unsigned long TIMEOUT_CONFERENCIA_MS = 15000; // Volta ao lembrete se nao confirmar em 15s
const unsigned long JANELA_ESQUECIMENTO_MS = 60000; // 60s sem confirmar -> registra esquecimento

String msg1 = "";
String msg2 = "";

// ================= AUXILIARES E GESTAO DE ENERGIA =================
String labelCaixa(int idx) {
  if (modoOperacao == 0) return String(DIAS[idx]);
  return "CX " + String(idx + 1);
}

void apagarTodosLeds() {
  for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], LOW);
}

void pararSinais() {
  digitalWrite(PIN_BUZZER, LOW);
  apagarTodosLeds();
}

void iniciarWiFiAP() {
  if (wifiAtivo) return;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("MedBox_UFPA", "12345678");
  WiFi.setTxPower(WIFI_POWER_8_5dBm); // Potencia reduzida p/ uso proximo (esquenta bem menos)
  server.begin();
  wifiAtivo = true;
}

void entrarSuspensao() {
  if (estadoAtual == SUSPENSAO) return;
  pararSinais();
  agendarSuspensao = false;
  estadoAtual = SUSPENSAO;

  if (oledOk) {
    display.clearDisplay();
    display.display();
    display.ssd1306_command(SSD1306_DISPLAYOFF); // Apaga fisicamente o painel OLED
  }

  if (wifiAtivo) {
    server.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF); // Desliga o radio Wi-Fi (maior fonte de calor)
    wifiAtivo = false;
  }

  setCpuFrequencyMhz(40); // Reduz CPU p/ 40 MHz mantendo relogio e alarmes ativos
  Serial.println("[ECO] Modo Suspensao ativado (40 MHz | OLED e WiFi OFF).");
}

void acordarSistema() {
  if (getCpuFrequencyMhz() < 80) {
    setCpuFrequencyMhz(80); // 80 MHz e o ponto ideal: Wi-Fi estavel e baixa temperatura
  }
  if (oledOk) {
    display.ssd1306_command(SSD1306_DISPLAYON);
  }
  if (!wifiAtivo) {
    iniciarWiFiAP();
  }
  ultimaAtividade = millis();
  Serial.println("[ECO] Sistema acordado (80 MHz | OLED e WiFi ON).");
}

int encontrarProximaCaixa() {
  if (modoOperacao == 0) return diaAtual;
  int agoraMin = horaAtual * 60 + minutoAtual;
  int melhor = 0;
  int menorDiff = 24 * 60 + 1;
  for (int i = 0; i < 7; i++) {
    if (caixas[i].dosesRestantes <= 0) continue;
    int alvoMin = caixas[i].hora * 60 + caixas[i].minuto;
    int diff = alvoMin - agoraMin;
    if (diff < 0) diff += 24 * 60;
    if (diff < menorDiff) {
      menorDiff = diff;
      melhor = i;
    }
  }
  return melhor;
}

// ================= DISPLAY OLED 128x64 =================
void atualizarOLED() {
  if (!oledOk || estadoAtual == SUSPENSAO) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  char relogio[10];
  snprintf(relogio, sizeof(relogio), "%02d:%02d:%02d", horaAtual, minutoAtual, segundoAtual);

  if (estadoAtual == STANDBY) {
    int prox = encontrarProximaCaixa();
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.printf("%s %s [%s]", DIAS[diaAtual], relogio, modoOperacao == 0 ? "SEM" : "HOR");
    display.drawLine(0, 11, 128, 11, SSD1306_WHITE);

    display.setCursor(0, 16);
    display.printf("Prox: %s (%02d:%02d)", labelCaixa(prox).c_str(),
                   caixas[prox].hora, caixas[prox].minuto);
    display.setCursor(0, 29);
    display.println(caixas[prox].nome);
    display.setCursor(0, 41);
    display.printf("Dose:%d | Est:%d", caixas[prox].dose, caixas[prox].estoque);
    display.setCursor(0, 54);
    display.print("WiFi: MedBox_UFPA");
  }
  else if (estadoAtual == ALERTA_HORA) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.printf("HORA DO REMEDIO! %02d:%02d", horaAtual, minutoAtual);
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setCursor(0, 15);
    display.println(caixas[caixaAlvo].nome);

    display.setTextSize(2);
    display.setCursor(0, 28);
    display.printf("ABRIR %s", labelCaixa(caixaAlvo).c_str());

    display.setTextSize(1);
    display.setCursor(0, 52);
    display.printf("LED %s | %d comp.", COR_LED[caixaAlvo], caixas[caixaAlvo].dose);
  }
  else if (estadoAtual == CONFERENCIA_VISUAL) {
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("CONFERENCIA DE SEGUR.");
    display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

    display.setCursor(0, 16);
    display.printf("Pegou de %s (%s)?", labelCaixa(caixaAlvo).c_str(), COR_LED[caixaAlvo]);
    display.setCursor(0, 30);
    display.printf("%s (%d comp.)", caixas[caixaAlvo].nome.c_str(), caixas[caixaAlvo].dose);
    display.setCursor(0, 49);
    display.println(">> Aperte OK de novo");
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
    display.println("LEMBRETE: ESQUECIDO!");
    display.drawLine(0, 13, 128, 13, SSD1306_WHITE);
    display.setCursor(0, 20);
    display.println(caixas[caixaAlvo].nome);
    display.setCursor(0, 34);
    display.printf("Abrir %s (LED %s)", labelCaixa(caixaAlvo).c_str(), COR_LED[caixaAlvo]);
    display.setCursor(0, 50);
    display.println("Aperte OK apos tomar");
  }

  display.display();
}

// ================= DISPARO E CONFIRMACAO =================
void iniciarAlarme(int idx) {
  if (idx < 0 || idx > 6) return;
  if (estadoAtual == SUSPENSAO) acordarSistema();

  if (caixas[idx].dosesRestantes <= 0) {
    estadoAtual = CONFIRMADO;
    msg1 = caixas[idx].nome;
    msg2 = "FIM DA ROTINA!";
    inicioEstado = millis();
    atualizarOLED();
    return;
  }

  caixaAlvo       = idx;
  estadoAtual     = ALERTA_HORA;
  inicioEstado    = millis();
  ultimoPisca     = inicioEstado;
  ultimaAtividade = inicioEstado;
  estadoPisca     = true;

  apagarTodosLeds();
  digitalWrite(PIN_LEDS[caixaAlvo], HIGH);
  digitalWrite(PIN_BUZZER, HIGH);

  Serial.printf("[ALARME] %s (%s): %s | %d comp.\n",
                labelCaixa(caixaAlvo).c_str(), COR_LED[caixaAlvo],
                caixas[caixaAlvo].nome.c_str(), caixas[caixaAlvo].dose);
  atualizarOLED();
}

void confirmarDose() {
  pararSinais();
  caixas[caixaAlvo].tomadoNoCiclo = true;
  caixas[caixaAlvo].estoque = max(0, caixas[caixaAlvo].estoque - caixas[caixaAlvo].dose);
  caixas[caixaAlvo].dosesRestantes = max(0, caixas[caixaAlvo].dosesRestantes - 1);

  msg1 = labelCaixa(caixaAlvo) + ": " + caixas[caixaAlvo].nome;
  if (caixas[caixaAlvo].dosesRestantes == 0) {
    msg2 = "FIM DA ROTINA!";
  } else if (caixas[caixaAlvo].estoque == 0) {
    msg2 = "ALERTA: SEM ESTOQUE!";
  } else if (caixas[caixaAlvo].estoque <= 2) {
    msg2 = "ESTOQUE BAIXO (" + String(caixas[caixaAlvo].estoque) + ")";
  } else {
    msg2 = "Restam " + String(caixas[caixaAlvo].estoque) + " comprim.";
  }

  estadoAtual     = CONFIRMADO;
  inicioEstado    = millis();
  ultimaAtividade = inicioEstado;
  Serial.printf("[CONFIRMADO] %s | %s\n", msg1.c_str(), msg2.c_str());
  atualizarOLED();
}

// ================= PAINEL WEB (LOGIN + 2 MODOS + MODO ECO) =================
void handleLoginPage() {
  ultimaAtividade = millis();
  String erro = server.hasArg("err") ? "<p class='err'>Usuario ou senha incorretos.</p>" : "";
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>MedBox Login</title>"
                "<style>body{font-family:system-ui,sans-serif;background:#111318;color:#eceff4;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0;padding:16px;box-sizing:border-box}"
                ".box{background:#1b1e27;border:1px solid #2b3040;border-radius:12px;padding:22px;width:100%;max-width:340px}"
                "h2{margin:0 0 6px;color:#8ab4f8}p.sub{margin:0 0 16px;font-size:13px;color:#9aa3b5}"
                "label{font-size:12px;color:#aeb6c8}input{width:100%;padding:9px;margin:4px 0 12px;background:#262a36;color:#fff;border:1px solid #3c4257;border-radius:6px;box-sizing:border-box}"
                "button{width:100%;padding:10px;border:none;border-radius:6px;background:#81c995;color:#111;font-weight:700;cursor:pointer}"
                ".err{color:#f28b82;font-size:13px;margin:0 0 10px}</style></head><body>"
                "<div class='box'><h2>MedBox UFPA</h2><p class='sub'>Acesso do cuidador / paciente</p>" + erro +
                "<form action='/login' method='POST'>"
                "<label>Usuario</label><input name='u' value='admin' required>"
                "<label>Senha</label><input type='password' name='p' placeholder='1234' required>"
                "<button type='submit'>Entrar no Painel</button></form></div></body></html>";
  server.send(200, "text/html", html);
}

void handleLoginPost() {
  ultimaAtividade = millis();
  if (server.arg("u") == LOGIN_USER && server.arg("p") == LOGIN_PASS) {
    sessaoAtiva = true;
    server.sendHeader("Location", "/");
    server.send(303);
  } else {
    server.sendHeader("Location", "/login?err=1");
    server.send(303);
  }
}

void handleLogout() {
  sessaoAtiva = false;
  server.sendHeader("Location", "/login");
  server.send(303);
}

bool verificarSessao() {
  ultimaAtividade = millis();
  if (!sessaoAtiva) {
    server.sendHeader("Location", "/login");
    server.send(303);
    return false;
  }
  return true;
}

void handleRoot() {
  if (!verificarSessao()) return;

  String html;
  html.reserve(6800);
  html += "<!DOCTYPE html><html><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'>"
          "<title>MedBox Painel</title>"
          "<style>body{font-family:system-ui,sans-serif;background:#111318;color:#eceff4;padding:14px;max-width:560px;margin:auto}"
          ".top{display:flex;justify-content:space-between;align-items:center}"
          ".card{background:#1b1e27;border:1px solid #2b3040;border-radius:10px;padding:12px;margin:10px 0}"
          ".row{display:grid;grid-template-columns:1fr 1fr;gap:8px}"
          "label{font-size:12px;color:#aeb6c8}"
          "input,select{width:100%;padding:7px;margin:3px 0 8px;background:#262a36;color:#fff;border:1px solid #3c4257;border-radius:6px;box-sizing:border-box}"
          "button,a.btn{display:inline-block;padding:8px 11px;margin:4px 4px 0 0;border:none;border-radius:6px;background:#8ab4f8;color:#111;font-weight:600;text-decoration:none;cursor:pointer;font-size:13px}"
          ".ok{background:#81c995}.warn{background:#fdd663}.eco{background:#c58af9}.muted{background:#303647;color:#eceff4}"
          ".tag{font-size:11px;padding:2px 7px;border-radius:4px;margin-left:6px;font-weight:600}"
          ".g{background:#1f3d2b;color:#81c995}.y{background:#423819;color:#fdd663}"
          ".rec{font-size:12px;padding:6px 8px;border-radius:6px;margin:2px 0 8px;background:#222736;color:#a8c7fa}"
          ".rec.over{background:#422727;color:#f28b82}</style></head><body>";

  html += "<div class='top'><h2>MedBox ESP32</h2><a class='btn muted' href='/logout'>Sair</a></div>";

  // Card de relogio, energia e selecao de modo
  html += "<div class='card'><b>Relogio:</b> " + String(DIAS[diaAtual]) + " " +
          (horaAtual < 10 ? "0" : "") + String(horaAtual) + ":" +
          (minutoAtual < 10 ? "0" : "") + String(minutoAtual) +
          "<br><button class='ok' onclick='sync()'>Sincronizar Hora</button>"
          "<a class='btn warn' href='/reset'>Resetar Tomadas</a>"
          "<a class='btn eco' href='/sleep'>Modo Suspensao (Eco)</a>"
          "<hr style='border:0;border-top:1px solid #2b3040;margin:10px 0'>"
          "<b>Modo de Operacao:</b><br>"
          "<a class='btn " + String(modoOperacao == 0 ? "ok" : "muted") + "' href='/mode?m=0'>1. Semanal (SEG-DOM)</a>"
          "<a class='btn " + String(modoOperacao == 1 ? "ok" : "muted") + "' href='/mode?m=1'>2. Horarios Personalizados</a>"
          "<div style='font-size:12px;color:#9aa3b5;margin-top:6px'>" +
          String(modoOperacao == 0
                 ? "Cada caixa corresponde a um dia da semana (1 rotina por dia)."
                 : "As 7 caixas funcionam como 7 horarios personalizados diarios.") +
          "</div></div>";

  // Cards das 7 caixas
  for (int i = 0; i < 7; i++) {
    int lim = CAPACIDADE_TAM[caixas[i].tamanho];
    bool excede = caixas[i].estoque > lim;
    String corClass = (i < 5) ? "g" : "y";
    String corTxt   = (i < 5) ? "LED Verde" : "LED Amarelo";

    html += "<div class='card'><form action='/save' method='GET'>";
    html += "<input type='hidden' name='id' value='" + String(i) + "'>";
    html += "<b>" + labelCaixa(i) + "</b><span class='tag " + corClass + "'>" + corTxt + "</span>";
    html += "<span class='tag' style='background:#2a3042;color:#ccc'>Esq: " + String(caixas[i].esquecimentos) + "</span><br>";

    html += "<label>Medicamento</label><input name='n' value='" + caixas[i].nome + "'>";

    html += "<div class='row'><div><label>Hora</label><input type='number' name='h' min='0' max='23' value='" + String(caixas[i].hora) + "'></div>";
    html += "<div><label>Minuto</label><input type='number' name='m' min='0' max='59' value='" + String(caixas[i].minuto) + "'></div></div>";

    html += "<div class='row'><div><label>Tamanho do Comprimido</label>"
            "<select name='t' id='t" + String(i) + "' onchange='upd(" + String(i) + ")'>"
            "<option value='0'" + String(caixas[i].tamanho == 0 ? " selected" : "") + ">Pequeno (~6mm - ate 10)</option>"
            "<option value='1'" + String(caixas[i].tamanho == 1 ? " selected" : "") + ">Medio (~10mm - ate 6)</option>"
            "<option value='2'" + String(caixas[i].tamanho == 2 ? " selected" : "") + ">Grande/Caps. (~16mm - ate 3)</option>"
            "</select></div>";
    html += "<div><label>Qtd. colocada na caixa</label>"
            "<input type='number' name='e' id='e" + String(i) + "' min='0' max='30' value='" + String(caixas[i].estoque) + "' oninput='upd(" + String(i) + ")'></div></div>";

    html += "<div id='r" + String(i) + "' class='rec" + String(excede ? " over" : "") + "'>" +
            (excede
             ? "Atencao: cabem no maximo " + String(lim) + " comp. (" + String(NOME_TAM[caixas[i].tamanho]) + ") nesta caixa!"
             : "Recomendacao: ate " + String(lim) + " comp. (" + String(NOME_TAM[caixas[i].tamanho]) + ") por caixa.") +
            "</div>";

    html += "<div class='row'><div><label>Dose por tomada</label><input type='number' name='d' min='1' max='5' value='" + String(caixas[i].dose) + "'></div>";
    html += "<div><label>Doses do tratamento</label><input type='number' name='r' min='0' max='99' value='" + String(caixas[i].dosesRestantes) + "'></div></div>";

    html += "<button type='submit'>Salvar " + labelCaixa(i) + "</button>";
    html += "<a class='btn warn' href='/test?id=" + String(i) + "'>Testar Alarme</a></form></div>";
  }

  html += "<script>"
          "const lims=[10,6,3],nms=['Pequeno','Medio','Grande/Caps.'];"
          "function upd(i){"
          "  const t=parseInt(document.getElementById('t'+i).value);"
          "  const e=parseInt(document.getElementById('e'+i).value)||0;"
          "  const b=document.getElementById('r'+i);"
          "  if(e>lims[t]){b.className='rec over';b.textContent='Atencao: cabem no maximo '+lims[t]+' comp. ('+nms[t]+') nesta caixa!';}"
          "  else{b.className='rec';b.textContent='Recomendacao: ate '+lims[t]+' comp. ('+nms[t]+') por caixa.';}"
          "}"
          "function sync(){const d=new Date();const dia=(d.getDay()+6)%7;"
          "  location.href='/time?dia='+dia+'&h='+d.getHours()+'&m='+d.getMinutes()+'&s='+d.getSeconds();}"
          "</script></body></html>";

  server.send(200, "text/html", html);
}

void handleSleep() {
  if (!verificarSessao()) return;
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'>"
                "<title>Modo Suspensao</title>"
                "<style>body{font-family:system-ui,sans-serif;background:#111318;color:#eceff4;display:flex;align-items:center;justify-content:center;min-height:100vh;margin:0;padding:18px;text-align:center}"
                ".box{background:#1b1e27;border:1px solid #2b3040;border-radius:12px;padding:22px;max-width:360px}"
                "h2{color:#c58af9;margin-top:0}p{color:#c4cad8;font-size:14px;line-height:1.5}</style></head><body>"
                "<div class='box'><h2>Modo Suspensao Ativo</h2>"
                "<p>A tela OLED e o Wi-Fi foram desligados para reduzir consumo e temperatura.</p>"
                "<p><b>O relogio e todos os alarmes continuam funcionando normalmente.</b></p>"
                "<p>Para religar o painel, aperte o botao <b>OK</b> no MedBox.</p></div></body></html>";
  server.send(200, "text/html", html);
  agendarSuspensao = true;
  tempoAgendarSusp = millis();
}

void handleMode() {
  if (!verificarSessao()) return;
  modoOperacao = (server.arg("m").toInt() == 1) ? 1 : 0;
  ultimoMinutoVerificado = -1;
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleSave() {
  if (!verificarSessao()) return;
  int i = server.arg("id").toInt();
  if (i >= 0 && i < 7) {
    caixas[i].nome           = server.arg("n");
    caixas[i].hora           = constrain(server.arg("h").toInt(), 0, 23);
    caixas[i].minuto         = constrain(server.arg("m").toInt(), 0, 59);
    caixas[i].tamanho        = constrain(server.arg("t").toInt(), 0, 2);
    caixas[i].estoque        = constrain(server.arg("e").toInt(), 0, 30);
    caixas[i].dose           = constrain(server.arg("d").toInt(), 1, 5);
    caixas[i].dosesRestantes = constrain(server.arg("r").toInt(), 0, 99);
    caixas[i].tomadoNoCiclo  = false;
    atualizarOLED();
  }
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTest() {
  if (!verificarSessao()) return;
  iniciarAlarme(server.arg("id").toInt());
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleTime() {
  if (!verificarSessao()) return;
  diaAtual     = constrain(server.arg("dia").toInt(), 0, 6);
  horaAtual    = constrain(server.arg("h").toInt(), 0, 23);
  minutoAtual  = constrain(server.arg("m").toInt(), 0, 59);
  segundoAtual = constrain(server.arg("s").toInt(), 0, 59);
  ultimoMinutoVerificado = -1;
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

void handleReset() {
  if (!verificarSessao()) return;
  for (int i = 0; i < 7; i++) caixas[i].tomadoNoCiclo = false;
  pararSinais();
  estadoAtual = STANDBY;
  atualizarOLED();
  server.sendHeader("Location", "/");
  server.send(303);
}

// ================= SETUP =================
void setup() {
  setCpuFrequencyMhz(80); // Otimizacao termica: 80 MHz em vez de 240 MHz
  Serial.begin(115200);

  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
  for (int i = 0; i < 7; i++) {
    pinMode(PIN_LEDS[i], OUTPUT);
    digitalWrite(PIN_LEDS[i], LOW);
  }
  pinMode(PIN_BTN_OK, INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C) || display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) {
    oledOk = true;
  } else {
    Serial.println("[AVISO] OLED nao encontrado.");
  }

  server.on("/",       HTTP_GET,  handleRoot);
  server.on("/login",  HTTP_GET,  handleLoginPage);
  server.on("/login",  HTTP_POST, handleLoginPost);
  server.on("/logout", HTTP_GET,  handleLogout);
  server.on("/sleep",  HTTP_GET,  handleSleep);
  server.on("/mode",   HTTP_GET,  handleMode);
  server.on("/save",   HTTP_GET,  handleSave);
  server.on("/test",   HTTP_GET,  handleTest);
  server.on("/time",   HTTP_GET,  handleTime);
  server.on("/reset",  HTTP_GET,  handleReset);
  iniciarWiFiAP();

  ultimaAtividade   = millis();
  ultimoTickRelogio = ultimaAtividade;

  Serial.println("=== MEDBOX OTIMIZADO (80 MHz + MODO ECO) ===");
  Serial.println("WiFi: MedBox_UFPA (12345678) | http://192.168.4.1 | Login: admin/1234");
  atualizarOLED();
}

// ================= LOOP PRINCIPAL =================
void loop() {
  if (wifiAtivo) server.handleClient();
  unsigned long agora = millis();

  // Executa suspensao agendada pelo site apos terminar de enviar a resposta HTTP
  if (agendarSuspensao && (agora - tempoAgendarSusp >= 700)) {
    entrarSuspensao();
  }

  // Suspensao automatica por inatividade (se AUTO_SUSPENSAO_MIN > 0)
  if (AUTO_SUSPENSAO_MIN > 0 && estadoAtual == STANDBY && !agendarSuspensao) {
    if (agora - ultimaAtividade >= (unsigned long)AUTO_SUSPENSAO_MIN * 60000UL) {
      entrarSuspensao();
    }
  }

  // 1. Relogio interno (1 Hz sem deriva) + disparo automatico mesmo em SUSPENSAO
  if (agora - ultimoTickRelogio >= 1000) {
    if (agora - ultimoTickRelogio > 5000) ultimoTickRelogio = agora;
    else ultimoTickRelogio += 1000;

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
          if (modoOperacao == 0) {
            caixas[diaAtual].tomadoNoCiclo = false;
          } else {
            for (int i = 0; i < 7; i++) caixas[i].tomadoNoCiclo = false;
          }
        }
      }
    }
    if (estadoAtual == STANDBY) atualizarOLED();

    if ((estadoAtual == STANDBY || estadoAtual == SUSPENSAO) && minutoAtual != ultimoMinutoVerificado) {
      if (modoOperacao == 0) {
        if (!caixas[diaAtual].tomadoNoCiclo && caixas[diaAtual].dosesRestantes > 0 &&
            caixas[diaAtual].hora == horaAtual && caixas[diaAtual].minuto == minutoAtual) {
          ultimoMinutoVerificado = minutoAtual;
          iniciarAlarme(diaAtual);
        }
      } else {
        for (int i = 0; i < 7; i++) {
          if (!caixas[i].tomadoNoCiclo && caixas[i].dosesRestantes > 0 &&
              caixas[i].hora == horaAtual && caixas[i].minuto == minutoAtual) {
            ultimoMinutoVerificado = minutoAtual;
            iniciarAlarme(i);
            break;
          }
        }
      }
    }
  }

  // 2. Leitura do Botao Unico OK (D13)
  static bool btnPressionado = false;
  static bool longoDisparado = false;
  static unsigned long btnInicio = 0;
  bool leituraOk = digitalRead(PIN_BTN_OK);

  if (leituraOk == LOW && !btnPressionado) {
    btnPressionado = true;
    longoDisparado = false;
    btnInicio = agora;
  } else if (leituraOk == LOW && btnPressionado && !longoDisparado) {
    // Segurar 2s (em Standby ou Suspensao) -> acorda e dispara alarme demo
    if ((estadoAtual == STANDBY || estadoAtual == SUSPENSAO) && (agora - btnInicio >= 2000)) {
      longoDisparado = true;
      iniciarAlarme(proxDemo);
      proxDemo = (proxDemo + 1) % 7;
    }
  } else if (leituraOk == HIGH && btnPressionado) {
    if (!longoDisparado && (agora - btnInicio >= 40)) {
      ultimaAtividade = agora;

      if (estadoAtual == SUSPENSAO) {
        // 1 clique curto acorda o OLED e religa o Wi-Fi
        acordarSistema();
        estadoAtual = STANDBY;
        atualizarOLED();
      }
      else if (estadoAtual == ALERTA_HORA || estadoAtual == ESQUECIMENTO) {
        if (CONFIRMACAO_DUPLA) {
          digitalWrite(PIN_BUZZER, LOW);
          digitalWrite(PIN_LEDS[caixaAlvo], HIGH);
          estadoAtual = CONFERENCIA_VISUAL;
          inicioEstado = agora;
          atualizarOLED();
        } else {
          confirmarDose();
        }
      }
      else if (estadoAtual == CONFERENCIA_VISUAL) {
        confirmarDose();
      }
      else if (estadoAtual == STANDBY) {
        int ref = encontrarProximaCaixa();
        estadoAtual = REPETICAO;
        msg1 = caixas[ref].tomadoNoCiclo ? "DOSE JA TOMADA!" : "FORA DO HORARIO!";
        msg2 = "Aguarde o LED acender.";
        inicioEstado = agora;
        digitalWrite(PIN_BUZZER, HIGH);
        atualizarOLED();
      }
    }
    btnPressionado = false;
  }

  // 3. Execucao dos sinais (LED 6s piscando -> LED fixo + lembrete suave)
  if (estadoAtual == ALERTA_HORA) {
    unsigned long decorrido = agora - inicioEstado;

    if (decorrido < DURACAO_PISCA_MS) {
      if (agora - ultimoPisca >= INTERVALO_PISCA_MS) {
        ultimoPisca = agora;
        estadoPisca = !estadoPisca;
        digitalWrite(PIN_LEDS[caixaAlvo], estadoPisca ? HIGH : LOW);
        digitalWrite(PIN_BUZZER, estadoPisca ? HIGH : LOW);
      }
    } else {
      digitalWrite(PIN_LEDS[caixaAlvo], HIGH);
      unsigned long ciclo = (decorrido - DURACAO_PISCA_MS) % CICLO_LEMBRETE_SUAVE;
      bool bipSuave = (ciclo < 120) || (ciclo >= 240 && ciclo < 360);
      digitalWrite(PIN_BUZZER, bipSuave ? HIGH : LOW);
    }

    if (decorrido >= JANELA_ESQUECIMENTO_MS) {
      caixas[caixaAlvo].esquecimentos++;
      estadoAtual = ESQUECIMENTO;
      atualizarOLED();
    }
  }
  else if (estadoAtual == ESQUECIMENTO) {
    digitalWrite(PIN_LEDS[caixaAlvo], HIGH);
    unsigned long ciclo = agora % 2500;
    bool bipLembrete = (ciclo < 120) || (ciclo >= 240 && ciclo < 360);
    digitalWrite(PIN_BUZZER, bipLembrete ? HIGH : LOW);
  }
  else if (estadoAtual == CONFERENCIA_VISUAL) {
    digitalWrite(PIN_LEDS[caixaAlvo], HIGH);
    digitalWrite(PIN_BUZZER, LOW);
    if (agora - inicioEstado >= TIMEOUT_CONFERENCIA_MS) {
      estadoAtual = ALERTA_HORA;
      inicioEstado = agora - DURACAO_PISCA_MS;
      atualizarOLED();
    }
  }
  else if (estadoAtual == REPETICAO) {
    if (agora - inicioEstado >= 1500) digitalWrite(PIN_BUZZER, LOW);
    if (agora - inicioEstado >= 3000) {
      estadoAtual = STANDBY;
      atualizarOLED();
    }
  }
  else if (estadoAtual == CONFIRMADO) {
    if (agora - inicioEstado >= 4500) {
      estadoAtual = STANDBY;
      ultimaAtividade = agora;
      atualizarOLED();
    }
  }

  // Pausa leve p/ reduzir uso da CPU e dissipacao termica
  delay(estadoAtual == SUSPENSAO ? 50 : 10);
}