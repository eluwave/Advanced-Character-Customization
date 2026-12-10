#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace advanced
{
    inline constexpr float StockMin = -10.0f;
    inline constexpr float StockMax = 10.0f;
    inline constexpr float SliderMin = -50.0f;
    inline constexpr float SliderMax = 50.0f;
    inline constexpr std::uint8_t CharacterSizeGroup = 13;
    inline constexpr std::size_t FigureGroupCount = 14;

    constexpr float decode(float stored)
    {
        return StockMin + (StockMax - StockMin) * stored;
    }

    constexpr float encode(float slider)
    {
        return (slider - StockMin) / (StockMax - StockMin);
    }

    // The original caller still applies its own affine transform. Return the
    // fraction that makes it display the old scale with the new UI end points.
    constexpr float fractionForBounds(float stored, float min, float max)
    {
        return (decode(stored) - min) / (max - min);
    }

    inline float encodeExpandedFraction(float fraction)
    {
        if (!std::isfinite(fraction))
            return encode(0.0f);
        return encode(SliderMin + (SliderMax - SliderMin) * std::clamp(fraction, 0.0f, 1.0f));
    }

    constexpr float sizeFraction(float stored)
    {
        return (100.0f * stored - SliderMin) / (SliderMax - SliderMin);
    }

    inline float encodeSize(float fraction)
    {
        return std::isfinite(fraction)
            ? (SliderMin + (SliderMax - SliderMin) * std::clamp(fraction, 0.0f, 1.0f)) / 100.0f
            : 0.0f;
    }

    inline float restoreValue(float value, std::size_t group)
    {
        // The global figure scale uses a raw additive value, not the
        // body's -10..10 normalization. Preserve its stock load bounds.
        const auto min = group == CharacterSizeGroup ? -0.99f : encode(SliderMin);
        const auto max = group == CharacterSizeGroup ? 1.0f : encode(SliderMax);
        return std::isnan(value) ? min : std::clamp(value, min, max);
    }
}
