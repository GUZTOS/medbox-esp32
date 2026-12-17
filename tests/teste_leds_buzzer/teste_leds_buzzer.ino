#define PIN_BUZZER 27

const int PIN_LEDS[7] = {32, 33, 25, 26, 14, 19, 18};
const char* DIAS[7]   = {"SEG", "TER", "QUA", "QUI", "SEX", "SAB", "DOM"};

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

  for (int i = 0; i < 7; i++) {
    pinMode(PIN_LEDS[i], OUTPUT);
    digitalWrite(PIN_LEDS[i], LOW);
  }

  Serial.println("\n=== TESTE: 7 LEDS + BUZZER ===");
}

void loop() {
  // 1. Testa cada LED individualmente (1 segundo cada)
  for (int i = 0; i < 7; i++) {
    Serial.printf("Acendendo LED %d (%s) -> pino D%d\n", i + 1, DIAS[i], PIN_LEDS[i]);
    digitalWrite(PIN_LEDS[i], HIGH);
    delay(1000);
    digitalWrite(PIN_LEDS[i], LOW);
    delay(200);
  }

  // 2. Acende todos os 7 LEDs juntos (verifica brilho e GND comum)
  Serial.println("Todos os 7 LEDs acesos...");
  for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], HIGH);
  delay(1500);
  for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], LOW);
  delay(500);

  // 3. Simula o ritmo do alarme: 3 bipes alternados (0,5s ON / 0,5s OFF) + pisca nos LEDs
  Serial.println("Testando buzzer (D27) em ritmo alternado...");
  for (int b = 0; b < 3; b++) {
    digitalWrite(PIN_BUZZER, HIGH);
    for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], HIGH);
    delay(500);

    digitalWrite(PIN_BUZZER, LOW);
    for (int i = 0; i < 7; i++) digitalWrite(PIN_LEDS[i], LOW);
    delay(500);
  }

  // Pausa em silêncio antes de reiniciar o ciclo
  Serial.println("Pausa de 4s...\n");
  delay(4000);
}