#pragma once

#include "native.hpp"

namespace advanced
{
    inline std::uint64_t sizeUid{};
    inline void* originalPageBuilder{};
    constexpr DWORD NativeGroupForName = 0x3e6f00;

    inline bool isSizeRow(void* item)
    {
        return sizeUid && field<std::uint64_t>(item, 0) == sizeUid &&
               field<std::uint8_t>(item, 0x20) == 2 && isExpanded(item);
    }

    inline bool groupForRow(void* agent, std::uint64_t name, std::uint8_t* result, void* item)
    {
        if (isSizeRow(item))
        {
            *result = CharacterSizeGroup;
            return true;
        }
        return native<bool (*)(void*, std::uint64_t, std::uint8_t*)>(NativeGroupForName)(agent, name, result);
    }

    template <class Build>
    auto sizeSites(Build build, void** resume)
    {
        return std::array<Site, 3>{{
            {0x3fa310, {0x48,0x8b,0xc4,0x48,0x89}, {0x48,0x08,0x55,0x53,0x57},
                {0x90,0x90,0x90}, reinterpret_cast<std::uintptr_t>(build), resume, 7},
            {0x3fa1fb, {0xe8,0x00,0xcd,0xfe,0xff}, {0x84,0xc0,0x74,0x75,0x49},
                {0x49,0x89,0xf9}, reinterpret_cast<std::uintptr_t>(&groupForRow)}, // mov r9,rdi
            {0x6253762, {0xe8,0x99,0x37,0x19,0xfa}, {0x84,0xc0,0x74,0x2d,0xf3},
                {0x49,0x89,0xd9}, reinterpret_cast<std::uintptr_t>(&groupForRow)}, // mov r9,rbx
        }};
    }
}
