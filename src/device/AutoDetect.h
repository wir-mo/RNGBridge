#pragma once

#include <functional>

#include <HardwareSerial.h>
#include <ModbusMaster.h>

#include "Constants.h"
#include "Detection.h"
#include "Modbus.h"
#include "RSDevice.h"

/// @brief Placeholder which identifies the connected device
///
/// Only reads registers. Does one request each time data should be read, because waiting for a device that does not
/// answer takes 2 seconds. The listener is never notified, so outputs are not controlled while there is no real data.
class AutoDetect : public RSDevice
{
public:
    /// @brief Callback for a detected device
    typedef std::function<void(const DeviceType type, const uint8_t address)> DetectedCallback;

public:
    /// @brief Construct a new AutoDetect object
    /// @param serial Hardware Serial for ModBus communication
    /// @param onDetected Gets called once a device was identified
    AutoDetect(HardwareSerial& serial, DetectedCallback onDetected) : _serial(serial), _onDetected(onDetected)
    {
        _serial.setTimeout(100);

        // D8 = RS485 DE/!RE (direction)
        pinMode(D8, OUTPUT);
        _modbus.preTransmission([]() { digitalWrite(D8, HIGH); });
        _modbus.postTransmission([]() { digitalWrite(D8, LOW); });
        // Keep the web interface responsive while waiting for an answer
        _modbus.idle([]() { yield(); });
    }

    virtual ~AutoDetect() override = default;

    AutoDetect(AutoDetect&&) = delete;

    void readAndProcessData() override
    {
        if (_detected)
        {
            return;
        }
        if (_pause > 0)
        {
            --_pause;
            return;
        }

        Probe& probe = _probes[_next];
        _next = (_next + 1) % PROBE_COUNT;
        if (_next == 0)
        {
            _pause = PAUSE;
        }

        const DeviceType type = run(probe);
        if (type != DeviceType::automatic)
        {
            RS_DEBUGF("[AutoDetect] Found %s at address %u\n", DeviceTypeToString(type).c_str(), probe.address);
            _detected = true;
            _onDetected(type, probe.address);
        }
    }

    void getDiagnostics(JsonDocument& json) const override
    {
        auto probes = json["probes"].to<JsonArray>();
        for (const Probe& probe : _probes)
        {
            auto entry = probes.add<JsonObject>();
            entry["baud"] = probe.baud;
            entry["address"] = probe.address;
            entry["register"] = probe.start;
            entry["result"] = probe.result;
            if (probe.result == ModbusMaster::ku8MBSuccess)
            {
                auto values = entry["values"].to<JsonArray>();
                for (const uint16_t value : probe.values)
                {
                    values.add(value);
                }
            }
        }
    }

    void enableLoad(const bool) override { }
    float getValueForType(const InputType) const override { return 0; }
    void updateUI(JsonDocument&) const override { }
    void publishHaDiscovery(MqttInterface&) const override { }
    void publishIndividualMqttData(MqttInterface&) const override { }

private:
    /// @brief A single request for identifying a device
    struct Probe
    {
        DeviceType type; /// Type of device using these registers
        uint32_t baud;
        uint8_t address;
        uint16_t start; /// Address of the first register
        uint8_t result = ModbusMaster::ku8MBResponseTimedOut; /// Result of the last request
        uint16_t values[Detection::MODEL_REGISTERS] = {};

        Probe(const DeviceType type, const uint32_t baud, const uint8_t address, const uint16_t start)
            : type(type), baud(baud), address(address), start(start)
        { }
    };

    /// @brief Do the request and check the answer
    /// @return Detected type or DeviceType::automatic
    DeviceType run(Probe& probe)
    {
        if (probe.baud != _baud)
        {
            _baud = probe.baud;
            _serial.begin(_baud);
        }
        _modbus.begin(probe.address, _serial);
        _modbus.clearResponseBuffer();

        const bool isEpever = probe.type == DeviceType::epever;
        probe.result = isEpever ? _modbus.readInputRegisters(probe.start, Detection::MODEL_REGISTERS)
                                : _modbus.readHoldingRegisters(probe.start, Detection::MODEL_REGISTERS);
        if (probe.result != ModbusMaster::ku8MBSuccess)
        {
            RS_DEBUGF("[AutoDetect] %u baud, address %u, register %u: %s (0x%02X)\n", probe.baud, probe.address,
                probe.start, ModBus::resultToString(probe.result), probe.result);
            return DeviceType::automatic;
        }
        for (uint8_t i = 0; i < Detection::MODEL_REGISTERS; ++i)
        {
            probe.values[i] = _modbus.getResponseBuffer(i);
        }

        if (isEpever)
        {
            return Detection::isEpever(probe.values) ? DeviceType::epever : DeviceType::automatic;
        }

        char model[Detection::MODEL_SIZE];
        if (!Detection::parseModel(probe.values, model))
        {
            return DeviceType::automatic;
        }
        RS_DEBUGF("[AutoDetect] Model: %s\n", model);
        switch (Detection::familyOf(model, familyOf(probe.type)))
        {
        case Detection::Family::controller:
            return DeviceType::renogy;
        case Detection::Family::battery:
            return DeviceType::renogyBattery;
        case Detection::Family::inverter:
            return DeviceType::renogyInverter;
        default:
            return DeviceType::automatic;
        }
    }

    static Detection::Family familyOf(const DeviceType type)
    {
        switch (type)
        {
        case DeviceType::renogy:
            return Detection::Family::controller;
        case DeviceType::renogyBattery:
            return Detection::Family::battery;
        case DeviceType::renogyInverter:
            return Detection::Family::inverter;
        default:
            return Detection::Family::unknown;
        }
    }

private:
    constexpr static const uint8_t PROBE_COUNT = 5;
    constexpr static const uint8_t PAUSE = 30 / RENOGY_INTERVAL; /// Calls to skip after all probes were tried (30s)

    Probe _probes[PROBE_COUNT] = {
        {DeviceType::renogy, 9600, 0xFF, 0x000C},
        {DeviceType::renogyBattery, 9600, 0xFF, 5122},
        {DeviceType::renogyInverter, 9600, 0xFF, 4311},
        {DeviceType::renogyInverter, 9600, 32, 4311},
        {DeviceType::epever, 115200, 1, 0x3100},
    };
    uint8_t _next = 0; /// Next probe to try
    uint8_t _pause = 0; /// Remaining calls to skip
    uint32_t _baud = 0; /// Current baud rate
    bool _detected = false;

    HardwareSerial& _serial;
    ModbusMaster _modbus;
    DetectedCallback _onDetected;
}; // class AutoDetect
