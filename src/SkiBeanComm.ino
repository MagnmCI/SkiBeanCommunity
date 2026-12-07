/*
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/****************************************************************
 * HiBean ESP32 BLE Roaster Control
 * v3.6 Motherboard Fixed Edition by Bear - implement RMT for TX
 ***************************************************************/

#include <Arduino.h>
#include <PID_v1.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "facilities/ble/ble.h"
#include "facilities/led/led.h"
#include "facilities/cmd/cmd.h"
#include "facilities/rx_parser/rx_parser.h"
#include "core/PIDConfig.h"

//-------------------------------------------------------------
// Setup optional features depending on environment build flags
//-------------------------------------------------------------

// ET measurement via CT1780
#ifdef ET_PIN_CT1780
#include "features/et/CT1780Async.h"
CT1780Async CT1780sensor(ET_PIN_CT1780);
#endif

// PWM motor control
#ifdef PWM_ENA_PIN
#include "features/pwm/drum_motor.h"
DrumMotor drumMotor(PWM_ENA_PIN, PWM_IN1_PIN, PWM_IN2_PIN);
#endif

// -----------------------------------------------------------------------------
// Current Sketch and Release Version (for BLE device info)
// -----------------------------------------------------------------------------
String firmWareVersion = String("v1.3.1");

// -----------------------------------------------------------------------------
// Global Bean Temperature Variable
// -----------------------------------------------------------------------------
double temp          = 0.0; // temperature
char CorF = 'C';            // default units

// -----------------------------------------------------------------------------
// Instantiate Parser for read messages from roaster
// -----------------------------------------------------------------------------
RX_Parser rx_parser;

// -----------------------------------------------------------------------------
// Track BLE writes from HiBean
// -----------------------------------------------------------------------------
QueueHandle_t commandQueue; // Holds commands written by Hibean to us

// -----------------------------------------------------------------------------
// Setup PID and Config interface
// -----------------------------------------------------------------------------
double pInput, pOutput;
double pSetpoint = 0.0; // Desired temperature (adjustable on the fly)
int manualHeatLevel = 50;

PIDConfig myPIDConfig;
PID myPID(&pInput, &pOutput, &pSetpoint,
        myPIDConfig.getKp(), myPIDConfig.getKi(), myPIDConfig.getKd(),
        myPIDConfig.getPMode(), DIRECT);  //pid instance with our default values

void setup() {
    Serial.begin(115200);
    ESP_LOGI("setup", "Starting HiBean ESP32 BLE Roaster Control (v3.6 Fixed).");
    delay(1000);

    // Allocate rgbLED rmt channel before we ask for one
    rgbLedWrite(RGB_BUILTIN, 0, 0, 0); 

    // Reset TX pin and initialize RMT hardware transmitter
    gpio_reset_pin((gpio_num_t)TX_PIN);
    setupRMT_TX();

    // Start interrupt-driven temperature pulse parser on RX_PIN
    rx_parser.begin(RX_PIN);

    // Launch dedicated continuous TX background task
    xTaskCreate(roasterTxTask, "RoasterTX", 4096, NULL, 5, NULL);
    ESP_LOGI("RMT", "Running on core %d", xPortGetCoreID());

    // Setup our commandQueue
    commandQueue = xQueueCreate(
        COMMAND_QUEUE_SIZE,
        COMMAND_LENGTH
    );
    configASSERT(commandQueue != nullptr);

    // Start BLE service
    initBLE();

    // Set PID to start in MANUAL mode
    myPID.SetMode(MANUAL);

    // clamp output limits to 0-100(% heat), set sample interval 
    myPID.SetOutputLimits(0.0,myPIDConfig.getMaxPower());
    myPID.SetSampleTime(myPIDConfig.getSampleTime());

    // Ensure heat starts at 0% for safety
    manualHeatLevel = 0;
    handleHEAT(manualHeatLevel);

    #ifdef PWM_ENA_PIN
    if (!drumMotor.begin()) {
        ESP_LOGE("DrumMotor", "Failed to initialize drum motor");
    }
    #endif

    shutdown();
}

void loop() {
    // Safety shutdown on communication timeout
    if (itsbeentoolong()) { 
        shutdown(); 
    }

    // Read and validate incoming temperature frames from the roaster
    if (rx_parser.msgAvailable()) {
        uint8_t msg[7];
        rx_parser.getMessage(msg);

        if(rx_parser.validate(msg)) {
            temp = rx_parser.getTemperature(msg);
        } else {
            ESP_LOGV("loop", "Checksum failed!");
        }
    }

    #ifdef ET_PIN_CT1780
    // acquire new reading from CT sensor if there is one
    CT1780sensor.update();
    #endif

    // Process incoming BLE commands from HiBean
    char msg[COMMAND_LENGTH];
    while (xQueueReceive(commandQueue, msg, 0) == pdTRUE) {
        parseAndExecuteCommands(String(msg));
    }

    // Update PID or manual heat target (non-blocking; updates sendBuffer only)
    handlePIDControl();
    
    // Update status LED
    handleLED();

    // Yield CPU time slice to FreeRTOS scheduler
    vTaskDelay(pdMS_TO_TICKS(1));
}
