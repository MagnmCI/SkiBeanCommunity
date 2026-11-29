/*
 * HiBean ESP32 BLE Roaster Control
 * v3.6 Motherboard Fixed Edition by Bear
 */

#include <Arduino.h>
#include <PID_v1.h>
#include "../lib/SkiBLE.h"
#include "../lib/SkiLED.h"
#include "../lib/SkiCMD.h"
#include "../lib/SkiPIDConfig.h"
#include "../lib/SkiParser.h"

// -----------------------------------------------------------------------------
// Current Sketch and Release Version
// -----------------------------------------------------------------------------
#define FW_VERSION "v1.2.4-v3.6Fix"
String firmWareVersion = String(FW_VERSION);
String sketchName = String(__FILE__).substring(String(__FILE__).lastIndexOf('/') + 1);

// -----------------------------------------------------------------------------
// Global Bean Temperature Variable
// -----------------------------------------------------------------------------
double temp = 0.0;
char CorF = 'C';

// -----------------------------------------------------------------------------
// Instantiate Parser for read messages from roaster
// -----------------------------------------------------------------------------
SkyRoasterParser roaster;

// -----------------------------------------------------------------------------
// Track BLE writes from HiBean
// -----------------------------------------------------------------------------
std::queue<String> messageQueue;

// -----------------------------------------------------------------------------
// Setup PID and Config interface
// -----------------------------------------------------------------------------
double pInput, pOutput;
double pSetpoint = 0.0;
int manualHeatLevel = 50;

PIDConfig myPIDConfig;
PID myPID(&pInput, &pOutput, &pSetpoint,
          myPIDConfig.getKp(), myPIDConfig.getKi(), myPIDConfig.getKd(),
          myPIDConfig.getPMode(), DIRECT);

void setup() {
    Serial.begin(115200);
    ESP_LOGI("setup", "Starting HiBean ESP32 BLE Roaster Control (v3.6 Fixed).");
    delay(1000);

    // Reset TX pin and initialize RMT hardware transmitter
    gpio_reset_pin((gpio_num_t)TX_PIN);
    setupRMT_TX();

    // Start interrupt-driven temperature pulse parser on RX_PIN
    roaster.begin(RX_PIN);

    // Launch dedicated continuous TX background task on Core 0 (priority 5)
    xTaskCreatePinnedToCore(roasterTxTask, "RoasterTX", 4096, NULL, 5, NULL, 0);

    // Start BLE service
    initBLE();

    // Initialize PID controller
    myPID.SetMode(MANUAL);
    myPID.SetOutputLimits(0.0, myPIDConfig.getMaxPower());
    myPID.SetSampleTime(myPIDConfig.getSampleTime());

    manualHeatLevel = 0;
    handleHEAT(manualHeatLevel);

    shutdown();
}

void loop() {
    // Safety shutdown on communication timeout
    if (itsbeentoolong()) { 
        shutdown(); 
    }

    // Read and validate incoming temperature frames from the roaster
    if (roaster.msgAvailable()) {
        uint8_t msg[7];
        roaster.getMessage(msg);

        if (roaster.validate(msg)) {
            temp = roaster.getTemperature(msg);
        } else {
            ESP_LOGV("loop", "Checksum failed!");
        }
    }

    // Process incoming BLE commands from HiBean
    while (!messageQueue.empty()) {
        String msg = messageQueue.front();
        messageQueue.pop();
        parseAndExecuteCommands(msg);
    }

    // Update PID or manual heat target (non-blocking; updates sendBuffer only)
    handlePIDControl();
    
    // Update status LED
    handleLED();

    // Yield CPU time slice to FreeRTOS scheduler
    vTaskDelay(pdMS_TO_TICKS(1));
}
