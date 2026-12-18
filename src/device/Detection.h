#pragma once

#include <stdint.h>
#include <string.h>

/// @brief Helpers for identifying a device by its registers
///
/// Does not depend on any hardware, so it can be tested on a computer
namespace Detection
{
    constexpr uint8_t MODEL_REGISTERS = 8; /// Number of registers containing the model
    constexpr uint8_t MODEL_SIZE = 2 * MODEL_REGISTERS + 1; /// Size of a model string including termination

    enum class Family
    {
        unknown,
        controller,
        battery,
        inverter,
    };

    /// @brief Read the model from registers containing two ASCII characters each
    ///
    /// @param registers MODEL_REGISTERS registers
    /// @param model Buffer of MODEL_SIZE for the model without surrounding spaces
    /// @return true if the registers contain a plausible model
    inline bool parseModel(const uint16_t* registers, char* model)
    {
        uint8_t length = 0;
        bool ended = false;
        model[0] = '\0';
        for (uint8_t i = 0; i < 2 * MODEL_REGISTERS; ++i)
        {
            const uint8_t c = (i % 2 == 0) ? registers[i / 2] >> 8 : registers[i / 2] & 0xFF;
            if (c == '\0')
            {
                ended = length > 0;
                continue;
            }
            if (ended || c < 0x20 || c > 0x7E)
            {
                model[0] = '\0';
                return false;
            }
            if (c == ' ' && length == 0)
            {
                continue;
            }
            model[length++] = c;
            model[length] = '\0';
        }
        while (length > 0 && model[length - 1] == ' ')
        {
            model[--length] = '\0';
        }
        return length >= 4;
    }

    /// @brief Get the device family of a model
    ///
    /// @param model Model returned by the device
    /// @param expected Family which uses the registers the model was read from
    inline Family familyOf(const char* model, const Family expected)
    {
        if (strstr(model, "RIV") != nullptr)
        {
            return Family::inverter;
        }
        if (strstr(model, "RBT") != nullptr)
        {
            return Family::battery;
        }
        return expected;
    }

    /// @brief Check if the registers starting at 0x3100 belong to an Epever controller
    ///
    /// There is no model, so this checks if the values make sense
    /// @param registers At least 5 registers
    inline bool isEpever(const uint16_t* registers)
    {
        const uint16_t panelVoltage = registers[0]; // * 0.01V
        const uint16_t batteryVoltage = registers[4]; // * 0.01V
        return panelVoltage <= 25000 && batteryVoltage >= 600 && batteryVoltage <= 7000;
    }
} // namespace Detection
