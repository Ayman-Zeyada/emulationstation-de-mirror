//  SPDX-License-Identifier: MIT
//
//  ES-DE Frontend
//  GameHotkeyManager.cpp
//
//  Handles controller hotkey combinations for exiting games while they are running.
//  Detects 3-button combinations and manages confirmation dialog.
//

#include "GameHotkeyManager.h"

#include "Log.h"
#include "Settings.h"
#include "Window.h"
#include "guis/GuiMsgBox.h"
#include "utils/LocalizationUtil.h"

GameHotkeyManager& GameHotkeyManager::getInstance()
{
    static GameHotkeyManager instance;
    return instance;
}

GameHotkeyManager::GameHotkeyManager()
{
}

void GameHotkeyManager::processControllerEvent(const SDL_Event& event)
{
    if (!isHotkeyEnabled()) {
        LOG(LogInfo) << "GameHotkeyManager: Hotkey disabled in settings";
        return;
    }
    
    if (mDialogShown) {
        LOG(LogInfo) << "GameHotkeyManager: Dialog already shown";
        return;
    }
    
    LOG(LogInfo) << "GameHotkeyManager: Processing event type " << event.type;

    auto now = std::chrono::steady_clock::now();

    if (event.type == SDL_CONTROLLERBUTTONDOWN || event.type == SDL_CONTROLLERBUTTONUP) {
        const int button = event.cbutton.button;
        const bool pressed = (event.type == SDL_CONTROLLERBUTTONDOWN);
        
        LOG(LogInfo) << "GameHotkeyManager: Button " << button << " " << (pressed ? "pressed" : "released");
        
        if (pressed) {
            mButtonStates[button].pressed = true;
            mButtonStates[button].pressTime = now;
            
            // Check if this completes the hotkey combination
            checkHotkeyCombo();
        } else {
            mButtonStates[button].pressed = false;
            mComboTriggered = false;
        }
    }
    else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
        // Handle keyboard fallback hotkey (Ctrl+Alt+Q)
        const bool pressed = (event.type == SDL_KEYDOWN);
        const int key = event.key.keysym.sym;
        
        LOG(LogInfo) << "GameHotkeyManager: Key " << key << " " << (pressed ? "pressed" : "released");
        
        // Check for Ctrl+Alt+Q combination
        if (key == SDLK_q && pressed) {
            SDL_Keymod mods = SDL_GetModState();
            if ((mods & KMOD_CTRL) && (mods & KMOD_ALT)) {
                LOG(LogInfo) << "GameHotkeyManager: Keyboard hotkey Ctrl+Alt+Q detected";
                showExitConfirmation();
            }
        }
    }
}

void GameHotkeyManager::checkHotkeyCombo()
{
    if (mComboTriggered)
        return;

    int button1, button2, button3;
    getHotkeyButtons(button1, button2, button3);
    
    LOG(LogInfo) << "GameHotkeyManager: Checking combo - buttons " << button1 << ", " << button2 << ", " << button3;
    LOG(LogInfo) << "GameHotkeyManager: Button states - " << button1 << ":" << mButtonStates[button1].pressed 
                  << " " << button2 << ":" << mButtonStates[button2].pressed 
                  << " " << button3 << ":" << mButtonStates[button3].pressed;
    
    // Check if all three hotkey buttons are currently pressed
    bool allPressed = mButtonStates[button1].pressed && 
                      mButtonStates[button2].pressed && 
                      mButtonStates[button3].pressed;
    
    if (!allPressed)
        return;
    
    auto now = std::chrono::steady_clock::now();
    
    // Find the latest press time among the three buttons
    auto latestPressTime = std::max({mButtonStates[button1].pressTime,
                                     mButtonStates[button2].pressTime,
                                     mButtonStates[button3].pressTime});
    
    // Check if all buttons have been held for the required duration
    if (now - latestPressTime >= COMBO_HOLD_TIME) {
        LOG(LogInfo) << "GameHotkeyManager: Exit hotkey combination detected";
        mComboTriggered = true;
        showExitConfirmation();
    }
}

void GameHotkeyManager::showExitConfirmation()
{
    if (mDialogShown || !Window::getInstance()->peekGui())
        return;
    
    mDialogShown = true;
    
    auto confirmCallback = [this]() {
        mDialogShown = false;
        executeGameExit();
    };
    
    auto cancelCallback = [this]() {
        mDialogShown = false;
        reset();
    };
    
    mConfirmationDialog = new GuiMsgBox(
        _("EXIT GAME") + "\n" + _("Are you sure you want to exit the current game?"),
        _("YES"), confirmCallback,
        _("NO"), cancelCallback
    );
    
    Window::getInstance()->pushGui(mConfirmationDialog);
}

void GameHotkeyManager::executeGameExit()
{
    LOG(LogInfo) << "GameHotkeyManager: Executing game exit";
    if (mGameExitCallback) {
        mGameExitCallback();
    }
    reset();
}

void GameHotkeyManager::reset()
{
    mButtonStates.clear();
    mComboTriggered = false;
    mDialogShown = false;
    mConfirmationDialog = nullptr;
}

void GameHotkeyManager::setGameExitCallback(const std::function<void()>& callback)
{
    mGameExitCallback = callback;
}

bool GameHotkeyManager::isHotkeyEnabled() const
{
    bool enabled = Settings::getInstance()->getBool("GameExitHotkey");
    LOG(LogInfo) << "GameHotkeyManager: Hotkey enabled = " << (enabled ? "true" : "false");
    return enabled;
}

void GameHotkeyManager::getHotkeyButtons(int& button1, int& button2, int& button3) const
{
    // Get combination from settings (button combinations only)
    std::string combo = Settings::getInstance()->getString("GameExitHotkeyCombo");
    LOG(LogInfo) << "GameHotkeyManager: Using combo setting: '" << combo << "'";

    if (combo == "L1+R1+Select" || combo.empty()) {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button3 = SDL_CONTROLLER_BUTTON_BACK;
    }
    else if (combo == "L1+R1+Start") {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button3 = SDL_CONTROLLER_BUTTON_START;
    }
    else if (combo == "L1+R1+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else if (combo == "L1+Start+Select") {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_START;
        button3 = SDL_CONTROLLER_BUTTON_BACK;
    }
    else if (combo == "L1+Start+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_START;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else if (combo == "L1+Select+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_BACK;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else if (combo == "R1+Start+Select") {
        button1 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_START;
        button3 = SDL_CONTROLLER_BUTTON_BACK;
    }
    else if (combo == "R1+Start+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_START;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else if (combo == "R1+Select+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_BACK;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else if (combo == "Start+Select+Guide") {
        button1 = SDL_CONTROLLER_BUTTON_START;
        button2 = SDL_CONTROLLER_BUTTON_BACK;
        button3 = SDL_CONTROLLER_BUTTON_GUIDE;
    }
    else {
        // Fallback to default
        button1 = SDL_CONTROLLER_BUTTON_LEFTSHOULDER;
        button2 = SDL_CONTROLLER_BUTTON_RIGHTSHOULDER;
        button3 = SDL_CONTROLLER_BUTTON_BACK;
    }
}