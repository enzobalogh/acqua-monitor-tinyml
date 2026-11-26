
/* =========================================================
   ACQUA MONITOR
   Monitoramento de turbidez com TinyML e IoT

   ESP32 + Edge Impulse + LCD I2C + Blynk
   ========================================================= */

// ==================== BLYNK ====================

#define BLYNK_TEMPLATE_ID "TMPL2k3hyAy_u"
#define BLYNK_TEMPLATE_NAME "Monitor de Qualidade da Água"
#define BLYNK_AUTH_TOKEN "4Osxw07uclj3eBu7Beao-u7kFOwtC7z6"

#define BLYNK_PRINT Serial

// ==================== BIBLIOTECAS ====================

#include <Acqua_Monitor_inferencing.h>
#include <WiFi.h>
#include <BlynkSimpleEsp32.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ==================== WIFI ====================

char ssid[] = "iPhone de Enzo (2)";
char pass[] = "mac&cheese";

// ==================== CONFIGURACOES ====================

#define SENSOR_TURBIDEZ 34
#define SDA_LCD 25
#define SCL_LCD 26

#define CONFIANCA_MINIMA 0.60f
#define INTERVALO_IOT 5000UL

LiquidCrystal_I2C lcd(0x27, 16, 2);

// ==================== VARIAVEIS ====================

// Vetor de leituras para alimentar o modelo
static float features[EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE];

size_t indiceAmostra = 0;

uint32_t ultimaAmostra = 0;
uint32_t ultimoEnvioIoT = 0;
uint32_t ultimaReconexao = 0;

const uint32_t intervaloAmostra =
    (uint32_t)(EI_CLASSIFIER_INTERVAL_MS * 1000.0f);

bool alertaEnviado = false;
bool resultadoDisponivel = false;

String estado = "Analisando...";
float confianca = 0.0f;
int leituraMedia = 0;

// ==================== EDGE IMPULSE ====================

// Disponibiliza as amostras para o modelo
int raw_feature_get_data(size_t offset,
                         size_t length,
                         float *out_ptr) {

    memcpy(out_ptr,
           features + offset,
           length * sizeof(float));

    return 0;
}

// ==================== DISPLAY LCD ====================

void atualizarLCD() {

    lcd.setCursor(0, 0);
    lcd.print("Agua - Status:  ");

    // Limpa a segunda linha
    lcd.setCursor(0, 1);
    lcd.print("                ");

    lcd.setCursor(0, 1);
    lcd.print(estado);
}

// ==================== COMUNICACAO IOT ====================

void enviarDadosBlynk() {

    if (!Blynk.connected() || !resultadoDisponivel) {
        return;
    }

    // V0: media das leituras ADC
    Blynk.virtualWrite(V0, leituraMedia);

    // V1: classificacao do modelo
    Blynk.virtualWrite(V1, estado);

    // Notifica apenas uma vez por episodio de turbidez
    if (estado == "Agua turva" && !alertaEnviado) {

        Blynk.logEvent(
            "agua_turva",
            "Acqua Monitor: alteracao de turbidez detectada!"
        );

        alertaEnviado = true;

        Serial.println("Alerta enviado ao Blynk.");
    }
}

// ==================== INTELIGENCIA ARTIFICIAL ====================

void executarInferencia() {

    signal_t signal;

    signal.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
    signal.get_data = &raw_feature_get_data;

    ei_impulse_result_t result = {0};

    // Executa o processamento e a rede neural
    EI_IMPULSE_ERROR res = run_classifier(
        &signal,
        &result,
        false
    );

    if (res != EI_IMPULSE_OK) {

        Serial.print("Erro na inferencia: ");
        Serial.println(res);

        estado = "Erro de leitura";
        resultadoDisponivel = false;

        atualizarLCD();
        return;
    }

    // Calcula a media ADC para telemetria
    float soma = 0;

    for (size_t i = 0;
         i < EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
         i++) {

        soma += features[i];
    }

    leituraMedia =
        soma / EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;

    // Identifica a classe com maior probabilidade
    int melhorClasse = 0;

    Serial.println("\n========== INFERENCIA ==========");

    for (size_t i = 0;
         i < EI_CLASSIFIER_LABEL_COUNT;
         i++) {

        Serial.print(result.classification[i].label);
        Serial.print(": ");

        Serial.print(
            result.classification[i].value * 100,
            2
        );

        Serial.println("%");

        if (result.classification[i].value >
            result.classification[melhorClasse].value) {

            melhorClasse = i;
        }
    }

    String label =
        result.classification[melhorClasse].label;

    confianca =
        result.classification[melhorClasse].value;

    // Tratamento da confianca do modelo
    if (confianca < CONFIANCA_MINIMA) {

        estado = "Inconclusivo";

    } else if (label == "sensor-agua-limpa") {

        estado = "Agua limpa";

    } else if (label == "sensor-agua-turva") {

        estado = "Agua turva";

    } else {

        estado = "Inconclusivo";
    }

    // Rearma a notificacao quando a agua volta
    // a ser classificada como limpa
    if (estado == "Agua limpa") {
        alertaEnviado = false;
    }

    resultadoDisponivel = true;

    // Diagnostico pelo monitor serial
    Serial.print("Media ADC: ");
    Serial.println(leituraMedia);

    Serial.print("Classificacao: ");
    Serial.println(estado);

    Serial.print("Confianca: ");
    Serial.print(confianca * 100, 2);
    Serial.println("%");

    Serial.print("Tempo de processamento: ");
    Serial.print(result.timing.dsp);
    Serial.println(" ms");

    Serial.print("Tempo de inferencia: ");
    Serial.print(result.timing.classification);
    Serial.println(" ms");

    Serial.println("================================");

    atualizarLCD();
}

// ==================== CONECTIVIDADE ====================

void gerenciarConexao() {

    if (WiFi.status() == WL_CONNECTED &&
        Blynk.connected()) {

        Blynk.run();
        return;
    }

    // Tenta reconectar a cada 10 segundos
    if (millis() - ultimaReconexao >= 10000UL) {

        ultimaReconexao = millis();

        if (WiFi.status() != WL_CONNECTED) {

            Serial.println("Reconectando WiFi...");
            WiFi.reconnect();

        } else {

            Serial.println("Reconectando Blynk...");
            Blynk.connect(100);
        }
    }
}

// ==================== SETUP ====================

void setup() {

    Serial.begin(115200);

    // Sensor de turbidez
    pinMode(SENSOR_TURBIDEZ, INPUT);
    analogReadResolution(12);

    // Display LCD
    Wire.begin(SDA_LCD, SCL_LCD);

    lcd.init();
    lcd.backlight();

    lcd.setCursor(0, 0);
    lcd.print("Acqua Monitor");

    lcd.setCursor(0, 1);
    lcd.print("Iniciando IA...");

    // Conexao WiFi e Blynk
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, pass);

    Blynk.config(BLYNK_AUTH_TOKEN);

    // Informacoes do modelo
    Serial.println("\nAcqua Monitor - TinyML");

    Serial.print("Quantidade de amostras: ");
    Serial.println(EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE);

    Serial.print("Intervalo de amostragem: ");
    Serial.print(EI_CLASSIFIER_INTERVAL_MS);
    Serial.println(" ms");

    Serial.print("Quantidade de classes: ");
    Serial.println(EI_CLASSIFIER_LABEL_COUNT);

    Serial.println("Classes do modelo:");

    for (size_t i = 0;
         i < EI_CLASSIFIER_LABEL_COUNT;
         i++) {

        Serial.println(
            ei_classifier_inferencing_categories[i]
        );
    }

    ultimaAmostra = micros();
}

// ==================== LOOP PRINCIPAL ====================

void loop() {

    // Mantem a comunicacao IoT ativa
    gerenciarConexao();

    uint32_t agora = micros();

    // Coleta sem utilizar delay()
    if ((uint32_t)(agora - ultimaAmostra) >=
        intervaloAmostra) {

        ultimaAmostra = agora;

        features[indiceAmostra] =
            analogRead(SENSOR_TURBIDEZ);

        indiceAmostra++;

        // Quando a janela estiver completa,
        // executa a rede neural
        if (indiceAmostra >=
            EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE) {

            executarInferencia();

            indiceAmostra = 0;
            ultimaAmostra = micros();
        }
    }

    // Envia os dados ao Blynk a cada 5 segundos
    if (millis() - ultimoEnvioIoT >= INTERVALO_IOT) {

        ultimoEnvioIoT = millis();

        enviarDadosBlynk();
    }
}
