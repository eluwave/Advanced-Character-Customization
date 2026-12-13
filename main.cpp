#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#pragma comment(lib,"User32.lib")
#include "native.hpp"
#include "parts.hpp"
#include "size_slider.hpp"
#include "body_files.hpp"
#include "gender_hooks.hpp"
#include "creation_slots.hpp"

#include <Mod/CppUserModBase.hpp>
#include <DynamicOutput/DynamicOutput.hpp>
#include <Unreal/Core/HAL/UnrealMemory.hpp>

#include <Unreal/UObject.hpp>
#include <Unreal/UObjectGlobals.hpp>
#include "localization.hpp"

namespace advanced
{
    namespace
    {
        constexpr DWORD BuildAppearance = 0x6250830;
        constexpr DWORD GetCatalogue = 0x41b090;
        constexpr DWORD FindCatalogueEntry = 0x447110;
        constexpr DWORD ResolveNativeText = 0x576e20;
        constexpr DWORD MakeLiteralText = 0x2108490;
        constexpr DWORD CopyAppearanceItem = 0x3d3710;
        constexpr DWORD DestroyAppearanceItem = 0x3d66f0;
        constexpr DWORD ResizeLiveCreationBank = 0x3f71d0;
        constexpr DWORD LoadCreationBank = 0x60df460;
        constexpr DWORD SaveCreationBank = 0x60ded40;
        constexpr DWORD ConstructSavedAppearance = 0x2b6ea0;
        constexpr DWORD ConstructSavedFigure = 0x2b6fa0;
        constexpr DWORD FreeGameMemory = 0xfa44c0;
        bool vanillaCreationSave{};

        Translations strings;
        fs::path modFolder()
        {
            HMODULE module{};
            wchar_t path[MAX_PATH]{};
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                    reinterpret_cast<LPCWSTR>(&modFolder), &module)) return {};
            const auto length=GetModuleFileNameW(module,path,MAX_PATH);
            if (!length || length>=MAX_PATH) return {};
            return fs::path(path).parent_path().parent_path();
        }

        bool readVanillaSaveOption()
        {
            const auto folder=modFolder();
            return !folder.empty() && GetPrivateProfileIntW(L"CreationData",L"VanillaSave",0,
                (folder/L"CreationData.ini").c_str())!=0;
        }

        // Query the engine on the game thread, not the Windows display locale.
        void refreshLanguage()
        {
            using namespace RC::Unreal;
            static UObject* library{};
            if (!library) library=UObjectGlobals::StaticFindObject<UObject*>(nullptr,nullptr,
                STR("/Script/Engine.Default__KismetInternationalizationLibrary"));
            std::wstring tag=L"en";
            if (library)
            {
                auto* fn=library->GetFunctionByNameInChain(STR("GetCurrentLanguage"));
                if (!fn) fn=library->GetFunctionByNameInChain(STR("GetCurrentCulture"));
                if (fn)
                {
                    struct { wchar_t* data; int count,capacity; } value{};
                    library->ProcessEvent(fn,&value);
                    if (value.data && value.count>1 && value.count<=value.capacity && value.count<=64)
                        tag.assign(value.data,value.count-1);
                    if (value.data) native<void (*)(void*)>(FreeGameMemory)(value.data);
                }
            }
            if (strings.language==Translations::resolve(tag)) return;
            const auto folder=modFolder();
            if (folder.empty()) return;
            strings.load(folder/L"Localization",tag);
            RC::Output::send<RC::LogLevel::Normal>(STR("[AdvancedCustomization] Language: {} -> {}, {} translated labels.\n"),
                tag.c_str(),strings.language.c_str(),strings.entries.size());
        }
        constexpr std::size_t AgentParts = 0x6a8;
        constexpr std::size_t AgentGender = 0x769;
        constexpr std::size_t AgentSheet = 0x658;

        struct LabelRange
        {
            void* agent{};
            const PartId* base{};
            int first{}, end{};
            std::uint8_t gender{};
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
            labels = {agent, parts.data, first, total, gender};
            RC::Output::send<RC::LogLevel::Normal>(
                STR("[AdvancedCustomization] Added {} native face/hair choices; {} unregistered IDs skipped.\n"),
                pending.count, pending.missing);
        }

        void captureCurrent(void* agent);

        void buildAppearance(void* agent)
        {
            try
            {
                refreshLanguage();
                addNativeParts(agent);
            }
            catch (...)
            {
                RC::Output::send<RC::LogLevel::Warning>(
                    STR("[AdvancedCustomization] Could not expand the catalog; using the original selections.\n"));
            }
            native<void (*)(void*)>(BuildAppearance)(agent);
            captureCurrent(agent);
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
        constexpr std::size_t DisplayName = 0x68;
        constexpr std::size_t NativeTextSize = 0x18;

        bool readBodyRows(void* agent, PreviewValues& values)
        {
            auto* sheet = field<void*>(agent, 0x660);
            if (!sheet) return false;
            const auto pages = field<AppearanceItems>(sheet,0x30);
            if (!pages.data || pages.count < 1 || pages.count > 128 || pages.count > pages.capacity) return false;
            for (int p=0; p<pages.count; ++p)
            {
                const auto rows = field<AppearanceItems>(pages.data+p*ItemSize,0x58);
                if (!rows.data || rows.count < PreviewCount || rows.count > 256 || rows.count > rows.capacity) continue;
                unsigned seen = 0;
                for (int r=0; r<rows.count; ++r)
                {
                    auto* row = rows.data + r*ItemSize;
                    const int index = previewIndex(row);
                    if (index < 0) continue;
                    const auto value = field<float>(row,0x3c);
                    if (!std::isfinite(value)) return false;
                    values[index] = std::clamp(value/50.f,-1.f,1.f);
                    seen |= 1u << index;
                }
                if (seen == (1u << PreviewCount)-1) return true;
            }
            return false;
        }

        bool menuEnabled{};
        std::uint64_t creationTitle{};
        struct PendingBody
        {
            void* agent{};
            BodyKey profile{};
            PreviewValues values{};
        };
        thread_local PendingBody picker{};
        thread_local GenderBack genderBack{};

        enum class Footer { None, Gender, Editor, Naming };
        thread_local Footer footer{};
        std::uint64_t backSymbol{};

        void* lookup(void* table,void* output,const void* key)
        {
            if (footer!=Footer::None && backSymbol && key &&
                !std::memcmp(key,&backSymbol,sizeof(backSymbol)))
            {
                const auto* label = strings.get(footer==Footer::Gender ? L"Exit" : L"Select Character Gender");
                const int n = static_cast<int>(std::wcslen(label))+1;
                const StringView text{label,n,n};
                return native<void* (*)(void*,const StringView*)>(MakeLiteralText)(output,&text);
            }
            return reinterpret_cast<void* (*)(void*,void*,const void*)>(originalLookup)(table,output,key);
        }

        void navigation(void* agent,void* bar)
        {
            if (!backSymbol) backSymbol = gameName("SYS_ButtonNavi_0094",1);
            const int mode = field<int>(agent,0x3c0);
            if (mode==1) refreshLanguage();
            if (footer==Footer::Naming && mode==3)
            {
                // Use the name-entry footer without changing the agent's real state.
                native<void (*)(void*)>(0x28ef10)(agent);
                native<void (*)(void*,std::uint64_t,int,bool)>(0x564260)(bar,gameName("Decide",1),15,false);
                return;
            }
            footer = mode==1 ? Footer::Gender : mode==3 ? Footer::Editor : Footer::None;
            reinterpret_cast<void (*)(void*,void*)>(originalNavigation)(agent,bar);
            if (mode==1)
                native<void (*)(void*,std::uint64_t,int,bool)>(0x564260)(bar,gameName("SelectCharaData",1),15,false);
        }

        void genderTick(void* agent,float delta)
        {
            DWORD pid{};
            GetWindowThreadProcessId(GetForegroundWindow(),&pid);
            auto& state = field<int>(agent,0x3c4);
            if (genderBack.pressed(state,(GetAsyncKeyState(VK_BACK)&0x8000)!=0,pid==GetCurrentProcessId()))
            {
                // State 5 closes/unbinds the gender widget. A negative result
                // selects state 7, which broadcasts the native cancel event.
                field<int>(agent,0x3c8) = -1;
                state = 5;
            }
            genderBack.syncCancel(agent,state);
            reinterpret_cast<void (*)(void*,float)>(originalGenderTick)(agent,delta);
        }

        // The editor processes this FName queue before applying its preview.
        // Do not tear down widgets from inside a row's selection callback.
        void queuePage(void* agent,void* page)
        {
            auto& queue = field<AppearanceItems>(agent,0x668);
            const auto name = field<std::uint64_t>(page,0);
            for (int i=0; i<queue.count; ++i)
                if (field<std::uint64_t>(queue.data,i*8)==name) return;
            const int index = queue.count++;
            if (queue.count > queue.capacity)
                native<void (*)(void*,int)>(0x12a9120)(&queue,index);
            field<std::uint64_t>(queue.data,index*8) = name;
        }

        thread_local bool redrawPresets{};

        void refreshPages(void* agent,bool presets,const PreviewValues& values={})
        {
            auto* sheet = field<void*>(agent,0x660);
            if (!sheet) return;
            const auto pages = field<AppearanceItems>(sheet,0x30);
            if (!pages.data || pages.count>128 || pages.count>pages.capacity) return;
            for (int p=0; p<pages.count; ++p)
            {
                auto* page = pages.data+p*ItemSize;
                if ((field<std::uint8_t>(page,0x40)==1)!=presets) continue;
                if (!presets)
                {
                    const auto rows = field<AppearanceItems>(page,0x58);
                    if (rows.data && rows.count<=rows.capacity && rows.count<=256)
                        for (int r=0; r<rows.count; ++r)
                        {
                            auto* row = rows.data+r*ItemSize;
                            const int index = previewIndex(row);
                            if (index>=0) field<float>(row,0x3c) = values[index]*50.f;
                        }
                }
                queuePage(agent,page);
                if (presets) redrawPresets = true;
            }
        }

        struct EntryLook
        {
            void* agent{};
            RC::Unreal::UObject* parts{};
            unsigned char figure[0x74]{};
            std::uint8_t voice{};
            PreviewValues extras{};
            void clear()
            {
                if (parts) parts->ClearRootSet();
                *this = {};
            }
        };
        thread_local EntryLook initial{};

        void captureCurrent(void* agent)
        {
            if (!menuEnabled) return;
            initial.clear();
            auto* parts = field<void*>(agent,0x770);
            auto* figure = field<void*>(agent,0x860);
            if (!parts || !figure) return;
            // Keep a private copy outside the agent's mutable preset bank.
            // Rebuilding the L menu replaces that bank, even on cancellation.
            auto* outer = native<void* (*)()>(0x11b4950)();
            auto* copy = native<RC::Unreal::UObject* (*)(void*,void*,std::uint64_t)>(0x1f72590)(parts,outer,0);
            if (!copy || copy==parts) return;
            copy->SetRootSet();
            initial.agent = agent;
            initial.parts = copy;
            initial.voice = field<std::uint8_t>(agent,0x768);
            std::memcpy(initial.figure,figure,sizeof(initial.figure));
            if (!readBodyRows(agent,initial.extras))
                initial.extras = valuesFor(editorKey(agent));
        }

        void replaceLabel(unsigned char* destination,const wchar_t* label)
        {
            alignas(8) unsigned char old[ItemSize]{};
            std::memcpy(old + DisplayName, destination, NativeTextSize);
            const int length = static_cast<int>(std::wcslen(label)) + 1;
            const StringView text{label, length, length};
            native<void* (*)(void*, const StringView*)>(MakeLiteralText)(destination, &text);
            native<void (*)(void*)>(DestroyAppearanceItem)(old);
        }

        void presetTitle(void* agent,int id,wchar_t (&title)[64])
        {
            const auto name = presetName(creationKey(agent,id));
            if (name[0]) swprintf_s(title,L"%d: %ls",id+1,name.data());
            else wcscpy_s(title,strings.number(L"Creation Data {0}",std::to_wstring(id+1)).c_str());
        }

        void fillSaveList(void* agent)
        {
            auto* widget = field<void*>(agent,0x648);
            if (!widget) return;
            auto* list = field<void*>(widget,0x580);
            const auto pages = field<AppearanceItems>(widget,0x588);
            const auto entries = field<AppearanceItems>(agent,0x690);
            if (!list || !pages.data || pages.count<1 || pages.count>pages.capacity || pages.count>32 ||
                !entries.data || entries.count>entries.capacity || entries.count>128) return;

            for (int p=0; p<pages.count; ++p)
            {
                const auto rows = field<AppearanceItems>(pages.data+p*0x50,0x40);
                if (!rows.data || rows.count>rows.capacity || rows.count>128) continue;
                for (int i=0; i<rows.count; ++i)
                {
                    auto* row = rows.data+i*0x20;
                    const int index = field<int>(row,0x18);
                    if (index<0 || index>=entries.count) continue;
                    auto* entry = entries.data+index*0x88;
                    const int id = field<int>(entry,0);
                    if (!field<std::uint8_t>(entry,4) || id<0 || id>=CreationSlots) continue;
                    const auto name = presetName(creationKey(agent,id));
                    if (!name[0]) continue;
                    wchar_t text[64]{};
                    swprintf_s(text,L"%d: %ls",id+1,name.data());
                    // The save list holds a bare FText followed by its native row ID.
                    replaceLabel(row,text);
                }
            }
            // Selecting an already-active page does not broadcast a change.
            // Explicitly repopulate its rows using the same native handler.
            const auto selected = native<int (*)(void*)>(0x578a90);
            if (selected(list)<0 || selected(list)>=pages.count) native<void (*)(void*,int)>(0x5923d0)(list,0);
            const int page = selected(list);
            if (page>=0 && page<pages.count) native<void (*)(void*)>(0x6baea70)(widget);
        }

        // A live page rebuild clears the visible list but the selector does
        // not fire again for the same tab. Rebind the active page, without
        // ever dispatching a row selection or applying a preset.
        void redrawCurrentTab(void* agent)
        {
            auto* widget = field<void*>(agent,0x650);
            if (!widget) return;
            auto* header = field<void*>(widget,0xd18);
            auto* tabs = header ? field<void*>(header,0x580) : nullptr;
            const auto pages = field<AppearanceItems>(widget,0xd30);
            if (!tabs || !pages.data || pages.count<2 || pages.count>pages.capacity) return;
            const auto index = native<int (*)(void*)>(0x502bb0)(tabs);
            if (index<0 || index>=pages.count || field<std::uint8_t>(pages.data+index*ItemSize,0x40)!=1) return;
            auto select = field<void (*)(void*,int,bool,bool)>(field<void*>(tabs,0),0x2c0);
            select(tabs,index ? 0 : 1,false,true);
            select(tabs,index,false,true);
        }

        // Reuse the game's WBP_NameInput, not the character-name
        // confirmation routine. Never assign the agent's entry_name (0x8c0).
        struct Naming
        {
            void* agent{};
            BodyKey key{};
            bool active{};
            std::uint8_t allowCancel{};
            float loading{};
        };
        thread_local Naming naming{};

        void promptName(void* agent,int id)
        {
            const auto key = creationKey(agent,id);
            if (key.valid()) naming = {agent,key};
        }

        using Widget = RC::Unreal::UObject;

        Widget* parentOf(Widget* child)
        {
            Widget* parent{};
            if (child)
                if (auto* get = child->GetFunctionByNameInChain(STR("GetParent")))
                    child->ProcessEvent(get,&parent);
            return parent;
        }

        void collapse(Widget* child)
        {
            if (child)
                if (auto* set = child->GetFunctionByNameInChain(STR("SetVisibility")))
                {
                    std::uint8_t visibility = 1; // ESlateVisibility::Collapsed
                    child->ProcessEvent(set,&visibility);
                }
        }

        void showName(void* widget)
        {
            // The instruction and silver strip share a canvas. The input
            // field and its frame are on a separate canvas. Never look up
            // numbered Image properties: their FNames share a base name.
            auto* input = static_cast<Widget*>(widget);
            auto* text = input->GetValuePtrByPropertyNameInChain<Widget*>(STR("txt_index"));
            auto* list = input->GetValuePtrByPropertyNameInChain<Widget*>(STR("input_list"));
            auto* header = parentOf(text ? *text : nullptr);
            auto* form = parentOf(list ? *list : nullptr);
            const bool separate = header && form && header!=form;
            if (separate) collapse(header);
            else if (text) collapse(*text);
            RC::Output::send<RC::LogLevel::Normal>(
                STR("[AdvancedCustomization] Name input: isolated header canvas {}.\n"),separate);
            native<void (*)(void*)>(0x6250c50)(widget);
        }

        thread_local void* skipEditorShow{};
        void showEditor(void* widget)
        {
            if (widget!=skipEditorShow)
                native<void (*)(void*)>(0x6b960e0)(widget);
        }

        void setInputText(void* widget,DWORD setter,const wchar_t* value)
        {
            alignas(8) unsigned char text[NativeTextSize]{};
            const int n = static_cast<int>(std::wcslen(value))+1;
            const StringView view{value,n,n};
            native<void* (*)(void*,const StringView*)>(MakeLiteralText)(text,&view);
            // These three setters take ownership of their FText parameter.
            native<void (*)(void*,void*)>(setter)(widget,text);
        }

        bool openNameInput(void* agent)
        {
            auto*& widget = field<void*>(agent,0x8b8);
            if (!widget)
            {
                auto* type = field<void*>(agent,0x8b0);
                if (!type) return false;
                auto* world = field<void* (*)(void*)>(field<void*>(agent,0),0x138)(agent);
                widget = native<void* (*)(void*,void*)>(0x3d00a0)(world,type);
                if (!widget) return false;
                field<void (*)(void*,int)>(field<void*>(widget,0),0x240)(widget,1);
                native<void (*)(void*,int)>(0x564a80)(widget,900);
            }
            // Same two delegates as normal name entry. Confirm sets substate
            // 5 and cancel sets 8. Both are intercepted before native validation.
            using Bind = void* (*)(void*,void*,void**);
            alignas(8) unsigned char handle[32]{};
            native<Bind>(0x3cd9e0)(static_cast<unsigned char*>(widget)+0x590,handle,&agent);
            native<Bind>(0x3ce700)(static_cast<unsigned char*>(widget)+0x600,handle,&agent);
            wchar_t caption[64]{};
            wcscpy_s(caption,strings.number(L"Creation Data {0}",std::to_wstring(naming.key.preset+1)).c_str());
            setInputText(widget,0x3f62f0,caption);
            setInputText(widget,0x3f6810,presetName(naming.key).data());
            native<void (*)(void*)>(0x3f8760)(widget);
            native<void (*)(void*)>(0x3dbce0)(widget);
            return true;
        }

        void finishNameInput(void* agent)
        {
            field<std::uint8_t>(agent,0x8a7) = naming.allowCancel;
            naming = {};
            footer = Footer::Editor;
            field<int>(agent,0x3c4) = 1;
            native<void (*)(void*)>(0x6f3170)(field<void*>(agent,0x650));
            field<std::uint8_t>(agent,0x3e1) = 1;
            refreshPages(agent,true);
        }

        void tickNameInput(void* agent,float delta)
        {
            auto& state = field<int>(agent,0x3c4);
            auto* widget = field<unsigned char*>(agent,0x8b8);
            switch (state)
            {
            case 0: case 1: // Native asynchronous widget class loading only.
                naming.loading += delta;
                if (naming.loading>15.f) { finishNameInput(agent); return; }
                break;
            case 2:
                if (!openNameInput(agent)) { finishNameInput(agent); return; }
                state = 3;
                return;
            case 3: case 4: case 9: // focus, input and close animation
                break;
            case 5:
            {
                alignas(8) unsigned char temp[ItemSize]{};
                auto* text = temp+DisplayName;
                native<void* (*)(void*,void*)>(0x3e6a70)(widget,text);
                const auto* value = native<const StringView* (*)(void*)>(0xff1b50)(text);
                if (value && !renamePreset(naming.key,enteredName(value->data,value->count)))
                    RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Could not store preset name.\n"));
                native<void (*)(void*)>(DestroyAppearanceItem)(temp);
                state = 9;
                return;
            }
            case 8: state = 9; return;
            case 10:
                if (field<bool (*)(void*)>(field<void*>(widget,0),0x418)(widget)) return;
                native<void (*)(void*)>(0x2bc2b0)(widget+0x590);
                native<void (*)(void*)>(0x2bc2b0)(widget+0x600);
                finishNameInput(agent);
                return;
            default: return;
            }
            native<void (*)(void*,float)>(0x3f0c20)(agent,delta);
        }

        thread_local Highlight highlighted{};
        thread_local TabFocus focus{};

        Highlight hoveredChoice(void* agent)
        {
            auto* widget = field<unsigned char*>(agent,0x650);
            auto* sheet = field<void*>(agent,0x660);
            if (!widget || !sheet || !field<void*>(agent,0x770)) return {};
            auto* header = field<void*>(widget,0xd18);
            auto* tabs = header ? field<void*>(header,0x580) : nullptr;
            if (!tabs) return {};
            const auto selected = native<int (*)(void*)>(0x502bb0);
            const int p = selected(tabs);
            const auto pages = field<AppearanceItems>(sheet,0x30);
            const auto visible = field<AppearanceItems>(widget,0xd30);
            const auto lists = field<AppearanceItems>(widget,0xd40);
            if (p<0 || !pages.data || !visible.data || !lists.data ||
                p>=pages.count || pages.count>pages.capacity || p>=visible.count ||
                visible.count>visible.capacity || p>=lists.count || lists.count>lists.capacity) return {};
            auto* page = pages.data+p*ItemSize;
            auto* shown = visible.data+p*ItemSize;
            const auto uid = field<std::uint64_t>(page,0);
            static const HighlightPages allowed{gameName("Face",1),gameName("Hair",1),
                gameName("Eyeblow",1),gameName("Decal",1),gameName("Voice",1)};
            if (!allowed.accepts(uid,field<std::uint8_t>(page,0x40)))
            {
                focus = {};
                return {};
            }
            // The tab cursor and active list can differ during a transition.
            auto* list = field<void*>(lists.data,p*sizeof(void*));
            if (!list || field<std::uint64_t>(shown,0)!=uid ||
                list!=native<void* (*)(void*)>(0x6ebd90)(widget)) return {};
            const int r = selected(list);
            const auto rows = field<AppearanceItems>(page,0x58);
            const auto displayed = field<AppearanceItems>(shown,0x58);
            if (!rows.data || !displayed.data ||
                rows.count>rows.capacity || rows.count!=displayed.count ||
                displayed.count>displayed.capacity) return {};
            const int applied = focus.enter(p,rows.data,rows.count);
            if (applied>=0 && applied!=r)
            {
                // Same list cursor setter as the native page builder. This
                // moves focus and scrolls the row into view without Enter.
                auto select = field<void (*)(void*,int,bool,bool)>(field<void*>(list,0),0x2c0);
                select(list,applied,false,false);
                return {};
            }
            if (r<0 || r>=rows.count) return {};
            auto* item = rows.data+r*ItemSize;
            if (!Highlight::selectable(item) || !Highlight::selectable(displayed.data+r*ItemSize)) return {};
            // The game's voice highlight callback already samples the
            // highlighted voice. Only Enter should update the chosen voice.
            if (field<std::uint8_t>(page,0x40)==9) return {};
            return {p,r};
        }

        bool previewChoice(void* agent,void* copy,Highlight choice)
        {
            // The cursor was validated against both arrays in hoveredChoice.
            const auto pages = field<AppearanceItems>(field<void*>(agent,0x660),0x30);
            auto* page = pages.data+choice.page*ItemSize;
            auto* item = field<AppearanceItems>(page,0x58).data+choice.row*ItemSize;
            const auto role = field<std::uint8_t>(page,0x40);
            if (role==8)
            {
                auto* entry = textureChoice(static_cast<unsigned char*>(agent)+0x718,
                    field<std::uint64_t>(page,0),choice.row);
                if (!entry) return false;
                auto* part = native<void* (*)(void*,std::uint8_t)>(0x4470d0)(copy,field<std::uint8_t>(entry,8));
                if (!part) return false;
                const auto texture = field<std::uint64_t*>(entry,0x18)[choice.row];
                native<void (*)(void*,void*,std::uint8_t,int,std::uint64_t,int)>(0x459bd0)(
                    copy,part,field<std::uint8_t>(entry,0x10),field<int>(entry,0xc),texture,0);
                return true;
            }
            const float index = field<float>(item,0x3c);
            if (!std::isfinite(index) || std::floor(index)!=index) return false;
            if (role==3)
            {
                const auto parts = field<AppearanceItems>(agent,0x6a8);
                if (!parts.data || parts.count>parts.capacity || index<0 || index>=parts.count) return false;
                const auto* part = reinterpret_cast<const PartId*>(parts.data)+static_cast<int>(index);
                if (part->category>1) return false;
                native<void (*)(void*,const PartId*,std::uint8_t)>(0x458a60)(copy,part,part->category);
                return true;
            }
            if (role==10)
            {
                const auto* decals = native<const AppearanceItems* (*)()>(0x4c0b30)();
                if (!decals || decals->count>decals->capacity || index< -1 || index>=decals->count) return false;
                if (index>=0 && !decals->data) return false;
                field<std::uint64_t>(copy,0x58) = index<0 ? 0 :
                    field<std::uint64_t>(decals->data,static_cast<int>(index)*0x58);
                return true;
            }
            return false;
        }

        bool displayChoice(void* agent,Highlight next)
        {
            // Do not repeatedly allocate copies for an unavailable catalog row.
            static thread_local Highlight rejected{};
            if (next.active() && next==rejected) return true;
            rejected = {};
            if (next==highlighted) return true;
            const auto gender = field<std::uint8_t>(agent,AgentGender);
            auto* confirmed = field<void*>(agent,0x770);
            if (gender>1 || !confirmed) return false;
            auto* actor = field<void*>(agent,0x680+gender*8);
            if (!actor) return false;
            auto* type = native<void* (*)()>(0x918410)();
            auto* component = field<void* (*)(void*,void*)>(field<void*>(actor,0),0x5e8)(actor,type);
            // Match the native editor's async model-load guard. Retry the
            // latest cursor next frame, never enqueue intermediate choices.
            if (!component || native<bool (*)(void*)>(0x44ca30)(component)) return false;
            void* shown = confirmed;
            if (next.active())
            {
                auto* copy = native<void* (*)(void*,void*,std::uint64_t)>(0x1f72590)(confirmed,agent,0);
                if (copy && copy!=confirmed && previewChoice(agent,copy,next)) shown = copy;
                else
                {
                    rejected = next;
                    next = {};
                    if (!highlighted.active()) return true;
                }
            }
            // Only change the preview component. The agent's editable parts,
            // row checks, preset saves and completion path retain the real pick.
            native<void (*)(void*,void*)>(0x4592d0)(component,shown);
            native<void (*)(void*)>(0x455120)(component);
            highlighted = next;
            return true;
        }

        void editorTick(void* agent,float delta)
        {
            auto& state = field<int>(agent,0x3c4);
            if (naming.agent==agent && naming.active)
            {
                tickNameInput(agent,delta);
                return;
            }
            if (state==0) { naming = {}; redrawPresets = false; highlighted = {}; focus = {}; }
            // Restore the actor before a modal, gender change or completion.
            // Never delay an exit indefinitely if the renderer is unavailable.
            static thread_local int waiting{};
            if (state!=1 && highlighted.active() && !displayChoice(agent,{}) && ++waiting<60) return;
            waiting = 0;
            if (state==14) // Skip only SYS_Dial_0060, never the overwrite prompt.
            {
                field<int>(agent,0x3c8) = -1;
                state = 16;
            }
            const int before = state;
            if (before==16 && initial.agent==agent) initial.clear();
            // Save-list teardown (state 12) normally reopens the editor.
            // Leave it hidden until the pending name widget has closed.
            const bool direct = before==12 && naming.agent==agent;
            if (direct) skipEditorShow = field<void*>(agent,0x650);
            reinterpret_cast<void (*)(void*,float)>(originalEditorTick)(agent,delta);
            skipEditorShow = nullptr;
            if (before==6 && state==7) fillSaveList(agent);
            if (before==10 && state==7 && naming.agent==agent) state = 11;
            if (before==12 && state==1 && !naming.agent) refreshPages(agent,true);
            if (state!=1) return;
            if (naming.agent==agent)
            {
                naming.active = true;
                naming.allowCancel = field<std::uint8_t>(agent,0x8a7);
                field<std::uint8_t>(agent,0x8a7) = 1;
                footer = Footer::Naming;
                if (!direct) native<void (*)(void*,bool)>(0x6e2770)(field<void*>(agent,0x650),false);
                state = 0;
            }
            else if (redrawPresets && before==1 && !field<int>(agent,0x670))
            {
                redrawPresets = false;
                redrawCurrentTab(agent);
            }
            else if (before==1 && !field<int>(agent,0x670) && !field<std::uint8_t>(agent,0x8a6))
            {
                if (field<std::uint8_t>(agent,0x8a1)) return;
                displayChoice(agent,hoveredChoice(agent));
            }
        }

        void savePreset(void* agent,int id)
        {
            PreviewValues values{};
            const auto key = creationKey(agent,id);
            const bool captured = key.valid() && readBodyRows(agent,values);
            native<void (*)(void*,int)>(0x3f58a0)(agent,id);
            if (!key.valid()) return;
            const auto entries = field<AppearanceItems>(agent,0x690);
            if (!entries.data || entries.count > entries.capacity || entries.count > 256) return;
            for (int i=0; i<entries.count; ++i)
            {
                auto* entry = entries.data + i*0x88;
                if (field<int>(entry,0)!=id || !field<std::uint8_t>(entry,4)) continue;
                promptName(agent,id);
                if (captured && !bodyFiles.write(key,values))
                    RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Could not save extra sliders for Creation Data {}.\n"),id+1);
                break;
            }
        }

        PresetRows availablePresets(void* agent)
        {
            const auto entries = field<AppearanceItems>(agent,0x690);
            PresetRows result{};
            result.collect(entries.data,entries.count,entries.capacity);
            return result;
        }

        void applyPreset(void* agent,void* page,int pageIndex,int row)
        {
            const auto list = availablePresets(agent);
            const auto items = field<AppearanceItems>(page,0x58);
            if (row<0 || row>=list.count || list.count!=items.count || !items.data) return;
            const auto selected = list.rows[row];
            const bool restore = selected.index<0;
            if (!restore && (GetAsyncKeyState(VK_SHIFT)&0x8000))
            {
                promptName(agent,selected.id);
                return;
            }
            if (restore && (initial.agent!=agent || !initial.parts)) return;
            auto* entry = restore ? nullptr : field<unsigned char*>(agent,0x690)+selected.index*0x88;
            auto* figure = field<void*>(agent,0x860);
            auto* current = field<void*>(agent,0x770);
            if (!figure || !current || (!restore && field<int>(entry,0x10)<0)) return;

            // Work on a private copy like the editor does on entry. Retain
            // the current outfit and clear equipment-only accessory slots.
            void* source = restore ? initial.parts : field<void*>(entry,8);
            auto* parts = native<void* (*)(void*,void*,std::uint64_t)>(0x1f72590)(source,agent,0);
            if (!parts) return;
            if (!restore)
            {
                auto* outfit = native<void* (*)(void*,std::uint8_t)>(0x4470d0)(current,2);
                const auto setPart = native<void (*)(void*,const void*,std::uint8_t)>(0x458a30);
                setPart(parts,outfit,2);
                alignas(8) unsigned char empty[0x20]{4,5};
                setPart(parts,empty,3);
                setPart(parts,empty,4);
                native<void (*)(void*,void*)>(0x459470)(parts,field<void*>(parts,0x50));
            }
            highlighted = {};
            field<void*>(agent,0x770) = parts;
            std::memcpy(figure,restore ? initial.figure : entry+0x10,0x74);
            field<std::uint8_t>(agent,0x768) = restore ? initial.voice : field<std::uint8_t>(entry,0x84);
            lastPreview = {};
            preview = {};
            refreshPages(agent,false,restore ? initial.extras : valuesFor(creationKey(agent,selected.id)));
            field<int>(page,0x68) = row;
            native<void (*)(void*,int,int)>(0x3f7c60)(agent,pageIndex,row);
            field<std::uint8_t>(agent,0x8a3) = 1;
            field<std::uint8_t>(agent,0x8a1) = 1;
            field<std::uint8_t>(agent,0x3e1) = 1;
        }

        void pickRow(void* agent,int pageIndex,int row)
        {
            auto* sheet = field<void*>(agent,0x660);
            if (sheet && creationTitle)
            {
                const auto pages = field<AppearanceItems>(sheet,0x30);
                if (pages.data && pageIndex>=0 && pageIndex<pages.count && pages.count<=pages.capacity)
                {
                    auto* page = pages.data + pageIndex*ItemSize;
                    if (field<std::uint8_t>(page,0x40)==1 && field<std::uint64_t>(page,8)==creationTitle)
                    {
                        applyPreset(agent,page,pageIndex,row);
                        return;
                    }
                }
            }
            // A real click/Enter supersedes any hover; the native handler
            // schedules a reload from the newly confirmed editor model.
            highlighted = {};
            reinterpret_cast<void (*)(void*,int,int)>(originalPick)(agent,pageIndex,row);
        }

        void appearanceBack(void*,int,void* agent)
        {
            picker = {};
            native<void (*)(void*,bool)>(0x3f88c0)(agent,false);
        }

        // The first-time character creation flow can still use the game's chooser.
        void presetResult(void* context,int result)
        {
            auto* mode = field<void*>(context,0);
            auto* agent = field<void*>(mode,0x500);
            picker = {};
            if (agent && result==0)
            {
                const auto selected = creationKey(agent,selectedCreation(agent));
                picker = {agent,editorKey(agent),valuesFor(selected)};
            }
            reinterpret_cast<void (*)(void*,int)>(originalPresetResult)(context,result);
        }

        void commitBody(void* agent, std::uint8_t actor, bool partsOnly)
        {
            BodyCommit state{};
            // The parts-only branch also calls the figure setter. Do not
            // discard it: this is how the in-game appearance editor confirms.
            const bool known = actor == 1 || actor == 2;
            const bool rows = known && readBodyRows(agent,state.values);
            const bool cached = known && lastPreview.matches(agent,field<void*>(agent,0x860));
            if (!rows && cached) state.values = lastPreview.frame.values;
            const bool capture = rows || cached;
            if (known) state.key = bodyKey(actor);
            auto profile = state.key;
            profile.gender = field<std::uint8_t>(agent,AgentGender);
            RC::Output::send<RC::LogLevel::Normal>(
                STR("[AdvancedCustomization] Body commit: actor {}, slot {}, partsOnly {}, rows {}, preview {}.\n"),
                static_cast<int>(actor),state.key.slot+1,partsOnly,rows,cached);
            auto* previous = committing;
            committing = capture && state.key.valid() ? &state : nullptr;
            reinterpret_cast<void (*)(void*,std::uint8_t,bool)>(originalCommit)(agent,actor,partsOnly);
            committing = previous;
            // Persist on confirmation independently of whether a live actor
            // was regenerated synchronously by the native commit.
            if (capture && state.key.valid() && bodyKey(actor)==state.key && bodyFiles.write(profile,state.values))
                RC::Output::send<RC::LogLevel::Normal>(STR("[AdvancedCustomization] Saved extra sliders: slot {}, actor {}.\n"),state.key.slot+1,actor);
            else if (capture)
                RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Extra sliders not saved: slot {}, actor {}, figure applied {}.\n"),state.key.slot+1,actor,state.applied);
        }

        void* ensureGlobalSize(void* agent, void* page)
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
                sizeUid = gameName("AdvancedCustomization_GlobalCharacterSize", 1);
            if (!sizeUid)
                return nullptr;
            int extras = 0;
            if (previewEnabled)
            {
                for (int i=0; i<PreviewCount; ++i)
                    if (!previewUids[i]) previewUids[i] = gameName(PreviewNames[i], 1);
                if (distinctPreviewNames(sizeUid))
                    extras = PreviewCount;
                else
                {
                    previewUids = {};
                    RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Preview IDs missing or duplicated; skipping experimental sliders.\n"));
                }
            }
            const int capacity = items.count + 1 + extras;
            if (capacity > 256) return nullptr;
            if (capacity > items.capacity)
            {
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
            PreviewValues saved{};
            if (extras && persistenceEnabled)
            {
                lastPreview = {};
                const auto actor = field<std::uint8_t>(agent,0x678);
                const auto key = editorKey(agent);
                bodyFiles.rememberOwner(key);
                saved = picker.agent==agent && picker.profile==key ? picker.values : valuesFor(key);
                picker = {};
                RC::Output::send<RC::LogLevel::Normal>(
                    STR("[AdvancedCustomization] Body editor: actor {}, slot {}.\n"),
                    static_cast<int>(actor),key.slot+1);
            }
            for (int i=0; i<extras; ++i)
            {
                auto* row = items.data + ItemSize * items.count;
                native<void* (*)(void*, const void*)>(CopyAppearanceItem)(row, item);
                field<std::uint64_t>(row,0) = previewUids[i];
                field<float>(row,0x3c) = saved[i]*50.f;
                field<float>(row,0x80) = 0.f;
                ++items.count;
            }
            BodyRanks ranks{};
            for (std::size_t i=0; i<ranks.size(); ++i)
                ranks[i] = gameName(BodyOrder[i],0);
            sortBodyRows(items.data,items.count,ranks);
            return item;
        }

        void buildPage(void* agent, void* page)
        {
            try
            {
                ensureGlobalSize(agent,page);
            }
            catch (...)
            {
                RC::Output::send<RC::LogLevel::Warning>(STR("[AdvancedCustomization] Could not add the Character Size slider.\n"));
            }
            const bool base = menuEnabled && field<std::uint8_t>(page,0x40)==1;
            if (base && !creationTitle) creationTitle = gameName("SYS_Custom_0006",1);
            if (base && creationTitle)
            {
                // The native Base builder appends rather than replacing rows.
                auto& rows = field<AppearanceItems>(page,0x58);
                if (rows.data && rows.count<=rows.capacity && rows.count<=256)
                    while (rows.count>0)
                        native<void (*)(void*)>(DestroyAppearanceItem)(rows.data+ItemSize*(--rows.count));
                field<std::uint64_t>(page,8) = creationTitle;
                native<void (*)(void*)>(0x3e4c50)(agent);
            }
            reinterpret_cast<void (*)(void*, void*)>(originalPageBuilder)(agent, page);
            // The game resolves display names during its build. Replace
            // only the custom row's text after that resolution, releasing
            // the old FText using the game's own item destructor.
            auto& items = field<AppearanceItems>(page, 0x58);
            if (!items.data || items.count < 1 || items.count > 256 || items.count > items.capacity)
                return;
            const auto gender = field<std::uint8_t>(agent, AgentGender);
            const bool inlinePresets = base && creationTitle;
            PresetRows list{};
            if (inlinePresets)
            {
                list = availablePresets(agent);
                if (!list.count) return;
                while (items.count>list.count)
                    native<void (*)(void*)>(DestroyAppearanceItem)(items.data+ItemSize*(--items.count));
                while (items.count<list.count)
                {
                    const int index = items.count++;
                    if (items.count>items.capacity)
                        native<void (*)(void*,int)>(0x330350)(&items,index);
                    native<void* (*)(void*,const void*)>(CopyAppearanceItem)(items.data+ItemSize*index,items.data);
                }
                field<int>(page,0x68) = 0;
            }
            if (gender == 0 && items.count >= 8)
            {
                static std::uint64_t chestUid{};
                if (!chestUid)
                    chestUid = gameName("BreastSize", 1);
                for (int i = 0; i < items.count; ++i)
                    if (showMaleChest(items.data + i * ItemSize, gender, chestUid))
                        break;
            }
            for (int i=0; i<items.count; ++i)
            {
                auto* item = items.data + ItemSize * i;
                const int index = previewIndex(item);
                if (!inlinePresets && index < 0 && !isSizeRow(item)) continue;
                wchar_t title[64]{};
                if (inlinePresets)
                {
                    const auto& choice = list.rows[i];
                    if (choice.index<0) wcscpy_s(title,strings.get(L"Current"));
                    else presetTitle(agent,choice.id,title);
                    field<std::uint8_t>(item,0x48) = 0;
                    field<float>(item,0x3c) = static_cast<float>(choice.index);
                }
                const wchar_t* label = inlinePresets ? title : strings.get(index < 0 ? L"Character Size" : PreviewLabels[index]);
                replaceLabel(item+DisplayName,label);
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
                    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, part->label[labels.gender], -1,
                                                    buffer, static_cast<int>(std::size(buffer)));
                    if (length)
                    {
                        const auto translated=strings.part(buffer);
                        length=static_cast<int>(translated.size())+1;
                        const StringView text{translated.c_str(), length, length};
                        return native<void* (*)(void*, const StringView*)>(MakeLiteralText)(output, &text);
                    }
                }
            }
            return native<void* (*)(const void*, void*)>(ResolveNativeText)(symbol, output);
        }

        void loadCreationBank(void* context, const CreationBank* saved, CreationBank* live)
        {
            if (!saved || !live || !saved->valid() || !live->valid())
                return;
            const int desired = std::max(CreationSlots, saved->count);
            if (live->count < desired)
                native<void (*)(CreationBank*, int, bool)>(ResizeLiveCreationBank)(live, desired, true);
            if (live->valid() && live->count >= saved->count)
                native<void (*)(void*, const CreationBank*, CreationBank*)>(LoadCreationBank)(context, saved, live);
        }

        void destroySavedCreationSlot(void* slot)
        {
            // Mirrors the native serializer's destructor for its temporary
            // FVGSaveAvatarCustomizeSetting/FVGSaveCharacterFigureSetting:
            // release each item's material array, then the three outer arrays.
            const auto free = native<void (*)(void*)>(FreeGameMemory);
            const auto& items = field<CreationBank>(slot, 0x08);
            for (int i = 0; i < items.count; ++i)
                if (auto* material = field<void*>(items.data + 0x20 * i, 0x10))
                    free(material);
            for (auto offset : {0x08, 0x18, 0x48})
                if (auto* data = field<void*>(slot, offset))
                    free(data);
        }

        void saveCreationBank(void* context, const CreationBank* live, CreationBank* saved)
        {
            if (!saved || !live || !live->valid())
                return;
            CreationBank retained = *live;
            retained.count = savedCreationCount(*live, vanillaCreationSave);
            const auto save = native<void (*)(void*, const CreationBank*, CreationBank*)>(SaveCreationBank);
            bool ready = false;
            try
            {
                ready = reserveSavedCreationBank(*saved, retained.count, [](void* memory, std::size_t bytes) {
                    return RC::Unreal::FMemory::Realloc(memory, bytes, 8);
                }, [](unsigned char* slot) {
                    native<void (*)(void*)>(ConstructSavedAppearance)(slot + 0x08);
                    native<void (*)(void*)>(ConstructSavedFigure)(slot + 0x40);
                });
            }
            catch (...)
            {
                // Fall back to the existing space rather than writing past
                // the allocation when the engine allocator is unavailable.
            }
            if (ready)
            {
                save(context, &retained, saved);
                for (int i = retained.count; i < saved->count; ++i)
                    destroySavedCreationSlot(saved->data + SavedCreationStride * i);
                saved->count = retained.count;
            }
            else if (saved->valid() && saved->count)
            {
                retained.count = std::min(retained.count, saved->count);
                save(context, &retained, saved);
                RC::Output::send<RC::LogLevel::Warning>(
                    STR("[AdvancedCustomization] Could not grow Creation Data during save.\n"));
            }
        }

        class AdvancedCustomization final : public RC::CppUserModBase
        {
        public:
            AdvancedCustomization()
            {
                ModName = STR("AdvancedCustomization");
                ModVersion = STR("0.9.0");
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
                const bool combined = genderHooks.install(image);
                const bool guides = guideHooks.install(guideSites(&navigation,&lookup));
                RC::Output::send<RC::LogLevel::Normal>(STR("[AdvancedCustomization] Gender and name: {}; navigation: {}.\n"),combined,guides);
                const bool sliders = sliderHooks.install(SliderSites);
                const bool parts = partHooks.install(partSites(&buildAppearance, &partText));
                const bool size = sliders && sizeHooks.install(sizeSites(&buildPage, &originalPageBuilder));
                previewEnabled = size && previewHooks.install(std::span(&PreviewSite, 1));
                reportBody = [](BodyView view, BodyKey key, int count) {
                    constexpr const wchar_t* views[]{L"gameplay",L"gender",L"preset",L"load",L"commit"};
                    RC::Output::send<RC::LogLevel::Normal>(
                        STR("[AdvancedCustomization] Body {}: slot {}, actor {}, {} bones adjusted.\n"),
                        views[static_cast<int>(view)],key.slot+1,key.actor,count);
                };
                persistenceEnabled = previewEnabled && bodyFiles.init() && bodyHooks.install(bodySites(&commitBody));
                menuEnabled = persistenceEnabled && menuHooks.install(menuSites(&savePreset,&pickRow,&appearanceBack,&presetResult,&genderTick,&editorTick,&showName,&showEditor));
                vanillaCreationSave = readVanillaSaveOption();
                const bool creation = creationHooks.install(creationSites(&loadCreationBank, &saveCreationBank));
                RC::Output::send<RC::LogLevel::Normal>(
                    STR("[AdvancedCustomization] 0.9.0 ready. Native sliders and figure load: {}; native face/hair choices: {}; size slider: {}; extra sliders: {}; body files: {}; 20 Creation Data slots: {}; preset menu: {}.\n"),
                    sliders, parts, size, previewEnabled, persistenceEnabled, creation, menuEnabled);
            }

            ~AdvancedCustomization() override
            {
                guideHooks.remove();
                menuHooks.remove();
                creationHooks.remove();
                bodyHooks.remove();
                previewHooks.remove();
                sizeHooks.remove();
                partHooks.remove();
                sliderHooks.remove();
            }

        private:
            gender::GenderHooks genderHooks;
            NativeHooks guideHooks, sliderHooks, partHooks, sizeHooks, creationHooks, previewHooks, bodyHooks, menuHooks;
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
