#include "pch.h"
#include "Crosshair.h"
#include "CustomSettings.h"
#include "Fov.h"
#include "SettingsTab.h"
#include "Unreal.h"
#include <cmath>
#include <cstdio>
#include <cwchar>

using namespace Engine1241;

namespace
{
    constexpr uint32_t HUDCanvas = 0x268;
    constexpr uint32_t PlayerPlayerController = 0x30;
    constexpr uint32_t ControllerAcknowledgedPawn = 0x298;
    constexpr uint32_t ControllerPlayerState = 0x220;
    constexpr uint32_t PawnCurrentWeapon = 0x588;
    constexpr uint32_t PawnTotalPlayerDamageDealt = 0xC3C;
    constexpr uint32_t PlayerStateReplicatedStatsZone = 0x784;
    constexpr int PlayerKillsIndex = 2;
    constexpr int ReplicatedStatSize = 8;

    struct FVector2D { float X, Y; };
    struct FLinearColor { float R, G, B, A; };
    struct FDrawLineParams { FVector2D A; FVector2D B; float Thickness; FLinearColor Color; };
    struct FDrawHUDParams { int32_t SizeX, SizeY; };
    struct FDrawTextParams
    {
        UObj* RenderFont;
        FStr RenderText;
        FVector2D ScreenPosition;
        FVector2D Scale;
        FLinearColor RenderColor;
        float Kerning;
        FLinearColor ShadowColor;
        FVector2D ShadowOffset;
        bool bCentreX;
        bool bCentreY;
        bool bOutlined;
        uint8_t Pad;
        FLinearColor OutlineColor;
    };

    using ProcessEventFn = void(__fastcall*)(UObj*, UObj*, void*);
    struct FHooked { void** VTable; ProcessEventFn Original; };
    FHooked Hooked[8]{};
    volatile long HookedCount = 0;

    UObj* volatile DrawHUDFunction = nullptr;
    UObj* volatile DrawLineFunction = nullptr;
    UObj* volatile DrawTextFunction = nullptr;
    volatile bool bLoggedFirstDraw = false;
    volatile bool bLoggedNoMats = false;
    volatile bool bLoggedNoFont = false;
    volatile bool bLoggedSnow = false;

    UObj* volatile WeaponFuncMag = nullptr;
    UObj* volatile WeaponFuncReserve = nullptr;
    UObj* volatile RangedClass = nullptr;
    UObj* volatile InventoryContext = nullptr;
    UObj* volatile InventoryFuncResource = nullptr;
    UObj* volatile InventoryClass = nullptr;
    UObj* volatile FontObject = nullptr;
    ULONGLONG NextFunctionScan = 0, NextInventoryScan = 0, NextFontScan = 0;

    struct FDamageLogEntry { float Amount; ULONGLONG Time; };
    struct FInfoCache
    {
        ULONGLONG NextUpdate = 0;
        UObj* Pawn = nullptr;
        bool bHasAmmo = false;
        int32_t Mag = 0, Reserve = 0;
        bool bHasMats = false;
        int32_t Wood = 0, Stone = 0, Metal = 0;
        float Damage = 0.f, LastDamage = 0.f;
        int32_t Kills = 0;
        ULONGLONG MatchStart = 0;
        bool bWasInMatch = false;
        FDamageLogEntry Log[5]{};
        int LogCount = 0;
    } Cache;

    void Line(UObj* Canvas, float X1, float Y1, float X2, float Y2, float Thickness, const FLinearColor& Color)
    {
        FDrawLineParams Params{ { X1, Y1 }, { X2, Y2 }, Thickness, Color };
        ProcessEvent(Canvas, DrawLineFunction, &Params);
    }

    void Dot(UObj* Canvas, float X, float Y, float Half, const FLinearColor& Color)
    {
        Line(Canvas, X - Half, Y, X + Half, Y, Half * 2.f, Color);
    }

    void Circle(UObj* Canvas, float X, float Y, float Radius, float Thickness, const FLinearColor& Color)
    {
        constexpr int Segments = 32;
        for (int i = 0; i < Segments; i++)
        {
            float A1 = 6.2831853f * i / Segments, A2 = 6.2831853f * (i + 1) / Segments;
            Line(Canvas, X + cosf(A1) * Radius, Y + sinf(A1) * Radius, X + cosf(A2) * Radius, Y + sinf(A2) * Radius, Thickness, Color);
        }
    }

    void DrawShape(UObj* Canvas, float CX, float CY, float Scale, bool bOutline)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        float Size = S.CrosshairSize * Scale;
        float Thickness = (S.CrosshairThickness * Scale) < 1.f ? 1.f : S.CrosshairThickness * Scale;
        float Gap = S.CrosshairGap * Scale;
        float Grow = bOutline ? (Scale < 1.f ? 1.f : Scale) : 0.f;
        FLinearColor Color = bOutline ? FLinearColor{ 0.f, 0.f, 0.f, 0.85f * S.CrosshairColor[3] }
            : FLinearColor{ S.CrosshairColor[0], S.CrosshairColor[1], S.CrosshairColor[2], S.CrosshairColor[3] };
        float T = Thickness + Grow * 2.f;
        auto Style = (Tellurium::CustomSettings::CrosshairStyle)S.CrosshairStyle;

        if (Style == Tellurium::CustomSettings::CrosshairStyle::Cross || Style == Tellurium::CustomSettings::CrosshairStyle::CrossAndDot)
        {
            float Near = Gap - Grow, Far = Gap + Size + Grow;
            Line(Canvas, CX - Far, CY, CX - Near, CY, T, Color);
            Line(Canvas, CX + Near, CY, CX + Far, CY, T, Color);
            Line(Canvas, CX, CY - Far, CX, CY - Near, T, Color);
            Line(Canvas, CX, CY + Near, CX, CY + Far, T, Color);
        }
        if (Style == Tellurium::CustomSettings::CrosshairStyle::Dot || Style == Tellurium::CustomSettings::CrosshairStyle::CrossAndDot)
            Dot(Canvas, CX, CY, Thickness * 0.5f + (Style == Tellurium::CustomSettings::CrosshairStyle::Dot ? Scale : 0.f) + Grow, Color);
        if (Style == Tellurium::CustomSettings::CrosshairStyle::Circle)
        {
            Circle(Canvas, CX, CY, Gap + Size * 0.5f, T, Color);
        }
    }

    constexpr int SnowFlakeCount = 80;
    struct FSnowFlake { float X, Y, Speed, Drift, SwayAmp, SwayFreq, Phase, Size, Alpha; };
    FSnowFlake SnowFlakes[SnowFlakeCount]{};
    bool bSnowReady = false;
    ULONGLONG SnowLastTick = 0;
    uint32_t SnowSeed = 0x1241u;

    float SnowRandom()
    {
        SnowSeed ^= SnowSeed << 13;
        SnowSeed ^= SnowSeed >> 17;
        SnowSeed ^= SnowSeed << 5;
        return (float)(SnowSeed & 0xFFFFFF) / 16777216.f;
    }

    void SpawnSnow(FSnowFlake& F, bool bAnywhere)
    {
        F.X = SnowRandom();
        F.Y = bAnywhere ? SnowRandom() : -0.02f - SnowRandom() * 0.05f;
        F.Speed = 0.07f + SnowRandom() * 0.11f;
        F.Drift = (SnowRandom() - 0.5f) * 0.05f;
        F.SwayAmp = 0.004f + SnowRandom() * 0.010f;
        F.SwayFreq = 0.8f + SnowRandom() * 1.8f;
        F.Phase = SnowRandom() * 6.2831853f;
        F.Size = 1.f + floorf(SnowRandom() * 3.f);
        F.Alpha = 0.35f + SnowRandom() * 0.6f;
    }

    void DrawSnow(UObj* Canvas, int32_t SizeX, int32_t SizeY)
    {
        ULONGLONG Now = GetTickCount64();
        float Delta = bSnowReady ? (float)(Now - SnowLastTick) / 1000.f : 0.f;
        if (Delta > 0.1f)
            Delta = 0.1f;
        SnowLastTick = Now;
        if (!bSnowReady)
        {
            bSnowReady = true;
            SnowSeed = 0x1241u;
            for (auto& F : SnowFlakes)
                SpawnSnow(F, true);
            if (!bLoggedSnow)
            {
                bLoggedSnow = true;
                Log("[Snow] snowflakes draw while the Shatter tab is open");
            }
        }
        float W = (float)SizeX, H = (float)SizeY;
        float Scale = H / 1080.f;
        float Seconds = (float)Now / 1000.f;
        for (auto& F : SnowFlakes)
        {
            F.Y += F.Speed * Delta;
            F.X += F.Drift * Delta;
            if (F.X < -0.05f)
                F.X += 1.1f;
            else if (F.X > 1.05f)
                F.X -= 1.1f;
            if (F.Y > 1.04f)
                SpawnSnow(F, false);
            float Sway = sinf(Seconds * F.SwayFreq + F.Phase) * F.SwayAmp;
            float PX = (F.X + Sway) * W, PY = F.Y * H;
            float R = F.Size * Scale * 0.5f;
            float Alpha = F.Y > 0.92f ? F.Alpha * (1.f - (F.Y - 0.92f) / 0.12f) : F.Alpha;
            if (Alpha <= 0.f)
                continue;
            FLinearColor Color{ 1.f, 1.f, 1.f, Alpha };
            Line(Canvas, PX - R, PY, PX + R, PY, 1.f, Color);
            Line(Canvas, PX, PY - R, PX, PY + R, 1.f, Color);
        }
    }

    UObj* FindFont()
    {
        ULONGLONG Now = GetTickCount64();
        if (FontObject || Now < NextFontScan)
            return FontObject;
        NextFontScan = Now + 5000;
        FontObject = FindObject(L"RobotoDistanceField");
        if (!FontObject)
            FontObject = FindObject(L"Roboto");
        if (!FontObject)
            FontObject = FindObject(L"DefaultFont");
        if (!FontObject)
        {
            auto FontClass = FindClass(L"Font");
            if (FontClass)
            {
                __try
                {
                    int32_t Num = ObjectCount();
                    for (int32_t i = 0; i < Num && i < 200000; i++)
                    {
                        auto Object = ObjectAt(i);
                        if (Object && Object->Outer && Object->Class && !(Object->Flags & 0x30) && IsA(Object, FontClass))
                        {
                            FontObject = Object;
                            KeepAlive(Object);
                            break;
                        }
                    }
                }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
            }
        }
        if (FontObject)
            Log("[Crosshair] text font found");
        else if (!bLoggedNoFont)
        {
            bLoggedNoFont = true;
            Log("[Crosshair] no font object found, ammo and stats text stays off");
        }
        return FontObject;
    }

    void Text(UObj* Canvas, const wchar_t* Content, float X, float Y, float Scale,
        const FLinearColor& Color, bool bCentreX, bool bCentreY)
    {
        auto Font = FindFont();
        if (!DrawTextFunction || !Font)
            return;
        FDrawTextParams Params{};
        Params.RenderFont = Font;
        Params.RenderText = MakeString(Content);
        Params.ScreenPosition = { X, Y };
        Params.Scale = { Scale, Scale };
        Params.RenderColor = Color;
        Params.Kerning = 0.f;
        Params.ShadowColor = { 0.f, 0.f, 0.f, 0.85f };
        Params.ShadowOffset = { 1.f, 1.f };
        Params.bCentreX = bCentreX;
        Params.bCentreY = bCentreY;
        Params.bOutlined = true;
        Params.OutlineColor = { 0.f, 0.f, 0.f, 0.85f };
        ProcessEvent(Canvas, DrawTextFunction, &Params);
        if (Params.RenderText.Data)
            Tellurium::Unreal::FMemory::Free(Params.RenderText.Data);
    }

    void RefreshInfo()
    {
        ULONGLONG Now = GetTickCount64();
        if (Now < Cache.NextUpdate)
            return;
        Cache.NextUpdate = Now + 100;

        if ((!WeaponFuncMag || !WeaponFuncReserve || !RangedClass || !InventoryFuncResource || !InventoryClass) && Now >= NextFunctionScan)
        {
            NextFunctionScan = Now + 5000;
            if (!WeaponFuncMag) WeaponFuncMag = FindFunction(L"GetLocalMagazineAmmoCount", L"FortWeapon");
            if (!WeaponFuncReserve) WeaponFuncReserve = FindFunction(L"GetLocalRemainingAmmo", L"FortWeapon");
            if (!RangedClass) RangedClass = FindClass(L"FortWeaponRanged");
            if (!InventoryFuncResource) InventoryFuncResource = FindFunction(L"GetResourceCount", L"FortInventoryContext");
            if (!InventoryClass) InventoryClass = FindClass(L"FortInventoryContext");
        }

        bool bInMatch = Tellurium::Fov::InMatch();
        if (bInMatch && !Cache.bWasInMatch)
        {
            Cache.MatchStart = Now;
            Cache.LastDamage = 0.f;
            Cache.LogCount = 0;
        }
        Cache.bWasInMatch = bInMatch;

        auto Player = (uint8_t*)LocalPlayer();
        auto Controller = Player ? *(uint8_t**)(Player + PlayerPlayerController) : nullptr;
        auto Pawn = Controller ? *(uint8_t**)((uint8_t*)Controller + ControllerAcknowledgedPawn) : nullptr;
        Cache.Pawn = (UObj*)Pawn;

        Cache.bHasAmmo = false;
        auto Weapon = Pawn ? *(UObj**)(Pawn + PawnCurrentWeapon) : nullptr;
        if (Weapon && RangedClass && WeaponFuncMag && WeaponFuncReserve && IsA(Weapon, RangedClass))
        {
            struct { int32_t ReturnValue; } Mag{}, Reserve{};
            ProcessEvent(Weapon, WeaponFuncMag, &Mag);
            ProcessEvent(Weapon, WeaponFuncReserve, &Reserve);
            if (Mag.ReturnValue >= 0 && Reserve.ReturnValue >= 0)
            {
                Cache.Mag = Mag.ReturnValue;
                Cache.Reserve = Reserve.ReturnValue;
                Cache.bHasAmmo = true;
            }
        }

        if (!InventoryContext && InventoryClass && Now >= NextInventoryScan)
        {
            NextInventoryScan = Now + 30000;
            __try
            {
                int32_t Num = ObjectCount();
                for (int32_t i = 0; i < Num && i < 200000; i++)
                {
                    auto Object = ObjectAt(i);
                    if (Object && Object->Outer && Object->Class && !(Object->Flags & 0x30) && IsA(Object, InventoryClass))
                    {
                        InventoryContext = Object;
                        KeepAlive(Object);
                        Log("[Crosshair] inventory context found for materials");
                        break;
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            if (!InventoryContext && !bLoggedNoMats)
            {
                bLoggedNoMats = true;
                Log("[Crosshair] no inventory context found yet, materials wait for it");
            }
        }

        Cache.bHasMats = false;
        if (InventoryContext && InventoryFuncResource)
        {
            auto Count = [&](uint8_t Type) -> int32_t
            {
                struct { uint8_t ResourceType; uint8_t Pad[3]; int32_t ReturnValue; } Params{};
                Params.ResourceType = Type;
                ProcessEvent(InventoryContext, InventoryFuncResource, &Params);
                return Params.ReturnValue;
            };
            Cache.Wood = Count(0);
            Cache.Stone = Count(1);
            Cache.Metal = Count(2);
            Cache.bHasMats = true;
        }

        if (Pawn)
        {
            float Damage = *(float*)(Pawn + PawnTotalPlayerDamageDealt);
            if (Damage == Damage && Damage >= 0.f && Damage < 1e8f)
            {
                if (Damage > Cache.LastDamage + 0.5f)
                {
                    float Delta = Damage - Cache.LastDamage;
                    Cache.LastDamage = Damage;
                    for (int i = 4; i > 0; i--)
                        Cache.Log[i] = Cache.Log[i - 1];
                    Cache.Log[0] = { Delta, Now };
                    if (Cache.LogCount < 5)
                        Cache.LogCount++;
                }
                else if (Damage < Cache.LastDamage - 1.f)
                {
                    Cache.LastDamage = Damage;
                    Cache.LogCount = 0;
                }
                Cache.Damage = Damage;
            }
            auto PlayerState = Controller ? *(uint8_t**)((uint8_t*)Controller + ControllerPlayerState) : nullptr;
            if (PlayerState)
            {
                int32_t Kills = *(int32_t*)(PlayerState + PlayerStateReplicatedStatsZone + PlayerKillsIndex * ReplicatedStatSize);
                Cache.Kills = Kills < 0 ? 0 : Kills;
            }
            else
                Cache.Kills = 0;
        }
        else
        {
            Cache.bHasAmmo = false;
            Cache.bHasMats = false;
        }
    }

    void DrawInfo(UObj* Canvas, float CX, float CY, float Scale, int32_t SizeX, int32_t SizeY)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!S.bCrosshairInfo && !S.bStatsOverlay)
            return;
        if (!DrawTextFunction)
            return;
        RefreshInfo();
        float TextScale = Scale * 0.8f;
        FLinearColor White{ 1.f, 1.f, 1.f, 1.f };
        FLinearColor Cyan{ 0.f, 1.f, 0.9f, 1.f };
        FLinearColor Yellow{ 1.f, 0.9f, 0.3f, 1.f };
        FLinearColor Orange{ 1.f, 0.55f, 0.2f, 1.f };

        if (S.bCrosshairInfo)
        {
            float Y = CY + 48.f * Scale;
            if (Cache.bHasAmmo)
            {
                wchar_t Buffer[64];
                swprintf_s(Buffer, L"%d / %d", Cache.Mag, Cache.Reserve);
                Text(Canvas, Buffer, CX, Y, TextScale, White, true, false);
                Y += 26.f * Scale;
            }
            if (Cache.bHasMats)
            {
                wchar_t Buffer[96];
                swprintf_s(Buffer, L"W %d   S %d   M %d", Cache.Wood, Cache.Stone, Cache.Metal);
                Text(Canvas, Buffer, CX, Y, TextScale, Cyan, true, false);
            }
        }

        if (S.bStatsOverlay)
        {
            ULONGLONG Now = GetTickCount64();
            double Elapsed = Cache.MatchStart ? (double)(Now - Cache.MatchStart) / 60000.0 : 0.0;
            double Kpm = Elapsed > 0.05 ? (double)Cache.Kills / Elapsed : 0.0;
            wchar_t Buffer[128];
            swprintf_s(Buffer, L"Kills %d   Damage %d   KPM %.1f", Cache.Kills, (int)Cache.Damage, Kpm);
            Text(Canvas, Buffer, CX, CY - 88.f * Scale, TextScale, Yellow, true, false);

            int Row = 0;
            for (int i = 0; i < Cache.LogCount && Row < 5; i++)
            {
                if (Now < Cache.Log[i].Time || Now - Cache.Log[i].Time > 6000)
                    continue;
                swprintf_s(Buffer, L"+%.0f", Cache.Log[i].Amount);
                Text(Canvas, Buffer, CX + 70.f * Scale, CY - 28.f * Scale + Row * 22.f * Scale, TextScale, Orange, false, false);
                Row++;
            }
        }
    }

    void Draw(UObj* HUD, const FDrawHUDParams* Params)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!Params)
            return;
        bool bSnow = DrawLineFunction && Tellurium::SettingsTab::IsShatterTabShown();
        bool bInMatch = Tellurium::Fov::InMatch();
        bool bDrawCrosshair = bInMatch && S.bCrosshair && DrawLineFunction;
        bool bDrawInfo = bInMatch && (S.bCrosshairInfo || S.bStatsOverlay) && DrawTextFunction;
        if (!bDrawCrosshair && !bDrawInfo && !bSnow)
            return;
        auto Canvas = *(UObj**)((uint8_t*)HUD + HUDCanvas);
        if (!Canvas || Params->SizeX <= 0 || Params->SizeY <= 0)
            return;
        if (bSnow)
            DrawSnow(Canvas, Params->SizeX, Params->SizeY);
        if (!bInMatch)
            return;
        float Scale = Params->SizeY / 1080.f;
        float CX = floorf(Params->SizeX * 0.5f), CY = floorf(Params->SizeY * 0.5f);
        if (bDrawCrosshair)
        {
            if (S.bCrosshairOutline)
                DrawShape(Canvas, CX, CY, Scale, true);
            DrawShape(Canvas, CX, CY, Scale, false);
        }
        DrawInfo(Canvas, CX, CY, Scale, Params->SizeX, Params->SizeY);
        if (!bLoggedFirstDraw)
        {
            bLoggedFirstDraw = true;
            Log("[Crosshair] drawing on the HUD canvas (%dx%d)", Params->SizeX, Params->SizeY);
        }
    }

    void __fastcall HUDProcessEventHook(UObj* Object, UObj* Function, void* Params)
    {
        ProcessEventFn Original = nullptr;
        for (long i = 0; i < HookedCount; i++)
            if (Hooked[i].VTable == Object->VTable)
                Original = Hooked[i].Original;
        if (!Original)
            Original = Hooked[0].Original;
        Original(Object, Function, Params);
        if (Function && Function == DrawHUDFunction)
        {
            __try { Draw(Object, (const FDrawHUDParams*)Params); }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
}

void Tellurium::Crosshair::Attach(UObj* HUD)
{
    if (!DrawHUDFunction) DrawHUDFunction = FindFunction(L"ReceiveDrawHUD", L"HUD");
    if (!DrawLineFunction) DrawLineFunction = FindFunction(L"K2_DrawLine", L"Canvas");
    if (!DrawTextFunction) DrawTextFunction = FindFunction(L"K2_DrawText", L"Canvas");
    if (!DrawHUDFunction || (!DrawLineFunction && !DrawTextFunction))
        return;

    void** VTable = HUD->VTable;
    if (VTable[ProcessEventIndex] == (void*)&HUDProcessEventHook || HookedCount >= 8)
        return;
    Hooked[HookedCount] = { VTable, (ProcessEventFn)VTable[ProcessEventIndex] };
    InterlockedIncrement(&HookedCount);
    DWORD OldProtect;
    VirtualProtect(&VTable[ProcessEventIndex], sizeof(void*), PAGE_READWRITE, &OldProtect);
    VTable[ProcessEventIndex] = (void*)&HUDProcessEventHook;
    VirtualProtect(&VTable[ProcessEventIndex], sizeof(void*), OldProtect, &OldProtect);
    Log("[Crosshair] hooked the HUD (module+0x%llX)", (unsigned long long)((uintptr_t)VTable - Base));
}
