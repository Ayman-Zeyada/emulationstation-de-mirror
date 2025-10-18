//  SPDX-License-Identifier: MIT
//
//  ES-DE Frontend
//  GameHotkeyManager.h
//
//  Handles controller hotkey combinations for exiting games while they are running.
//  Detects 3-button combinations and manages confirmation dialog.
//

#ifndef ES_CORE_GAME_HOTKEY_MANAGER_H
#define ES_CORE_GAME_HOTKEY_MANAGER_H

#include <SDL2/SDL.h>
#include <chrono>
#include <functional>
#include <map>
#include <set>

class GuiMsgBox;

class GameHotkeyManager
{
public:
    static GameHotkeyManager& getInstance();
    
    void processControllerEvent(const SDL_Event& event);
    void reset();
    void setGameExitCallback(const std::function<void()>& callback);
    
    bool isHotkeyEnabled() const;
    void getHotkeyButtons(int& button1, int& button2, int& button3) const;

private:
    GameHotkeyManager();
    ~GameHotkeyManager() = default;
    
    void checkHotkeyCombo();
    void showExitConfirmation();
    void executeGameExit();
    
    struct ButtonState {
        bool pressed = false;
        std::chrono::steady_clock::time_point pressTime;
    };
    
    std::map<int, ButtonState> mButtonStates; // button -> state
    std::chrono::steady_clock::time_point mComboStartTime;
    bool mComboTriggered = false;
    bool mDialogShown = false;
    
    std::function<void()> mGameExitCallback;
    GuiMsgBox* mConfirmationDialog = nullptr;
    
    static constexpr std::chrono::milliseconds COMBO_HOLD_TIME{1500}; // 1.5 seconds
};

#endif // ES_CORE_GAME_HOTKEY_MANAGER_H