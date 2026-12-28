# Quick guide

## Add it to Tellurium

1. Copy everything in `src` into your Tellurium project folder (next to `Hooks.cpp`).
2. In Visual Studio right click the project, Add, Existing Item, and pick the new files.
3. In `Hooks.cpp` add `#include "SettingsTab.h"` and `#include "Fov.h"` at the top.
4. In the init function, after the redirect is set up, call:

```cpp
if (Tellurium::Fov::Start()) // loads the saved values; false if this isn't 12.41
    Tellurium::SettingsTab::Start();
```

5. Build Release x64 and use the DLL like normal.

Open settings in game and the tab shows up next to the others.

## The files

| File | What it does |
| --- | --- |
| `SettingsTab.cpp` | The tab, its rows, the rows in the game's own tabs, graphics, resolution and frame rate |
| `CustomSettings.cpp` | The values, loading and saving `client.ini` |
| `Fov.cpp` | Custom and ADS FOV, toggle/auto sprint, no screen shake, build and edit sensitivity, custom diagonals, and the per-frame tick that runs the rest |
| `BuildTweaks.cpp` | Disable Pre-Edits, Reset on Release, and the quick edit part of Simple Edit |
| `SimpleEdit.cpp` | Simple Edit on walls, floors and roofs |
| `PreferredSlots.cpp` | Preferred Item Slots |
| `Crosshair.cpp` | Draws the custom crosshair, ammo and materials at the crosshair, and the stats and damage log |
| `Engine1241.cpp` | 12.41 addresses, object lookups, `ProcessEvent`, the log |
| `TabIcon.h` | The tab icon PNG |

`Fov::Start()` starts everything except the tab itself, so you only need the two calls above.

## Using the values

Everything lives in `Tellurium::CustomSettings::Settings`:

```cpp
auto& S = Tellurium::CustomSettings::Settings;
if (S.bCustomFOV)
    FOV = S.FOV;
```

`SettingsVersion` goes up every time a value changes, so you can check it to see if something needs updating. Saving to disk happens a moment after the last change, so dragging a slider doesn't write the file every step.

Every row applies straight away, no restart needed. `Fov::InMatch()` tells you whether you're in a match, and `SettingsTab::IsShatterTabShown()` whether the settings menu is open on the tab.

## What the newer rows use in 12.41

- ADS FOV: `AFortWeapon::bIsTargeting` (0x879), with the weapon at pawn + 0x588
- Toggle Sprint / Auto-Sprint: `UFortClientSettingsRecord::bToggleSprint` and `bSprintByDefault` (0x468 / 0x469, record at local player + 0x320) and `AFortPlayerController::bSprintByDefault` (0xAA3)
- No Screen Shake: `APlayerCameraManager::StopAllCameraShakes(true)` through `ProcessEvent`
- Gamma Boost: console variable `r.Color.Mid` (neutral 0.5, slider 100 maps to 0.5, 160 maps to 0.8); No Zoom Blur: `r.DepthOfFieldQuality 0`
- Ammo: `AFortWeapon::GetLocalMagazineAmmoCount` and `GetLocalRemainingAmmo`; materials: `UFortInventoryContext::GetResourceCount` (Wood 0, Stone 1, Metal 2)
- Stats: damage from `AFortPawn::TotalPlayerDamageDealt` (0xC3C), kills from the replicated `PlayerKills` stat (player state at controller + 0x220, `ReplicatedStats_Zone` at + 0x784, index 2, 8 bytes per stat)

Log lines `[Movement]`, `[Camera]`, `[Crosshair]` and `[Snow]` show these turning on and whether the needed functions were found.

## Changing the tab

- Name: search `Text(L"Shatter", L"ShatterTab_Name")` in `SettingsTab.cpp`
- Icon: replace the bytes in `TabIcon.h` with your own PNG (128x128 or 256x256 works well). Any file to C array converter works
- Background: the tab keeps the game's own settings background, no brush swap
- Snow: `SnowFlakeCount` and `DrawSnow` in `Crosshair.cpp`; it draws only while `IsShatterTabShown()` is true
- Rows: `BuildCollection` in `SettingsTab.cpp`. Use `AddBool` for on/off rows, `AddScalar` for sliders and `AddNumber` for arrow lists
- Rows in the game's tabs: `AttachMouseKeyboardRows`, `AttachPerformanceRow` and `AttachPreferredSlotsPage` in `SettingsTab.cpp`

A new row also needs an entry in `ESetting`, a `case` in the getter and setter, a `FillVTable<>()` call, and a field in `CustomSettings.h` that `CustomSettings.cpp` loads and saves.

## If something goes wrong

Check `%LOCALAPPDATA%\Shatter\client.log`. The first line says when the DLL was built, so you can tell the right one loaded. Every step logs a `[Settings]` line, and if something fails it says which row it was on. Movement, edit and slot changes log `[Movement]`, `[Edit]` and `[Slots]` lines, and every 10 seconds a `[Perf]` line shows how long each part takes per frame.
