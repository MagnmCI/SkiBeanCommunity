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

// -----------------------------------------------------------------------------
// All HiBean commands TO roaster
// -----------------------------------------------------------------------------
#pragma once
#include "PID_v1.h"
#include "core/PIDConfig.h"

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
// Pull in PWM if we have it
// -----------------------------------------------------------------------------
#ifdef PWM_ENA_PIN
#include "features/pwm/drum_motor.h" 
extern DrumMotor drumMotor;
#endif

// -----------------------------------------------------------------------------
// Pull in ET if we have it
// -----------------------------------------------------------------------------
#ifdef ET_PIN_CT1780
#include "features/et/CT1780Async.h"
extern CT1780Async et_sensor;
#endif

// -----------------------------------------------------------------------------
// Timing Constants (Skywalker v3.6 standard hardware pulse timings)
// -----------------------------------------------------------------------------
const int PULSE_ONE       = 1500;
const int PULSE_ZERO      = 650;
const int POST_PULSE_DELAY= 750;
const int START_PULSE     = 7500;
const int START_DELAY     = 3800;

// -----------------------------------------------------------------------------
// Allocate buffers & RMT Hardware Resources
// -----------------------------------------------------------------------------
const int CONTROLLER_LENGTH = 6;   // 6 bytes sent to roaster
uint8_t sendBuffer[CONTROLLER_LENGTH];

// -----------------------------------------------------------------------------
// Control Byte Indices
// -----------------------------------------------------------------------------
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
// Command Strings(why declared if not used?)
// https://github.com/greencardigan/TC4-shield/blob/master/applications/Artisan/aArtisan/trunk/src/aArtisan/commands.txt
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
    if (myPID.GetMode() == AUTOMATIC) {
        myPID.SetMode(MANUAL);   // Exit PID mode so heater stays off
    }
    manualHeatLevel = 0;         // Prevent handlePIDControl() from restoring previous manual heat

    for (int i = 0; i < CONTROLLER_LENGTH; i++) {
        sendBuffer[i] = 0;
    }
    sendBuffer[FILTER_BYTE] = 0; // Byte 1 must be 0x00 during standby/shutdown on v3.6
    setControlChecksum();

    #ifdef PWM_ENA_PIN
    drumMotor.stop();
    #endif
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
            .init_level = true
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

    // Enforce v3.6 AC TRIAC mode lock
    if (snapshot[VENT_BYTE] > 0 || snapshot[HEAT_BYTE] > 0) {
        snapshot[FILTER_BYTE] = 4; // Byte 1 must be 0x04 when heating or venting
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
        rmt_tx_wait_all_done(tx_channel, 100); // Wait for the ~90ms frame transmission to complete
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
      manualHeatLevel = constrain(value, 0, 100); // Set manual heat level
      handleHEAT(manualHeatLevel); // Apply the new setting
    } else if (myPID.GetMode() == AUTOMATIC) {
      myPIDConfig.setMaxPower(constrain(value, 0, 100));
      myPIDConfig.apply(myPID);
    }
}

void handleREAD() {
    double ET;
    
    #ifdef ET_PIN_CT1780
    ET = et_sensor.getTemperature();
    #else
    ET = temp;
    #endif

    //0: Ambient, 1: ET, 2: BT, 3: heater, 4: fan
    String readMsg = "0," + String(ET, 1) + "," + String(temp, 1) + "," +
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
            handleFILTER((int) round(4-((value-1)*4/100))); //convert 0-100 to inverted 4-1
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

    #ifdef PWM_ENA_PIN
    drumMotor.setSpeed(value);
    #endif

    lastEventTime = micros();
}

void handleFILTER(uint8_t value) {
    if (value <= 4 ) {
        setValue(&sendBuffer[FILTER_BYTE], value); //0 off; 1 fastest -> 4 slowest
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

//PID hControls///
//adjusting the heating power based on PID temperature control
void handlePIDControl() {
    if (myPID.GetMode() == AUTOMATIC) {
        pInput = temp; // give current temperature as input to pid model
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
        myPID.SetMode(AUTOMATIC); // Enable PID
        ESP_LOGI("SkiCMD", "PID mode set to AUTOMATIC");
    } else {
        myPID.SetMode(MANUAL); // Disable PID
        manualHeatLevel = 0;  // Set heat to 0% for safety
        handleHEAT(manualHeatLevel); // Apply the change immediately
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
            setPIDMode(true);  // Enable PID control
        } else if (param == "OFF") {
            setPIDMode(false); // Disable PID control
        } else if (subcommand == "SV") {
            double newSetpoint = param.toDouble();
            if (newSetpoint > 0 && newSetpoint <= 300) {  // Example range check
                pSetpoint = newSetpoint;
                ESP_LOGI("SkiCMD", "New Setpoint: %f", pSetpoint);
            }
        } else if (subcommand == "T") {
            double pidTune[3]; //pp.p;ii.i;dd.d
            int paramCount = 0;
            while(param.length() > 0) {
                int index = param.indexOf(';');
                if (index == -1) { // No delim found
                    pidTune[paramCount++] = param.toDouble(); //remaining string
                    break;
                } else {
                    pidTune[paramCount++] = param.substring(0, index).toDouble(); //grab first
                    param = param.substring(index+1); //trim string
                }
            }
            myPIDConfig.setKp(pidTune[0]);
            myPIDConfig.setKi(pidTune[1]);
            myPIDConfig.setKd(pidTune[2]);
            myPIDConfig.apply(myPID); // apply the pid params to running config
        } else if (subcommand == "PM") {
            ESP_LOGI("SkiCMD", "Setting PMode to: %s", param);
            if (param == "M") {
              myPIDConfig.setPMode(P_ON_M);
              myPIDConfig.apply(myPID); // apply the pid params to running config
            } else {
              myPIDConfig.setPMode(P_ON_E);
              myPIDConfig.apply(myPID); // apply the pid params to running config
            }
        } else if (subcommand == "CT") {
            ESP_LOGI("SkiCMD", "Setting Cycle Time to: %i", param.toInt());
            myPIDConfig.setSampleTime(param.toInt());
            myPIDConfig.apply(myPID);
        }
    } else if (command == "OT1") {  
        ESP_LOGI("SkiCMD", "Setting OT1: %i", param.toInt());
        handleOT1(param.toInt());  // Manual heater control (only in MANUAL mode)
    } else if (command == "READ") {
        handleREAD();
    } else if (command == "OT2") { 
        ESP_LOGI("SkiCMD", "Setting OT2: %i", param.toInt()); 
        handleVENT(param.toInt());  // Set fan duty
    } else if (command == "OFF") {  
        shutdown();  // Shut down system
    } else if (command == "ESTOP") {  
        eStop();  // Emergency stop (heater = 0, vent = 100)
    } else if (command == "DRUM") {  
        ESP_LOGI("SkiCMD", "Setting Drum: %i", param.toInt()); 
        handleDRUM(param.toInt());  // Start/stop the drum
    } else if (command == "FILTER") { 
        ESP_LOGI("SkiCMD", "Setting Filter: %i", param.toInt());
        handleFILTER(param.toInt());  // Turn on/off filter fan
    } else if (command == "COOL") {  
        ESP_LOGI("SkiCMD", "Setting Cool: %i", param.toInt());  
        handleCOOL(param.toInt());  // Cool the beans
    } else if (command == "CHAN") {  
        handleCHAN();  // Handle TC4 init message
    } else if (command == "UNITS") {  
        if (split1 >= 0) CorF = input.charAt(split1 + 1);  // Set temperature units
    }
}