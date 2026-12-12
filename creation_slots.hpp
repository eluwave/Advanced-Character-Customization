#pragma once

#include "native.hpp"

namespace advanced
{
    inline constexpr int CreationSlots = 20;
    inline constexpr int VanillaCreationSlots = 5;
    inline constexpr int MaxCreationBank = 256;
    inline constexpr std::size_t SavedCreationStride = 0x60;
    inline constexpr std::size_t LiveCreationStride = 0x80;

    struct CreationBank
    {
        unsigned char* data;
        std::int32_t count, capacity;

        bool valid() const
        {
            return count >= 0 && count <= capacity && capacity >= 0 &&
                   count <= MaxCreationBank && (!capacity || data);
        }
    };
    static_assert(sizeof(CreationBank) == 16);

    inline int savedCreationCount(const CreationBank& live, bool vanillaOnly)
    {
        int count = live.count;
        if (vanillaOnly)
            return std::min(count, VanillaCreationSlots);
        // Avoid extending a player's actual save unless an extra slot is
        // used. The first pointer in each live slot is its avatar setting.
        while (count > VanillaCreationSlots)
        {
            std::uintptr_t setting{};
            std::memcpy(&setting, live.data + LiveCreationStride * (count - 1), sizeof(setting));
            if (setting)
                break;
            --count;
        }
        return count;
    }

    // Existing nested array allocations are relocated by the engine's
    // allocator. Construct only slots added beyond the old logical length.
    template <class Grow, class Initialize>
    bool reserveSavedCreationBank(CreationBank& bank, int desired, Grow grow, Initialize initialize)
    {
        if (!bank.valid() || desired < 0 || desired > MaxCreationBank)
            return false;
        if (desired <= bank.count)
            return true;
        if (desired > bank.capacity)
        {
            auto* expanded = grow(bank.data, SavedCreationStride * desired);
            if (!expanded)
                return false;
            bank.data = static_cast<unsigned char*>(expanded);
            bank.capacity = desired;
        }
        for (int i = bank.count; i < desired; ++i)
        {
            auto* slot = bank.data + SavedCreationStride * i;
            std::memset(slot, 0, SavedCreationStride);
            initialize(slot);
        }
        bank.count = desired;
        return true;
    }

    template <class Load, class Save>
    auto creationSites(Load load, Save save)
    {
        constexpr unsigned char n = CreationSlots;
        return std::array<Site, 7>{{
            // VGPlayerData initialises four separate preset banks (male/
            // female for player and ArFA-sys). Leave Custom Data alone.
            {0x623734c, {0x8d,0x53,0x05,0xe8,0x7c}, {0xfe,0x1b,0xfa,0x48,0x8d}, {}, 0, nullptr, 0, 2, n},
            {0x623735b, {0x8d,0x53,0x05,0xe8,0x6d}, {0xfe,0x1b,0xfa,0x48,0x8d}, {}, 0, nullptr, 0, 2, n},
            {0x623736d, {0x8d,0x53,0x05,0xe8,0x5b}, {0xfe,0x1b,0xfa,0x48,0x8d}, {}, 0, nullptr, 0, 2, n},
            {0x623737f, {0x8d,0x53,0x05,0xe8,0x49}, {0xfe,0x1b,0xfa,0x48,0x8d}, {}, 0, nullptr, 0, 2, n},
            // Creation Data row builder. The game's preview/selection uses
            // row identifiers and the actual array count.
            {0x3e5079, {0x83,0xfe,0x05,0x0f,0x8c}, {0x8e,0xfe,0xff,0xff,0x48}, {}, 0, nullptr, 0, 2, n},
            {0x3d8a30, {0xe9,0x2b,0x6a,0xd0,0x05}, {0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90}, reinterpret_cast<std::uintptr_t>(load)},
            {0x3d86d0, {0xe9,0x6b,0x66,0xd0,0x05}, {0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90}, reinterpret_cast<std::uintptr_t>(save)},
        }};
    }
}
