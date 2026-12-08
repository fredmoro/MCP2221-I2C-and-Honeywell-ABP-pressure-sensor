// Honeywell ABP I2C data decoding (ABP series datasheet, "I2C communication").
#pragma once

#include "abp_mcp2221.h"

#include <cstdint>

namespace abp {

constexpr double kMbarPerPsi = 68.947572931683;

// raw: 4 bytes read from the sensor
//   byte0[7:6] status, byte0[5:0]+byte1 = 14-bit bridge data,
//   byte2 + byte3[7:5] = 11-bit temperature data.
inline void decodeAbp(const uint8_t raw[4], const AbpConfig& cfg, AbpReading& r) {
    r.status             = static_cast<uint8_t>(raw[0] >> 6);
    r.pressure_counts    = static_cast<uint16_t>(((raw[0] & 0x3F) << 8) | raw[1]);
    r.temperature_counts = static_cast<uint16_t>(((raw[2] << 8) | raw[3]) >> 5);

    const double span = static_cast<double>(cfg.output_max_counts) - cfg.output_min_counts;
    r.pressure_psi = (static_cast<double>(r.pressure_counts) - cfg.output_min_counts) *
                         (cfg.pmax_psi - cfg.pmin_psi) / span + cfg.pmin_psi;
    r.pressure_mbar = r.pressure_psi * kMbarPerPsi;
    r.temperature_c = r.temperature_counts * 200.0 / 2047.0 - 50.0;
}

} // namespace abp
