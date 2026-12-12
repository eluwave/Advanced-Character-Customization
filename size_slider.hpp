#pragma once

#include "native.hpp"

namespace advanced
{
    inline std::uint64_t sizeUid{};
    inline void* originalPageBuilder{};
    constexpr DWORD NativeGroupForName = 0x3e6f00;

    // The native row decoder sets hidden after loading the slider value.
    // Only undo that flag for the male BreastSize row, not other tagged items.
    inline bool showMaleChest(void* item, std::uint8_t gender, std::uint64_t chestUid)
    {
        if (gender != 0 || !chestUid || field<std::uint64_t>(item, 0) != chestUid ||
            field<std::uint8_t>(item, 0x20) != 2 || field<std::uint8_t>(item, ItemEdit) != 1)
            return false;
        field<std::uint8_t>(item, 0x49) = 0;
        return true;
    }

    inline bool isSizeRow(void* item)
    {
        return sizeUid && field<std::uint64_t>(item, 0) == sizeUid &&
               field<std::uint8_t>(item, 0x20) == 2 && isExpanded(item);
    }

    inline int previewIndex(void* item)
    {
        if (!isExpanded(item) || field<std::uint8_t>(item,0x20) != 2) return -1;
        const auto uid = field<std::uint64_t>(item,0);
        if (uid)
            for (int i=0; i<PreviewCount; ++i)
                if (previewUids[i] == uid) return i;
        return -1;
    }

    // Native UIDs ordered by the English SYS_Custom labels, not their
    // internal names (ChestSize is Shoulder Width, HipSize is Waist Size).
    inline constexpr const char* BodyOrder[]{
        "ArmLength", "ArmThickness", "ACC_Calf", "ACC_ChestHeight", "ACC_Separation",
        "BreastSize", "ACC_Feet", "ACC_Forearm", "HandSize", "HeadSize", "LegLength",
        "LegThickness", "NeckLength", "NeckSize", "ChestSize", "TorsoLength",
        "TorsoThickness", "HipSize"
    };
    static_assert(std::size(BodyOrder) == 13 + PreviewCount);
    using BodyRanks = std::array<std::uint64_t,std::size(BodyOrder)>;
    inline constexpr std::size_t ItemSize = 0x88;

    // DA_AvatarCustomize spells the eyebrow page UID "Eyeblow".
    struct HighlightPages
    {
        std::uint64_t face, hair, brows, decal, voice;
        bool accepts(std::uint64_t uid, int role) const
        {
            return uid && ((role==3 && (uid==face || uid==hair)) ||
                (role==8 && uid==brows) || (role==10 && uid==decal) ||
                (role==9 && uid==voice));
        }
    };

    struct Highlight
    {
        int page{-1}, row{-1};
        bool operator==(const Highlight&) const = default;
        bool active() const { return page>=0 && row>=0; }

        static bool selectable(void* item)
        {
            return !field<std::uint8_t>(item,0x48) && // already checked
                   !field<std::uint8_t>(item,0x49) && // hidden
                   !field<std::uint8_t>(item,0x4a);   // disabled
        }
    };

    // Track the active tab independently of the temporary model. Confirming
    // a choice clears the model preview, but is not a new tab visit.
    struct TabFocus
    {
        int page{-1};
        int enter(int next,unsigned char* rows,int count)
        {
            if (next==page || !rows || count<=0) return -1;
            page=next;
            for (int i=0; i<count; ++i)
            {
                auto* item=rows+i*ItemSize;
                if (field<std::uint8_t>(item,0x48) && !field<std::uint8_t>(item,0x49)
                    && !field<std::uint8_t>(item,0x4a)) return i;
            }
            return -1;
        }
    };

    // Read the native eyebrow collection without inserting a missing key.
    inline unsigned char* textureChoice(void* map,std::uint64_t uid,int row)
    {
        auto* data = field<unsigned char*>(map,0);
        const int count = field<int>(map,8);
        const int buckets = field<int>(map,0x48);
        if (!data || count<=0 || count>field<int>(map,12) || count>4096 ||
            buckets<1 || buckets>8192 || (buckets & (buckets-1)) || row<0) return nullptr;
        auto* hashes = field<int*>(map,0x40);
        if (!hashes && buckets>1) return nullptr;
        if (!hashes) hashes = &field<int>(map,0x38);
        const auto hash = static_cast<std::uint32_t>(uid+(uid>>32));
        int i = hashes[hash & (buckets-1)];
        for (int step=0; step<count && i>=0 && i<count; ++step)
        {
            auto* entry = data+i*0x38;
            if (field<std::uint64_t>(entry,0)==uid)
            {
                const int n = field<int>(entry,0x20);
                if (field<void*>(entry,0x18) && row<n && n<=field<int>(entry,0x24)) return entry;
                return nullptr;
            }
            i = field<int>(entry,0x30);
        }
        return nullptr;
    }

    inline void sortBodyRows(unsigned char* data, int count, const BodyRanks& ranks)
    {
        if (!data || count < 2 || !isSizeRow(data)) return;
        auto rank = [&](unsigned char* row) {
            const auto uid = field<std::uint64_t>(row,0);
            if (uid && field<std::uint8_t>(row,0x20)==2 && field<std::uint8_t>(row,ItemEdit)==1)
                for (std::size_t i=0; i<ranks.size(); ++i)
                    if (uid==ranks[i]) return i;
            return ranks.size();
        };
        // Relocate whole UE rows before native index assignment. Keep the
        // size row pinned and preserve the relative order of unknown rows.
        for (int i=2; i<count; ++i)
        {
            auto* row = data + i*ItemSize;
            const auto key = rank(row);
            int j=i;
            while (j>1 && rank(data+(j-1)*ItemSize)>key) --j;
            if (j==i) continue;
            unsigned char temp[ItemSize];
            auto* dest = data+j*ItemSize;
            std::memcpy(temp,row,ItemSize);
            std::memmove(dest+ItemSize,dest,(i-j)*ItemSize);
            std::memcpy(dest,temp,ItemSize);
        }
    }

    inline bool groupForRow(void* agent, std::uint64_t name, std::uint8_t* result, void* item)
    {
        if (isSizeRow(item))
        {
            *result = CharacterSizeGroup;
            return true;
        }
        if (const int index = previewIndex(item); index >= 0)
        {
            *result = static_cast<std::uint8_t>(PreviewBase + index);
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
