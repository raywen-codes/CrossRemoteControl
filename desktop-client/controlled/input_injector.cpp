#include "input_injector.h"
#include <windows.h>

InputInjector::InputInjector() {}

void InputInjector::injectMouseMove(int x, int y) {
    // Calculate absolute coordinates (0-65535 range)
    int screen_w = GetSystemMetrics(SM_CXSCREEN);
    int screen_h = GetSystemMetrics(SM_CYSCREEN);
    int abs_x = static_cast<int>((static_cast<double>(x) / screen_w) * 65535);
    int abs_y = static_cast<int>((static_cast<double>(y) / screen_h) * 65535);

    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dx = abs_x;
    input.mi.dy = abs_y;
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;
    input.mi.time = 0;
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::injectMouseButton(int button, bool down) {
    INPUT input = {};
    input.type = INPUT_MOUSE;

    DWORD flags = 0;
    switch (button) {
        case 0: flags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; break;
        case 1: flags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; break;
        case 2: flags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; break;
    }
    input.mi.dwFlags = flags;
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::injectMouseWheel(int delta) {
    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_WHEEL;
    input.mi.mouseData = static_cast<DWORD>(delta * WHEEL_DELTA);
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::injectKeyDown(int key_code) {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(key_code);
    input.ki.dwFlags = 0;
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::injectKeyUp(int key_code) {
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(key_code);
    input.ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(INPUT));
}

void InputInjector::injectCtrlAltDel() {
    INPUT inputs[3] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = VK_CONTROL;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = VK_MENU;
    inputs[2].type = INPUT_KEYBOARD;
    inputs[2].ki.wVk = VK_DELETE;
    SendInput(3, inputs, sizeof(INPUT));

    // Release keys
    inputs[0].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    inputs[2].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(3, inputs, sizeof(INPUT));
}
