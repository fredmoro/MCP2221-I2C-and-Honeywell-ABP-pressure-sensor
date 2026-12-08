#include "mcp2221_hid.h"

#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace abp {

namespace {

// MCP2221 HID command codes (datasheet DS20005565, chapter 3).
constexpr uint8_t CMD_STATUS_SET_PARAMS = 0x10;
constexpr uint8_t CMD_I2C_READ_DATA     = 0x91;
constexpr uint8_t CMD_I2C_GET_DATA      = 0x40;
constexpr uint8_t CMD_RESET_CHIP        = 0x70;

constexpr uint8_t SUB_CANCEL_TRANSFER   = 0x10;
constexpr uint8_t SUB_SET_SPEED         = 0x20;
constexpr uint8_t RESP_SPEED_ACCEPTED   = 0x20;

constexpr uint8_t  I2C_DATA_ERROR_LEN   = 0x7F; // "read error" marker in Get I2C Data
constexpr uint32_t MCP2221_CLOCK_HZ     = 12000000;

std::string winError(const char* what, DWORD code = GetLastError()) {
    char buf[256] = {};
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, MAKELANGID(LANG_ENGLISH, SUBLANG_DEFAULT), buf, sizeof(buf), nullptr);
    std::string sys = buf;
    while (!sys.empty() && (sys.back() == '\n' || sys.back() == '\r' || sys.back() == ' '))
        sys.pop_back();
    return std::string(what) + " (Win32 error " + std::to_string(code) + ": " + sys + ")";
}

} // namespace

Mcp2221::~Mcp2221() { close(); }

std::vector<std::wstring> Mcp2221::enumerate(uint16_t vid, uint16_t pid) {
    std::vector<std::wstring> paths;
    GUID hidGuid;
    HidD_GetHidGuid(&hidGuid);

    HDEVINFO devs = SetupDiGetClassDevsW(&hidGuid, nullptr, nullptr,
                                         DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devs == INVALID_HANDLE_VALUE) return paths;

    SP_DEVICE_INTERFACE_DATA ifData{};
    ifData.cbSize = sizeof(ifData);
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devs, nullptr, &hidGuid, i, &ifData); ++i) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(devs, &ifData, nullptr, 0, &needed, nullptr);
        if (needed == 0) continue;

        std::vector<uint8_t> buf(needed);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(devs, &ifData, detail, needed, nullptr, nullptr))
            continue;

        // Zero access rights: enough for HidD_GetAttributes, works even for
        // devices the OS opens exclusively (keyboards, mice).
        HANDLE h = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            // Opened exclusively by another process (e.g. another instance of
            // this library): still count it, matching VID/PID from the path,
            // so open() can report "in use" instead of "not found".
            if (GetLastError() == ERROR_SHARING_VIOLATION) {
                wchar_t tag[32];
                swprintf(tag, 32, L"vid_%04x&pid_%04x", vid, pid);
                std::wstring path = detail->DevicePath;
                std::transform(path.begin(), path.end(), path.begin(), ::towlower);
                if (path.find(tag) != std::wstring::npos) paths.emplace_back(detail->DevicePath);
            }
            continue;
        }

        HIDD_ATTRIBUTES attr{};
        attr.Size = sizeof(attr);
        const bool match = HidD_GetAttributes(h, &attr) &&
                           attr.VendorID == vid && attr.ProductID == pid;
        CloseHandle(h);
        if (match) paths.emplace_back(detail->DevicePath);
    }
    SetupDiDestroyDeviceInfoList(devs);

    std::sort(paths.begin(), paths.end()); // stable index between runs
    return paths;
}

int Mcp2221::countDevices(uint16_t vid, uint16_t pid) {
    return static_cast<int>(enumerate(vid, pid).size());
}

bool Mcp2221::open(uint16_t vid, uint16_t pid, int index, std::string& err) {
    close();

    const auto paths = enumerate(vid, pid);
    if (paths.empty()) {
        char buf[96];
        snprintf(buf, sizeof(buf), "no MCP2221 found (VID 0x%04X, PID 0x%04X)", vid, pid);
        err = buf;
        return false;
    }
    if (index < 0 || index >= static_cast<int>(paths.size())) {
        err = "device index " + std::to_string(index) + " out of range (found " +
              std::to_string(paths.size()) + ")";
        return false;
    }

    // Exclusive open: a second application (e.g. Microchip's MCP2221 Utility)
    // talking to the chip at the same time corrupts the I2C state machine and
    // its responses show up in our input queue as well.
    handle_ = CreateFileW(paths[index].c_str(), GENERIC_READ | GENERIC_WRITE,
                          0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_SHARING_VIOLATION)
            err = "MCP2221 is in use by another application "
                  "(another AbpTest / program using this DLL, or MCP2221 Utility)";
        else
            err = winError("cannot open MCP2221 HID interface", code);
        return false;
    }

    PHIDP_PREPARSED_DATA pp = nullptr;
    if (HidD_GetPreparsedData(handle_, &pp)) {
        HIDP_CAPS caps{};
        if (HidP_GetCaps(pp, &caps) == HIDP_STATUS_SUCCESS) {
            outLen_ = std::max<DWORD>(caps.OutputReportByteLength, kReportSize + 1);
            inLen_  = std::max<DWORD>(caps.InputReportByteLength,  kReportSize + 1);
        }
        HidD_FreePreparsedData(pp);
    }

    event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!event_) {
        err = winError("CreateEvent failed");
        close();
        return false;
    }
    HidD_FlushQueue(handle_);
    vid_ = vid;
    pid_ = pid;
    index_ = index;
    return true;
}

bool Mcp2221::resetChip(std::string& err) {
    if (!isOpen()) {
        err = "device not open";
        return false;
    }
    // Reset command; the chip drops off the bus without answering.
    std::vector<uint8_t> out(outLen_, 0);
    out[1] = CMD_RESET_CHIP;
    out[2] = 0xAB;
    out[3] = 0xCD;
    out[4] = 0xEF;
    std::string ignored;
    io(true, out.data(), outLen_, 500, ignored);
    close();

    // Wait for re-enumeration (typically ~1 s).
    Sleep(800);
    const ULONGLONG deadline = GetTickCount64() + 5000;
    for (;;) {
        uint8_t st[kReportSize];
        if (open(vid_, pid_, index_, err) && readStatus(st, err)) {
            if (speedHz_ == 0) return true;
            const uint32_t hz = speedHz_;
            return setI2cSpeed(hz, err);
        }
        close();
        if (GetTickCount64() >= deadline) {
            err = "MCP2221 did not come back after reset: " + err;
            return false;
        }
        Sleep(200);
    }
}

bool Mcp2221::ensureIdle(std::string& err) {
    uint8_t st[kReportSize] = {};
    if (!readStatus(st, err)) return false;
    if (st[8] == 0) return true;

    // Cancel only when not idle: cancelling an idle engine can hang it.
    if (!cancelI2c(err) || !readStatus(st, err)) return false;
    if (st[8] == 0) return true;

    if (!resetChip(err) || !readStatus(st, err)) return false;
    if (st[8] == 0) return true;

    char buf[96];
    snprintf(buf, sizeof(buf), "MCP2221 I2C engine stuck (state 0x%02X) even after chip reset", st[8]);
    err = buf;
    return false;
}

void Mcp2221::close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CancelIo(handle_);
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
    if (event_) {
        CloseHandle(event_);
        event_ = nullptr;
    }
}

bool Mcp2221::io(bool write, uint8_t* buf, DWORD len, uint32_t timeoutMs, std::string& err) {
    OVERLAPPED ov{};
    ov.hEvent = event_;
    ResetEvent(event_);

    const BOOL ok = write ? WriteFile(handle_, buf, len, nullptr, &ov)
                          : ReadFile(handle_, buf, len, nullptr, &ov);
    if (!ok && GetLastError() != ERROR_IO_PENDING) {
        err = winError(write ? "HID write failed" : "HID read failed");
        return false;
    }

    if (WaitForSingleObject(event_, timeoutMs) != WAIT_OBJECT_0) {
        CancelIo(handle_);
        DWORD dummy = 0;
        GetOverlappedResult(handle_, &ov, &dummy, TRUE);
        err = write ? "HID write timeout" : "HID read timeout (no response from MCP2221)";
        return false;
    }

    DWORD transferred = 0;
    if (!GetOverlappedResult(handle_, &ov, &transferred, FALSE)) {
        err = winError(write ? "HID write failed" : "HID read failed");
        return false;
    }
    return true;
}

bool Mcp2221::transfer(const uint8_t cmd[kReportSize], uint8_t resp[kReportSize],
                       uint32_t timeoutMs, std::string& err) {
    if (!isOpen()) {
        err = "device not open";
        return false;
    }

    std::vector<uint8_t> out(outLen_, 0);
    out[0] = 0; // report ID
    std::memcpy(&out[1], cmd, kReportSize);
    if (!io(true, out.data(), outLen_, timeoutMs, err)) return false;

    // The MCP2221 answers every command with exactly one report whose first
    // byte echoes the command code. Skip anything unexpected.
    std::vector<uint8_t> in(inLen_, 0);
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (!io(false, in.data(), inLen_, timeoutMs, err)) return false;
        if (in[1] == cmd[0]) {
            std::memcpy(resp, &in[1], kReportSize);
            return true;
        }
    }
    err = "unexpected HID response from MCP2221 (is another application using it?)";
    return false;
}

bool Mcp2221::readStatus(uint8_t resp[kReportSize], std::string& err) {
    uint8_t cmd[kReportSize] = {CMD_STATUS_SET_PARAMS};
    return transfer(cmd, resp, 500, err);
}

bool Mcp2221::cancelI2c(std::string& err) {
    uint8_t cmd[kReportSize] = {CMD_STATUS_SET_PARAMS, 0x00, SUB_CANCEL_TRANSFER};
    uint8_t resp[kReportSize];
    const bool ok = transfer(cmd, resp, 500, err);
    Sleep(2); // let the engine settle
    return ok;
}

bool Mcp2221::setI2cSpeed(uint32_t hz, std::string& err) {
    if (hz < 47000 || hz > 400000) {
        err = "I2C speed must be 47000..400000 Hz";
        return false;
    }
    const uint8_t divider = static_cast<uint8_t>(MCP2221_CLOCK_HZ / hz - 3);

    for (int attempt = 0; attempt < 2; ++attempt) {
        uint8_t cmd[kReportSize] = {CMD_STATUS_SET_PARAMS, 0x00, 0x00, SUB_SET_SPEED, divider};
        uint8_t resp[kReportSize];
        if (!transfer(cmd, resp, 500, err)) return false;
        if (resp[3] == RESP_SPEED_ACCEPTED) {
            speedHz_ = hz;
            return true;
        }
        // 0x21: engine busy -> cancel the pending transfer and retry
        if (!cancelI2c(err)) return false;
    }
    err = "MCP2221 refused the I2C speed setting (I2C engine busy)";
    return false;
}

I2cResult Mcp2221::i2cRead(uint8_t addr7, uint8_t* data, uint16_t len,
                           uint32_t timeoutMs, std::string& err) {
    if (len == 0 || len > kMaxI2cChunk) {
        err = "I2C read length must be 1.." + std::to_string(kMaxI2cChunk);
        return I2cResult::IoError;
    }

    uint8_t cmd[kReportSize] = {};
    uint8_t resp[kReportSize] = {};

    // 1) Start the read transfer.
    bool started = false;
    for (int attempt = 0; attempt < 2 && !started; ++attempt) {
        std::memset(cmd, 0, sizeof(cmd));
        cmd[0] = CMD_I2C_READ_DATA;
        cmd[1] = static_cast<uint8_t>(len & 0xFF);
        cmd[2] = static_cast<uint8_t>(len >> 8);
        cmd[3] = static_cast<uint8_t>((addr7 << 1) | 1);
        if (!transfer(cmd, resp, timeoutMs, err)) return I2cResult::IoError;
        if (resp[1] == 0x00) {
            started = true;
        } else if (attempt == 0) {
            // engine busy -> cancel / chip reset, then retry once
            if (!ensureIdle(err)) return I2cResult::Busy;
        }
    }
    if (!started) {
        err = "MCP2221 I2C engine busy (read command rejected)";
        return I2cResult::Busy;
    }

    // 2) Poll for the data.
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    bool readError = false;
    for (;;) {
        std::memset(cmd, 0, sizeof(cmd));
        cmd[0] = CMD_I2C_GET_DATA;
        if (!transfer(cmd, resp, timeoutMs, err)) return I2cResult::IoError;

        if (resp[1] == 0x00) {
            if (resp[3] == I2C_DATA_ERROR_LEN) { readError = true; break; }
            if (resp[3] >= len) {
                std::memcpy(data, &resp[4], len);
                return I2cResult::Ok;
            }
        }
        if (GetTickCount64() >= deadline) break;
        Sleep(1);
    }

    // 3) Failure: find out whether the slave NACKed, then reset the engine.
    uint8_t st[kReportSize] = {};
    std::string e2;
    const bool statusOk = readStatus(st, e2);
    const bool nack = statusOk && (st[20] & 0x40);
    if (statusOk && st[8] != 0) cancelI2c(e2); // never cancel an idle engine

    char buf[160];
    if (nack || readError) {
        snprintf(buf, sizeof(buf),
                 "no ACK from I2C address 0x%02X (check wiring, pull-ups, sensor supply, address)",
                 addr7);
        err = buf;
        return I2cResult::Nack;
    }
    snprintf(buf, sizeof(buf), "I2C read from 0x%02X timed out after %u ms", addr7, timeoutMs);
    err = buf;
    return I2cResult::Timeout;
}

} // namespace abp
