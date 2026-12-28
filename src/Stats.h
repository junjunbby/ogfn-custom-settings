#pragma once
#include "Engine1241.h"

namespace Tellurium
{
    namespace Stats
    {
        struct FHit
        {
            wchar_t Text[48];
            float Damage;
            bool bKill;
            unsigned long long Time;
        };

        void OnWorld(Engine1241::UObj* World);
        void RecordHit(float Damage, bool bKill, const wchar_t* Target);
        void Reset();

        int Kills();
        float TotalDamage();
        float KPM();
        int HitCount();
        int Snapshot(FHit* Out, int Max);
    }
}
