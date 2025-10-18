//  SPDX-License-Identifier: MIT
//
//  ES-DE Frontend
//  LinuxInputMonitor.h
//
//  Linux-specific direct input device monitoring for controller hotkeys.
//  Reads from /dev/input/ to bypass SDL when games grab exclusive access.
//

#ifndef ES_CORE_LINUX_INPUT_MONITOR_H
#define ES_CORE_LINUX_INPUT_MONITOR_H

#if defined(__linux__)

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

struct input_event;

class LinuxInputMonitor
{
public:
    static LinuxInputMonitor& getInstance();
    
    void start(const std::function<void()>& hotkeyCallback);
    void stop();
    
    bool isRunning() const { return mRunning.load(); }
    
    struct ButtonCombo {
        int button1, button2, button3;
        std::string name;
    };
    
    void setHotkeyCombo(const ButtonCombo& combo);

private:
    LinuxInputMonitor() = default;
    ~LinuxInputMonitor();
    
    void monitorThread();
    void processInputEvent(const std::string& devicePath, const struct input_event& event);
    void checkHotkeyCombination();
    
    std::vector<std::string> findControllerDevices();
    bool isControllerDevice(const std::string& devicePath);
    
    std::atomic<bool> mRunning{false};
    std::thread mMonitorThread;
    std::function<void()> mHotkeyCallback;
    
    struct ButtonState {
        bool pressed = false;
        std::chrono::steady_clock::time_point pressTime;
    };
    
    std::map<int, ButtonState> mButtonStates;
    ButtonCombo mCurrentCombo;
    bool mComboTriggered = false;
    
    static constexpr std::chrono::milliseconds COMBO_HOLD_TIME{1500};
    
    // Linux input event codes for common gamepad buttons
    static constexpr int BTN_TL = 0x136;       // L1/LB (Left Shoulder)
    static constexpr int BTN_TR = 0x137;       // R1/RB (Right Shoulder) 
    static constexpr int BTN_SELECT = 0x13a;   // Select/Back button
    static constexpr int BTN_TL2 = 0x138;      // L2/LT (Left Trigger)
    static constexpr int BTN_TR2 = 0x139;      // R2/RT (Right Trigger)
    static constexpr int BTN_START = 0x13b;    // Start button
    static constexpr int BTN_MODE = 0x13c;     // Guide/Home button
};

#endif // __linux__

#endif // ES_CORE_LINUX_INPUT_MONITOR_H