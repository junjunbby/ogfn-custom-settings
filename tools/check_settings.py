#!/usr/bin/env python3
"""Static checks for the Shatter settings rows (no Windows build needed)."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "src"


def read(name):
    return (SRC / name).read_text(encoding="utf-8")


def fail(msg):
    print("CHECK FAILED: " + msg)
    sys.exit(1)


def section(text, start, end):
    a = text.find(start)
    b = text.find(end, a + len(start))
    if a < 0 or b < 0:
        fail(f"section {start!r} .. {end!r} not found")
    return text[a:b]


def switch_cases(body):
    return re.findall(r"\bcase\s+([A-Za-z_][A-Za-z0-9_]*)\s*:", body)


tab = read("SettingsTab.cpp")
hdr = read("CustomSettings.h")
cpp = read("CustomSettings.cpp")
fov = read("Fov.cpp")
cross = read("Crosshair.cpp")

enum_body = section(tab, "enum ESetting {", "SettingCount };")
ids = []
for token in re.findall(r"[A-Za-z_][A-Za-z0-9_]*", enum_body):
    if token in ("enum", "ESetting", "SettingCount"):
        continue
    ids.append(token)
if len(ids) != len(set(ids)):
    dupes = sorted({x for x in ids if ids.count(x) > 1})
    fail(f"duplicate ESetting entries: {dupes}")

fill = section(tab, "void FillVTables()", "FSharedRef MakeDataSource")
bool_for = section(tab, "bool* BoolFor(int Id)", "bool IsBool")
value_string = section(tab, "void ValueString(int Id", "volatile ULONGLONG SaveAfter")
set_string = section(tab, "void SetValueFromString(int Id", "void* DataSourceVTables")
build = section(tab, "void BuildCollection(", "UObj* FrameRateSetting")

bool_cases = switch_cases(bool_for)
value_cases = switch_cases(value_string)
set_cases = switch_cases(set_string)
for name, cases in (("BoolFor", bool_cases), ("ValueString", value_cases), ("SetValueFromString", set_cases)):
    dup = sorted({c for c in cases if cases.count(c) > 1})
    if dup:
        fail(f"duplicate case labels in {name}: {dup}")
    unknown = sorted(set(cases) - set(ids))
    if unknown:
        fail(f"{name} has cases that are not in ESetting: {unknown}")

for ident in ids:
    if f"FillVTable<{ident}>()" not in fill:
        fail(f"{ident}: missing FillVTable<{ident}>() in FillVTables")
    row = re.search(rf"Add(?:Bool|Scalar|Number)\(\s*[A-Za-z_][A-Za-z0-9_]*\s*,\s*{ident}\s*,", tab)
    if not row and not (ident.startswith("LoadoutSlot") and re.search(rf"\{{ LoadoutSlot[1-5], L\"ShatterLoadoutSlot", tab)):
        fail(f"{ident}: no AddBool/AddScalar/AddNumber row in SettingsTab.cpp")
    is_bool = ident in bool_cases
    is_num = ident in value_cases and ident in set_cases
    if not is_bool and not is_num:
        fail(f"{ident}: needs a BoolFor case or both ValueString and SetValueFromString cases")
    if is_bool and ident in value_cases:
        fail(f"{ident}: bool row also has a ValueString case")

# The new rows of this round: settings field and load/save keys must exist.
new_rows = {
    "CustomAdsFOV": ("bCustomAdsFOV", "CustomAdsFOV"),
    "AdsFOV": ("AdsFOV", "AdsFOV"),
    "ToggleSprint": ("bToggleSprint", "ToggleSprint"),
    "AutoSprint": ("bAutoSprint", "AutoSprint"),
    "Gamma": ("Gamma", "Gamma"),
    "NoScreenShake": ("bNoScreenShake", "NoScreenShake"),
    "NoZoomBlur": ("bNoZoomBlur", "NoZoomBlur"),
    "CrosshairInfo": ("bCrosshairInfo", "CrosshairInfo"),
    "StatsOverlay": ("bStatsOverlay", "StatsOverlay"),
}
for ident, (field, key) in new_rows.items():
    if ident not in ids:
        fail(f"{ident}: missing from ESetting")
    if not re.search(rf"\b{field}\b", hdr):
        fail(f"{ident}: field {field} missing in CustomSettings.h")
    load = section(cpp, "void Load()", "void Save()")
    save = section(cpp, "void Save()", "\n    }\n}")
    if f'L"{key}"' not in load:
        fail(f"{ident}: load key {key} missing in CustomSettings.cpp")
    if f'L"{key}"' not in save:
        fail(f"{ident}: save key {key} missing in CustomSettings.cpp")

# Offsets/functions used by the new behaviour must be present and sourced from 12.41.
required = {
    "Fov.cpp": ["0x879", "0x468", "0x469", "0xAA3", "0x320",
                "StopAllCameraShakes", "PlayerCameraManager", "bToggleSprint", "bAutoSprint"],
    "Crosshair.cpp": ["GetLocalMagazineAmmoCount", "GetLocalRemainingAmmo", "GetResourceCount",
                      "FortInventoryContext", "FortWeaponRanged", "0xC3C", "0x220", "0x784",
                      "TotalPlayerDamageDealt", "K2_DrawText", "IsShatterTabShown",
                      "SnowFlakeCount", "DrawSnow", "K2_DrawLine"],
    "SettingsTab.cpp": ["r.Color.Mid", "r.ShadowQuality 0", "r.AmbientOcclusionLevels 0",
                        "r.BloomQuality 0", "r.MotionBlurQuality 0", "r.DepthOfFieldQuality 0",
                        "r.LensFlareQuality 0", "r.SSR.Quality 0", "Percent = 65"],
}
for name, needles in required.items():
    body = {"Fov.cpp": fov, "Crosshair.cpp": cross, "SettingsTab.cpp": tab}[name]
    for needle in needles:
        if needle not in body:
            fail(f"{name}: expected {needle!r}")

# The old pink background swap must stay gone, so the tab keeps the game's brush.
for needle in ("SettingsPanelBG", "PinkWidget", "SafeTickPink", "PinkR"):
    if needle in tab:
        fail(f"SettingsTab.cpp: old pink background code still present: {needle!r}")

# Forbidden leftovers from the old list must not be mentioned anywhere in src/docs.
for path in list(SRC.glob("*")) + [ROOT / "README.md", ROOT / "GUIDE.md"]:
    if path.suffix not in (".cpp", ".h", ".md"):
        continue
    low = path.read_text(encoding="utf-8", errors="ignore").lower()
    for word in ("mouse wheel", "mausrad", "wheel switch", "build keys", "bautasten"):
        if word in low:
            fail(f"{path.name}: forbidden mention {word!r}")

# Simple delimiter balance for all source files.
for path in SRC.glob("*"):
    if path.suffix not in (".cpp", ".h"):
        continue
    body = path.read_text(encoding="utf-8", errors="ignore")
    # ignore text in strings/chars and comments roughly
    body = re.sub(r"//.*", "", body)
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    body = re.sub(r'"(?:\\.|[^"\\])*"', '""', body)
    body = re.sub(r"'(?:\\.|[^'\\])*'", "''", body)
    if body.count("{") != body.count("}") or body.count("(") != body.count(")"):
        fail(f"{path.name}: unbalanced braces or parentheses")

print(f"CHECK OK: {len(ids)} settings, {len(new_rows)} new rows, no duplicate case labels")
