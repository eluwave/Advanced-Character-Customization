#pragma once
#include "native.hpp"

namespace advanced
{
    // The game regenerates a fresh setting after reading all
    // body rows. Never add indices to its fixed-size figure or save arrays.
    struct EditorFrame
    {
        const void* agent{};
        PreviewFrame frame{};
        bool matches(const void* editor, const void* setting) const
        {
            return editor && editor == agent && setting &&
                static_cast<const void*>(frame.figure) == static_cast<const unsigned char*>(setting)+4 &&
                frame.seen == (1u << PreviewCount)-1;
        }
    };
    inline thread_local EditorFrame lastPreview{};
    inline void* generatePreview(void* generator, int config, const float* figure, void* agent);
    inline const Site PreviewSite{
        0x62537d8, {0xe8,0x63,0x82,0x22,0xfa}, {0x48,0x89,0x86,0x70,0x08},
        {0x49,0x89,0xf1}, reinterpret_cast<std::uintptr_t>(&generatePreview)};
    inline bool previewEnabled{};

    struct BoneDelta
    {
        float x{}, y{}, z{}, dx{}, dy{}, dz{};
    };

    // Scale deltas and translations (cm) in local skeleton axes at +50.
    // The leg axis is Y, the arm axis is X.
    template<class Apply>
    void adjustBones(const PreviewValues& v, Apply apply)
    {
        auto bone = [&](const char* name, BoneDelta d) {
            if (d.x || d.y || d.z || d.dx || d.dy || d.dz)
                apply(name, d);
        };
        bone("b_C_Breast", {.dy=-2.5f*v[ChestHeight]});
        for (bool left : {true,false})
        {
            const float side = left ? 1.f : -1.f;
            const float fore=.30f*v[Forearm];
            const float calf=.28f*v[Calf], foot=.25f*v[Feet];
            bone(left ? "b_L_Arm2" : "b_R_Arm2", {0,fore,fore});
            bone(left ? "b_L_ArmRoll" : "b_R_ArmRoll", {0,fore*.65f,fore*.65f});
            bone(left ? "b_L_Leg2" : "b_R_Leg2", {calf,0,calf});
            bone(left ? "b_L_Foot" : "b_R_Foot", {foot,foot,foot});
            bone(left ? "b_L_Breast1" : "b_R_Breast1", {.dx=side*1.6f*v[Separation]});
        }
    }

    inline void applyDelta(void* transform, BoneDelta d)
    {
        // FVGCharacterBoneTransform: Ignore=0, Replace=1, Additive=2.
        auto change = [&](int offset, float x, float y, float z, bool scale) {
            if (!x && !y && !z) return;
            auto& mode = field<std::uint8_t>(transform, offset+12);
            if (mode > 2) return;
            for (float delta : {x,y,z})
            {
                auto& value = field<float>(transform, offset);
                if (!mode) value = 0;
                if (scale)
                    value += (mode == 1 ? value : 1.f + value) * delta;
                else
                    value += delta;
                offset += 4;
            }
            if (!mode) mode = 2;
        };
        change(0x18,d.dx,d.dy,d.dz,false);
        change(0x38,d.x,d.y,d.z,true);
    }

    inline int applyBody(void* setting, const PreviewValues& values)
    {
        if (!setting) return 0;
        int applied = 0;
        adjustBones(values, [setting,&applied](const char* name, BoneDelta delta) {
            const auto id = gameName(name,0); // FNAME_Find
            if (!id) return;
            // Native find-or-add may relocate the array; use each result immediately.
            auto* bone = native<void* (*)(void*,const std::uint64_t*)>(0x449b50)(setting,&id);
            if (bone && field<std::uint64_t>(bone,0)==id)
            {
                applyDelta(bone,delta);
                ++applied;
            }
        });
        return applied;
    }

    inline void* generatePreview(void* generator, int config, const float* figure, void* agent)
    {
        auto values = preview;
        preview = {};
        auto* setting = native<void* (*)(void*,int,const float*)>(0x47ba40)(generator,config,figure);
        if (!setting || values.figure != figure) return setting;
        if (values.seen == (1u << PreviewCount)-1)
            lastPreview = {agent,values};
        applyBody(setting, values.values);
        return setting;
    }
}
