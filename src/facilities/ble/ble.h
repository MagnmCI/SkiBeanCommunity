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

#include <NimBLEDevice.h>
#include <string>   // for std::string
#include "core/PIDConfig.h"
#include "facilities/cmd/cmd.h"

// -----------------------------------------------------------------------------
// NimBLE UUIDs for Hibean roaster Control writes and notifies
// -----------------------------------------------------------------------------
#define SERVICE_UUID           "6e400001-b5a3-f393-e0a9-e50e24dcca9e" // NUS service
#define CHARACTERISTIC_UUID_RX "6e400002-b5a3-f393-e0a9-e50e24dcca9e" // Write
#define CHARACTERISTIC_UUID_TX "6e400003-b5a3-f393-e0a9-e50e24dcca9e" // Notify

// -----------------------------------------------------------------------------
// NimBLE UUIDs for PID Config
// -----------------------------------------------------------------------------
#define PID_TUNE          "6dbf0201-758d-4b5e-bc11-40cfaea42dfe" // ppp.pp,iii.ii,ddd.dd
#define PID_MODE          "6dbf0202-758d-4b5e-bc11-40cfaea42dfe" // "P_ON_M" | "P_ON_E"
#define PID_SAMPLE_TIME   "6dbf0203-758d-4b5e-bc11-40cfaea42dfe" // iiii (ms)
#define PID_MAX_POWER     "6dbf0204-758d-4b5e-bc11-40cfaea42dfe" // 0-100 (%)

// -----------------------------------------------------------------------------
// NimBLE Globals
// -----------------------------------------------------------------------------
NimBLEServer* pServer = nullptr;
NimBLECharacteristic* pTxCharacteristic = nullptr;

bool deviceConnected = false;
extern String firmWareVersion;
extern QueueHandle_t commandQueue;
constexpr size_t COMMAND_LENGTH = 64;
constexpr size_t COMMAND_QUEUE_SIZE = 20;
extern PID myPID;
extern PIDConfig myPIDConfig;
extern void shutdown(void);

// -----------------------------------------------------------------------------
// NimBLE Server Callbacks
// -----------------------------------------------------------------------------
class MyServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo) override {
    deviceConnected = true;

    // Change NimBLE connection parameters per apple NimBLE guidelines
    // (for this client, min interval 15ms (/1.25), max 30ms (/1.25), latency 4 frames, timeout 5sec(/10ms)
    // https://docs.silabs.com/bluetooth/4.0/bluetooth-miscellaneous-mobile/selecting-suitaNimBLE-connection-parameters-for-apple-devices
    pServer->updateConnParams(connInfo.getConnHandle(), 12, 24, 4, 500);
   
    ESP_LOGI("SkiBLE", "Client connected.");
  }
  void onDisconnect(NimBLEServer* pServer, NimBLEConnInfo& connInfo, int reason) override {
    deviceConnected = false;
    ESP_LOGI("SkiBLE", "Client disconnected. Shutdown and restart advertising...");
    shutdown();
    pServer->getAdvertising()->start();
  }
};

// -----------------------------------------------------------------------------
// NimBLE Characteristic Callbacks
// -----------------------------------------------------------------------------
class RoasterCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pCharacteristic,
               NimBLEConnInfo& connInfo) override {

    String rxValue = String(pCharacteristic->getValue().c_str());

    // Remove trailing CR/LF characters
    while (rxValue.length() > 0 &&
           (rxValue.endsWith("\n") || rxValue.endsWith("\r"))) {
      rxValue.remove(rxValue.length() - 1);
    }

    if (rxValue.length() > 0) {
      if (rxValue.length() >= COMMAND_LENGTH) {
        ESP_LOGW("SkiBLE", "BLE command too long: %d", rxValue.length());
        return;
      }

      char command[COMMAND_LENGTH] = {};
      memcpy(command, rxValue.c_str(), rxValue.length());

      ESP_LOGV("SkiBLE", "Write Received: %s", command);

      if (xQueueSend(commandQueue, command, 0) != pdTRUE) {
        ESP_LOGW("SkiBLE", "Command queue full; command dropped: %s", command);
      }
    }
  }
};

class PIDTuneCallback : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
    String rxValue = String(pCharacteristic->getValue().c_str());
    
    double pidTune[3]; //pp.p;ii.i;dd.d
    int paramCount = 0;
    while(rxValue.length() > 0) {
        int index = rxValue.indexOf(',');
        if (index == -1) { // No delim found
            pidTune[paramCount++] = rxValue.toDouble(); //remaining string
            break;
        } else {
            pidTune[paramCount++] = rxValue.substring(0, index).toDouble(); //grab first
            rxValue = rxValue.substring(index+1); //trim string
        }
      }
    myPIDConfig.setKp(pidTune[0]); myPIDConfig.setKi(pidTune[1]); myPIDConfig.setKd(pidTune[2]);
    myPIDConfig.apply(myPID);
  }
  void onRead(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
      ESP_LOGI("SkiBLE", "PIDTuneRead Received.");
      pCharacteristic->setValue(String(myPIDConfig.getKp()) + ',' + String(myPIDConfig.getKi()) + ',' + String(myPIDConfig.getKd()));
  }
};

class PIDModeCallback : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
    String rxValue = String(pCharacteristic->getValue().c_str());
    
    if(rxValue == "P_ON_E") {
      myPIDConfig.setPMode(P_ON_E);
    } else {
      myPIDConfig.setPMode(P_ON_M);
    }
    myPIDConfig.apply(myPID);
  }
  void onRead(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
      ESP_LOGI("SkiBLE", "PMode Received.");
      if (myPIDConfig.getPMode() == P_ON_E) {
        pCharacteristic->setValue("P_ON_E");
      } else {
        pCharacteristic->setValue("P_ON_M");
      }
  }
};

class PIDSampleTimeCallback : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
    String rxValue = String(pCharacteristic->getValue().c_str()); 
    myPIDConfig.setSampleTime(rxValue.toInt());
    myPIDConfig.apply(myPID);
  }
  void onRead(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
      ESP_LOGI("SkiBLE", "SampleTime Received.");
      pCharacteristic->setValue(String(myPIDConfig.getSampleTime()));
  }
};

class PIDMaxPowerCallback : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
    String rxValue = String(pCharacteristic->getValue().c_str()); 
    myPIDConfig.setMaxPower(rxValue.toInt());
    myPIDConfig.apply(myPID);
  }
  void onRead(NimBLECharacteristic* pCharacteristic, NimBLEConnInfo& connInfo) override {
      ESP_LOGI("SkiBLE", "MaxPower Received.");
      pCharacteristic->setValue(String(myPIDConfig.getMaxPower()));
  }
};

// HiBean notify response to write()
void notifyNimBLEClient(const String& message) {
    ESP_LOGV("SkiBLE", "Attempting to notify NimBLE client with: %s", message.c_str());
    delay(30); //Give up time so hibean sees delta between write and notify timestamps

    if (deviceConnected && pTxCharacteristic) {
        pTxCharacteristic->setValue(message.c_str());
        pTxCharacteristic->notify();
       ESP_LOGV("SkiBLE", "Notification sent successfully.");
    } else {
      ESP_LOGW("SkiBLE", "Notification failed. Device not connected or TX characteristic unavailable.");
    }
}

void extern initBLE() {
    std::string NimBLEDeviceName = "ESP32_Skycommand_BLE";
    NimBLEDevice::init(NimBLEDeviceName);

    pServer = NimBLEDevice::createServer();
    pServer->setCallbacks(new MyServerCallbacks());

    NimBLEService* pService = pServer->createService(SERVICE_UUID);

    // Roaster notifes to HiBean
    pTxCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_UUID_TX, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ
    );

    // Hibean commands to Roaster
    NimBLECharacteristic* pRxCharacteristic = pService->createCharacteristic(
        CHARACTERISTIC_UUID_RX, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
    pRxCharacteristic->setCallbacks(new RoasterCallbacks());

    // PID_TUNE handler
    NimBLECharacteristic* pidTuneCharacteristic = pService->createCharacteristic(
        PID_TUNE, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE
    );
    pidTuneCharacteristic->setCallbacks(new PIDTuneCallback());
    BLEDescriptor* pidTuneDescriptor = pidTuneCharacteristic->createDescriptor(PID_TUNE, NIMBLE_PROPERTY::READ);
    pidTuneDescriptor->setValue("PID Tune: p.pp,i.ii,d.dd");
    pidTuneCharacteristic->addDescriptor(pidTuneDescriptor);

    // PID_MODE handler
    NimBLECharacteristic* pidModeCharacteristic = pService->createCharacteristic(
        PID_MODE, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE
    );
    pidModeCharacteristic->setCallbacks(new PIDModeCallback());
    BLEDescriptor* pidModeDescriptor = pidModeCharacteristic->createDescriptor(PID_MODE, NIMBLE_PROPERTY::READ);
    pidModeDescriptor->setValue("PID Mode: P_ON_M | P_ON_E");
    pidModeCharacteristic->addDescriptor(pidModeDescriptor);

    // PID_SAMPLE_TIME handler
    NimBLECharacteristic* pidSampletimeCharacteristic = pService->createCharacteristic(
        PID_SAMPLE_TIME, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE
    );
    pidSampletimeCharacteristic->setCallbacks(new PIDSampleTimeCallback());
    BLEDescriptor* pidSampleTimeDescriptor = pidSampletimeCharacteristic->createDescriptor(PID_SAMPLE_TIME, NIMBLE_PROPERTY::READ);
    pidSampleTimeDescriptor->setValue("PID Sample Time: iiii (ms)");
    pidSampletimeCharacteristic->addDescriptor(pidSampleTimeDescriptor);

    // PID_MAX_POWER handler
    NimBLECharacteristic* pidMaxPowerCharacteristic = pService->createCharacteristic(
        PID_MAX_POWER, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE
    );
    pidMaxPowerCharacteristic->setCallbacks(new PIDMaxPowerCallback());
    NimBLEDescriptor* pidMaxPowerDescriptor = pidMaxPowerCharacteristic->createDescriptor(PID_MAX_POWER, NIMBLE_PROPERTY::READ);
    pidMaxPowerDescriptor->setValue("PID Max Power: 0-100 (%)");
    pidMaxPowerCharacteristic->addDescriptor(pidMaxPowerDescriptor);

    // esp32 information to HiBean for support/debug purposes
    NimBLEService* devInfoService = pServer->createService("180A");
    NimBLECharacteristic* boardCharacteristic = devInfoService->createCharacteristic("2A29", NIMBLE_PROPERTY::READ);
      boardCharacteristic->setValue(ARDUINO_BOARD);
    NimBLECharacteristic* envNameCharacteristic = devInfoService->createCharacteristic("2A28", NIMBLE_PROPERTY::READ);
      envNameCharacteristic->setValue(String(PIO_ENV_NAME));
    NimBLECharacteristic* firmwareCharacteristic = devInfoService->createCharacteristic("2A26", NIMBLE_PROPERTY::READ);
      firmwareCharacteristic->setValue(String(PIO_ENV_NAME) + " " + firmWareVersion);

    NimBLEAdvertising* pAdvertising = pServer->getAdvertising();
    pAdvertising->setName(NimBLEDeviceName);
    pAdvertising->start();
    
	  ESP_LOGI("SkiBLE", "BLE Advertising started...");
}