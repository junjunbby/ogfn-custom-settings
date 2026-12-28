#include "pch.h"
#include "CustomKeys.h"
#include "Engine1241.h"
#include "CustomSettings.h"
#include <windows.h>

namespace
{
    constexpr int BuildKeyCount = 5;
    const int BuildDefaultVk[BuildKeyCount] = { VK_F1, VK_F2, VK_F4, VK_F3, VK_F5 };
    const wchar_t* const BuildDefaultName[BuildKeyCount] = { L"F1", L"F2", L"F4", L"F3", L"F5" };

    int KeyIndexToVk(int Index)
    {
        if (Index <= 0)
            return 0;
        if (Index <= 12)
            return VK_F1 + (Index - 1);
        if (Index <= 38)
            return 'A' + (Index - 13);
        if (Index <= 48)
            return '0' + (Index - 39);
        return 0;
    }

    bool GameWindowFocused()
    {
        HWND Window = GetForegroundWindow();
        if (!Window)
            return false;
        DWORD Pid = 0;
        GetWindowThreadProcessId(Window, &Pid);
        return Pid == GetCurrentProcessId();
    }

    DWORD WINAPI KeysThread(LPVOID)
    {
        bool Previous[BuildKeyCount]{};
        int Logged = 0;
        while (true)
        {
            Sleep(15);
            auto& S = Tellurium::CustomSettings::Settings;
            bool bFocused = GameWindowFocused();
            if (!bFocused)
            {
                for (bool& Down : Previous)
                    Down = false;
                continue;
            }
            for (int i = 0; i < BuildKeyCount; i++)
            {
                int Vk = KeyIndexToVk(S.BuildKey[i]);
                bool bDown = Vk && (GetAsyncKeyState(Vk) & 0x8000) != 0;
                bool bEdge = bDown && !Previous[i];
                Previous[i] = bDown;
                if (!bEdge || Vk == BuildDefaultVk[i])
                    continue;
                INPUT Inputs[2]{};
                Inputs[0].type = INPUT_KEYBOARD;
                Inputs[0].ki.wVk = (WORD)BuildDefaultVk[i];
                Inputs[1] = Inputs[0];
                Inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
                SendInput(2, Inputs, sizeof(INPUT));
                if (Logged < 5)
                {
                    Logged++;
                    Engine1241::Log("[Keys] custom build key for piece %d (vk 0x%X) sent the default %ls", i, Vk, BuildDefaultName[i]);
                }
            }
        }
        return 0;
    }
}

void Tellurium::CustomKeys::Start()
{
    if (!Engine1241::IsSupported())
        return;
    Engine1241::Log("[Keys] custom build keys active (game Defaults: wall F1, floor F2, roof F4, stairs F3, trap F5)");
    CreateThread(0, 0, KeysThread, 0, 0, 0);
}
