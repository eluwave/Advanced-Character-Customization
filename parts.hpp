#pragma once

#include "native.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>

namespace advanced
{
    struct PartId
    {
        std::uint8_t gender, category;
        std::uint16_t padding;
        std::uint32_t type, index;

        constexpr bool operator==(const PartId& other) const
        {
            return gender == other.gender && category == other.category && type == other.type && index == other.index;
        }
    };
    static_assert(sizeof(PartId) == 12 && offsetof(PartId, type) == 4 && offsetof(PartId, index) == 8);

    struct Part
    {
        PartId id;
        const char* label;
    };
#include "catalog.inc"
    inline constexpr std::size_t PartCount = std::size(face_type) + std::size(hair_type);
    static_assert(std::size(face_type) == 70 && std::size(hair_type) == 180);

    struct PartArray
    {
        PartId* data;
        std::int32_t count, capacity;
    };
    static_assert(sizeof(PartArray) == 16);

    struct PendingParts
    {
        std::array<PartId, PartCount> ids{};
        std::size_t count{}, missing{};
    };

    // The game puts the global array index into each visible choice. Only
    // append: inserting, removing or reordering stock IDs breaks selection.
    template <class IsAvailable>
    PendingParts collectParts(std::span<const PartId> stock, std::uint8_t preferredGender, IsAvailable available)
    {
        PendingParts result;
        for (bool matchingGender : {true, false})
        {
            for (auto group : {std::span<const Part>(hair_type), std::span<const Part>(face_type)})
            {
                for (const auto& part : group)
                {
                    if (part.id.type == 0 || (part.id.gender == preferredGender) != matchingGender)
                        continue;
                    auto pending = std::span(result.ids).first(result.count);
                    if (std::ranges::find(stock, part.id) != stock.end() ||
                        std::ranges::find(pending, part.id) != pending.end())
                        continue;
                    if (available(part.id))
                        result.ids[result.count++] = part.id;
                    else
                        ++result.missing;
                }
            }
        }
        // The game filters the combined catalogue into Hair and Face.
        // Add both no-mesh choices after every asset-backed part.
        for (auto group : {std::span<const Part>(hair_type), std::span<const Part>(face_type)})
            for (const auto& part : group)
                if (part.id.type == 0 && std::ranges::find(stock, part.id) == stock.end())
                    result.ids[result.count++] = part.id;
        return result;
    }

    inline const Part* findPart(PartId id)
    {
        const std::span<const Part> group = id.category == 0 ? std::span<const Part>(hair_type) : std::span<const Part>(face_type);
        const auto it = std::ranges::find(group, id, &Part::id);
        return it == group.end() ? nullptr : &*it;
    }

    template <class Build, class Text>
    auto partSites(Build build, Text text)
    {
        return std::array<Site, 2>{{
            {0x3f8600, {0xe9,0x2b,0x82,0xe5,0x05}, {0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90}, reinterpret_cast<std::uintptr_t>(build)},
            {0x3fb0da, {0xe8,0x41,0xbd,0x17,0x00}, {0x48,0x8d,0x95,0xe8,0x03},
                {0x4d,0x89,0xe8}, reinterpret_cast<std::uintptr_t>(text)}, // mov r8,r13
        }};
    }
}
