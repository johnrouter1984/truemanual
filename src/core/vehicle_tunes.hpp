// From NativeTransmission by 0xAuro (GPL-3.0-or-later), https://github.com/0xAuro/NativeTransmission,
// which has it from DriveLab (MIT), https://codefloe.com/eswrg1243124srg/DriveLab.
// Pure real-world vehicle powerband & gearing tune math (ported from DriveLab, MIT License).
// Zero Win32 / VISE dependencies; deterministic and unit-tested.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "core/vehicle_tunes_data.hpp"

namespace mt {

inline constexpr std::size_t kMaxTuneGears = 10;

// Looks up a calibrated real-world tune by 32-bit JOAAT vehicle model hash.
// Returns nullptr if the model has no tune entry.
const tunes_data::TuneEntry* find_vehicle_tune(std::uint32_t model_joaat) noexcept;

// Computes tuned gear ratios into `out[0..count-1]` from stock ratios:
// - Negative (reverse) ratios stay stock.
// - Forward ratios scale by 1 / (gear_scale * gear_div), and when the tune carries
//   real-world forward gear ratios, resamples their log-space step shape while
//   preserving the game's first-to-top gear spread.
std::size_t compute_tuned_ratios(const float* stock, std::size_t count, const tunes_data::TuneEntry& spec,
                                 float* out) noexcept;

// Evaluates the speed-dependent torque multiplier from the tune's piecewise-linear curve
// (or default v^2 launch->full ramp if no curve points exist), clamping reverse gear
// push so reverse never pulls harder than stock 1st gear.
float eval_tune_torque_mult(const tunes_data::TuneEntry& spec, float mph, const float* stock_ratios, std::size_t count,
                            bool in_gear_zero) noexcept;

// Validates stock ratio array & engine definition torque before recording a baseline.
bool tune_baseline_valid(const float* ratios, std::size_t count, float torque) noexcept;

// The game's own gearing and torque of each model tuned. They are of the model, not of one car, so what was written
// and never put back (the car went away first) must not be taken for the game's own the next time.
class TuneMemory {
public:
    struct Own {
        std::uint32_t joaat = 0;
        std::size_t count = 0;
        std::array<float, kMaxTuneGears> ratios{};
        float torque = 0.0f;
    };

    // A car of this model as it is now. nullptr when that makes no sense, or for one model too many.
    const Own* meet(std::uint32_t joaat, const float* ratios, std::size_t count, float torque) noexcept;
    const Own* find(std::uint32_t joaat) const noexcept;
    // What it has been given, and that its own is back.
    void gave(std::uint32_t joaat, const float* ratios, std::size_t count, float torque) noexcept;
    void put_back(std::uint32_t joaat) noexcept;

private:
    struct Model {
        Own own;
        std::array<float, kMaxTuneGears> given{};
        float given_torque = 0.0f;
        bool tuned = false;
    };
    Model* model(std::uint32_t joaat) noexcept;
    std::array<Model, tunes_data::kTunes.size()> models_{};  // room for every model with a tune
    std::size_t size_ = 0;
};

}  // namespace mt
