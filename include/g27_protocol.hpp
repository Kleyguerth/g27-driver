#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace g27 {

constexpr uint16_t LOGITECH_VID = 0x046D;
constexpr uint16_t G27_COMPAT_PID = 0xC294; // Driving Force compatibility mode (200 deg)
constexpr uint16_t G27_NATIVE_PID = 0xC29B; // G27 native mode (900 deg, LEDs, full FFB)

constexpr uint16_t MIN_RANGE_DEG = 40;
constexpr uint16_t MAX_RANGE_DEG = 900;

using Report7 = std::array<uint8_t, 7>;

// Vendor-specific command: switch from compatibility mode (0xC294) to native G27 (0xC29B).
// After sending both reports, the wheel re-enumerates on USB as PID 0xC29B.
inline Report7 cmd_native_mode_step1() {
    return {0xF8, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00};
}

inline Report7 cmd_native_mode_step2() {
    return {0xF8, 0x09, 0x04, 0x01, 0x00, 0x00, 0x00};
}

// Set physical wheel rotation range in degrees (40..900).
inline Report7 cmd_set_range(uint16_t degrees) {
    const uint16_t clamped = std::clamp(degrees, MIN_RANGE_DEG, MAX_RANGE_DEG);
    const uint8_t lo = static_cast<uint8_t>(clamped & 0xFF);
    const uint8_t hi = static_cast<uint8_t>((clamped >> 8) & 0xFF);
    return {0xF8, 0x81, lo, hi, 0x00, 0x00, 0x00};
}

// Set the 5 RPM shift LEDs (bits 0..4 = green -> amber -> red).
inline Report7 cmd_set_leds(uint8_t mask) {
    return {0xF8, 0x12, static_cast<uint8_t>(mask & 0x1F), 0x00, 0x00, 0x00, 0x00};
}

// Stop all active Force Feedback slots.
inline Report7 cmd_stop_all_forces() {
    return {0xF3, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
}

// Disable hardware auto-center spring.
inline Report7 cmd_autocenter_off() {
    return {0xF5, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
}

// Enable hardware auto-center spring with configurable strength/clip (0..255).
inline Report7 cmd_autocenter_params(uint8_t k1, uint8_t k2, uint8_t clip) {
    return {0xFE, 0x0D, k1, k2, clip, 0x00, 0x00};
}

inline Report7 cmd_autocenter_on() {
    return {0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
}

// Slot mask helper: slot 0..3 -> 0x10, 0x20, 0x40, 0x80.
inline uint8_t slot_mask(uint8_t slot) {
    return static_cast<uint8_t>(0x10u << (slot & 0x03u));
}

// Download & Play Constant Force on a hardware slot (0..3).
// force_u8: 0x80 = neutral, 0x00 = full left, 0xFF = full right.
inline Report7 cmd_constant_force(uint8_t slot, uint8_t force_u8) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x01u); // Download & Play
    return {header, 0x00, force_u8, 0x00, 0x00, 0x00, 0x00};
}

// Download & Play Standard Spring effect on a hardware slot (0..3).
// d1, d2: deadband/center bounds (0..255, 0x80 = center)
// k1, k2: negative/positive slope (0..7)
// s1, s2: negative/positive sign/direction (0 or 1)
// clip: maximum force clip (0..255)
inline Report7 cmd_spring_force(uint8_t slot, uint8_t d1, uint8_t d2, uint8_t k1, uint8_t k2, uint8_t s1, uint8_t s2, uint8_t clip) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x01u);
    const uint8_t k = static_cast<uint8_t>(((k2 & 0x07u) << 4) | (k1 & 0x07u));
    const uint8_t s = static_cast<uint8_t>(((s2 & 0x01u) << 4) | (s1 & 0x01u));
    return {header, 0x01, d1, d2, k, s, clip};
}

// Download & Play High-Resolution Spring effect (0x0B) on a hardware slot (0..3).
// d1, d2: deadband bounds (0..255, 0x80 = center)
// k1, k2: negative/positive slope (0..15)
// s1, s2: negative/positive sign/direction (0 or 1)
// clip: maximum force clip (0..255)
inline Report7 cmd_hires_spring_force(uint8_t slot, uint8_t d1, uint8_t d2, uint8_t k1, uint8_t k2, uint8_t s1, uint8_t s2, uint8_t clip) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x01u);
    const uint8_t k = static_cast<uint8_t>(((k2 & 0x0Fu) << 4) | (k1 & 0x0Fu));
    const uint8_t s = static_cast<uint8_t>(((s2 & 0x01u) << 4) | (s1 & 0x01u));
    return {header, 0x0B, d1, d2, k, s, clip};
}

// Download & Play Damper effect on a hardware slot (0..3).
// k1, k2: negative/positive velocity coefficient (0..15)
// s1, s2: negative/positive direction sign (0 or 1)
// clip: maximum force clip (0..255)
inline Report7 cmd_damper_force(uint8_t slot, uint8_t k1, uint8_t s1, uint8_t k2, uint8_t s2, uint8_t clip) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x01u);
    return {header, 0x02, static_cast<uint8_t>(k1 & 0x0Fu), static_cast<uint8_t>(s1 & 0x01u),
            static_cast<uint8_t>(k2 & 0x0Fu), static_cast<uint8_t>(s2 & 0x01u), clip};
}

// Download & Play Trapezoid/Periodic effect on a hardware slot (0..3).
// l1, l2: upper/lower force levels (0x00..0xFF, 0x80 = neutral)
// t1, t2, t3: timing parameters (0..15)
// s1, s2: step sizes (0..15)
inline Report7 cmd_trapezoid_force(uint8_t slot, uint8_t l1, uint8_t l2, uint8_t t1, uint8_t t2, uint8_t t3, uint8_t s1, uint8_t s2) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x01u);
    const uint8_t t1_t2 = static_cast<uint8_t>(((t2 & 0x0Fu) << 4) | (t1 & 0x0Fu));
    const uint8_t t3_s1 = static_cast<uint8_t>(((s1 & 0x0Fu) << 4) | (t3 & 0x0Fu));
    return {header, 0x06, l1, l2, t1_t2, t3_s1, static_cast<uint8_t>(s2 & 0x0Fu)};
}

// Stop a specific hardware FFB slot (0..3).
inline Report7 cmd_stop_slot(uint8_t slot) {
    const uint8_t header = static_cast<uint8_t>(slot_mask(slot) | 0x03u); // Stop
    return {header, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
}

// Compute boundary spring (soft-lock wall) on the given slot for ranges < 900 deg.
// Uses raw 900-deg encoder coordinates (verified on G27 hardware with 0x0B).
inline Report7 cmd_softlock_spring(uint8_t slot, uint16_t degrees) {
    const uint16_t clamped = std::clamp(degrees, MIN_RANGE_DEG, MAX_RANGE_DEG);
    if (clamped >= MAX_RANGE_DEG) {
        return cmd_stop_slot(slot);
    }
    const int half_span = static_cast<int>(std::lround((static_cast<double>(clamped) / 900.0) * 127.0));
    const uint8_t d1 = static_cast<uint8_t>(std::clamp(128 - half_span, 0, 255));
    const uint8_t d2 = static_cast<uint8_t>(std::clamp(128 + half_span, 0, 255));
    return cmd_hires_spring_force(slot, d1, d2, 15, 15, 0, 0, 255);
}

} // namespace g27
