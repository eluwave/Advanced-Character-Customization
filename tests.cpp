#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "native.hpp"
#include "parts.hpp"
#include "size_slider.hpp"

#include <cassert>

static void checkGameImage(const wchar_t* path)
{
    using namespace advanced;
    // Map a private image in this test process. No game entry point runs,
    // and modifying a mapped instruction never writes to the executable.
    const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    assert(file != INVALID_HANDLE_VALUE);
    const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr);
    assert(mapping);
    image = static_cast<unsigned char*>(MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0));
    assert(image && NativeHooks::supportsExecutable());

    constexpr DWORD callSites[]{0x3fa222, 0x3fa253, 0x6253793, 0x453bf0, 0x3f8600, 0x3fb0da,
                                0x3fa310, 0x3fa1fb, 0x6253762};
    std::array<std::array<unsigned char, 5>, std::size(callSites)> saved{};
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        std::memcpy(saved[i].data(), image + callSites[i], saved[i].size());

    NativeHooks hooks, parts, size;
    void* resume{};
    assert(hooks.install(SliderSites));
    assert(parts.install(partSites(+[](void*) {}, +[](const void*, void*, const PartId*) {})));
    assert(size.install(sizeSites(+[](void*, void*) {}, &resume)));
    assert(resume && std::memcmp(resume, saved[6].data(), 5) == 0);
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        assert(std::memcmp(saved[i].data(), image + callSites[i], saved[i].size()) != 0);

    // Call the small native leaf routines reached by the wrappers, against
    // a test buffer laid out like the in-game figure and item structures.
    alignas(8) unsigned char item[0x88]{};
    field<std::uint8_t>(item, ItemEdit) = 1;
    field<float>(item, ItemMin) = StockMin;
    field<float>(item, ItemMax) = StockMax;
    float figure[28]{};
    figure[0] = encode(5);
    figure[14] = encode(0);
    // On first load, the caller has already cached the old minimum.
    assert(std::abs(loadCurrent(figure, 0, item) * (SliderMax - StockMin) + StockMin - 5) < 1e-4);
    assert(field<float>(item, ItemMin) == SliderMin && field<float>(item, ItemMax) == SliderMax);
    assert(std::abs(loadDefault(figure, 0, item) * (SliderMax - SliderMin) + SliderMin) < 1e-4);
    storeFigure(figure, 0, 1, item);
    storeFigure(figure, 1, 0, item);
    storeFigure(figure, CharacterSizeGroup, 1.0f, item);
    assert(figure[0] == encode(SliderMax) && figure[1] == encode(SliderMin) && figure[CharacterSizeGroup] == 0.5f);
    assert(loadCurrent(figure, CharacterSizeGroup, item) == 1.0f);
    assert(loadDefault(figure, CharacterSizeGroup, item) == 0.5f);

    // Call the patched save/preset importer itself. Its stock clamp would
    // turn these endpoints into -0.99 and 1.0 after leaving the editor.
    float reloaded[FigureGroupCount]{};
    const SavedFigure save{0, 0, figure, FigureGroupCount, FigureGroupCount};
    native<void (*)(float*, const SavedFigure*)>(0x453bf0)(reloaded, &save);
    assert(reloaded[0] == figure[0] && reloaded[1] == figure[1] && reloaded[CharacterSizeGroup] == 0.5f);
    field<float>(item, ItemMin) = StockMin;
    field<float>(item, ItemMax) = StockMax;
    storeFigure(figure, CharacterSizeGroup, 1.5f, item);
    assert(figure[CharacterSizeGroup] == 1.0f);

    size.remove();
    parts.remove();
    hooks.remove();
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        assert(std::memcmp(saved[i].data(), image + callSites[i], saved[i].size()) == 0);
    native<void (*)(float*, const SavedFigure*)>(0x453bf0)(reloaded, &save);
    assert(reloaded[0] == 1.0f && reloaded[1] == -0.99f);
    UnmapViewOfFile(image);
    CloseHandle(mapping);
    CloseHandle(file);
}

int wmain(int argc, wchar_t** argv)
{
    using namespace advanced;
    for (int position = static_cast<int>(SliderMin); position <= static_cast<int>(SliderMax); ++position)
    {
        const auto slider = static_cast<float>(position);
        const float stored = encode(slider);
        const auto atReload = fractionForBounds(stored, SliderMin, SliderMax);
        const auto firstLoad = fractionForBounds(stored, StockMin, SliderMax);
        assert(std::abs(SliderMin + (SliderMax - SliderMin) * atReload - slider) < 1e-4);
        assert(std::abs(StockMin + (SliderMax - StockMin) * firstLoad - slider) < 1e-4);
        assert(std::abs(encodeExpandedFraction(atReload) - stored) < 1e-5);
    }
    assert(encode(StockMin) == 0.0f && encode(0) == 0.5f && encode(StockMax) == 1.0f);
    assert(encodeExpandedFraction(-100) == encode(SliderMin));
    assert(encodeExpandedFraction(100) == encode(SliderMax));
    assert(encodeSize(0.0f) == -0.5f && encodeSize(0.5f) == 0.0f && encodeSize(1.0f) == 0.5f);
    assert(sizeFraction(-0.5f) == 0.0f && sizeFraction(0.0f) == 0.5f && sizeFraction(0.5f) == 1.0f);
    float shortSave[]{2.0f};
    float restored[FigureGroupCount]{};
    restoreFigure(restored, nullptr);
    const SavedFigure partial{0, 0, shortSave, 1, 1};
    restoreFigure(restored, &partial);
    assert(restored[0] == 2.0f && restored[1] == 0.0f);
    const PartId stock[]{hair_type[0].id, face_type[0].id};
    const auto pending = collectParts(stock, 1, [](PartId id) { return id.index == 0; });
    const auto appended = std::span(pending.ids).first(pending.count);
    assert(pending.missing > 0 && pending.count > 2);
    assert(std::ranges::find(appended, stock[0]) == appended.end());
    assert(std::ranges::find(appended, stock[1]) == appended.end());
    assert(std::ranges::any_of(appended, [](PartId id) { return id.category == 0 && id.type == 0; }));
    assert(std::ranges::any_of(appended, [](PartId id) { return id.category == 1 && id.type == 0; }));
    assert(appended[appended.size() - 2].category == 0 && appended[appended.size() - 2].type == 0);
    assert(appended.back().category == 1 && appended.back().type == 0);
    assert(std::ranges::none_of(appended.first(appended.size() - 2), [](PartId id) { return id.type == 0; }));
    for (std::size_t i = 0; i < appended.size(); ++i)
        assert(std::ranges::find(appended.first(i), appended[i]) == appended.first(i).end());
    if (argc == 2)
        checkGameImage(argv[1]);
}
