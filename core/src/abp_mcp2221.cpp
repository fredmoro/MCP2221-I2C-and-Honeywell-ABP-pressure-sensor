// C API implementation of the AbpMcp2221 DLL.
#include "abp_mcp2221.h"
#include "abp_sensor.h"
#include "mcp2221_hid.h"

#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

#ifndef ABPMCP_VERSION_STRING
#define ABPMCP_VERSION_STRING "1.0.0"
#endif

struct AbpDevice {
    abp::Mcp2221 hid;
    AbpConfig    cfg{};
    double       offsetMbar = 0.0;
    std::mutex   mtx;
};

namespace {

thread_local std::string g_lastError;

int fail(int code, std::string msg) {
    g_lastError = std::move(msg);
    return code;
}

int mapI2c(abp::I2cResult r) {
    switch (r) {
    case abp::I2cResult::Ok:      return ABP_OK;
    case abp::I2cResult::Timeout: return ABP_ERR_TIMEOUT;
    case abp::I2cResult::Nack:    return ABP_ERR_I2C_NACK;
    case abp::I2cResult::Busy:    return ABP_ERR_I2C_BUSY;
    default:                      return ABP_ERR_USB_IO;
    }
}

int readLocked(AbpDevice* dev, AbpReading* out) {
    uint8_t raw[4] = {};
    std::string err;
    const auto r = dev->hid.i2cRead(dev->cfg.i2c_address, raw, sizeof(raw),
                                    dev->cfg.timeout_ms, err);
    if (r != abp::I2cResult::Ok) return fail(mapI2c(r), err);

    AbpReading reading{};
    abp::decodeAbp(raw, dev->cfg, reading);
    reading.offset_mbar    = dev->offsetMbar;
    reading.pressure_mbar -= dev->offsetMbar;
    reading.pressure_psi   = reading.pressure_mbar / abp::kMbarPerPsi;
    *out = reading;

    switch (reading.status) {
    case 0:
        g_lastError.clear();
        return ABP_OK;
    case 2:
        g_lastError = "stale data (sampled faster than the sensor update rate)";
        return ABP_WARN_STALE_DATA;
    case 1:
        return fail(ABP_ERR_SENSOR_CMD_MODE, "sensor is in command mode (status = 01)");
    default:
        return fail(ABP_ERR_SENSOR_DIAG, "sensor diagnostic fault (status = 11)");
    }
}

} // namespace

extern "C" {

ABPMCP_API void ABPMCP_CALL abp_default_config(AbpConfig* c) {
    if (!c) return;
    *c = AbpConfig{};
    c->usb_vid           = abp::Mcp2221::kDefaultVid;
    c->usb_pid           = abp::Mcp2221::kDefaultPid;
    c->device_index      = 0;
    c->i2c_address       = 0x28;
    c->i2c_speed_hz      = 100000;
    c->pmin_psi          = -15.0;
    c->pmax_psi          = 15.0;
    c->output_min_counts = 1638;
    c->output_max_counts = 14745;
    c->timeout_ms        = 200;
}

ABPMCP_API int ABPMCP_CALL abp_device_count(uint16_t vid, uint16_t pid) {
    return abp::Mcp2221::countDevices(vid ? vid : abp::Mcp2221::kDefaultVid,
                                      pid ? pid : abp::Mcp2221::kDefaultPid);
}

ABPMCP_API int ABPMCP_CALL abp_open(const AbpConfig* cfg, AbpDevice** out) {
    if (!out) return fail(ABP_ERR_INVALID_ARG, "out pointer is NULL");
    *out = nullptr;

    AbpConfig c;
    if (cfg) c = *cfg; else abp_default_config(&c);
    if (!c.usb_vid) c.usb_vid = abp::Mcp2221::kDefaultVid;
    if (!c.usb_pid) c.usb_pid = abp::Mcp2221::kDefaultPid;
    if (!c.timeout_ms) c.timeout_ms = 200;

    if (c.device_index < 0)
        return fail(ABP_ERR_INVALID_ARG, "device_index must be >= 0");
    if (c.i2c_address > 0x7F)
        return fail(ABP_ERR_INVALID_ARG, "i2c_address must be a 7-bit address");
    if (c.i2c_speed_hz < 47000 || c.i2c_speed_hz > 400000)
        return fail(ABP_ERR_INVALID_ARG, "i2c_speed_hz must be 47000..400000");
    if (!(c.pmax_psi > c.pmin_psi))
        return fail(ABP_ERR_INVALID_ARG, "pmax_psi must be greater than pmin_psi");
    if (c.output_max_counts <= c.output_min_counts || c.output_max_counts > 0x3FFF)
        return fail(ABP_ERR_INVALID_ARG, "invalid output_min/max_counts");

    if (abp::Mcp2221::countDevices(c.usb_vid, c.usb_pid) <= c.device_index) {
        char buf[128];
        snprintf(buf, sizeof(buf), "MCP2221 #%d not found (VID 0x%04X, PID 0x%04X)",
                 c.device_index, c.usb_vid, c.usb_pid);
        return fail(ABP_ERR_NOT_FOUND, buf);
    }

    auto dev = std::make_unique<AbpDevice>();
    dev->cfg = c;
    std::string err;

    if (!dev->hid.open(c.usb_vid, c.usb_pid, c.device_index, err))
        return fail(ABP_ERR_USB_IO, err);

    // Recover an I2C engine left in a non-idle state by a previous session.
    if (!dev->hid.ensureIdle(err)) return fail(ABP_ERR_I2C_BUSY, err);
    if (!dev->hid.setI2cSpeed(c.i2c_speed_hz, err)) return fail(ABP_ERR_I2C_BUSY, err);

    // Probe the sensor once so wiring problems show up at open time.
    AbpReading probe{};
    const int rc = readLocked(dev.get(), &probe);
    if (rc < 0) return rc;

    g_lastError.clear();
    *out = dev.release();
    return ABP_OK;
}

ABPMCP_API int ABPMCP_CALL abp_read(AbpDevice* dev, AbpReading* out) {
    if (!dev || !out) return fail(ABP_ERR_INVALID_ARG, "NULL argument");
    std::lock_guard<std::mutex> lock(dev->mtx);
    return readLocked(dev, out);
}

ABPMCP_API int ABPMCP_CALL abp_zero(AbpDevice* dev, int samples, double* offset_mbar_out) {
    if (!dev) return fail(ABP_ERR_INVALID_ARG, "NULL device");
    if (samples < 1 || samples > 10000) return fail(ABP_ERR_INVALID_ARG, "samples must be 1..10000");

    std::lock_guard<std::mutex> lock(dev->mtx);
    double sum = 0.0;
    int got = 0, attempts = 0;
    const int maxAttempts = samples * 5 + 20; // tolerate stale samples
    while (got < samples) {
        if (++attempts > maxAttempts)
            return fail(ABP_ERR_TIMEOUT, "zeroing: too few fresh samples from the sensor");
        AbpReading r{};
        const int rc = readLocked(dev, &r);
        if (rc < 0) return rc;
        if (rc == ABP_OK) {
            sum += r.pressure_mbar + r.offset_mbar; // uncorrected value
            ++got;
        }
        Sleep(2); // ABP update period is ~1 ms; avoid stale data
    }
    dev->offsetMbar = sum / got;
    if (offset_mbar_out) *offset_mbar_out = dev->offsetMbar;
    g_lastError.clear();
    return ABP_OK;
}

ABPMCP_API int ABPMCP_CALL abp_set_offset(AbpDevice* dev, double offset_mbar) {
    if (!dev) return fail(ABP_ERR_INVALID_ARG, "NULL device");
    if (!(offset_mbar == offset_mbar)) return fail(ABP_ERR_INVALID_ARG, "offset is NaN");
    std::lock_guard<std::mutex> lock(dev->mtx);
    dev->offsetMbar = offset_mbar;
    return ABP_OK;
}

ABPMCP_API int ABPMCP_CALL abp_get_offset(AbpDevice* dev, double* offset_mbar) {
    if (!dev || !offset_mbar) return fail(ABP_ERR_INVALID_ARG, "NULL argument");
    std::lock_guard<std::mutex> lock(dev->mtx);
    *offset_mbar = dev->offsetMbar;
    return ABP_OK;
}

ABPMCP_API int ABPMCP_CALL abp_i2c_scan(const AbpConfig* cfg, uint8_t* found, int max_found) {
    if (max_found < 0 || (max_found > 0 && !found))
        return fail(ABP_ERR_INVALID_ARG, "invalid found buffer");

    AbpConfig c;
    if (cfg) c = *cfg; else abp_default_config(&c);
    if (!c.usb_vid) c.usb_vid = abp::Mcp2221::kDefaultVid;
    if (!c.usb_pid) c.usb_pid = abp::Mcp2221::kDefaultPid;

    if (abp::Mcp2221::countDevices(c.usb_vid, c.usb_pid) <= c.device_index || c.device_index < 0)
        return fail(ABP_ERR_NOT_FOUND, "MCP2221 #" + std::to_string(c.device_index) + " not found");

    abp::Mcp2221 hid;
    std::string err;
    if (!hid.open(c.usb_vid, c.usb_pid, c.device_index, err)) return fail(ABP_ERR_USB_IO, err);
    if (!hid.ensureIdle(err)) return fail(ABP_ERR_I2C_BUSY, err);
    if (!hid.setI2cSpeed(c.i2c_speed_hz, err)) return fail(ABP_ERR_I2C_BUSY, err);

    int count = 0;
    for (uint8_t addr = 0x08; addr < 0x78; ++addr) {
        uint8_t b = 0;
        const auto r = hid.i2cRead(addr, &b, 1, 50, err);
        if (r == abp::I2cResult::Ok) {
            if (count < max_found) found[count] = addr;
            ++count;
        } else if (r == abp::I2cResult::IoError) {
            return fail(ABP_ERR_USB_IO, err);
        }
    }

    // Report the idle bus line levels (status bytes 22/23) for diagnostics.
    uint8_t st[abp::Mcp2221::kReportSize] = {};
    if (hid.readStatus(st, err)) {
        char buf[64];
        snprintf(buf, sizeof(buf), "SCL=%u SDA=%u", st[22] ? 1u : 0u, st[23] ? 1u : 0u);
        g_lastError = buf;
    } else {
        g_lastError.clear();
    }
    return count;
}

ABPMCP_API void ABPMCP_CALL abp_close(AbpDevice* dev) {
    delete dev;
}

ABPMCP_API const char* ABPMCP_CALL abp_last_error(void) {
    return g_lastError.c_str();
}

ABPMCP_API const char* ABPMCP_CALL abp_result_string(int code) {
    switch (code) {
    case ABP_OK:                  return "OK";
    case ABP_WARN_STALE_DATA:     return "stale data";
    case ABP_ERR_INVALID_ARG:     return "invalid argument";
    case ABP_ERR_NOT_FOUND:       return "MCP2221 not found";
    case ABP_ERR_USB_IO:          return "USB communication error";
    case ABP_ERR_TIMEOUT:         return "timeout";
    case ABP_ERR_I2C_NACK:        return "I2C NACK";
    case ABP_ERR_I2C_BUSY:        return "I2C bus busy";
    case ABP_ERR_SENSOR_CMD_MODE: return "sensor in command mode";
    case ABP_ERR_SENSOR_DIAG:     return "sensor diagnostic fault";
    default:                      return "unknown error";
    }
}

ABPMCP_API const char* ABPMCP_CALL abp_version(void) {
    return ABPMCP_VERSION_STRING;
}

} // extern "C"
