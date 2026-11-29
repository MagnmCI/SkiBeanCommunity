/*
 * SkiBeanCommunity - v3.6 RMT Hardware Continuous Stream Edition
 * Modified with Bear's v3.6 Motherboard Fix Logic for ESP32-S3-Zero
 */

#pragma once

#include <Arduino.h>
#include "PID_v1.h"
#include "SkiPIDConfig.h"

// ESP-IDF RMT hardware driver and FreeRTOS task support
#include "driver/rmt_tx.h"
#include "driver/gpio.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// -----------------------------------------------------------------------------
// External variables
// -----------------------------------------------------------------------------
extern double temp;
extern char CorF;
extern PID myPID;
extern PIDConfig myPIDConfig;
extern double pInput, pOutput, pSetpoint;
extern int manualHeatLevel;
void notifyNimBLEClient(const String& message);

// -----------------------------------------------------------------------------
// Timing Constants (Skywalker v3.6 standard hardware pulse timings)
// -----------------------------------------------------------------------------
const int PULSE_ONE        = 1500;
const int PULSE_ZERO       = 650;
const int POST_PULSE_DELAY = 750;
const int START_PULSE      = 7500;
const int START_DELAY      = 3800;

// -----------------------------------------------------------------------------
// Allocate buffers & RMT Hardware Resources
// -----------------------------------------------------------------------------
const int CONTROLLER_LENGTH = 6;   // 6 bytes sent to roaster
uint8_t sendBuffer[CONTROLLER_LENGTH];

enum ControlBytes {
    VENT_BYTE   = 0,
    FILTER_BYTE = 1,
    COOL_BYTE   = 2,
    DRUM_BYTE   = 3,
    HEAT_BYTE   = 4,
    CHECK_BYTE  = 5
};

#define RMT_RESOLUTION_HZ 1000000 // 1MHz clock resolution (1 tick = 1us)
static rmt_channel_handle_t tx_channel = NULL;
static rmt_encoder_handle_t copy_encoder = NULL;
static rmt_symbol_word_t tx_symbols[1 + CONTROLLER_LENGTH * 8];

// -----------------------------------------------------------------------------
// Command Strings
// -----------------------------------------------------------------------------
const String CMD_READ         = "READ";
const String CMD_HEAT         = "OT1";
const String CMD_VENT         = "OT2";
const String CMD_OFF          = "OFF";
const String CMD_DRUM         = "DRUM";
const String CMD_FILTER       = "FILTER";
const String CMD_COOL         = "COOL";
const String CMD_CHAN         = "CHAN";
const String CMD_UNITS        = "UNITS";

// -----------------------------------------------------------------------------
// Forward declarations
// -----------------------------------------------------------------------------
void handleCHAN();
void handleOT1(uint8_t value);
void handleREAD();
void handleHEAT(uint8_t value);
void handleVENT(uint8_t value);
void handleDRUM(uint8_t value);
void handleFILTER(uint8_t value);
void handleCOOL(uint8_t value);
void eStop();
void handlePIDControl();
void setPIDMode(bool usePID);
void setValue(uint8_t* bytePtr, uint8_t value);
void setControlChecksum();

// -----------------------------------------------------------------------------
// Utility Functions
// -----------------------------------------------------------------------------
unsigned long lastEventTime = 0;
const unsigned long LAST_EVENT_TIMEOUT = 10UL * 1000000UL;

bool itsbeentoolong() {
    unsigned long now = micros();
    unsigned long duration = now - lastEventTime;
    return (duration > LAST_EVENT_TIMEOUT);
}

void shutdown() {
    for (int i = 0; i < CONTROLLER_LENGTH; i++) {
        sendBuffer[i] = 0;
    }
    sendBuffer[FILTER_BYTE] = 0; // Byte 1 must be 0x00 during standby/shutdown on v3.6
    setControlChecksum();
}

void setControlChecksum() {
    uint8_t sum = 0;
    for (int i = 0; i < (CONTROLLER_LENGTH - 1); i++) {
        sum += sendBuffer[i];
    }
    sendBuffer[CHECK_BYTE] = sum;
}

void setValue(uint8_t* bytePtr, uint8_t value) {
    *bytePtr = value;
    setControlChecksum();
}

// -----------------------------------------------------------------------------
// RMT Hardware Driver Initialization
// -----------------------------------------------------------------------------
void setupRMT_TX() {
    rmt_tx_channel_config_t tx_config = {
        .gpio_num = (gpio_num_t)TX_PIN,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
        .intr_priority = 0,
        .flags = {
            .invert_out = false,
            .with_dma = false,
            .io_loop_back = false,
            .io_od_mode = false,
            .allow_pd = false,
            .init_level = false
        }
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_config, &tx_channel));

    rmt_copy_encoder_config_t encoder_config = {};
    ESP_ERROR_CHECK(rmt_new_copy_encoder(&encoder_config, &copy_encoder));

    ESP_ERROR_CHECK(rmt_enable(tx_channel));
}

// -----------------------------------------------------------------------------
// Continuous Non-Stop TX Function on Core 0 (v3.6 AC TRIAC & Watchdog Fix)
// -----------------------------------------------------------------------------
void sendRoasterMessageContinuous() {
    uint8_t snapshot[CONTROLLER_LENGTH];
    memcpy(snapshot, sendBuffer, CONTROLLER_LENGTH);

    // Enforce v3.6 AC TRIAC mode lock and anti-dry-burn safety interlocks
    if (snapshot[VENT_BYTE] > 0 || snapshot[HEAT_BYTE] > 0) {
        snapshot[FILTER_BYTE] = 4; // Byte 1 must be 0x04 when heating or venting
        if (snapshot[HEAT_BYTE] > 0) {
            snapshot[DRUM_BYTE] = 100; // Enforce 100% drum rotation when heater is active
            if (snapshot[VENT_BYTE] < 50) {
                snapshot[VENT_BYTE] = 50; // Maintain at least 50% exhaust airflow when heating
            }
        }
    } else {
        snapshot[FILTER_BYTE] = 0; // Standby or cooling-only mode requires Byte 1 = 0x00
    }

    // Calculate 8-bit checksum
    uint8_t sum = 0;
    for (int i = 0; i < (CONTROLLER_LENGTH - 1); i++) {
        sum += snapshot[i];
    }
    snapshot[CHECK_BYTE] = sum;

    int idx = 0;
    // Preamble: Low 7500us, High 3800us
    tx_symbols[idx].val = 0;
    tx_symbols[idx].val |= (START_PULSE & 0x7FFF);
    tx_symbols[idx].val |= (0 << 15);
    tx_symbols[idx].val |= ((START_DELAY & 0x7FFF) << 16);
    tx_symbols[idx].val |= (1U << 31);
    idx++;

    // Data Bits (LSB first: 1 = Low 1500us / 0 = Low 650us, Gap = High 750us)
    for (int i = 0; i < CONTROLLER_LENGTH; i++) {
        for (int j = 0; j < 8; j++) {
            int low_dur = (bitRead(snapshot[i], j) == 1) ? PULSE_ONE : PULSE_ZERO;
            tx_symbols[idx].val = 0;
            tx_symbols[idx].val |= (low_dur & 0x7FFF);
            tx_symbols[idx].val |= (0 << 15);
            tx_symbols[idx].val |= ((POST_PULSE_DELAY & 0x7FFF) << 16);
            tx_symbols[idx].val |= (1U << 31);
            idx++;
        }
    }

    rmt_transmit_config_t tx_conf = {
    .loop_count = 0,
    .flags = {
        .eot_level = 1,
        .queue_nonblocking = false
        }
    };

    if (rmt_transmit(tx_channel, copy_encoder, tx_symbols,
                     idx * sizeof(rmt_symbol_word_t), &tx_conf) == ESP_OK) {
        rmt_tx_wait_all_done(tx_channel, 200); // Wait for the ~90ms frame transmission to complete
    }
}

// Dedicated Core 0 background TX task: eliminates inter-packet gaps (~2ms interval)
void roasterTxTask(void *pvParameters) {
    vTaskDelay(pdMS_TO_TICKS(1000)); // Initial delay for power rail stabilization
    for (;;) {
        sendRoasterMessageContinuous();
        vTaskDelay(pdMS_TO_TICKS(2));   // Keep gap minimal (~2ms) to prevent TRIAC/PWM starvation
    }
}

// -----------------------------------------------------------------------------
// Command handlers (synchronous TX calls removed to prevent blocking)
// -----------------------------------------------------------------------------
void handleCHAN() {
    String message = "# Active channels set to 2100\n";
    notifyNimBLEClient(message);
}

void handleOT1(uint8_t value) {
    if (myPID.GetMode() == MANUAL) {
        manualHeatLevel = constrain(value, 0, 100);
        handleHEAT(manualHeatLevel);
    } else if (myPID.GetMode() == AUTOMATIC) {
        myPIDConfig.setMaxPower(constrain(value, 0, 100));
        myPIDConfig.apply(myPID);
    }
}

void handleREAD() {
    String readMsg = "0," + String(temp, 1) + "," + String(temp, 1) + "," +
                     String(sendBuffer[HEAT_BYTE]) + "," +
                     String(sendBuffer[VENT_BYTE]) + "\n";
    notifyNimBLEClient(readMsg);
    lastEventTime = micros();
}

void handleHEAT(uint8_t value) {
    if (value <= 100) {
        setValue(&sendBuffer[HEAT_BYTE], value);
    }
    lastEventTime = micros();
}

void handleVENT(uint8_t value) {
    if (value <= 100) {
        setValue(&sendBuffer[VENT_BYTE], value);
        if (value == 0) {
            handleFILTER(value);
        } else {
            handleFILTER((int) round(4 - ((value - 1) * 4 / 100.0)));
        }
    }
    lastEventTime = micros();
}

void handleDRUM(uint8_t value) {
    if (value != 0) {
        setValue(&sendBuffer[DRUM_BYTE], 100);
    } else {
        setValue(&sendBuffer[DRUM_BYTE], 0);
    }
    lastEventTime = micros();
}

void handleFILTER(uint8_t value) {
    if (value <= 4) {
        setValue(&sendBuffer[FILTER_BYTE], value);
    }
    lastEventTime = micros();
}

void handleCOOL(uint8_t value) {
    if (value <= 100) {
        setValue(&sendBuffer[COOL_BYTE], value);
        handleFILTER(value > 0 ? 4 : 0);
    }
    lastEventTime = micros();
}

void eStop() {
    ESP_LOGE("SkiCMD", "Emergency Stop Activated! Heater OFF, Vent ON.");
    handleHEAT(0);
    handleVENT(100);
    handleCOOL(100);
}

void handlePIDControl() {
    if (myPID.GetMode() == AUTOMATIC) {
        pInput = temp;
        myPID.Compute();
        int roundedHeat = std::round(pOutput / 5.0) * 5;
        if (sendBuffer[HEAT_BYTE] != roundedHeat) {
            handleHEAT(roundedHeat);
        }
    } else {
        if (sendBuffer[HEAT_BYTE] != manualHeatLevel) {
            handleHEAT(manualHeatLevel);
        }
    }
}

void setPIDMode(bool usePID) {
    if (usePID) {
        myPID.SetMode(AUTOMATIC);
        ESP_LOGI("SkiCMD", "PID mode set to AUTOMATIC");
    } else {
        myPID.SetMode(MANUAL);
        manualHeatLevel = 0;
        handleHEAT(manualHeatLevel);
        ESP_LOGI("SkiCMD", "PID mode set to MANUAL");
    }
}

void parseAndExecuteCommands(String input) {
    input.trim();
    input.toUpperCase();

    int split1 = input.indexOf(';');
    String command = "";
    String param = "";
    String subcommand = "";

    if (split1 >= 0) {
        command = input.substring(0, split1);
        String remainder = input.substring(split1 + 1);
        int split2 = remainder.indexOf(';');

        if (split2 >= 0) {
            subcommand = remainder.substring(0, split2);
            param = remainder.substring(split2 + 1);
        } else {
            param = remainder;
        }
    } else {
        command = input;
    }

    if (command == "PID") {
        if (param == "ON") {
            setPIDMode(true);
        } else if (param == "OFF") {
            setPIDMode(false);
        } else if (subcommand == "SV") {
            double newSetpoint = param.toDouble();
            if (newSetpoint > 0 && newSetpoint <= 300) {
                pSetpoint = newSetpoint;
                ESP_LOGI("SkiCMD", "New Setpoint: %f", pSetpoint);
            }
        } else if (subcommand == "T") {
            double pidTune[3];
            int paramCount = 0;
            while (param.length() > 0) {
                int index = param.indexOf(';');
                if (index == -1) {
                    pidTune[paramCount++] = param.toDouble();
                    break;
                } else {
                    pidTune[paramCount++] = param.substring(0, index).toDouble();
                    param = param.substring(index + 1);
                }
            }
            myPIDConfig.setKp(pidTune[0]);
            myPIDConfig.setKi(pidTune[1]);
            myPIDConfig.setKd(pidTune[2]);
            myPIDConfig.apply(myPID);
        } else if (subcommand == "PM") {
            if (param == "M") {
                myPIDConfig.setPMode(P_ON_M);
            } else {
                myPIDConfig.setPMode(P_ON_E);
            }
            myPIDConfig.apply(myPID);
        } else if (subcommand == "CT") {
            myPIDConfig.setSampleTime(param.toInt());
            myPIDConfig.apply(myPID);
        }
    } else if (command == "OT1") {
        handleOT1(param.toInt());
    } else if (command == "READ") {
        handleREAD();
    } else if (command == "OT2") {
        handleVENT(param.toInt());
    } else if (command == "OFF") {
        shutdown();
    } else if (command == "ESTOP") {
        eStop();
    } else if (command == "DRUM") {
        handleDRUM(param.toInt());
    } else if (command == "FILTER") {
        handleFILTER(param.toInt());
    } else if (command == "COOL") {
        handleCOOL(param.toInt());
    } else if (command == "CHAN") {
        handleCHAN();
    } else if (command == "UNITS") {
        if (split1 >= 0) CorF = input.charAt(split1 + 1);
    }
}
