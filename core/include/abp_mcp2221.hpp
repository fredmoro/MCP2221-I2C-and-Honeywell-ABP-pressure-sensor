// Header-only C++ RAII wrapper around the AbpMcp2221 C API.
#pragma once

#include "abp_mcp2221.h"

#include <stdexcept>
#include <string>
#include <utility>

namespace abp {

class Error : public std::runtime_error {
public:
    Error(int code, const std::string& msg) : std::runtime_error(msg), code_(code) {}
    int code() const noexcept { return code_; }
private:
    int code_;
};

class Sensor {
public:
    static AbpConfig defaultConfig() {
        AbpConfig c;
        abp_default_config(&c);
        return c;
    }

    static int deviceCount(uint16_t vid = 0, uint16_t pid = 0) {
        return abp_device_count(vid, pid);
    }

    explicit Sensor(const AbpConfig& cfg = defaultConfig()) {
        int rc = abp_open(&cfg, &dev_);
        if (rc < 0) throw Error(rc, message(rc));
    }

    ~Sensor() { abp_close(dev_); }

    Sensor(const Sensor&) = delete;
    Sensor& operator=(const Sensor&) = delete;
    Sensor(Sensor&& o) noexcept : dev_(std::exchange(o.dev_, nullptr)) {}
    Sensor& operator=(Sensor&& o) noexcept {
        if (this != &o) { abp_close(dev_); dev_ = std::exchange(o.dev_, nullptr); }
        return *this;
    }

    // Returns ABP_OK or ABP_WARN_STALE_DATA, throws abp::Error on failure.
    int read(AbpReading& r) {
        int rc = abp_read(dev_, &r);
        if (rc < 0) throw Error(rc, message(rc));
        return rc;
    }

    AbpReading read() {
        AbpReading r{};
        read(r);
        return r;
    }

    double readMbar() { return read().pressure_mbar; }

    // Zeroing: both ports at the same pressure! Returns the new offset (mbar).
    double zero(int samples = 50) {
        double off = 0.0;
        check(abp_zero(dev_, samples, &off));
        return off;
    }

    void setOffset(double mbar) { check(abp_set_offset(dev_, mbar)); }

    double offset() const {
        double off = 0.0;
        check(abp_get_offset(dev_, &off));
        return off;
    }

    AbpDevice* handle() const noexcept { return dev_; }

private:
    static void check(int rc) {
        if (rc < 0) throw Error(rc, message(rc));
    }

    static std::string message(int rc) {
        std::string m = abp_result_string(rc);
        const char* detail = abp_last_error();
        if (detail && *detail) { m += ": "; m += detail; }
        return m;
    }

    AbpDevice* dev_ = nullptr;
};

} // namespace abp
