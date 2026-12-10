#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "native.hpp"
#include "parts.hpp"
#include "size_slider.hpp"

#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <Unreal/Core/HAL/UnrealMemory.hpp>

namespace advanced
{
    namespace
    {
        constexpr DWORD BuildAppearance = 0x6250830;
        constexpr DWORD GetCatalogue = 0x41b090;
        constexpr DWORD FindCatalogueEntry = 0x447110;
        constexpr DWORD ResolveNativeText = 0x576e20;
        constexpr DWORD MakeLiteralText = 0x2108490;
        constexpr DWORD MakeName = 0x10545d0;
        constexpr DWORD CopyAppearanceItem = 0x3d3710;
        constexpr DWORD DestroyAppearanceItem = 0x3d66f0;
        constexpr std::size_t AgentParts = 0x6a8;
        constexpr std::size_t AgentGender = 0x769;
        constexpr std::size_t AgentSheet = 0x658;

        struct LabelRange
        {
            void* agent{};
            const PartId* base{};
            int first{}, end{};
        };
        thread_local LabelRange labels;

        // This runs before the native page builder assigns row indices. The
        // game owns the expanded array and uses it to update the preview and save.
        void addNativeParts(void* agent)
        {
            if (!agent || !field<void*>(agent, AgentSheet))
                return;
            auto& parts = field<PartArray>(agent, AgentParts);
            const auto gender = field<std::uint8_t>(agent, AgentGender);
            if (!parts.data || parts.count < 1 || parts.count > 4096 ||
                parts.capacity < parts.count || parts.capacity > 8192 || gender > 1)
                return;
            if (labels.agent != agent || labels.base != parts.data || labels.end != parts.count)
                labels = {};
            const auto* catalogue = native<const void* (*)()>(GetCatalogue)();
            if (!catalogue)
                return;
            const auto pending = collectParts(std::span(parts.data, static_cast<std::size_t>(parts.count)), gender,
                [catalogue](const PartId& id) {
                    const auto* entry = native<const PartId* (*)(const void*, const PartId*)>(FindCatalogueEntry)(catalogue, &id);
                    return entry && *entry == id;
                });
            if (!pending.count)
                return;

            const int first = labels.base ? labels.first : parts.count;
            const int total = parts.count + static_cast<int>(pending.count);
            if (total > parts.capacity)
            {
                auto* expanded = RC::Unreal::FMemory::Realloc(parts.data, sizeof(PartId) * total, alignof(PartId));
                if (!expanded)
                    return;
                parts.data = static_cast<PartId*>(expanded);
                parts.capacity = total;
            }
            std::copy_n(pending.ids.begin(), pending.count, parts.data + parts.count);
            parts.count = total;
            labels = {agent, parts.data, first, total};
            RC::Output::send<RC::LogLevel::Normal>(
                STR("[AdvancedCustomization] Added {} native face/hair choices; {} unregistered IDs skipped.\n"),
                pending.count, pending.missing);
        }

        void buildAppearance(void* agent)
        {
            try
            {
                addNativeParts(agent);
            }
            catch (...)
            {
                RC::Output::send<RC::LogLevel::Warning>(
                    STR("[AdvancedCustomization] Could not expand the catalog; using the original selections.\n"));
            }
            native<void (*)(void*)>(BuildAppearance)(agent);
        }

        struct StringView
        {
            const wchar_t* data;
            std::int32_t count, capacity;
        };

        struct AppearanceItems
        {
            unsigned char* data;
            int count, capacity;
        };
        constexpr std::size_t ItemSize = 0x88, DisplayName = 0x68;
        constexpr std::size_t NativeTextSize = 0x18;

        void* ensureGlobalSize(void* page)
        {
            auto& items = field<AppearanceItems>(page, 0x58);
            if (!items.data || items.count < 8 || items.count > 256 ||
                items.capacity < items.count || items.capacity > 512)
                return nullptr;

            int shapeCount{}, prototype = -1;
            for (int i = 0; i != items.count; ++i)
            {
                auto* item = items.data + i * ItemSize;
                if (isSizeRow(item))
                    return item;
                if (field<std::uint8_t>(item, 0x20) == 2 && field<std::uint8_t>(item, ItemEdit) == 1)
                {
                    if (prototype < 0)
                        prototype = i;
                    ++shapeCount;
                }
            }
            if (shapeCount < 8)
                return nullptr;
            if (!sizeUid)
                native<void* (*)(void*, const wchar_t*, int)>(MakeName)(&sizeUid, L"AdvancedCustomization_GlobalCharacterSize", 1);
            if (!sizeUid)
                return nullptr;
            if (items.count == items.capacity)
            {
                const int capacity = items.count + 1;
                auto* expanded = RC::Unreal::FMemory::Realloc(items.data, ItemSize * capacity, 8);
                if (!expanded)
                    return nullptr;
                items.data = static_cast<unsigned char*>(expanded);
                items.capacity = capacity;
            }
            // Relocate the existing rows, including their owned UE values.
            // The first slot is now uninitialized; deep-copy the prototype
            // from its new index.
            auto* item = items.data;
            std::memmove(item + ItemSize, item, ItemSize * items.count);
            native<void* (*)(void*, const void*)>(CopyAppearanceItem)(item, item + ItemSize * (prototype + 1));
            field<std::uint64_t>(item, 0) = sizeUid;
            field<float>(item, ItemMin) = SliderMin;
            field<float>(item, ItemMax) = SliderMax;
            field<std::uint8_t>(item, 0x49) = 0; // hidden
            field<std::uint8_t>(item, 0x4a) = 0; // disabled
            ++items.count;
            return item;
        }

        void buildPage(void* agent, void* page)
        {
            try
            {
                ensureGlobalSize(page);
            }
            catch (...)
            {
                RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Could not add the Character Size slider.\n"));
            }
            reinterpret_cast<void (*)(void*, void*)>(originalPageBuilder)(agent, page);
            // The game resolves display names during its build. Replace
            // only the custom row's text after that resolution, releasing
            // the old FText using the game's own item destructor.
            const auto& items = field<AppearanceItems>(page, 0x58);
            if (!items.data || items.count < 1 || items.count > 256 || items.count > items.capacity)
                return;
            auto* item = items.data;
            if (isSizeRow(item))
            {
                alignas(8) unsigned char old[ItemSize]{};
                std::memcpy(old + DisplayName, item + DisplayName, NativeTextSize);
                constexpr wchar_t label[] = L"Character Size";
                const StringView text{label, std::size(label), std::size(label)};
                native<void* (*)(void*, const StringView*)>(MakeLiteralText)(item + DisplayName, &text);
                native<void (*)(void*)>(DestroyAppearanceItem)(old);
            }
        }

        // For added rows, use the table's readable names (including variants
        // that don't have localized labels). For stock rows, keep game text.
        void* partText(const void* symbol, void* output, const PartId* id)
        {
            const auto addr = reinterpret_cast<std::uintptr_t>(id);
            if (labels.base && addr >= reinterpret_cast<std::uintptr_t>(labels.base + labels.first) &&
                addr < reinterpret_cast<std::uintptr_t>(labels.base + labels.end))
            {
                if (const auto* part = findPart(*id))
                {
                    wchar_t buffer[256]{};
                    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, part->label, -1,
                                                    buffer, static_cast<int>(std::size(buffer)));
                    if (length)
                    {
                        if (id->type != 0)
                        {
                            const auto* suffix = id->gender == 0 ? L" (Male)" : L" (Female)";
                            const auto suffixLength = static_cast<int>(std::wcslen(suffix));
                            if (length + suffixLength <= static_cast<int>(std::size(buffer)))
                            {
                                std::wmemcpy(buffer + length - 1, suffix, suffixLength + 1);
                                length += suffixLength;
                            }
                        }
                        const StringView text{buffer, length, length};
                        return native<void* (*)(void*, const StringView*)>(MakeLiteralText)(output, &text);
                    }
                }
            }
            return native<void* (*)(const void*, void*)>(ResolveNativeText)(symbol, output);
        }

        class AdvancedCustomization final : public RC::CppUserModBase
        {
        public:
            AdvancedCustomization()
            {
                ModName = STR("AdvancedCustomization");
                ModVersion = STR("0.3.1");
                ModAuthors = STR("eluwave (original table)");
                ModDescription = STR("Expanded body sliders and hidden face/hair parts in Fatal Bullet's native appearance menu.");
            }

            void on_unreal_init() override
            {
                image = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr));
                if (!NativeHooks::supportsExecutable())
                {
                    RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Unsupported game executable. Nothing installed.\n"));
                    return;
                }
                const bool sliders = sliderHooks.install(SliderSites);
                const bool parts = partHooks.install(partSites(&buildAppearance, &partText));
                const bool size = sliders && sizeHooks.install(sizeSites(&buildPage, &originalPageBuilder));
                RC::Output::send<RC::LogLevel::Normal>(
                    STR("[AdvancedCustomization] 0.3.1 ready. Native sliders and figure load: {}; native face/hair choices: {}; size slider: {}.\n"),
                    sliders, parts, size);
            }

            ~AdvancedCustomization() override
            {
                sizeHooks.remove();
                partHooks.remove();
                sliderHooks.remove();
            }

        private:
            NativeHooks sliderHooks, partHooks, sizeHooks;
        };
    }
}

extern "C" __declspec(dllexport) RC::CppUserModBase* start_mod()
{
    return new advanced::AdvancedCustomization();
}

extern "C" __declspec(dllexport) void uninstall_mod(RC::CppUserModBase* mod)
{
    delete mod;
}
