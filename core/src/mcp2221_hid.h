// Minimal MCP2221/MCP2221A USB-HID driver (I2C master part only).
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace abp {

enum class I2cResult { Ok, Timeout, Nack, Busy, IoError };

class Mcp2221 {
public:
    static constexpr uint16_t kDefaultVid = 0x04D8;
    static constexpr uint16_t kDefaultPid = 0x00DD;
    static constexpr size_t   kReportSize = 64;   // payload, without report ID
    static constexpr uint16_t kMaxI2cChunk = 60;  // max data bytes per HID report

    Mcp2221() = default;
    ~Mcp2221();
    Mcp2221(const Mcp2221&) = delete;
    Mcp2221& operator=(const Mcp2221&) = delete;

    static int countDevices(uint16_t vid, uint16_t pid);

    bool open(uint16_t vid, uint16_t pid, int index, std::string& err);
    void close();
    bool isOpen() const { return handle_ != INVALID_HANDLE_VALUE; }

    bool readStatus(uint8_t resp[kReportSize], std::string& err);
    bool cancelI2c(std::string& err);
    // Software-reset the chip (it re-enumerates on USB) and reopen it.
    bool resetChip(std::string& err);
    // Bring the I2C engine to idle: cancel if needed, chip reset as last resort.
    bool ensureIdle(std::string& err);
    bool setI2cSpeed(uint32_t hz, std::string& err);

    I2cResult i2cRead(uint8_t addr7, uint8_t* data, uint16_t len,
                      uint32_t timeoutMs, std::string& err);

private:
    static std::vector<std::wstring> enumerate(uint16_t vid, uint16_t pid);
    bool transfer(const uint8_t cmd[kReportSize], uint8_t resp[kReportSize],
                  uint32_t timeoutMs, std::string& err);
    bool io(bool write, uint8_t* buf, DWORD len, uint32_t timeoutMs, std::string& err);

    uint16_t vid_ = kDefaultVid, pid_ = kDefaultPid;
    int      index_ = 0;
    uint32_t speedHz_ = 0;     // last set I2C speed, restored after a reset

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    HANDLE event_  = nullptr;
    DWORD  outLen_ = kReportSize + 1;
    DWORD  inLen_  = kReportSize + 1;
};

} // namespace abp
