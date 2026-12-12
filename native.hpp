#pragma once

#include "figure.hpp"

#include <Windows.h>
#include <array>
#include <cstring>
#include <span>

namespace advanced
{
    // Shipping PC 1.9.0. All edits are local call sites in the appearance
    // editor, not changes to shared figure setters used by other characters.
    inline constexpr DWORD GameTimestamp = 0x5e0517a6;
    inline constexpr DWORD GameImageSize = 0x0fa65000;
    inline constexpr DWORD CurrentGetter = 0x449d10;
    inline constexpr DWORD DefaultGetter = 0x446550;
    inline constexpr DWORD StockSetter = 0x459c50;
    inline unsigned char* image{};

    template <class T>
    T& field(void* object, std::size_t offset)
    {
        return *reinterpret_cast<T*>(static_cast<unsigned char*>(object) + offset);
    }

    template <class Fn>
    Fn native(DWORD rva)
    {
        return reinterpret_cast<Fn>(image + rva);
    }

    constexpr std::size_t ItemEdit = 0x38, ItemMin = 0x40, ItemMax = 0x44;

    inline bool isExpanded(void* item)
    {
        return field<std::uint8_t>(item, ItemEdit) == 1 &&
               field<float>(item, ItemMin) == SliderMin && field<float>(item, ItemMax) == SliderMax;
    }

    using GetFigure = float (*)(const float*, std::uint8_t);
    using SetFigure = void (*)(float*, std::uint8_t, float);

    struct SavedFigure
    {
        std::int32_t config, padding;
        const float* values;
        std::int32_t count, capacity;
    };
    static_assert(offsetof(SavedFigure, values) == 8);

    inline void restoreFigure(float* destination, const SavedFigure* saved)
    {
        if (!destination || !saved || !saved->values || saved->count < 1 || saved->count > saved->capacity)
            return;
        const auto count = std::min(static_cast<std::size_t>(saved->count), FigureGroupCount);
        for (std::size_t i = 0; i != count; ++i)
            destination[i] = restoreValue(saved->values[i], i);
    }

    enum PreviewIndex : std::size_t {
        Calf, ChestHeight, Separation, Feet, Forearm, PreviewCount
    };
    // The FName overload called by the native figure generator takes ANSICHAR,
    // unlike the FText display function, which takes wide characters.
    inline std::uint64_t gameName(const char* text, int findOrAdd)
    {
        std::uint64_t id{};
        native<void* (*)(void*, const char*, int)>(0x10545d0)(&id, text, findOrAdd);
        return id;
    }

    inline constexpr const char* PreviewNames[]{
        "ACC_Calf", "ACC_ChestHeight", "ACC_Separation", "ACC_Feet", "ACC_Forearm"
    };
    static_assert(std::size(PreviewNames) == PreviewCount);

    inline constexpr const wchar_t* PreviewLabels[]{
        L"Calf Thickness", L"Chest Height", L"Chest Separation", L"Foot Size", L"Forearm Thickness"
    };
    static_assert(std::size(PreviewLabels) == PreviewCount);
    using PreviewValues = std::array<float, PreviewCount>;
    struct PreviewFrame { const float* figure{}; PreviewValues values{}; unsigned seen{}; };
    inline thread_local PreviewFrame preview;
    inline std::array<std::uint64_t, PreviewCount> previewUids{};
    inline bool distinctPreviewNames(std::uint64_t sizeName)
    {
        for (std::size_t i=0; i<previewUids.size(); ++i)
        {
            if (!previewUids[i] || previewUids[i] == sizeName) return false;
            for (std::size_t j=0; j<i; ++j)
                if (previewUids[i] == previewUids[j]) return false;
        }
        return true;
    }
    inline constexpr std::uint8_t PreviewBase = 64;
    inline bool previewGroup(std::uint8_t group)
    {
        return group >= PreviewBase && group < PreviewBase + PreviewCount;
    }

    inline float loadCurrent(const float* figure, std::uint8_t group, void* item)
    {
        if (previewGroup(group))
            return std::clamp(field<float>(item, 0x3c) / 100.f + .5f, 0.f, 1.f);
        const float stored = native<GetFigure>(CurrentGetter)(figure, group);
        if (group == CharacterSizeGroup && isExpanded(item))
            return sizeFraction(stored);
        if (group >= CharacterSizeGroup || field<std::uint8_t>(item, ItemEdit) != 1)
            return stored;
        const float previousMin = field<float>(item, ItemMin);
        if (previousMin == StockMin && field<float>(item, ItemMax) == StockMax)
        {
            field<float>(item, ItemMin) = SliderMin;
            field<float>(item, ItemMax) = SliderMax;
        }
        // The native caller cached MinValue before this call, and reads
        // MaxValue afterward. Account for that on the first update.
        return isExpanded(item) ? fractionForBounds(stored, previousMin, SliderMax) : stored;
    }

    inline float loadDefault(const float* figure, std::uint8_t group, void* item)
    {
        if (previewGroup(group)) return .5f;
        const float stored = native<GetFigure>(DefaultGetter)(figure, group);
        if (group == CharacterSizeGroup && isExpanded(item))
            return sizeFraction(stored);
        return group < CharacterSizeGroup && isExpanded(item)
            ? fractionForBounds(stored, SliderMin, SliderMax) : stored;
    }

    inline void storeFigure(float* figure, std::uint8_t group, float fraction, void* item)
    {
        if (previewGroup(group))
        {
            if (preview.figure != figure) preview = {figure};
            preview.seen |= 1u << (group - PreviewBase);
            preview.values[group - PreviewBase] = std::isfinite(fraction)
                ? std::clamp(2.f*fraction-1.f, -1.f, 1.f) : 0.f;
            return;
        }
        if (group == CharacterSizeGroup && isExpanded(item))
            figure[group] = encodeSize(fraction);
        else if (group < CharacterSizeGroup && isExpanded(item))
            figure[group] = encodeExpandedFraction(fraction);
        else
            native<SetFigure>(StockSetter)(figure, group, fraction);
    }

    struct Site
    {
        DWORD call;
        std::array<unsigned char, 5> original;
        std::array<unsigned char, 5> following;
        std::array<unsigned char, 3> argument;
        std::uintptr_t target;
        void** resume{};
        std::size_t replay{};
        int immediateOffset{-1};
        unsigned char immediateValue{};
    };

    // Native item decoder has the current item in RDI. The figure recompute
    // loop has it in RBX. Pass it as argument three or four.
    inline const Site SliderSites[] = {
            {0x3fa222, {0xe8,0xe9,0xfa,0x04,0x00}, {0xf3,0x0f,0x10,0x4f,0x44},
                {0x49,0x89,0xf8}, reinterpret_cast<std::uintptr_t>(&loadCurrent)}, // mov r8,rdi
            {0x3fa253, {0xe8,0xf8,0xc2,0x04,0x00}, {0xf3,0x0f,0x10,0x4f,0x44},
                {0x49,0x89,0xf8}, reinterpret_cast<std::uintptr_t>(&loadDefault)},
            {0x6253793, {0xe8,0xb8,0x64,0x20,0xfa}, {0x48,0x81,0xc3,0x88,0x00},
                {0x49,0x89,0xd9}, reinterpret_cast<std::uintptr_t>(&storeFigure)}, // mov r9,rbx
            // Outside the character editor, save/preset loading passed all
            // 14 values through this separate, narrower import clamp.
            {0x453bf0, {0xe9,0x2b,0xf0,0xec,0x05}, {0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90}, reinterpret_cast<std::uintptr_t>(&restoreFigure)},
    };

    class NativeHooks
    {
        struct Edit
        {
            unsigned char* word{};
            LONG64 original{};
            LONG64 replacement{};
        };
        Edit edits[8]{};
        unsigned char* relay{};
        std::size_t applied{};

        static unsigned char* allocateNear()
        {
            SYSTEM_INFO system{};
            GetSystemInfo(&system);
            const auto start = reinterpret_cast<std::uintptr_t>(image);
            const auto granularity = system.dwAllocationGranularity;
            const auto limit = start + 0x70000000;
            auto cursor = start + GameImageSize;
            MEMORY_BASIC_INFORMATION region{};
            while (cursor < limit && VirtualQuery(reinterpret_cast<void*>(cursor), &region, sizeof(region)))
            {
                const auto next = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
                const auto aligned = (cursor + granularity - 1) & ~(static_cast<std::uintptr_t>(granularity) - 1);
                if (region.State == MEM_FREE && aligned < limit && next > aligned && next - aligned >= 4096)
                    if (auto* ptr = VirtualAlloc(reinterpret_cast<void*>(aligned), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE))
                        return static_cast<unsigned char*>(ptr);
                if (next <= cursor)
                    break;
                cursor = next;
            }
            return nullptr;
        }

        static bool replace(const Edit& edit, bool restore)
        {
            DWORD protection{};
            if (!VirtualProtect(edit.word, 8, PAGE_EXECUTE_READWRITE, &protection))
                return false;
            const auto before = restore ? edit.replacement : edit.original;
            const auto after = restore ? edit.original : edit.replacement;
            const bool ok = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(edit.word), after, before) == before;
            FlushInstructionCache(GetCurrentProcess(), edit.word, 8);
            DWORD unused{};
            VirtualProtect(edit.word, 8, protection, &unused);
            return ok;
        }

    public:
        static bool supportsExecutable()
        {
            if (!image)
                return false;
            const auto& dos = field<IMAGE_DOS_HEADER>(image, 0);
            if (dos.e_magic != IMAGE_DOS_SIGNATURE)
                return false;
            const auto& pe = field<IMAGE_NT_HEADERS64>(image, dos.e_lfanew);
            return pe.Signature == IMAGE_NT_SIGNATURE && pe.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
                   pe.FileHeader.TimeDateStamp == GameTimestamp && pe.OptionalHeader.SizeOfImage == GameImageSize;
        }

        bool install(std::span<const Site> sites)
        {
            if (sites.empty() || sites.size() > std::size(edits))
                return false;
            if (applied)
                return applied == sites.size();
            for (const auto& site : sites)
                if (std::memcmp(image + site.call, site.original.data(), site.original.size()) ||
                    std::memcmp(image + site.call + 5, site.following.data(), site.following.size()))
                    return false;
            relay = allocateNear();
            if (!relay)
                return false;

            for (std::size_t i = 0; i != sites.size(); ++i)
            {
                const auto& site = sites[i];
                auto& edit = edits[i];
                if (site.immediateOffset >= 0)
                {
                    if (site.immediateOffset >= static_cast<int>(site.original.size()))
                    {
                        remove();
                        return false;
                    }
                    const DWORD address = site.call + site.immediateOffset;
                    edit.word = image + (address & ~DWORD{7});
                    std::memcpy(&edit.original, edit.word, 8);
                    edit.replacement = edit.original;
                    reinterpret_cast<unsigned char*>(&edit.replacement)[address & 7] = site.immediateValue;
                    continue;
                }
                auto* stub = relay + i * 64;
                std::memcpy(stub, site.argument.data(), site.argument.size());
                const unsigned char absoluteJump[]{0xff, 0x25, 0, 0, 0, 0};
                std::memcpy(stub + 3, absoluteJump, sizeof(absoluteJump)); // jmp [rip]
                std::memcpy(stub + 9, &site.target, sizeof(site.target));
                const auto diff = reinterpret_cast<std::intptr_t>(stub) -
                                  reinterpret_cast<std::intptr_t>(image + site.call + 5);
                const auto rel32 = static_cast<std::int32_t>(diff);
                edit.word = image + (site.call & ~DWORD{7});
                std::memcpy(&edit.original, edit.word, 8);
                edit.replacement = edit.original;
                auto* bytes = reinterpret_cast<unsigned char*>(&edit.replacement);
                if (site.replay)
                {
                    if ((site.call & 7) || site.replay < 5 || site.replay > 8 || !site.resume)
                    {
                        remove();
                        return false;
                    }
                    // Replay only complete, straight-line instructions
                    // before the original function changes its stack.
                    auto* original = stub + 32;
                    std::memcpy(original, image + site.call, site.replay);
                    std::memcpy(original + site.replay, absoluteJump, sizeof(absoluteJump));
                    const auto destination = reinterpret_cast<std::uintptr_t>(image + site.call + site.replay);
                    std::memcpy(original + site.replay + 6, &destination, sizeof(destination));
                    *site.resume = original;
                    bytes[0] = 0xe9;
                }
                // Patch only the rel32 operand, in one aligned 8-byte write.
                const auto offset = (site.call & 7) + 1;
                if (offset > 4 || diff != rel32)
                {
                    remove();
                    return false;
                }
                std::memcpy(bytes + offset, &rel32, 4);
            }
            DWORD unused{};
            if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &unused) ||
                !FlushInstructionCache(GetCurrentProcess(), relay, 4096))
            {
                remove();
                return false;
            }
            // Stubs may be executing while UE4SS stops. Pin this DLL until the
            // game exits so a racing return cannot enter unmapped code.
            HMODULE ownModule{};
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                    reinterpret_cast<LPCWSTR>(&loadCurrent), &ownModule))
            {
                remove();
                return false;
            }
            for (const auto& edit : std::span(edits).first(sites.size()))
            {
                if (!replace(edit, false))
                {
                    remove();
                    return false;
                }
                ++applied;
            }
            return true;
        }

        void remove()
        {
            const bool wasLive = applied != 0;
            while (applied)
                if (!replace(edits[--applied], true))
                    OutputDebugStringW(L"[AdvancedCustomization] Native hook restore failed; restart the game.");
            // Keep a live relay readable/executable until process exit.
            if (relay && !wasLive)
                VirtualFree(relay, 0, MEM_RELEASE);
            relay = nullptr;
        }
    };
}
