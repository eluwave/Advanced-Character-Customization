#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "native.hpp"
#include "parts.hpp"
#include "localization.hpp"
#include "size_slider.hpp"
#include "body_files.hpp"
#include "gender_hooks.hpp"
#include "creation_slots.hpp"

#include <cassert>
#include <set>
#include <string>
#include <string_view>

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

    // Exercise both native gender cancel delegates in the private Steam
    // image. These leaf functions only access the supplied fake agent.
    {
        alignas(8) unsigned char agent[0x900]{};
        void* delegate[]{nullptr,agent};
        auto& state = field<int>(agent,0x3c4);
        auto& result = field<int>(agent,0x3c8);
        auto& flag = field<std::uint8_t>(agent,0x8a7);
        GenderBack gate{};
        auto cancel = native<void (*)(void*)>(0x3e3f50);
        auto handled = native<bool (*)(void*)>(0x3e4430);
        state = 2;
        cancel(delegate);
        assert(state==2 && result==0);
        for (int path=0; path<2; ++path)
        {
            state = result = 0;
            gate.syncCancel(agent,state);
            cancel(delegate);
            assert(state==0);
            state = 2;
            gate.syncCancel(agent,state);
            if (path) assert(handled(delegate));
            else cancel(delegate);
            assert(state==5 && result==-1);
            gate.syncCancel(agent,state);
            assert(flag==0);
        }
        for (int initial=0; initial<2; ++initial)
        {
            flag = static_cast<std::uint8_t>(initial);
            gate.syncCancel(agent,0);
            gate.syncCancel(agent,1);
            gate.syncCancel(agent,2);
            gate.syncCancel(agent,3); // confirmed rather than cancelled
            assert(flag==initial);
        }
    }

    constexpr DWORD callSites[]{0x3fa222, 0x3fa253, 0x6253793, 0x453bf0, 0x3f8600, 0x3fb0da,
                                0x3fa310, 0x3fa1fb, 0x6253762, 0x62537d8};
    std::array<std::array<unsigned char, 5>, std::size(callSites)> saved{};
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        std::memcpy(saved[i].data(), image + callSites[i], saved[i].size());

    NativeHooks hooks, parts, size;
    void* resume{};
    assert(hooks.install(SliderSites));
    assert(parts.install(partSites(+[](void*) {}, +[](const void*, void*, const PartId*) {})));
    assert(size.install(sizeSites(+[](void*, void*) {}, &resume)));
    assert(resume && std::memcmp(resume, saved[6].data(), 5) == 0);
    NativeHooks experimental;
    assert(experimental.install(std::span(&PreviewSite, 1)));
    NativeHooks bodies;
    const auto bodyHooks = bodySites(+[](void*,std::uint8_t,bool){});
    assert(bodies.install(bodyHooks) && originalCommit);
    NativeHooks guides;
    assert(guides.install(guideSites(+[](void*,void*){},+[](void*,void* o,const void*){return o;})));
    assert(originalNavigation && originalLookup);
    for (const auto& patch : gender::Patches)
        assert(!std::memcmp(image+patch.functionRva,patch.signature,patch.signatureSize));
    // SEC_IMAGE does not run the loader's base relocation pass. Rebase
    // just the three delegate pointers in the private mapping for this test.
    gender::gameImage = image;
    for (const auto& patch : gender::DelegatePatches)
    {
        auto* target = field<void*>(image,patch.slotRva);
        auto* mapped = image+patch.originalRva;
        if (target!=mapped)
        {
            assert(reinterpret_cast<std::uintptr_t>(target)==0x140000000ull+patch.originalRva);
            assert(gender::replaceDelegate(patch.slotRva,target,mapped));
        }
    }
    {
        gender::GenderHooks integrated;
        assert(integrated.install(image));
        for (const auto& patch : gender::DelegatePatches)
            assert(field<void*>(image,patch.slotRva)==patch.replacement);
        for (const auto& patch : gender::Patches)
            assert(field<SHORT>(image,patch.functionRva+patch.offset)==patch.replacement);
    }
    for (const auto& patch : gender::DelegatePatches)
        assert(field<void*>(image,patch.slotRva)==image+patch.originalRva);
    for (const auto& patch : gender::Patches)
        assert(!std::memcmp(image+patch.functionRva,patch.signature,patch.signatureSize));
    guides.remove();
    NativeHooks menus;
    auto menu = menuSites(+[](void*,int){},+[](void*,int,int){},+[](void*,int,void*){},+[](void*,int){},+[](void*,float){},+[](void*,float){},+[](void*){},+[](void*){});
    assert(menus.install(menu) && originalEditorTick && originalGenderTick && originalPick && originalPresetResult);
    NativeHooks creation;
    const auto presetSites = creationSites(+[](void*, const CreationBank* input, CreationBank* output) {
        output->count = input->count + 1;
    }, +[](void*, const CreationBank* input, CreationBank* output) {
        output->count = input->count - 1;
    });
    assert(creation.install(presetSites));
    for (const auto& site : std::span(presetSites).first(5))
        assert(image[site.call + 2] == CreationSlots);
    CreationBank input{nullptr, 19, 19}, output{};
    native<void (*)(void*, const CreationBank*, CreationBank*)>(0x3d8a30)(nullptr, &input, &output);
    assert(output.count == 20);
    native<void (*)(void*, const CreationBank*, CreationBank*)>(0x3d86d0)(nullptr, &output, &input);
    assert(input.count == 19);
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        assert(std::memcmp(saved[i].data(), image + callSites[i], saved[i].size()) != 0);

    // Call the small native leaf routines reached by the wrappers, against
    // a test buffer laid out like the in-game figure and item structures.
    alignas(8) unsigned char item[0x88]{};
    field<std::uint8_t>(item, ItemEdit) = 1;
    field<float>(item, ItemMin) = StockMin;
    field<float>(item, ItemMax) = StockMax;
    field<std::uint64_t>(item, 0) = 123;
    field<std::uint8_t>(item, 0x49) = 1;
    assert(!showMaleChest(item, 0, 123)); // not a shape row
    field<std::uint8_t>(item, 0x20) = 2;
    assert(!showMaleChest(item, 1, 123));
    assert(!showMaleChest(item, 0, 456));
    assert(field<std::uint8_t>(item, 0x49) == 1);
    assert(showMaleChest(item, 0, 123) && field<std::uint8_t>(item, 0x49) == 0);
    // Synthetic preview rows go through the same resolver as both native call
    // sites, but not one of their values may enter the game's figure buffer.
    field<float>(item, ItemMin) = SliderMin;
    field<float>(item, ItemMax) = SliderMax;
    assert(std::strcmp(reinterpret_cast<const char*>(image + 0x47bca9 + 0x34f5027), "b_C_Root") == 0);
    std::set<std::string_view> ids;
    for (auto name : PreviewNames) assert(ids.insert(name).second);
    previewUids.fill(123);
    assert(!distinctPreviewNames(999));
    for (int i=0; i<PreviewCount; ++i) previewUids[i] = 1000+i;
    assert(!distinctPreviewNames(1000) && distinctPreviewNames(999));
    std::array<float,28> untouched{};
    for (int i=0; i<PreviewCount; ++i)
    {
        field<std::uint64_t>(item,0) = previewUids[i];
        std::uint8_t group{};
        assert(groupForRow(nullptr,0,&group,item) && group == PreviewBase+i);
        assert(loadDefault(untouched.data(),group,item)==.5f);
        for (float end : {-1.f,0.f,1.f})
        {
            preview = {};
            field<float>(item,0x3c) = end*50;
            const float fraction = loadCurrent(untouched.data(),group,item);
            storeFigure(untouched.data(),group,fraction,item);
            assert(preview.figure == untouched.data() && preview.values[i] == end);
            int edits{};
            adjustBones(preview.values,[&](const char* name, BoneDelta delta) {
                assert(std::string_view(name).starts_with("b_") && std::strlen(name)>4);
                alignas(8) unsigned char transform[0x48]{};
                applyDelta(transform,delta);
                assert(field<unsigned char>(transform,0x24)==2 || field<unsigned char>(transform,0x44)==2);
                for (int offset : {0x38,0x3c,0x40})
                    assert(std::abs(field<float>(transform,offset)) < .5f);
                ++edits;
            });
            assert((edits > 0) == (end != 0));
        }
    }
    alignas(8) float setting[29]{};
    preview = {};
    for (int i=0; i<PreviewCount; ++i)
        storeFigure(setting+1,PreviewBase+i,.75f,item);
    EditorFrame cached{item,preview};
    assert(cached.matches(item,setting));
    assert(!cached.matches(untouched.data(),setting) && !cached.matches(item,setting+1));
    cached.frame.seen &= ~1u;
    assert(!cached.matches(item,setting));
    assert(std::ranges::all_of(untouched, [](float f) {return f==0;}));
    preview = {};
    previewUids = {};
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
    storeFigure(figure, 4, 1, item);
    assert(figure[4] == encode(SliderMax) && loadCurrent(figure, 4, item) == 1.0f);
    storeFigure(figure, CharacterSizeGroup, 1.0f, item);
    assert(figure[0] == encode(SliderMax) && figure[1] == encode(SliderMin) && figure[CharacterSizeGroup] == 0.5f);
    assert(loadCurrent(figure, CharacterSizeGroup, item) == 1.0f);
    assert(loadDefault(figure, CharacterSizeGroup, item) == 0.5f);

    // Call the patched save/preset importer itself. Its stock clamp would
    // turn these endpoints into -0.99 and 1.0 after leaving the editor.
    float reloaded[FigureGroupCount]{};
    const SavedFigure save{0, 0, figure, FigureGroupCount, FigureGroupCount};
    native<void (*)(float*, const SavedFigure*)>(0x453bf0)(reloaded, &save);
    assert(reloaded[4] == encode(SliderMax));
    assert(reloaded[0] == figure[0] && reloaded[1] == figure[1] && reloaded[CharacterSizeGroup] == 0.5f);
    field<float>(item, ItemMin) = StockMin;
    field<float>(item, ItemMax) = StockMax;
    storeFigure(figure, CharacterSizeGroup, 1.5f, item);
    assert(figure[CharacterSizeGroup] == 1.0f);

    creation.remove();
    for (const auto& site : presetSites)
        assert(std::memcmp(image + site.call, site.original.data(), site.original.size()) == 0);
    menus.remove();
    for (const auto& site : menu)
        assert(!std::memcmp(image + site.call,site.original.data(),5));
    bodies.remove();
    for (const auto& site : bodyHooks)
        assert(std::memcmp(image + site.call,site.original.data(),5)==0);
    experimental.remove();
    size.remove();
    parts.remove();
    hooks.remove();
    for (std::size_t i = 0; i != std::size(callSites); ++i)
        assert(std::memcmp(saved[i].data(), image + callSites[i], saved[i].size()) == 0);
    native<void (*)(float*, const SavedFigure*)>(0x453bf0)(reloaded, &save);
    assert(reloaded[4] == 1.0f);
    assert(reloaded[0] == 1.0f && reloaded[1] == -0.99f);
    UnmapViewOfFile(image);
    CloseHandle(mapping);
    CloseHandle(file);
}

int wmain(int argc, wchar_t** argv)
{
    using namespace advanced;
    static_assert(PreviewCount == 5);
    const HighlightPages allowed{1,2,3,4,5};
    assert(allowed.accepts(1,3) && allowed.accepts(2,3) && allowed.accepts(3,8));
    assert(allowed.accepts(4,10) && allowed.accepts(5,9));
    assert(!allowed.accepts(1,1) && !allowed.accepts(4,9) && !allowed.accepts(6,3));
    TabFocus tab{};
    alignas(8) unsigned char choices[ItemSize*4]{};
    choices[2*ItemSize+0x48]=1;
    assert(tab.enter(3,choices,4)==2); // first visit
    assert(tab.enter(3,choices,4)==-1); // movement within Hair is unrestricted
    assert(tab.enter(2,choices,4)==2 && tab.enter(3,choices,4)==2);
    choices[2*ItemSize+0x48]=0;
    choices[ItemSize+0x48]=1;
    tab={}; // a non-preview tab
    assert(tab.enter(3,choices,4)==1); // Enter changed the applied hair
    choices[ItemSize+0x49]=1;
    assert(tab.enter(4,choices,4)==-1);
    choices[ItemSize+0x49]=0;
    choices[ItemSize+0x4a]=1;
    assert(tab.enter(5,choices,4)==-1);
    Highlight cursor{};
    assert(!cursor.active());
    cursor={2,0};
    assert((cursor.active() && cursor==Highlight{2,0} && cursor!=Highlight{3,0} && cursor!=Highlight{}));
    alignas(8) unsigned char textureMap[0x50]{}, entry[0x38]{};
    std::uint64_t textureIds[]{123,456};
    field<unsigned char*>(textureMap,0)=entry;
    field<int>(textureMap,8)=field<int>(textureMap,12)=field<int>(textureMap,0x48)=1;
    field<std::uint64_t>(entry,0)=42;
    field<std::uint64_t*>(entry,0x18)=textureIds;
    field<int>(entry,0x20)=field<int>(entry,0x24)=2;
    assert(textureChoice(textureMap,42,1)==entry && !textureChoice(textureMap,42,2));
    assert(!textureChoice(textureMap,43,0) && !textureChoice(textureMap,42,-1));
    unsigned char choice[ItemSize]{};
    assert(Highlight::selectable(choice));
    for (int flag=0x48; flag<=0x4a; ++flag)
    {
        choice[flag]=1;
        assert(!Highlight::selectable(choice));
        choice[flag]=0;
    }
    BodyRanks ranks{};
    alignas(8) unsigned char rows[ItemSize*(1+std::size(BodyOrder))]{};
    sizeUid = 9999;
    for (int i=0; i<=static_cast<int>(ranks.size()); ++i)
    {
        auto* row = rows+i*ItemSize;
        const auto id = i ? ranks.size()+1-i : sizeUid;
        if (i) ranks[i-1] = i;
        field<std::uint64_t>(row,0) = id;
        field<std::uint8_t>(row,0x20) = 2;
        field<std::uint8_t>(row,ItemEdit) = 1;
        field<float>(row,ItemMin) = SliderMin;
        field<float>(row,ItemMax) = SliderMax;
        field<float>(row,0x3c) = static_cast<float>(id);
    }
    sortBodyRows(rows,1+static_cast<int>(ranks.size()),ranks);
    assert(isSizeRow(rows));
    for (std::size_t i=1; i<=ranks.size(); ++i)
    {
        assert(field<std::uint64_t>(rows,i*ItemSize)==i);
        assert(field<float>(rows,i*ItemSize+0x3c)==static_cast<float>(i));
    }
    sizeUid = 0;
    BodyFiles files;
    wchar_t temp[MAX_PATH]{}, file[MAX_PATH]{};
    assert(GetTempPathW(MAX_PATH,temp) && std::wcslen(temp)<MAX_PATH-64);
    swprintf_s(files.root,L"%lsACC-test-%lu-%llu",temp,GetCurrentProcessId(),GetTickCount64());
    assert(CreateDirectoryW(files.root,nullptr));
    const PreviewValues controls{-1,.5f,-.5f,.02f,1};
    assert(!files.write({-1,1},controls) && !files.write({0,3},controls));
    assert(files.write({0,1},controls) && files.read({0,1})==controls);
    assert(files.read({1,1})==PreviewValues{} && files.read({0,2})==PreviewValues{});
    bodyFiles = files;
    assert(valuesFor({0,1})==controls);
    alignas(8) unsigned char chooser[0x780]{}, entries[0x88*2]{};
    field<unsigned char*>(chooser,0x690)=entries;
    field<int>(chooser,0x698)=field<int>(chooser,0x69c)=2;
    field<int>(entries,0)=-1;
    field<std::uint8_t>(entries,4)=1;
    assert(selectedCreation(chooser)==-1 && !creationKey(chooser,-1).valid());
    field<int>(chooser,0x6a0)=1;
    field<int>(entries,0x88)=19;
    assert(selectedCreation(chooser)==-1);
    field<std::uint8_t>(entries,0x8c)=1;
    assert(selectedCreation(chooser)==19);
    field<int>(chooser,0x6a0)=2;
    assert(selectedCreation(chooser)==-1);
    GenderBack back{};
    assert(!back.pressed(0,true,true) && !back.pressed(2,true,true));
    assert(!back.pressed(2,false,true) && back.pressed(2,true,true));
    assert(!back.pressed(2,true,true) && !back.pressed(2,false,false) && !back.pressed(2,true,false));
    PresetRows list{};
    field<void*>(entries,8)=entries;
    field<void*>(entries,0x90)=entries;
    list.collect(entries,2,2);
    assert(list.count==2 && list.rows[1].number==20 && list.rows[1].index==1);
    assert(list.rows[0].id==-1 && list.rows[0].index==-1);
    field<std::uint8_t>(entries,0x8c)=0;
    list.collect(entries,2,2);
    assert(list.count==1 && list.rows[0].id==-1);
    list.collect(entries,3,2);
    assert(list.count==1 && list.rows[0].index==-1);
    const BodyKey presetKey{0,1,19,1};
    assert(valuesFor(presetKey)==PreviewValues{});
    assert(enteredName(L"",1)==PresetName{} && enteredName(L"  ",3)==PresetName{});
    assert(std::wcscmp(enteredName(L"Hero  ",7).data(),L"Hero")==0);
    assert(std::wcslen(enteredName(L"12345678901234567890123456",27).data())==24);
    PresetName name{};
    wcscpy_s(name.data(),name.size(),L"Sky \u2605");
    assert(renamePreset(presetKey,name) && presetName(presetKey)==name);
    assert(presetName({0,1,19,0})==PresetName{} && !renamePreset({0,1},name));
    assert(files.write(presetKey,controls) && presetName(presetKey)==name);
    assert(renamePreset(presetKey,{}) && presetName(presetKey)==PresetName{});
    assert(files.write(presetKey,controls) && valuesFor(presetKey)==controls);
    assert(valuesFor({0,1,19,0})==PreviewValues{} && valuesFor({0,1,18,1})==PreviewValues{});
    assert(valuesFor({0,2,19,1})==PreviewValues{} && valuesFor({1,1,19,1})==PreviewValues{});
    assert(files.write(presetKey,{}) && valuesFor(presetKey)==PreviewValues{} && valuesFor({0,1})==controls);
    assert(files.path(presetKey,file) && DeleteFileW(file));
    BodyCommit pendingBody{{0,1},{}};
    pendingBody.values[Calf] = 1;
    committing = &pendingBody;
    assert(valuesFor({0,1})==pendingBody.values);
    assert(valuesFor({0,2})==PreviewValues{} && valuesFor({1,1})==PreviewValues{});
    committing = nullptr;
    PreviewValues sample{};
    sample[Calf] = sample[ChestHeight] = sample[Separation] = 1.f;
    assert(files.write({1,1},sample));
    for (int model=0; model<2; ++model)
    {
        std::set<std::string_view> bones;
        adjustBones(valuesFor({1,1}),[&](const char* name,BoneDelta){ bones.insert(name); });
        assert(bones.size()==5 && bones.contains("b_C_Breast") && bones.contains("b_L_Leg2")
               && bones.contains("b_R_Leg2") && bones.contains("b_L_Breast1") && bones.contains("b_R_Breast1"));
    }
    const BodyKey female{1,1,-1,1}, male{1,1,-1,0};
    files.rememberOwner(female);
    files.rememberOwner(male); // returning from the editor must not reassign the legacy file
    assert(files.read(female)==sample && files.read(male)==PreviewValues{});
    PreviewValues other{};
    other[Calf] = -1;
    assert(files.write(male,other) && files.read({1,1})==other);
    BodyFiles reopened{};
    wcscpy_s(reopened.root,files.root);
    assert(reopened.read(female)==sample && reopened.read(male)==other);
    assert(reopened.write(female,{}) && reopened.read({1,1})==PreviewValues{});
    assert(reopened.read(male)==other && reopened.read(female)==PreviewValues{});
    assert(files.path({1,1},file) && DeleteFileW(file));
    bodyFiles = {};
    assert(files.write({0,1},{}) && files.read({0,1})==PreviewValues{});
    assert(files.path({0,1},file) && DeleteFileW(file) && RemoveDirectoryW(files.root));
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
    unsigned char liveMemory[CreationSlots * LiveCreationStride]{};
    CreationBank live{liveMemory, CreationSlots, CreationSlots};
    assert(savedCreationCount(live, false) == VanillaCreationSlots);
    constexpr std::uintptr_t occupied = 123;
    std::memcpy(liveMemory + 19 * LiveCreationStride, &occupied, sizeof(occupied));
    assert(savedCreationCount(live, false) == CreationSlots);
    assert(savedCreationCount(live, true) == VanillaCreationSlots);
    unsigned char oldBank[VanillaCreationSlots * SavedCreationStride];
    std::memset(oldBank, 0x37, sizeof(oldBank));
    unsigned char expandedBank[CreationSlots * SavedCreationStride];
    CreationBank storage{oldBank, VanillaCreationSlots, VanillaCreationSlots};
    assert(!reserveSavedCreationBank(storage, CreationSlots, [](void*, std::size_t) -> void* { return nullptr; },
        [](unsigned char*) { assert(false); }));
    assert(storage.data == oldBank && storage.count == VanillaCreationSlots);
    int initialized{};
    assert(reserveSavedCreationBank(storage, CreationSlots, [&](void* existing, std::size_t size) {
        assert(existing == oldBank && size == sizeof(expandedBank));
        std::memcpy(expandedBank, oldBank, sizeof(oldBank));
        return expandedBank;
    }, [&](unsigned char* slot) {
        assert(slot[0] == 0);
        ++initialized;
    }));
    assert(storage.count == CreationSlots && initialized == 15);
    assert(std::memcmp(storage.data, oldBank, sizeof(oldBank)) == 0);
    assert(sizeFraction(-0.5f) == 0.0f && sizeFraction(0.0f) == 0.5f && sizeFraction(0.5f) == 1.0f);
    float shortSave[]{2.0f};
    float restored[FigureGroupCount]{};
    restoreFigure(restored, nullptr);
    const SavedFigure partial{0, 0, shortSave, 1, 1};
    restoreFigure(restored, &partial);
    assert(restored[0] == 2.0f && restored[1] == 0.0f);
    for (std::uint8_t gender : {0, 1})
    {
        std::array<PartId, PartCount> menu{};
        std::size_t count{};
        for (auto group : {std::span<const Part>(hair_type), std::span<const Part>(face_type)})
            for (const auto& part : group)
            {
                const std::string_view name = part.label[gender];
                if (part.id.gender == gender && (name.starts_with("Hairstyle ") || name.starts_with("Face ")))
                    menu[count++] = part.id;
            }
        assert(count == (gender ? 96 : 83));
        const auto all = collectParts(std::span(menu).first(count), gender, [](PartId) { return true; });
        assert(count + all.count == 184);
        std::copy_n(all.ids.begin(), all.count, menu.begin() + count);
        const auto choices = std::span(menu).first(count + all.count);
        std::set<std::string_view> names;
        std::set<std::size_t> meshes;
        for (auto id : choices)
        {
            const auto* part = findPart(id);
            assert(part && meshes.insert(part->mesh).second);
            assert(names.insert(part->label[gender]).second);
        }
        for (int i = 1; i <= 67; ++i)
            assert(names.contains("Hairstyle " + std::to_string(i)));
        for (int i = 1; i <= 50; ++i)
            assert(names.contains("Face " + std::to_string(i)));
        for (int category : {0, 1})
        {
            const int numbered = category ? 50 : 67;
            int row = 0;
            const char* previous = nullptr;
            for (auto id : choices)
            {
                if (id.category != category)
                    continue;
                const auto* label = findPart(id)->label[gender];
                if (++row <= numbered)
                    assert((category ? "Face " : "Hairstyle ") + std::to_string(row) == label);
                else if (id.type)
                {
                    assert(!previous || _stricmp(previous, label) < 0);
                    previous = label;
                }
                else
                    assert(row == (category ? 70 : 114));
            }
        }
        assert(names.contains("NPC Hair 1") && names.contains("NPC Hair 2"));
        assert(names.contains("NPC Face 1") && names.contains("NPC Face 2") && names.contains("NPC Face 3"));
        assert(std::ranges::find(choices, PartId{0, 0, 0, 21, 10}) != choices.end());
        assert(collectParts(choices, gender, [](PartId) { return true; }).count == 0);
    }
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
    Translations loc;
    const auto folder=fs::path(__FILE__).parent_path()/L"Localization";
    loc.load(folder,L"en-US");
    const auto english=loc.entries;
    assert(english.size()==76);
    for (auto tag:{L"en",L"fr-FR",L"it",L"de",L"es-ES",L"pt_BR",L"ru",L"ja",L"ko",L"zh-CN",L"zh_TW"})
    {
        loc.load(folder,tag);
        assert(loc.entries.size()==english.size());
        for (auto& [key,value]:english) assert(loc.entries.contains(key));
        for (auto label:PreviewLabels) assert(loc.entries.contains(label));
        for (auto bank:{std::span<const Part>(face_type),std::span<const Part>(hair_type)})
            for (const auto& item:bank) for (auto name:item.label)
            {
                wchar_t label[256]{};
                assert(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,label,256));
                const auto result=loc.part(label);
                assert(!result.empty() && result.find(L"{0}")==result.npos);
                if (loc.language==L"en") assert(result==label);
                else assert(result!=label);
            }
        assert(loc.number(L"Creation Data {0}",L"20").find(L"20")!=std::wstring::npos);
    }
    assert(loc.language==L"zh-Hant" && loc.resolve(L"zh-Hans-CN")==L"zh-Hans");
    assert(loc.resolve(L"unknown")==L"en" && loc.resolve(L"pt")==L"pt-BR");
    loc.load(folder/L"missing",L"ru");
    assert(loc.part(L"NPC Hair 6")==L"NPC Hair 6" && loc.entries.empty());
    if (argc == 2)
        checkGameImage(argv[1]);
}
