#pragma once
#include <cstdint>

class InputInjector {
public:
    InputInjector();

    void injectMouseMove(int x, int y);
    void injectMouseButton(int button, bool down);
    void injectMouseWheel(int delta);
    void injectKeyDown(int key_code);
    void injectKeyUp(int key_code);
    void injectCtrlAltDel();
};
