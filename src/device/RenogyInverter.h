#pragma once

#include <HardwareSerial.h>
#include <ModbusMaster.h>

#include "Constants.h"
#include "Modbus.h"
#include "RSDevice.h"

/// @brief Experimental, read only support for Renogy inverter chargers (RIV series)
///
/// The register meanings are based on community findings for the RIV4835CSH1S and RIV1230RCH, see
/// https://github.com/cyrils/renogy-bt. They are not confirmed for other models like the RIV2430HCS.
/// RIVxxxxPCH models use the same addresses with a different meaning, so they are not decoded.
class RenogyInverter : public RSDevice
{
public:
    /// @brief Contains data retreived from the inverter
    struct Data
    {
        float inputVoltage = 0.0f; /// AC input voltage in Volt
        float inputCurrent = 0.0f; /// AC input current in Ampere
        float inputFrequency = 0.0f; /// AC input frequency in Hz
        float outputVoltage = 0.0f; /// AC output voltage in Volt
        float outputCurrent = 0.0f; /// AC output current in Ampere
        float outputFrequency = 0.0f; /// AC output frequency in Hz
        float temperature = 0.0f; /// Inverter temperature in degrees C

        float batteryVoltage = 0.0f; /// Battery voltage in Volt
        float batteryCurrent = 0.0f; /// Battery charging current in Ampere
        uint16_t batteryCharge = 0; /// Battery charge in % [0-100]

        float panelVoltage = 0.0f; /// Solar panel voltage in Volt
        float panelCurrent = 0.0f; /// Solar panel current in Ampere
        uint16_t chargingState = 0; /// Charging state

        uint16_t loadPower = 0; /// Active load power in W
        uint16_t loadApparentPower = 0; /// Apparent load power in VA
        uint16_t loadPercentage = 0; /// Load in % of the rated power
    };

public:
    /// @brief Construct a new RenogyInverter object
    /// @param serial Hardware Serial for ModBus communication
    /// @param address Modbus device address
    RenogyInverter(HardwareSerial& serial, const uint8_t address)
    {
        serial.setTimeout(100);
        serial.begin(9600);
        _modbus.begin(address, serial);

        // D8 = RS485 DE/!RE (direction)
        pinMode(D8, OUTPUT);
        _modbus.preTransmission([]() { digitalWrite(D8, HIGH); });
        _modbus.postTransmission([]() { digitalWrite(D8, LOW); });
    }

    virtual ~RenogyInverter() override = default;

    RenogyInverter(RenogyInverter&&) = delete;

    void readAndProcessData() override
    {
        bool success = true;
        for (Block& block : _blocks)
        {
            // The model never changes, so it only needs to be read once
            if (&block == &_blocks[MODEL] && block.valid)
            {
                continue;
            }
            success &= readBlock(block);
            if (block.result == _modbus.ku8MBResponseTimedOut)
            {
                // Nothing is answering, so don't block any longer
                return;
            }
            delay(50);
        }
        if (!success)
        {
            return;
        }

        if (_model.isEmpty())
        {
            _model = modelFromRegisters(_blocks[MODEL].values, _blocks[MODEL].count);
            RS_DEBUGF("[RenogyInverter] Model: %s\n", _model.c_str());
        }
        if (_model.indexOf("PCH") >= 0)
        {
            RS_DEBUGLN(F("[RenogyInverter] Model uses an unsupported register map"));
            return;
        }

        const uint16_t* stats = _blocks[STATS].values;
        _data.inputVoltage = 0.1f * stats[0];
        _data.inputCurrent = 0.01f * stats[1];
        _data.outputVoltage = 0.1f * stats[2];
        _data.outputCurrent = 0.01f * stats[3];
        _data.outputFrequency = 0.01f * stats[4];
        _data.batteryVoltage = 0.1f * stats[5];
        _data.temperature = 0.1f * static_cast<int16_t>(stats[6]);
        _data.inputFrequency = 0.01f * stats[9];

        const uint16_t* charging = _blocks[CHARGING].values;
        _data.batteryCharge = charging[0];
        _data.batteryCurrent = 0.1f * static_cast<int16_t>(charging[1]);
        _data.panelVoltage = 0.1f * charging[2];
        _data.panelCurrent = 0.1f * charging[3];
        _data.chargingState = charging[5];

        const uint16_t* load = _blocks[LOAD].values;
        _data.loadPower = load[1];
        _data.loadApparentPower = load[2];
        _data.loadPercentage = load[5];

        // All data was read so notify the listener
        notifyListener();
    }

    void enableLoad(const bool) override
    {
        RS_DEBUGLN(F("[RenogyInverter] Controlling the load is not supported"));
    }

    void updateUI(JsonDocument& json) const override
    {
        auto battery = json["b"];
        battery["ch"] = _data.batteryCharge;
        battery["vo"] = _data.batteryVoltage;
        battery["cu"] = _data.batteryCurrent;

        auto panel = json["p"];
        panel["vo"] = _data.panelVoltage;
        panel["cu"] = _data.panelCurrent;

        auto inverter = json["i"];
        inverter["mo"] = _model;
        inverter["st"] = _data.chargingState;
        inverter["te"] = _data.temperature;
        inverter["ivo"] = _data.inputVoltage;
        inverter["icu"] = _data.inputCurrent;
        inverter["ifr"] = _data.inputFrequency;
        inverter["ovo"] = _data.outputVoltage;
        inverter["ocu"] = _data.outputCurrent;
        inverter["ofr"] = _data.outputFrequency;
        inverter["lpo"] = _data.loadPower;
        inverter["lap"] = _data.loadApparentPower;
        inverter["lpe"] = _data.loadPercentage;
    }

    void getDiagnostics(JsonDocument& json) const override
    {
        json["model"] = _model;
        for (const Block& block : _blocks)
        {
            auto entry = json["registers"][String(block.start)];
            entry["result"] = block.result;
            auto values = entry["values"].to<JsonArray>();
            for (uint8_t i = 0; block.valid && i < block.count; ++i)
            {
                values.add(block.values[i]);
            }
        }
    }

    void publishHaDiscovery(MqttInterface& mqtt) const override
    {
        mqtt.publishSensorDiscovery("Battery SOC", "batsoc", "battery", "%", "measurement", "{{value_json.b.ch}}");
        mqtt.publishSensorDiscovery(
            "Battery Voltage", "batvol", "voltage", "V", "measurement", "{{value_json.b.vo|round(1)}}", "mdi:battery");
        mqtt.publishSensorDiscovery(
            "Battery Current", "batcur", "current", "A", "measurement", "{{value_json.b.cu|round(1)}}", "mdi:battery");

        mqtt.publishSensorDiscovery("Panel Voltage", "panvol", "voltage", "V", "measurement",
            "{{value_json.p.vo|round(1)}}", "mdi:solar-panel");
        mqtt.publishSensorDiscovery("Panel Current", "pancur", "current", "A", "measurement",
            "{{value_json.p.cu|round(1)}}", "mdi:solar-panel");
        mqtt.publishSensorDiscovery("Panel Power", "panpow", "power", "W", "measurement",
            "{{(value_json.p.vo*value_json.p.cu)|round(1)}}", "mdi:solar-panel");

        mqtt.publishSensorDiscovery("AC Input Voltage", "acivol", "voltage", "V", "measurement",
            "{{value_json.i.ivo|round(1)}}", "mdi:transmission-tower");
        mqtt.publishSensorDiscovery("AC Input Frequency", "acifre", "frequency", "Hz", "measurement",
            "{{value_json.i.ifr|round(2)}}", "mdi:transmission-tower");
        mqtt.publishSensorDiscovery("AC Output Voltage", "acovol", "voltage", "V", "measurement",
            "{{value_json.i.ovo|round(1)}}", "mdi:power-socket");
        mqtt.publishSensorDiscovery("AC Output Frequency", "acofre", "frequency", "Hz", "measurement",
            "{{value_json.i.ofr|round(2)}}", "mdi:power-socket");
        mqtt.publishSensorDiscovery(
            "Load Power", "loapow", "power", "W", "measurement", "{{value_json.i.lpo}}", "mdi:power-socket");
        mqtt.publishSensorDiscovery("Inverter Temperature", "invtem", "temperature", "°C", "measurement",
            "{{value_json.i.te|round(1)}}", "mdi:server");

        mqtt.publishSensorDiscovery("RSSI", "rssi", "signal_strength", "dBm", "measurement", "{{value_json.rssi}}");

        mqtt.publishSwitchDiscovery(
            "Out 1", "o1", "{{'true' if value_json.o.o1 else 'false'}}", "mdi:numeric-1-box-outline");
        mqtt.publishSwitchDiscovery(
            "Out 2", "o2", "{{'true' if value_json.o.o2 else 'false'}}", "mdi:numeric-2-box-outline");
        mqtt.publishSwitchDiscovery(
            "Out 3", "o3", "{{'true' if value_json.o.o3 else 'false'}}", "mdi:numeric-3-box-outline");
    }

    void publishIndividualMqttData(MqttInterface& mqtt) const override
    {
        mqtt.publishSub("/battery/charge", String(_data.batteryCharge).c_str(), false);
        mqtt.publishSub("/battery/voltage", String(_data.batteryVoltage).c_str(), false);
        mqtt.publishSub("/battery/current", String(_data.batteryCurrent).c_str(), false);

        mqtt.publishSub("/panel/voltage", String(_data.panelVoltage).c_str(), false);
        mqtt.publishSub("/panel/current", String(_data.panelCurrent).c_str(), false);

        mqtt.publishSub("/input/voltage", String(_data.inputVoltage).c_str(), false);
        mqtt.publishSub("/input/current", String(_data.inputCurrent).c_str(), false);
        mqtt.publishSub("/input/frequency", String(_data.inputFrequency).c_str(), false);

        mqtt.publishSub("/output/voltage", String(_data.outputVoltage).c_str(), false);
        mqtt.publishSub("/output/current", String(_data.outputCurrent).c_str(), false);
        mqtt.publishSub("/output/frequency", String(_data.outputFrequency).c_str(), false);
        mqtt.publishSub("/output/power", String(_data.loadPower).c_str(), false);

        mqtt.publishSub("/inverter/state", String(_data.chargingState).c_str(), false);
        mqtt.publishSub("/inverter/temperature", String(_data.temperature).c_str(), false);
    }

    float getValueForType(const InputType type) const override
    {
        switch (type)
        {
        case InputType::bsoc:
            return _data.batteryCharge;
        case InputType::bvoltage:
            return _data.batteryVoltage;
        case InputType::pvoltage:
            return _data.panelVoltage;
        case InputType::pcurrent:
            return _data.panelCurrent;
        case InputType::ctemp:
            return _data.temperature;

        // The battery temperature is not known
        default:
            return 0;
        }
    }

private:
    /// @brief Consecutive registers which are read at once
    struct Block
    {
        uint16_t start; /// Address of the first register
        uint8_t count; /// Number of registers
        uint8_t result = 0xFF; /// Result of the last read
        bool valid = false; /// If values were read at least once
        uint16_t values[10] = {};

        Block(const uint16_t start, const uint8_t count) : start(start), count(count) { }
    };

    enum BlockIndex
    {
        MODEL,
        STATS,
        CHARGING,
        LOAD,
    };

    bool readBlock(Block& block)
    {
        _modbus.clearResponseBuffer();
        block.result = _modbus.readHoldingRegisters(block.start, block.count);
        if (block.result != _modbus.ku8MBSuccess)
        {
            RS_DEBUGF("[RenogyInverter] Could not read registers (%u): %s (0x%02X)\n", block.start,
                ModBus::resultToString(block.result), block.result);
            return false;
        }
        for (uint8_t i = 0; i < block.count; ++i)
        {
            block.values[i] = _modbus.getResponseBuffer(i);
        }
        block.valid = true;
        return true;
    }

    /// @brief Get the printable characters of the model registers
    static String modelFromRegisters(const uint16_t* values, const uint8_t count)
    {
        String model;
        for (uint8_t i = 0; i < count * 2; ++i)
        {
            const char c = (i % 2 == 0) ? values[i / 2] >> 8 : values[i / 2] & 0xFF;
            if (c >= 0x20 && c < 0x7F)
            {
                model += c;
            }
        }
        model.trim();
        return model;
    }

private:
    Block _blocks[4] = {{4311, 8}, {4000, 10}, {4327, 7}, {4408, 6}};
    Data _data;
    ModbusMaster _modbus;
    String _model;
}; // class RenogyInverter

// Address (words) - Assumed meaning
//
// 4000 (1) - AC input voltage * 0.1
// 4001 (1) - AC input current * 0.01
// 4002 (1) - AC output voltage * 0.1
// 4003 (1) - AC output current * 0.01
// 4004 (1) - AC output frequency * 0.01
// 4005 (1) - Battery voltage * 0.1
// 4006 (1) - Temperature * 0.1
// 4009 (1) - AC input frequency * 0.01
//
// 4311 (8) - Model as ASCII
//
// 4327 (1) - Battery SOC
// 4328 (1) - Charging current * 0.1 (signed)
// 4329 (1) - Solar panel voltage * 0.1
// 4330 (1) - Solar panel current * 0.1
// 4331 (1) - Solar panel power
// 4332 (1) - Charging state
//            0: deactivated
//            1: constant current
//            2: constant voltage
//            4: floating
//            6: battery activation
//            7: battery disconnecting
// 4333 (1) - Charging power
//
// 4408 (1) - Load current * 0.1
// 4409 (1) - Load active power
// 4410 (1) - Load apparent power
// 4412 (1) - Line charging current * 0.1
// 4413 (1) - Load percentage
