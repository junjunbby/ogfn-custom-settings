#include "pch.h"
#include "Crosshair.h"
#include "CustomSettings.h"
#include "Fov.h"
#include "Stats.h"
#include "Unreal.h"
#include <cmath>
#include <cstdio>
#include <cwchar>

using namespace Engine1241;

namespace
{
    constexpr uint32_t HUDCanvas = 0x268;
    constexpr uint32_t PlayerControllerOffset = 0x30;
    constexpr uint32_t ControllerAcknowledgedPawn = 0x298;
    constexpr uint32_t PawnCurrentWeapon = 0x588;

    struct FVector2D { float X, Y; };
    struct FLinearColor { float R, G, B, A; };
    struct FDrawLineParams { FVector2D A; FVector2D B; float Thickness; FLinearColor Color; };
    struct FDrawTextParams
    {
        UObj* Font;
        FStr Text;
        FVector2D Position;
        FLinearColor Color;
        float Kerning;
        float ShadowOffsetX;
        float ShadowOffsetY;
        uint8_t bCentreX;
        uint8_t bCentreY;
        uint8_t bOutlined;
        uint8_t Pad;
        FLinearColor OutlineColor;
    };
    static_assert(sizeof(FDrawTextParams) == 0x50, "K2_DrawText param layout");
    struct FDrawHUDParams { int32_t SizeX, SizeY; };

    using ProcessEventFn = void(__fastcall*)(UObj*, UObj*, void*);
    struct FHooked { void** VTable; ProcessEventFn Original; };
    FHooked Hooked[8]{};
    volatile long HookedCount = 0;

    UObj* volatile DrawHUDFunction = nullptr;
    UObj* volatile DrawLineFunction = nullptr;
    UObj* volatile DrawTextFunction = nullptr;
    UObj* volatile FontObject = nullptr;
    volatile bool bLoggedFirstDraw = false;

    UObj* volatile SpreadFunction = nullptr;
    UObj* volatile MagazineFunction = nullptr;
    UObj* volatile RemainingFunction = nullptr;
    UObj* volatile ResourceFunction = nullptr;
    bool bSpreadLookup = false;
    bool bAmmoLookup = false;
    bool bResourceLookup = false;
    bool bFontLookup = false;
    bool bSpreadLogged = false;
    bool bAmmoLogged = false;
    bool bResourceLogged = false;
    bool bFontLogged = false;

    void Line(UObj* Canvas, float X1, float Y1, float X2, float Y2, float Thickness, const FLinearColor& Color)
    {
        FDrawLineParams Params{ { X1, Y1 }, { X2, Y2 }, Thickness, Color };
        ProcessEvent(Canvas, DrawLineFunction, &Params);
    }

    void Text(UObj* Canvas, const wchar_t* Value, float X, float Y, const FLinearColor& Color, bool bCenter)
    {
        if (!DrawTextFunction || !FontObject)
            return;
        FDrawTextParams Params{};
        Params.Font = FontObject;
        Params.Text = MakeString(Value);
        Params.Position = { X, Y };
        Params.Color = Color;
        Params.bCentreX = bCenter ? 1 : 0;
        Params.bOutlined = 1;
        Params.OutlineColor = { 0.f, 0.f, 0.f, 0.85f * Color.A };
        ProcessEvent(Canvas, DrawTextFunction, &Params);
        if (Params.Text.Data)
            Tellurium::Unreal::FMemory::Free(Params.Text.Data);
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

    void DrawShape(UObj* Canvas, float CX, float CY, float Scale, bool bOutline, float Grow)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        float Size = S.CrosshairSize * Scale;
        float Thickness = (S.CrosshairThickness * Scale) < 1.f ? 1.f : S.CrosshairThickness * Scale;
        float Gap = S.CrosshairGap * Scale + Grow;
        float GrowOut = bOutline ? (Scale < 1.f ? 1.f : Scale) : 0.f;
        FLinearColor Color = bOutline ? FLinearColor{ 0.f, 0.f, 0.f, 0.85f * S.CrosshairColor[3] }
            : FLinearColor{ S.CrosshairColor[0], S.CrosshairColor[1], S.CrosshairColor[2], S.CrosshairColor[3] };
        float T = Thickness + GrowOut * 2.f;
        auto Style = (Tellurium::CustomSettings::CrosshairStyle)S.CrosshairStyle;

        if (Style == Tellurium::CustomSettings::CrosshairStyle::Cross || Style == Tellurium::CustomSettings::CrosshairStyle::CrossAndDot)
        {
            float Near = Gap - GrowOut, Far = Gap + Size + GrowOut;
            Line(Canvas, CX - Far, CY, CX - Near, CY, T, Color);
            Line(Canvas, CX + Near, CY, CX + Far, CY, T, Color);
            Line(Canvas, CX, CY - Far, CX, CY - Near, T, Color);
            Line(Canvas, CX, CY + Near, CX, CY + Far, T, Color);
        }
        if (Style == Tellurium::CustomSettings::CrosshairStyle::Dot || Style == Tellurium::CustomSettings::CrosshairStyle::CrossAndDot)
            Dot(Canvas, CX, CY, Thickness * 0.5f + (Style == Tellurium::CustomSettings::CrosshairStyle::Dot ? Scale : 0.f) + GrowOut, Color);
        if (Style == Tellurium::CustomSettings::CrosshairStyle::Circle)
        {
            Circle(Canvas, CX, CY, Gap + Size * 0.5f, T, Color);
        }
    }

    UObj* CurrentController()
    {
        __try
        {
            auto Player = (uint8_t*)LocalPlayer();
            return Player ? *(UObj**)(Player + PlayerControllerOffset) : nullptr;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    }

    UObj* CurrentWeapon()
    {
        __try
        {
            auto Controller = CurrentController();
            if (!Controller)
                return nullptr;
            auto Pawn = *(uint8_t**)((uint8_t*)Controller + ControllerAcknowledgedPawn);
            return Pawn ? *(UObj**)(Pawn + PawnCurrentWeapon) : nullptr;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
    }

    float SpreadGrow()
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!S.bCrosshairDynamicSpread)
            return 0.f;
        if (!bSpreadLookup)
        {
            bSpreadLookup = true;
            SpreadFunction = FindFunction(L"GetCalculatedReticleSpread", L"FortWeaponRanged");
        }
        if (!SpreadFunction)
        {
            if (!bSpreadLogged)
            {
                bSpreadLogged = true;
                Log("[Crosshair] dynamic spread needs GetCalculatedReticleSpread from FortWeaponRanged; not found in 12.41, the row stays without effect");
            }
            return 0.f;
        }
        if (!bSpreadLogged)
        {
            bSpreadLogged = true;
            Log("[Crosshair] dynamic spread follows GetCalculatedReticleSpread");
        }
        auto Weapon = CurrentWeapon();
        if (!Weapon)
            return 0.f;
        float Spread = 0.f;
        __try
        {
            struct { float ReturnValue; } Params{ 0.f };
            ProcessEvent(Weapon, SpreadFunction, &Params);
            Spread = Params.ReturnValue;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; }
        if (!(Spread == Spread) || Spread <= 0.f)
            return 0.f;
        if (Spread > 20.f)
            Spread = 20.f;
        return Spread * 2.5f;
    }

    void DrawCrosshairInfo(UObj* Canvas, float CX, float CY, float Scale, float ExtraGrow)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!bFontLookup)
        {
            bFontLookup = true;
            DrawTextFunction = FindFunction(L"K2_DrawText", L"Canvas");
            FontObject = FindObject(L"RobotoDistanceField");
            if (!FontObject)
                FontObject = FindObject(L"Default__Font");
            if (!DrawTextFunction || !FontObject)
            {
                if (!bFontLogged)
                {
                    bFontLogged = true;
                    Log("[Crosshair] ammo and materials need K2_DrawText and a font; draw text %p, font %p, the row stays without effect",
                        DrawTextFunction, FontObject);
                }
                return;
            }
        }
        if (!DrawTextFunction || !FontObject)
            return;

        wchar_t Ammo[48] = L"";
        auto Weapon = CurrentWeapon();
        if (!bAmmoLookup)
        {
            bAmmoLookup = true;
            MagazineFunction = FindFunction(L"GetLocalMagazineAmmoCount", L"FortWeapon");
            RemainingFunction = FindFunction(L"GetLocalRemainingAmmo", L"FortWeapon");
        }
        if (Weapon && MagazineFunction && RemainingFunction)
        {
            __try
            {
                struct { int32_t ReturnValue; } Mag{ -1 }, Rest{ -1 };
                ProcessEvent(Weapon, MagazineFunction, &Mag);
                ProcessEvent(Weapon, RemainingFunction, &Rest);
                if (Mag.ReturnValue >= 0 && Rest.ReturnValue >= 0)
                    swprintf_s(Ammo, L"%d / %d", Mag.ReturnValue, Rest.ReturnValue);
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        if (!bAmmoLogged && (!MagazineFunction || !RemainingFunction))
        {
            bAmmoLogged = true;
            Log("[Crosshair] ammo numbers need GetLocalMagazineAmmoCount/GetLocalRemainingAmmo on FortWeapon; not found in 12.41, ammo stays hidden");
        }

        wchar_t Mats[64] = L"";
        if (!bResourceLookup)
        {
            bResourceLookup = true;
            ResourceFunction = FindFunction(L"GetResourceCount", L"FortPlayerController");
        }
        auto Controller = CurrentController();
        if (ResourceFunction && Controller)
        {
            wchar_t Wood[16] = L"", Stone[16] = L"", Metal[16] = L"";
            bool bAny = false;
            __try
            {
                struct { uint8_t ResourceType; uint8_t Pad[3]; int32_t ReturnValue; } Params{};
                Params.ResourceType = 0;
                ProcessEvent(Controller, ResourceFunction, &Params);
                if (Params.ReturnValue >= 0) { swprintf_s(Wood, L"%d", Params.ReturnValue); bAny = true; }
                Params.ResourceType = 1;
                ProcessEvent(Controller, ResourceFunction, &Params);
                if (Params.ReturnValue >= 0) { swprintf_s(Stone, L"%d", Params.ReturnValue); bAny = true; }
                Params.ResourceType = 2;
                ProcessEvent(Controller, ResourceFunction, &Params);
                if (Params.ReturnValue >= 0) { swprintf_s(Metal, L"%d", Params.ReturnValue); bAny = true; }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) { bAny = false; }
            if (bAny)
                swprintf_s(Mats, L"%ls  %ls  %ls", Wood, Stone, Metal);
        }
        if (!ResourceFunction && !bResourceLogged)
        {
            bResourceLogged = true;
            Log("[Crosshair] material numbers need GetResourceCount on FortPlayerController; not found in 12.41, materials stay hidden");
        }

        FLinearColor Color{ S.CrosshairColor[0], S.CrosshairColor[1], S.CrosshairColor[2], S.CrosshairColor[3] };
        float Y = CY + S.CrosshairGap * Scale + ExtraGrow + S.CrosshairSize * Scale + 10.f * Scale;
        if (Ammo[0])
        {
            Text(Canvas, Ammo, CX, Y, Color, true);
            Y += 18.f * Scale;
        }
        if (Mats[0])
            Text(Canvas, Mats, CX, Y, Color, true);
    }

    void DrawStats(UObj* Canvas, float Scale)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!S.bSessionStats && !S.bDamageLog)
            return;
        if (!bFontLookup)
        {
            bFontLookup = true;
            DrawTextFunction = FindFunction(L"K2_DrawText", L"Canvas");
            FontObject = FindObject(L"RobotoDistanceField");
            if (!FontObject)
                FontObject = FindObject(L"Default__Font");
            if (!DrawTextFunction || !FontObject)
            {
                if (!bFontLogged)
                {
                    bFontLogged = true;
                    Log("[Crosshair] stats need K2_DrawText and a font; draw text %p, font %p", DrawTextFunction, FontObject);
                }
                return;
            }
        }
        if (!DrawTextFunction || !FontObject)
            return;
        FLinearColor Color{ 1.f, 1.f, 1.f, 1.f };
        float Y = 14.f * Scale;
        if (S.bSessionStats)
        {
            wchar_t Line[128];
            swprintf_s(Line, L"Kills %d   Damage %.0f   KPM %.1f", Tellurium::Stats::Kills(),
                (double)Tellurium::Stats::TotalDamage(), (double)Tellurium::Stats::KPM());
            Text(Canvas, Line, 14.f * Scale, Y, Color, false);
            Y += 20.f * Scale;
        }
        if (S.bDamageLog)
        {
            Text(Canvas, L"Last hits:", 14.f * Scale, Y, Color, false);
            Y += 18.f * Scale;
            Tellurium::Stats::FHit Hits[8]{};
            int Count = Tellurium::Stats::Snapshot(Hits, 8);
            for (int i = 0; i < Count; i++)
            {
                wchar_t Line[80];
                swprintf_s(Line, L"%ls  %.0f", Hits[i].Text, (double)Hits[i].Damage);
                Text(Canvas, Line, 20.f * Scale, Y, Color, false);
                Y += 18.f * Scale;
            }
        }
    }

    void Draw(UObj* HUD, const FDrawHUDParams* Params)
    {
        auto& S = Tellurium::CustomSettings::Settings;
        if (!Tellurium::Fov::InMatch() || !DrawLineFunction || !Params)
            return;
        auto Canvas = *(UObj**)((uint8_t*)HUD + HUDCanvas);
        if (!Canvas || Params->SizeX <= 0 || Params->SizeY <= 0)
            return;
        float Scale = Params->SizeY / 1080.f;
        float CX = floorf(Params->SizeX * 0.5f), CY = floorf(Params->SizeY * 0.5f);
        if (S.bCrosshair)
        {
            float Extra = SpreadGrow();
            if (S.bCrosshairOutline)
                DrawShape(Canvas, CX, CY, Scale, true, Extra);
            DrawShape(Canvas, CX, CY, Scale, false, Extra);
            if (S.bCrosshairInfo)
                DrawCrosshairInfo(Canvas, CX, CY, Scale, Extra);
            if (!bLoggedFirstDraw)
            {
                bLoggedFirstDraw = true;
                Log("[Crosshair] drawing on the HUD canvas (%dx%d)", Params->SizeX, Params->SizeY);
            }
        }
        DrawStats(Canvas, Scale);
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
    if (!DrawHUDFunction || !DrawLineFunction)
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
