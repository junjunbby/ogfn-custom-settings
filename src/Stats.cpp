#include "pch.h"
#include "Stats.h"
#include "CustomSettings.h"
#include <windows.h>
#include <cwchar>

namespace
{
    Engine1241::UObj* StatsWorld = nullptr;
    int KillsCount = 0;
    float DamageTotal = 0.f;
    unsigned long long MatchStart = 0;
    constexpr int MaxHits = 8;
    Tellurium::Stats::FHit Hits[MaxHits]{};
    int HitTotal = 0;
}

void Tellurium::Stats::Reset()
{
    KillsCount = 0;
    DamageTotal = 0.f;
    MatchStart = GetTickCount64();
    HitTotal = 0;
    memset(Hits, 0, sizeof(Hits));
}

void Tellurium::Stats::OnWorld(Engine1241::UObj* World)
{
    if (World == StatsWorld)
        return;
    StatsWorld = World;
    Reset();
}

void Tellurium::Stats::RecordHit(float Damage, bool bKill, const wchar_t* Target)
{
    if (!MatchStart)
        MatchStart = GetTickCount64();
    DamageTotal += Damage > 0.f ? Damage : 0.f;
    if (bKill)
        KillsCount++;
    int Slot = HitTotal % MaxHits;
    Hits[Slot].Damage = Damage;
    Hits[Slot].bKill = bKill;
    Hits[Slot].Time = GetTickCount64();
    if (Target && Target[0])
        wcsncpy_s(Hits[Slot].Text, Target, _TRUNCATE);
    else
        swprintf_s(Hits[Slot].Text, bKill ? L"Kill %.0f" : L"Hit %.0f", (double)Damage);
    HitTotal++;
}

int Tellurium::Stats::Kills() { return KillsCount; }
float Tellurium::Stats::TotalDamage() { return DamageTotal; }

float Tellurium::Stats::KPM()
{
    if (!KillsCount)
        return 0.f;
    unsigned long long Now = GetTickCount64();
    unsigned long long Elapsed = Now > MatchStart ? Now - MatchStart : 0;
    double Minutes = (double)Elapsed / 60000.0;
    if (Minutes < 1.0 / 60.0)
        Minutes = 1.0 / 60.0;
    return (float)((double)KillsCount / Minutes);
}

int Tellurium::Stats::HitCount() { return HitTotal; }

int Tellurium::Stats::Snapshot(FHit* Out, int Max)
{
    if (!Out || Max <= 0)
        return 0;
    int Count = HitTotal < MaxHits ? HitTotal : MaxHits;
    if (Count > Max)
        Count = Max;
    for (int i = 0; i < Count; i++)
    {
        int Index = (HitTotal - 1 - i) % MaxHits;
        if (Index < 0)
            Index += MaxHits;
        Out[i] = Hits[Index];
    }
    return Count;
}
