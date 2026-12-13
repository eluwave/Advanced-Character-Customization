#pragma once
#include "preview.hpp"
#include "size_slider.hpp"
#include <cstdio>
#include <cwchar>

namespace advanced
{
    // One file per campaign slot and avatar, never part of SaveData.sav.
    struct BodyKey
    {
        int slot{-1}, actor{}, preset{-1}, gender{-1};
        bool valid() const { return slot >= 0 && slot < 128 && (actor == 1 || actor == 2)
            && ((preset == -1 && gender == -1) || (preset >= -1 && preset < 20 && (gender == 0 || gender == 1))); }
        bool operator==(const BodyKey&) const = default;
    };

    inline BodyKey bodyKey(int actor, const void* savedFigure = nullptr)
    {
        // Steam 1.9.0: same singleton as the game's figure generator getter.
        auto* engine = field<void*>(image,0x4c91b58);
        auto* singleton = engine ? field<void*>(engine,0x1e0) : nullptr;
        auto* supervisor = singleton ? field<void*>(singleton,0x58) : nullptr;
        auto* game = supervisor ? field<void*>(supervisor,0x40) : nullptr;
        if (!game || (actor != 1 && actor != 2)) return {};
        const auto count = field<int>(game,0x270);
        if (count < 1 || count > 128 || count > field<int>(game,0x274)) return {};
        const int active = field<int>(supervisor,0x4c);
        if (savedFigure)
        {
            // Loading can precede the active-slot update. Prefer the actual
            // source slot when the engine is reading its native slot array.
            auto* slots = field<unsigned char*>(game,0x268);
            if (slots)
                for (int i=0; i<count; ++i)
                    if (slots + i*0x4f0 + 0x148 + (actor-1)*0xc8 == savedFigure)
                        return {i,actor};
        }
        return active >= 0 && active < count ? BodyKey{active,actor} : BodyKey{};
    }

    inline BodyKey editorKey(void* agent)
    {
        auto key = bodyKey(field<std::uint8_t>(agent,0x678));
        key.gender = field<std::uint8_t>(agent,0x769);
        return key;
    }

    struct BodyFiles
    {
        wchar_t root[MAX_PATH]{};
        bool init()
        {
            wchar_t base[MAX_PATH]{};
            const auto n = GetEnvironmentVariableW(L"LOCALAPPDATA",base,MAX_PATH);
            if (!n || n+86 >= MAX_PATH) return false;
            swprintf_s(root,L"%ls\\SAOFB\\Saved\\AdvancedCustomization",base);
            return CreateDirectoryW(root,nullptr) || GetLastError()==ERROR_ALREADY_EXISTS;
        }
        bool path(BodyKey key, wchar_t (&out)[MAX_PATH]) const
        {
            if (!root[0] || !key.valid()) return false;
            if (key.preset >= 0)
                return swprintf_s(out,L"%ls\\Slot%02d-%ls-%ls-Creation%02d.ini",root,key.slot+1,
                    key.actor==1 ? L"Player" : L"ArFA-sys",key.gender ? L"F" : L"M",key.preset+1)>0;
            return swprintf_s(out,L"%ls\\Slot%02d-%ls.ini",root,key.slot+1,
                              key.actor==1 ? L"Player" : L"ArFA-sys") > 0;
        }
        // Older files only had [Body]. Remember the saved avatar on first
        // entry, not the cursor on a later Backspace. Never write on preview.
        unsigned char legacyOwner[128][2]{};
        void rememberOwner(BodyKey key)
        {
            if (!key.valid() || key.preset!=-1 || key.gender<0) return;
            auto& owner = legacyOwner[key.slot][key.actor-1];
            if (!owner) owner = static_cast<unsigned char>(key.gender+1);
        }
        PreviewValues read(BodyKey key) const
        {
            PreviewValues result{};
            wchar_t file[MAX_PATH]{};
            if (!path(key,file) || GetFileAttributesW(file)==INVALID_FILE_ATTRIBUTES) return result;
            const wchar_t* section = L"Body";
            if (key.preset==-1 && key.gender>=0)
            {
                const int fallback = legacyOwner[key.slot][key.actor-1]-1;
                const int owner = static_cast<int>(GetPrivateProfileIntW(L"Body",L"Gender",fallback,file));
                if (owner!=key.gender) section = L"Alternate";
            }
            for (int i=0; i<PreviewCount; ++i)
            {
                wchar_t name[48]{};
                swprintf_s(name,L"%hs",PreviewNames[i]);
                const int v = static_cast<int>(GetPrivateProfileIntW(section,name,0,file));
                if (v >= -50 && v <= 50) result[i] = v/50.f;
            }
            return result;
        }
        bool write(BodyKey key, const PreviewValues& values) const
        {
            wchar_t file[MAX_PATH]{}, temp[MAX_PATH]{};
            if (!path(key,file)) return false;
            swprintf_s(temp,L"%ls.tmp",file);
            char data[1024] = "[Body]\r\n";
            auto used = std::strlen(data);
            const auto append = [&](const PreviewValues& sliders)
            {
                for (int i=0; i<PreviewCount; ++i)
                {
                    if (!std::isfinite(sliders[i])) return false;
                    const int v = static_cast<int>(std::round(std::clamp(sliders[i],-1.f,1.f)*50));
                    const int n = sprintf_s(data+used,sizeof(data)-used,"%s=%d\r\n",PreviewNames[i],v);
                    if (n<0) return false;
                    used += n;
                }
                return true;
            };
            if (!append(values)) return false;
            // Keep [Body] compatible with gameplay, and swap the opposite
            // model into [Alternate] in the same atomic file replacement.
            if (key.preset==-1 && key.gender>=0)
            {
                const int n = sprintf_s(data+used,sizeof(data)-used,"Gender=%d\r\n[Alternate]\r\n",key.gender);
                if (n<0) return false;
                used += n;
                key.gender ^= 1;
                if (!append(read(key))) return false;
            }
            HANDLE h = CreateFileW(temp,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (h==INVALID_HANDLE_VALUE) return false;
            DWORD written{};
            bool ok = WriteFile(h,data,static_cast<DWORD>(used),&written,nullptr) && written==used && FlushFileBuffers(h);
            CloseHandle(h);
            if (ok && MoveFileExW(temp,file,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
            DeleteFileW(temp);
            return false;
        }
    };
    inline BodyFiles bodyFiles;
    inline bool persistenceEnabled{};
    inline void* originalCommit{};
    struct BodyCommit
    {
        BodyKey key{};
        PreviewValues values{};
        bool applied{};
    };
    inline thread_local BodyCommit* committing{};

    enum class BodyView { Gameplay, Gender, Preset, Load, Commit };
    inline void (*reportBody)(BodyView,BodyKey,int){};

    inline PreviewValues valuesFor(BodyKey key)
    {
        if (!key.valid()) return {};
        // A world rebuild can happen inside confirmation, before the INI write.
        return committing && committing->key == key ? committing->values : bodyFiles.read(key);
    }

    inline void restoreBody(void* setting, BodyKey key, BodyView view)
    {
        if (!setting) return;
        const int count = applyBody(setting,valuesFor(key));
        if (reportBody) reportBody(view,key,count);
    }

    // Only touch newly generated figures. The alternate spawn path reuses
    // the already adjusted VGAvatarCustomizeParam and must not be scaled twice.
    inline void* generateWorld(void* generator, int config, const float* figure, void* character)
    {
        auto* setting = native<void* (*)(void*,int,const float*)>(0x47ba40)(generator,config,figure);
        if (character)
            restoreBody(setting,bodyKey(field<std::uint8_t>(character,0x831)),BodyView::Gameplay);
        return setting;
    }

    inline int selectedCreation(void* agent)
    {
        const auto index = field<int>(agent,0x6a0);
        const auto count = field<int>(agent,0x698);
        auto* data = field<unsigned char*>(agent,0x690);
        if (!data || index < 0 || index >= count || count > 256 || count > field<int>(agent,0x69c))
            return -1;
        const auto row = data + index*0x88;
        return field<std::uint8_t>(row,4) ? field<int>(row,0) : -1;
    }

    inline BodyKey creationKey(void* agent,int id)
    {
        // Built-in templates and empty rows must never resolve to the active profile.
        if (id < 0 || id >= 20) return {};
        auto key = bodyKey(field<std::uint8_t>(agent,0x678));
        key.preset = id;
        key.gender = field<std::uint8_t>(agent,0x769);
        return key;
    }

    struct GenderBack
    {
        bool held{};
        void* owner{};
        std::uint8_t previous{};

        // Both gender widget cancel delegates check AllowCancel at 0x8a7.
        // Leave the actual binding and input dispatch to the game. Restore
        // before closing, as the same agent is reused by other menus.
        void syncCancel(void* agent,int state)
        {
            auto& flag = field<std::uint8_t>(agent,0x8a7);
            if (state>=0 && state<=2)
            {
                if (owner!=agent || state==0) previous = flag;
                owner = agent;
                flag = 1;
            }
            else if (owner==agent)
            {
                flag = previous;
                owner = nullptr;
            }
        }
        bool pressed(int state,bool down,bool focused)
        {
            const bool exit = focused && state==2 && down && !held;
            held = down;
            return exit;
        }
    };

    struct PresetRows
    {
        struct Row { int index, id, number; };
        std::array<Row,128> rows{};
        int count{};
        void collect(unsigned char* data,int n,int capacity)
        {
            count = 1;
            rows[0] = {-1,-1,0}; // Current, never a native Creation Data slot
            if (!data || n<1 || n>capacity || n>128) return;
            for (int i=0; i<n && count<static_cast<int>(rows.size()); ++i)
            {
                auto* entry = data+i*0x88;
                const int id = field<int>(entry,0);
                if (id<0 || id>=20 || !field<std::uint8_t>(entry,4) || !field<void*>(entry,8)) continue;
                rows[count++] = {i,id,id+1};
            }
        }
    };

    using PresetName = std::array<wchar_t,25>;
    inline bool namePath(BodyKey key,wchar_t (&file)[MAX_PATH])
    {
        if (key.preset<0 || !bodyFiles.path(key,file)) return false;
        wcscpy_s(file+std::wcslen(file)-3,4,L"txt");
        return true;
    }

    inline PresetName presetName(BodyKey key)
    {
        wchar_t file[MAX_PATH]{};
        PresetName result{};
        if (!namePath(key,file)) return {};
        HANDLE h = CreateFileW(file,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        if (h==INVALID_HANDLE_VALUE) return {};
        char utf8[100]{};
        DWORD size{};
        const bool ok = ReadFile(h,utf8,sizeof(utf8),&size,nullptr);
        CloseHandle(h);
        if (!ok || !size || !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,utf8,size,result.data(),24)) return {};
        for (auto& ch : result) if (ch<32) ch=0;
        return result;
    }

    inline bool renamePreset(BodyKey key,const PresetName& name)
    {
        wchar_t file[MAX_PATH]{}, temp[MAX_PATH]{};
        if (!namePath(key,file) || name.back()) return false;
        if (!name[0]) return DeleteFileW(file) || GetLastError()==ERROR_FILE_NOT_FOUND;
        char utf8[100]{};
        const int n = WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,name.data(),-1,utf8,sizeof(utf8),nullptr,nullptr);
        if (n<=1) return false;
        swprintf_s(temp,L"%ls.tmp",file);
        HANDLE h = CreateFileW(temp,GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (h==INVALID_HANDLE_VALUE) return false;
        DWORD written{};
        const bool ok = WriteFile(h,utf8,n-1,&written,nullptr) && written==static_cast<DWORD>(n-1);
        CloseHandle(h);
        if (ok && MoveFileExW(temp,file,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temp);
        return false;
    }

    inline void *originalNavigation{}, *originalLookup{};
    inline std::array<Site,2> guideSites(void (*navigation)(void*,void*),void* (*lookup)(void*,void*,const void*))
    {
        return {{
            {0x3dc900,{0x40,0x55,0x53,0x57,0x48},{0x8b,0xec,0x48,0x83,0xec},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(navigation),&originalNavigation,7},
            {0x65f0df0,{0x48,0x89,0x5c,0x24,0x08},{0x48,0x89,0x6c,0x24,0x10},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(lookup),&originalLookup,5}
        }};
    }

    inline PresetName enteredName(const wchar_t* text,int count)
    {
        PresetName result{};
        if (!text || count<=0) return result;
        int n=0;
        while (n<count && n<24 && text[n]>=32) { result[n]=text[n]; ++n; }
        if (n && result[n-1]>=0xd800 && result[n-1]<=0xdbff) result[--n]=0;
        while (n && result[n-1]==L' ') result[--n]=0;
        return result;
    }

    inline void *originalEditorTick{};
    inline void *originalPick{}, *originalPresetResult{}, *originalGenderTick{};
    inline std::array<Site,8> menuSites(void (*save)(void*,int), void (*pick)(void*,int,int),
                                        void (*back)(void*,int,void*), void (*result)(void*,int), void (*tick)(void*,float),void (*editor)(void*,float),
                                        void (*showName)(void*),void (*showEditor)(void*))
    {
        return {{
            // Native entry thunks (jmp, not call); wrappers call the unmodified targets.
            {0x3f8760,{0xe9,0xeb,0x84,0xe5,0x05},{0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(showName)},
            {0x6f3170,{0xe9,0x6b,0x2f,0x4a,0x06},{0xcc,0xcc,0xcc,0xcc,0xcc},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(showEditor)},
            {0x3ef8d0,{0x4c,0x8b,0xdc,0x55,0x56},{0x49,0x8d,0x6b,0xe8,0x48},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(editor),&originalEditorTick,5},
            {0x3f0570,{0x4c,0x8b,0xdc,0x55,0x57},{0x49,0x8d,0x6b,0xa1,0x48},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(tick),&originalGenderTick,5},
            {0x3f02a3,{0xe8,0xf8,0x55,0,0},{0x48,0x8b,0xce,0xe8,0x60},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(save)},
            {0x3e23b0,{0x40,0x53,0x55,0x56,0x57},{0x41,0x54,0x41,0x56,0x41},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(pick),&originalPick,5},
            {0x3f04d8,{0xe8,0x93,0x1e,0x72,0x02},{0xc7,0x86,0xc4,0x03,0},
                {0x49,0x89,0xf0},reinterpret_cast<std::uintptr_t>(back)}, // r8 = rsi
            {0x6073250,{0x56,0x48,0x81,0xec,0xe0},{0,0,0,0x48,0x89},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(result),&originalPresetResult,8}
        }};
    }

    inline void* generatePreset(void* generator, int config, const float* figure, void* agent)
    {
        auto* setting = native<void* (*)(void*,int,const float*)>(0x47ba40)(generator,config,figure);
        if (agent)
            restoreBody(setting,creationKey(agent,selectedCreation(agent)),BodyView::Preset);
        return setting;
    }

    // The gender picker duplicates the figure for each display component.
    // Apply to the private copy, not the editor source or shared settings.
    inline void* assignGender(void* component, void* copy, void* agent)
    {
        if (agent && component && copy)
        {
            auto key = editorKey(agent);
            bodyFiles.rememberOwner(key);
            // The picker builds both models irrespective of the selected row.
            auto* type = native<void* (*)()>(0x918410)();
            for (int model=0; model<2; ++model)
            {
                auto* actor = field<void*>(agent,0x680+model*8);
                if (!actor) continue;
                auto find = field<void* (*)(void*,void*)>(field<void*>(actor,0),0x5e8);
                if (find(actor,type)!=component) continue;
                key.gender = model;
                restoreBody(copy,key,BodyView::Gender);
                break;
            }
        }
        return native<void* (*)(void*,void*)>(0x4581e0)(component,copy);
    }

    inline void* generateCommitted(void* generator, int config, const float* figure, void* owner)
    {
        auto* setting = native<void* (*)(void*,int,const float*)>(0x47ba40)(generator,config,figure);
        if (setting && owner)
        {
            const auto key = bodyKey(field<std::uint8_t>(owner,0x28));
            restoreBody(setting,key,BodyView::Commit);
            if (committing && committing->key == key) committing->applied = true;
        }
        return setting;
    }

    inline void* loadBody(void* owner, const void* saved, int actorIndex)
    {
        auto* result = native<void* (*)(void*,const void*)>(0x3f2150)(owner,saved);
        if (owner && (actorIndex==0 || actorIndex==1))
        {
            const auto key = bodyKey(actorIndex+1,saved);
            restoreBody(field<void*>(owner,0xb0),key,BodyView::Load);
        }
        return result;
    }

    template<class Commit>
    auto bodySites(Commit commit)
    {
        return std::array<Site,6>{{
            {0x48e4d3,{0xe8,0x68,0xd5,0xfe,0xff},{0x48,0x8b,0xd0,0x49,0x8b},
                {0x49,0x89,0xf1},reinterpret_cast<std::uintptr_t>(&generateWorld)}, // r9 = rsi
            {0x3f0789,{0xe8,0x52,0x7a,0x06,0x00},{0x48,0x8b,0xcb,0xe8,0x8a},
                {0x49,0x89,0xf8},reinterpret_cast<std::uintptr_t>(&assignGender)}, // r8 = rdi
            {0x3f1b19,{0xe8,0x22,0x9f,0x08,0x00},{0x48,0x8b,0xd0,0x49,0x8b},
                {0x4d,0x89,0xf1},reinterpret_cast<std::uintptr_t>(&generatePreset)}, // r9 = r14
            {0x3dec60,{0x48,0x89,0x5c,0x24,0x10},{0x55,0x56,0x57,0x41,0x54},
                {0x90,0x90,0x90},reinterpret_cast<std::uintptr_t>(commit),&originalCommit,5},
            {0x62446e1,{0xe8,0x5a,0x73,0x23,0xfa},{0x48,0x89,0x83,0xb0,0x00},
                {0x49,0x89,0xd9},reinterpret_cast<std::uintptr_t>(&generateCommitted)}, // r9 = rbx
            {0x6260c29,{0xe8,0x22,0x15,0x19,0xfa},{0x48,0x8b,0x5c,0x24,0x50},
                {0x41,0x89,0xf0},reinterpret_cast<std::uintptr_t>(&loadBody)}, // r8d = esi
        }};
    }
}
