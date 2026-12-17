#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// Mude para false se quiser testar a tela e os LEDs sem o apito do buzzer
#define USAR_BUZZER true

#define PIN_SDA    21
#define PIN_SCL    22
#define PIN_BUZZER 27

const int PIN_LEDS[7] = {32, 33, 25, 26, 14, 19, 18};
const char* DIAS[7]   = {"SEG", "TER", "QUA", "QUI", "SEX", "SAB", "DOM"};

Adafruit_SSD1306 display(128, 64, &Wire, -1);
bool oledOk = false;

void setBuzzer(bool ligar) {
  digitalWrite(PIN_BUZZER, (USAR_BUZZER && ligar) ? HIGH : LOW);
}

void apagarLeds() {
  for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], LOW);
}

// ---------- TELAS DO MEDBOX NO OLED ----------
// Obs: sem acentos para evitar caracteres estranhos na fonte padrao 5x7

void telaStandby(int diaIdx, const char* horaStr, const char* med, int dose, int est) {
  Serial.printf("[TELA] Standby -> %s %s | %s\n", DIAS[diaIdx], horaStr, med);
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.printf("%s  %s", DIAS[diaIdx], horaStr);
  display.drawLine(0, 11, 128, 11, SSD1306_WHITE);

  display.setCursor(0, 16);
  display.printf("Prox. dose (%s):", DIAS[diaIdx]);
  display.setCursor(0, 29);
  display.println(med);
  display.setCursor(0, 41);
  display.printf("Dose: %d | Est: %d", dose, est);
  display.setCursor(0, 54);
  display.print("WiFi: MedBox_UFPA");
  display.display();
}

void telaAlarme(int diaIdx, const char* med, int dose) {
  Serial.printf("[TELA] Alarme -> ABRIR %s | %s (%d comp.)\n", DIAS[diaIdx], med, dose);
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 0);
  display.printf("HORA DO REMEDIO! %s", DIAS[diaIdx]);
  display.drawLine(0, 10, 128, 10, SSD1306_WHITE);

  display.setCursor(0, 16);
  display.println(med);

  display.setTextSize(2);
  display.setCursor(0, 30);
  display.printf("ABRIR %s", DIAS[diaIdx]);

  display.setTextSize(1);
  display.setCursor(0, 53);
  display.printf("Tomar %d comprim.", dose);
  display.display();
}

void telaAviso(const char* titulo, const char* linha1, const char* linha2) {
  Serial.printf("[TELA] %s | %s | %s\n", titulo, linha1, linha2);
  if (!oledOk) return;
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);

  display.setTextSize(2);
  display.setCursor(0, 4);
  display.println(titulo);
  display.drawLine(0, 23, 128, 23, SSD1306_WHITE);

  display.setTextSize(1);
  display.setCursor(0, 31);
  display.println(linha1);
  display.setCursor(0, 47);
  display.println(linha2);
  display.display();
}

// Simula o alarme real: LED piscando + buzzer alternado (0,5s ON / 0,5s OFF)
void simularAlarme(int diaIdx, const char* med, int dose, unsigned long duracaoMs) {
  apagarLeds();
  telaAlarme(diaIdx, med, dose);

  unsigned long inicio = millis();
  unsigned long ultimoLed = inicio;
  unsigned long ultimoBip = inicio;
  bool ledOn = true;
  bool bipOn = true;

  digitalWrite(PIN_LEDS[diaIdx], HIGH);
  setBuzzer(true);

  while (millis() - inicio < duracaoMs) {
    unsigned long agora = millis();

    if (agora - ultimoLed >= 300) { // LED pisca a cada 0,3s
      ultimoLed = agora;
      ledOn = !ledOn;
      digitalWrite(PIN_LEDS[diaIdx], ledOn ? HIGH : LOW);
    }

    if (agora - ultimoBip >= 500) { // Buzzer alternado (0,5s ON / 0,5s OFF)
      ultimoBip = agora;
      bipOn = !bipOn;
      setBuzzer(bipOn);
    }
  }

  setBuzzer(false);
  digitalWrite(PIN_LEDS[diaIdx], LOW);
}

void setup() {
  Serial.begin(115200);
  delay(400);
  Serial.println("\n=== TESTE MEDBOX: OLED + 7 LEDS + BUZZER ===");

  pinMode(PIN_BUZZER, OUTPUT);
  setBuzzer(false);
  for (int i = 0; i < 7; i++) {
    pinMode(PIN_LEDS[i], OUTPUT);
    digitalWrite(PIN_LEDS[i], LOW);
  }

  // Inicia I2C e testa enderecos 0x3C e 0x3D automaticamente
  Wire.begin(PIN_SDA, PIN_SCL);
  if (display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    oledOk = true;
    Serial.println("[OK] OLED SSD1306 iniciado em 0x3C!");
  } else if (display.begin(SSD1306_SWITCHCAPVCC, 0x3D)) {
    oledOk = true;
    Serial.println("[OK] OLED SSD1306 iniciado em 0x3D!");
  } else {
    Serial.println("[ERRO] OLED nao respondeu! Escaneando barramento I2C...");
    int encontrados = 0;
    for (byte addr = 1; addr < 127; addr++) {
      Wire.beginTransmission(addr);
      if (Wire.endTransmission() == 0) {
        Serial.printf(" -> Dispositivo I2C encontrado em 0x%02X\n", addr);
        encontrados++;
      }
    }
    if (encontrados == 0) {
      Serial.println(" -> Nenhum dispositivo I2C encontrado. Confira VCC, GND, SDA (D21) e SCL (D22).");
    }
  }

  // Tela inicial + varredura rapida dos 7 LEDs
  telaAviso("MEDBOX", "UFPA - Untitled", "Testando 7 LEDs...");
  delay(1500);

  for (int i = 0; i < 7; i++) {
    char info[24];
    snprintf(info, sizeof(info), "Pino D%d (%s)", PIN_LEDS[i], i < 5 ? "Semana" : "FimSem");
    telaAviso(DIAS[i], "Testando LED:", info);
    digitalWrite(PIN_LEDS[i], HIGH);
    delay(600);
    digitalWrite(PIN_LEDS[i], LOW);
  }
}

void loop() {
  // 1. Tela de repouso (Standby)
  telaStandby(0, "08:00:00", "Losartana 50mg", 1, 10);
  delay(3500);

  // 2. Alarme completo de dia util (SEG - D32): 8 segundos piscando + buzzer alternado
  simularAlarme(0, "Losartana 50mg", 1, 8000);

  // 3. Tela de confirmacao apos tomar a dose
  telaAviso("MUITO BEM!", "SEG: Losartana 50mg", "Restam 9 comprim.");
  delay(3500);

  // 4. Alarme de fim de semana (SAB - D19): 4 segundos para validacao rapida
  simularAlarme(5, "Vitamina D", 1, 4000);

  // 5. Alerta de estoque baixo
  telaAviso("ESTOQUE!", "SAB: Vitamina D", "Restam apenas 2 comp.");
  delay(3500);

  // 6. Alerta de repeticao indevida (bip continuo curto)
  telaAviso("ATENCAO!", "DOSE JA TOMADA!", "Nao tome de novo.");
  setBuzzer(true);
  delay(1200);
  setBuzzer(false);
  delay(2300);
}