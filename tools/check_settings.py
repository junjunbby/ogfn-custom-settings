#!/usr/bin/env python3
"""Static checks for the Shatter settings rows (12.41)."""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / "src"

errors = []


def fail(message):
    errors.append(message)


tab = (SRC / "SettingsTab.cpp").read_text(encoding="utf-8")
header = (SRC / "CustomSettings.h").read_text(encoding="utf-8")
settings_cpp = (SRC / "CustomSettings.cpp").read_text(encoding="utf-8")

# 1. ESetting enum: unique names.
match = re.search(r"enum ESetting\s*\{(.*?)\}", tab, re.S)
if not match:
    fail("ESetting enum not found")
    enum_ids = []
else:
    body = re.sub(r"//.*", "", match.group(1))
    enum_ids = [item.strip() for item in body.split(",") if item.strip()]
    seen = set()
    for name in enum_ids:
        if name in seen:
            fail(f"duplicate ESetting entry: {name}")
        seen.add(name)
    if "SettingCount" in enum_ids:
        enum_ids.remove("SettingCount")
    else:
        fail("SettingCount missing in ESetting")

# 2. Duplicate case labels in every switch block of SettingsTab.cpp.
for switch in re.finditer(r"switch\s*\([^)]*\)\s*\{", tab):
    start = switch.end()
    depth = 1
    pos = start
    while pos < len(tab) and depth:
        if tab[pos] == "{":
            depth += 1
        elif tab[pos] == "}":
            depth -= 1
        pos += 1
    block = tab[start:pos - 1]
    labels = re.findall(r"\bcase\s+([A-Za-z_][A-Za-z0-9_]*)\s*:", block)
    seen = set()
    for label in labels:
        if label in seen:
            fail(f"duplicate case label in switch at offset {switch.start()}: {label}")
        seen.add(label)

# 3. Getter/setter, vtable and tab row coverage for every ESetting id.
def section(text, start_marker, end_marker):
    start = text.find(start_marker)
    if start < 0:
        return ""
    end = text.find(end_marker, start)
    return text[start:end if end >= 0 else len(text)]

boolfor = section(tab, "bool* BoolFor(int Id)", "bool IsBool(int Id)")
value_get = section(tab, "void ValueString(int Id, wchar_t (&Out)[32])", "volatile ULONGLONG SaveAfter")
value_set = section(tab, "void SetValueFromString(int Id, const wchar_t* Text)", "void* DataSourceVTables")
fill_vtables = section(tab, "void FillVTables()", "FSharedRef MakeDataSource(int Id)")
build_collection = section(tab, "void BuildCollection(UObj* Registry, UObj* LocalPlayer)", "UObj* FrameRateSetting")

for name in enum_ids:
    token = re.compile(r"\b" + re.escape(name) + r"\b")
    if not token.search(boolfor):
        if not (token.search(value_get) and token.search(value_set)):
            fail(f"{name}: missing getter/setter case (BoolFor or ValueString + SetValueFromString)")
    if not re.search(r"FillVTable\s*<\s*" + re.escape(name) + r"\s*>\s*\(\s*\)", fill_vtables):
        fail(f"{name}: missing FillVTable<{name}>() call")

# 4. New settings: fields, header, ini load/save, getter/setter coverage.
new_settings = [
    # (enum id, field, ini key, is_bool)
    ("NoScreenShake", "bNoScreenShake", "NoScreenShake", True),
    ("NoAdsBlur", "bNoAdsBlur", "NoAdsBlur", True),
    ("NoMuzzleFlash", "bNoMuzzleFlash", "NoMuzzleFlash", True),
    ("Saturation", "Saturation", "Saturation", False),
    ("Contrast", "Contrast", "Contrast", False),
    ("DynamicSpread", "bCrosshairDynamicSpread", "CrosshairDynamicSpread", True),
    ("CrosshairInfo", "bCrosshairInfo", "CrosshairInfo", True),
    ("BuildKeyWall", "BuildKey", "BuildKeyWall", False),
    ("BuildKeyFloor", "BuildKey", "BuildKeyFloor", False),
    ("BuildKeyRoof", "BuildKey", "BuildKeyRoof", False),
    ("BuildKeyStairs", "BuildKey", "BuildKeyStairs", False),
    ("BuildKeyTrap", "BuildKey", "BuildKeyTrap", False),
    ("MouseWheelSwitch", "bMouseWheelSwitch", "MouseWheelSwitch", True),
    ("DamageLog", "bDamageLog", "DamageLog", True),
    ("SessionStats", "bSessionStats", "SessionStats", True),
]

load_body = section(settings_cpp, "void Load()", "void Save()")
save_body = section(settings_cpp, "void Save()", "}\n    }\n}")

for enum_id, field, key, is_bool in new_settings:
    if enum_id not in enum_ids:
        fail(f"new setting {enum_id} missing from ESetting")
    if not re.search(r"\b" + re.escape(field) + r"\b", header):
        fail(f"{enum_id}: field {field} missing in CustomSettings.h")
    if f'L"{key}"' not in load_body:
        fail(f"{enum_id}: key {key} missing in CustomSettings::Load")
    if f'L"{key}"' not in save_body:
        fail(f"{enum_id}: key {key} missing in CustomSettings::Save")
    if is_bool:
        if not re.search(r"\bcase\s+" + re.escape(enum_id) + r"\s*:", boolfor):
            fail(f"{enum_id}: missing BoolFor case")
    else:
        if not re.search(r"\bcase\s+" + re.escape(enum_id) + r"\s*:", value_get):
            fail(f"{enum_id}: missing ValueString case")
        if not re.search(r"\bcase\s+" + re.escape(enum_id) + r"\s*:", value_set):
            fail(f"{enum_id}: missing SetValueFromString case")

# 5. New rows must actually be added in BuildCollection.
row_checks = [
    ("NoScreenShake", r"AddBool\(Visibility,\s*NoScreenShake"),
    ("NoAdsBlur", r"AddBool\(Visibility,\s*NoAdsBlur"),
    ("NoMuzzleFlash", r"AddBool\(Visibility,\s*NoMuzzleFlash"),
    ("Saturation", r"AddScalar\(Visibility,\s*Saturation"),
    ("Contrast", r"AddScalar\(Visibility,\s*Contrast"),
    ("DynamicSpread", r"AddBool\(Cross,\s*DynamicSpread"),
    ("CrosshairInfo", r"AddBool\(Cross,\s*CrosshairInfo"),
    ("BuildKeyWall", r"BuildKeyWall"),
    ("BuildKeyFloor", r"BuildKeyFloor"),
    ("BuildKeyRoof", r"BuildKeyRoof"),
    ("BuildKeyStairs", r"BuildKeyStairs"),
    ("BuildKeyTrap", r"BuildKeyTrap"),
    ("MouseWheelSwitch", r"AddBool\(Controls,\s*MouseWheelSwitch"),
    ("DamageLog", r"AddBool\(StatsGroup,\s*DamageLog"),
    ("SessionStats", r"AddBool\(StatsGroup,\s*SessionStats"),
]
for name, pattern in row_checks:
    if not re.search(pattern, build_collection):
        fail(f"{name}: missing BuildCollection row ({pattern})")

if errors:
    print("CHECK FAILED")
    for error in errors:
        print(" - " + error)
    sys.exit(1)

print(f"CHECK OK: {len(enum_ids)} settings, {len(new_settings)} new rows, no duplicate case labels")
