//  SPDX-License-Identifier: MIT
//
//  ES-DE Frontend
//  LinuxInputMonitor.cpp
//
//  Linux-specific direct input device monitoring for controller hotkeys.
//  Reads from /dev/input/ to bypass SDL when games grab exclusive access.
//

#if defined(__linux__)

#include "LinuxInputMonitor.h"

#include "Log.h"
#include "Settings.h"

#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <unistd.h>

LinuxInputMonitor& LinuxInputMonitor::getInstance()
{
    static LinuxInputMonitor instance;
    return instance;
}

LinuxInputMonitor::~LinuxInputMonitor()
{
    stop();
}

void LinuxInputMonitor::start(const std::function<void()>& hotkeyCallback)
{
    if (mRunning.load()) {
        LOG(LogWarning) << "LinuxInputMonitor: Already running";
        return;
    }
    
    mHotkeyCallback = hotkeyCallback;
    mRunning.store(true);
    mComboTriggered = false;
    mButtonStates.clear();

    // Read combo from settings (button combinations only)
    std::string comboSetting = Settings::getInstance()->getString("GameExitHotkeyCombo");
    if (comboSetting == "L1+R1+Start") {
        mCurrentCombo = {BTN_TL, BTN_TR, BTN_START, "L1+R1+Start"};
    } else if (comboSetting == "L1+R1+Guide") {
        mCurrentCombo = {BTN_TL, BTN_TR, BTN_MODE, "L1+R1+Guide"};
    } else if (comboSetting == "L1+Start+Select") {
        mCurrentCombo = {BTN_TL, BTN_START, BTN_SELECT, "L1+Start+Select"};
    } else if (comboSetting == "L1+Start+Guide") {
        mCurrentCombo = {BTN_TL, BTN_START, BTN_MODE, "L1+Start+Guide"};
    } else if (comboSetting == "L1+Select+Guide") {
        mCurrentCombo = {BTN_TL, BTN_SELECT, BTN_MODE, "L1+Select+Guide"};
    } else if (comboSetting == "R1+Start+Select") {
        mCurrentCombo = {BTN_TR, BTN_START, BTN_SELECT, "R1+Start+Select"};
    } else if (comboSetting == "R1+Start+Guide") {
        mCurrentCombo = {BTN_TR, BTN_START, BTN_MODE, "R1+Start+Guide"};
    } else if (comboSetting == "R1+Select+Guide") {
        mCurrentCombo = {BTN_TR, BTN_SELECT, BTN_MODE, "R1+Select+Guide"};
    } else if (comboSetting == "Start+Select+Guide") {
        mCurrentCombo = {BTN_START, BTN_SELECT, BTN_MODE, "Start+Select+Guide"};
    } else {
        // Default: L1+R1+Select
        mCurrentCombo = {BTN_TL, BTN_TR, BTN_SELECT, "L1+R1+Select"};
    }

    LOG(LogInfo) << "LinuxInputMonitor: Using combo: " << mCurrentCombo.name;
    LOG(LogInfo) << "LinuxInputMonitor: Starting input monitoring thread";
    mMonitorThread = std::thread(&LinuxInputMonitor::monitorThread, this);
}

void LinuxInputMonitor::stop()
{
    if (!mRunning.load())
        return;
        
    LOG(LogInfo) << "LinuxInputMonitor: Stopping input monitoring";
    mRunning.store(false);
    
    if (mMonitorThread.joinable()) {
        mMonitorThread.join();
    }
    
    mButtonStates.clear();
    mComboTriggered = false;
}

void LinuxInputMonitor::setHotkeyCombo(const ButtonCombo& combo)
{
    mCurrentCombo = combo;
    mButtonStates.clear();
    mComboTriggered = false;
    LOG(LogInfo) << "LinuxInputMonitor: Set hotkey combo to " << combo.name;
}

void LinuxInputMonitor::monitorThread()
{
    std::vector<std::string> devices = findControllerDevices();
    std::vector<int> deviceFds;
    
    if (devices.empty()) {
        LOG(LogError) << "LinuxInputMonitor: No controller devices found";
        mRunning.store(false);
        return;
    }
    
    LOG(LogInfo) << "LinuxInputMonitor: Found " << devices.size() << " controller device(s)";
    
    // Open all controller devices
    for (const std::string& device : devices) {
        int fd = open(device.c_str(), O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            deviceFds.push_back(fd);
            LOG(LogInfo) << "LinuxInputMonitor: Monitoring " << device;
        } else {
            LOG(LogWarning) << "LinuxInputMonitor: Failed to open " << device;
        }
    }
    
    if (deviceFds.empty()) {
        LOG(LogError) << "LinuxInputMonitor: Failed to open any controller devices";
        mRunning.store(false);
        return;
    }
    
    struct input_event event;
    fd_set readfds;
    struct timeval timeout;
    
    while (mRunning.load()) {
        FD_ZERO(&readfds);
        int maxfd = 0;
        
        for (int fd : deviceFds) {
            FD_SET(fd, &readfds);
            if (fd > maxfd) maxfd = fd;
        }
        
        timeout.tv_sec = 0;
        timeout.tv_usec = 50000; // 50ms timeout for more responsive timing checks
        
        int ready = select(maxfd + 1, &readfds, nullptr, nullptr, &timeout);
        
        if (ready > 0) {
            for (size_t i = 0; i < deviceFds.size(); ++i) {
                int fd = deviceFds[i];
                if (FD_ISSET(fd, &readfds)) {
                    while (read(fd, &event, sizeof(event)) == sizeof(event)) {
                        processInputEvent(devices[i], event);
                    }
                }
            }
        }
        
        // Check for hotkey combination timing even when no new input events
        // This ensures we trigger the combo after the hold time even without new button presses
        checkHotkeyCombination();
    }
    
    // Close all device file descriptors
    for (int fd : deviceFds) {
        close(fd);
    }
    
    LOG(LogInfo) << "LinuxInputMonitor: Monitor thread exiting";
}

void LinuxInputMonitor::processInputEvent(const std::string& devicePath, const struct input_event& event)
{
    // Only process button events
    if (event.type != EV_KEY)
        return;
    
    int button = event.code;
    bool pressed = (event.value == 1);
    
    LOG(LogInfo) << "LinuxInputMonitor: Button " << button << " " << (pressed ? "pressed" : "released") 
                 << " on " << devicePath;
    
    auto now = std::chrono::steady_clock::now();
    
    if (pressed) {
        mButtonStates[button].pressed = true;
        mButtonStates[button].pressTime = now;
        checkHotkeyCombination();
    } else {
        mButtonStates[button].pressed = false;
        mComboTriggered = false;
    }
}

void LinuxInputMonitor::checkHotkeyCombination()
{
    if (mComboTriggered)
        return;
    
    // Check if all three hotkey buttons are currently pressed
    bool allPressed = mButtonStates[mCurrentCombo.button1].pressed && 
                      mButtonStates[mCurrentCombo.button2].pressed && 
                      mButtonStates[mCurrentCombo.button3].pressed;
    
    if (!allPressed)
        return;
    
    auto now = std::chrono::steady_clock::now();
    
    // Find the latest press time among the three buttons
    auto latestPressTime = std::max({mButtonStates[mCurrentCombo.button1].pressTime,
                                     mButtonStates[mCurrentCombo.button2].pressTime,
                                     mButtonStates[mCurrentCombo.button3].pressTime});
    
    // Check if all buttons have been held for the required duration
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - latestPressTime);
    LOG(LogInfo) << "LinuxInputMonitor: All buttons held for " << elapsed.count() << "ms (need " << COMBO_HOLD_TIME.count() << "ms)";
    
    if (elapsed >= COMBO_HOLD_TIME) {
        LOG(LogInfo) << "LinuxInputMonitor: Hotkey combination " << mCurrentCombo.name << " triggered!";
        mComboTriggered = true;
        
        if (mHotkeyCallback) {
            mHotkeyCallback();
        }
    }
}

std::vector<std::string> LinuxInputMonitor::findControllerDevices()
{
    std::vector<std::string> devices;
    
    DIR* dir = opendir("/dev/input");
    if (!dir) {
        LOG(LogError) << "LinuxInputMonitor: Cannot open /dev/input";
        return devices;
    }
    
    struct dirent* entry;
    while ((entry = readdir(dir)) != nullptr) {
        if (strncmp(entry->d_name, "event", 5) == 0) {
            std::string devicePath = "/dev/input/" + std::string(entry->d_name);
            if (isControllerDevice(devicePath)) {
                devices.push_back(devicePath);
            }
        }
    }
    
    closedir(dir);
    return devices;
}

bool LinuxInputMonitor::isControllerDevice(const std::string& devicePath)
{
    int fd = open(devicePath.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    
    // Check if device supports the buttons we need
    unsigned char keyBits[KEY_MAX/8 + 1];
    memset(keyBits, 0, sizeof(keyBits));
    
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0) {
        close(fd);
        return false;
    }
    
    auto testBit = [&keyBits](int bit) {
        return keyBits[bit/8] & (1 << (bit % 8));
    };
    
    // Check if it has gamepad buttons (at least shoulder buttons and select)
    bool hasGamepadButtons = testBit(BTN_TL) && testBit(BTN_TR) && testBit(BTN_SELECT);
    
    close(fd);
    
    if (hasGamepadButtons) {
        LOG(LogInfo) << "LinuxInputMonitor: Found controller device: " << devicePath;
    }
    
    return hasGamepadButtons;
}

#endif // __linux__