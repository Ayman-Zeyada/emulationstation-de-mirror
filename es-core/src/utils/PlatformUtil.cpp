//  SPDX-License-Identifier: MIT
//
//  ES-DE Frontend
//  PlatformUtil.cpp
//
//  Platform utility functions.
//

#if !defined(_WIN64)
#define MAX_GAME_LOG_OUTPUT 5242880
#endif

#include "utils/PlatformUtil.h"
#include "../GameHotkeyManager.h"
#if defined(__linux__)
#include "../LinuxInputMonitor.h"
#endif

#include "InputManager.h"
#include "Log.h"
#include "Scripting.h"
#include "Window.h"
#if defined(_WIN64)
#include "utils/StringUtil.h"
#include <SDL2/SDL_opengl.h>
#endif

#include <SDL2/SDL.h>
#include <SDL2/SDL_events.h>

#if !defined(_WIN64)
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#endif

#if defined(__HAIKU__)
#include <sys/time.h>
#endif

#include <algorithm>
#include <array>
#include <fcntl.h>
#include <functional>
#include <vector>

namespace Utils
{
    namespace Platform
    {
        int runRebootCommand()
        {
#if defined(__APPLE__)
            return 0;
#elif defined(_WIN64)
            return system("shutdown -r -t 0");
#elif defined(__FreeBSD__)
            return system("shutdown -r now");
#elif defined(__HAIKU__)
            return system("shutdown -r");
#else
            return system("shutdown --reboot now");
#endif
        }

        int runPoweroffCommand()
        {
#if defined(__APPLE__)
            return 0;
#elif defined(_WIN64)
            return system("shutdown -s -t 0");
#elif defined(__FreeBSD__)
            return system("shutdown -p now");
#elif defined(__HAIKU__)
            return system("shutdown");
#else
            return system("shutdown --poweroff now");
#endif
        }

        int runSuspendCommand()
        {
#if defined(_APPLE__)
            return 0;
#elif defined(_WIN64)
            return system("rundll32.exe powrprof.dll,SetSuspendState 0,1,0");
#elif defined(__FreeBSD__)
            if (Utils::FileSystem::getPathToBinary("zzz") != "")
                return system("zzz");

            return -1;
#else
            // This should work on all Linux distributions that use systemd.
            if (Utils::FileSystem::getPathToBinary("systemctl") != "")
                return system("systemctl suspend");

            // Fallback to the zzz command on some distributions.
            if (Utils::FileSystem::getPathToBinary("zzz") != "")
                return system("zzz");

            return -1;
#endif
        }

        int runSystemCommand(const std::string& cmd_utf8)
        {
#if defined(_WIN64) || defined(__IOS__)
            return 0;
#else
            return system(cmd_utf8.c_str());
#endif
        }

        int runSystemCommand(const std::wstring& cmd_utf16)
        {
#if defined(_WIN64)
            STARTUPINFOW si {};
            PROCESS_INFORMATION pi;

            si.cb = sizeof(si);

            // Always hide the console window.
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;

            bool processReturnValue {true};
            DWORD errorCode {0};

            std::wstring startDirectoryTemp {Utils::String::stringToWideString(
                Utils::FileSystem::getAppDataDirectory() + "/scripts/")};
            wchar_t* startDirectory {&startDirectoryTemp[0]};

            // clang-format off
            processReturnValue = CreateProcessW(
                nullptr,                         // No application name (use command line).
                const_cast<wchar_t*>(cmd_utf16.c_str()), // Command line.
                nullptr,                         // Process attributes.
                nullptr,                         // Thread attributes.
                FALSE,                           // Handles inheritance.
                0,                               // Creation flags.
                nullptr,                         // Use parent's environment block.
                startDirectory,                  // Starting directory.
                &si,                             // Pointer to the STARTUPINFOW structure.
                &pi);                            // Pointer to the PROCESS_INFORMATION structure.
            // clang-format on

            // We always wait forever for the script to finish its execution.
            WaitForSingleObject(pi.hProcess, INFINITE);

            // If the return value is false, then something failed.
            if (!processReturnValue) {
                LPWSTR pBuffer {nullptr};

                FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER, nullptr,
                               GetLastError(), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                               reinterpret_cast<LPWSTR>(&pBuffer), 0, nullptr);

                errorCode = GetLastError();
            }

            // Close process and thread handles.
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);

            return errorCode;
#else
            return 0;
#endif
        }

#if !defined(_WIN64)
        // Helper function to escape regex special characters for pgrep
        std::string escapeRegex(const std::string& str)
        {
            std::string escaped;
            for (char c : str) {
                // Escape regex special characters
                if (c == '\\' || c == '.' || c == '*' || c == '[' || c == ']' ||
                    c == '^' || c == '$' || c == '+' || c == '?' || c == '(' ||
                    c == ')' || c == '{' || c == '}' || c == '|') {
                    escaped += '\\';
                }
                escaped += c;
            }
            return escaped;
        }

        // Helper function to get all child PIDs of a parent process
        std::vector<pid_t> getChildProcesses(pid_t parentPid)
        {
            std::vector<pid_t> children;
            std::string command = "pgrep -P " + std::to_string(parentPid);

            FILE* pipe = popen(command.c_str(), "r");
            if (pipe) {
                char buffer[128];
                while (fgets(buffer, sizeof(buffer), pipe)) {
                    pid_t childPid = std::atoi(buffer);
                    if (childPid > 0) {
                        children.push_back(childPid);
                    }
                }
                pclose(pipe);
            }

            return children;
        }

        // Recursively kill an entire process tree
        void killProcessTree(pid_t pid, bool force)
        {
            // First, recursively kill all children
            std::vector<pid_t> children = getChildProcesses(pid);
            for (pid_t child : children) {
                killProcessTree(child, force);
            }

            // Then kill this process
            int signal = force ? SIGKILL : SIGTERM;
            if (kill(pid, 0) == 0) {  // Check if process exists
                LOG(LogInfo) << "Sending " << (force ? "SIGKILL" : "SIGTERM")
                             << " to PID: " << pid;
                kill(pid, signal);
            }
        }
#endif

        int launchGameUnix(const std::string& cmd_utf8,
                           const std::string& startDirectory,
                           bool runInBackground)
        {
#if defined(__unix__) || defined(__APPLE__) || defined(__HAIKU__)
            std::string command = std::string(cmd_utf8) + " 2>&1 &";

            LOG(LogInfo) << "launchGameUnix: runInBackground = " << (runInBackground ? "true" : "false");

            // Launching games while keeping ES-DE running in the background is very crude as for
            // instance no output from the command is captured and no real error handling is
            // implemented. It should therefore only be used when absolutely necessary.
            if (runInBackground) {
                if (startDirectory != "")
                    command = "cd " + startDirectory + " && " + command;
                LOG(LogDebug)
                    << "Platform::launchGameUnix(): Launching game while keeping ES-DE running "
                       "in the background, no command output will be written to the log file";
#if defined(__IOS__)
                return 0;
#else
                return system(command.c_str());
#endif
            }

            FILE* commandPipe;
            std::array<char, 128> buffer {};
            std::string commandOutput;
            int returnValue;
            bool gameExitRequested = false;

            if (startDirectory != "")
                command = "cd " + startDirectory + " && " + command;

            // Setup game exit callback for hotkey manager
            auto exitCallback = [&gameExitRequested, cmd_utf8]() {
                gameExitRequested = true;
                LOG(LogInfo) << "Game exit requested via hotkey, terminating game";

                // Extract the command/script name from the launch command
                LOG(LogInfo) << "Original command: " << cmd_utf8;

                // First, unescape the entire command (remove shell escape backslashes)
                std::string unescapedCmd;
                for (size_t i = 0; i < cmd_utf8.length(); ++i) {
                    if (cmd_utf8[i] == '\\' && i + 1 < cmd_utf8.length()) {
                        // Skip the backslash, keep the next character
                        ++i;
                        unescapedCmd += cmd_utf8[i];
                    } else {
                        unescapedCmd += cmd_utf8[i];
                    }
                }
                LOG(LogInfo) << "After unescaping: " << unescapedCmd;

                std::string cmdAfterEnvVars = unescapedCmd;
                while (!cmdAfterEnvVars.empty()) {
                    size_t firstSpace = cmdAfterEnvVars.find(' ');
                    if (firstSpace == std::string::npos)
                        break;

                    std::string firstWord = cmdAfterEnvVars.substr(0, firstSpace);
                    if (firstWord.find('=') != std::string::npos && firstWord[0] != '/') {
                        cmdAfterEnvVars = cmdAfterEnvVars.substr(firstSpace + 1);
                        size_t nonSpace = cmdAfterEnvVars.find_first_not_of(" \t");
                        if (nonSpace != std::string::npos) {
                            cmdAfterEnvVars = cmdAfterEnvVars.substr(nonSpace);
                        }
                        LOG(LogInfo) << "Skipped environment variable, remaining: " << cmdAfterEnvVars;
                    } else {
                        break;
                    }
                }
                LOG(LogInfo) << "After skipping env vars: " << cmdAfterEnvVars;

                std::string cmdToKill;
                size_t firstSpace = cmdAfterEnvVars.find(' ');
                if (firstSpace != std::string::npos) {
                    cmdToKill = cmdAfterEnvVars.substr(0, firstSpace);
                } else {
                    cmdToKill = cmdAfterEnvVars;
                }
                LOG(LogInfo) << "After extracting first word: '" << cmdToKill << "'";

                size_t lastSlash = cmdToKill.find_last_of('/');
                if (lastSlash != std::string::npos) {
                    cmdToKill = cmdToKill.substr(lastSlash + 1);
                }
                LOG(LogInfo) << "After extracting basename: '" << cmdToKill << "'";

                if (cmdToKill == "bash" || cmdToKill == "sh" || cmdToKill == "zsh" ||
                    cmdToKill == "fish" || cmdToKill == "dash") {
                    size_t shellEnd = cmdAfterEnvVars.find(' ');
                    if (shellEnd != std::string::npos) {
                        std::string remaining = cmdAfterEnvVars.substr(shellEnd + 1);
                        size_t scriptStart = remaining.find_first_not_of(" \t");
                        if (scriptStart != std::string::npos) {
                            remaining = remaining.substr(scriptStart);
                            size_t scriptEnd = remaining.find(' ');
                            std::string scriptPath = (scriptEnd != std::string::npos) ?
                                                     remaining.substr(0, scriptEnd) : remaining;

                            lastSlash = scriptPath.find_last_of('/');
                            if (lastSlash != std::string::npos) {
                                cmdToKill = scriptPath.substr(lastSlash + 1);
                            } else if (!scriptPath.empty()) {
                                cmdToKill = scriptPath;
                            }
                        }
                    }
                }

                cmdToKill.erase(std::remove(cmdToKill.begin(), cmdToKill.end(), '"'), cmdToKill.end());
                cmdToKill.erase(std::remove(cmdToKill.begin(), cmdToKill.end(), '\''), cmdToKill.end());
                LOG(LogInfo) << "After removing quotes: '" << cmdToKill << "'";

                std::vector<std::string> scriptExtensions = {".sh", ".bash", ".py", ".pl", ".rb"};
                for (const auto& ext : scriptExtensions) {
                    if (cmdToKill.length() > ext.length() &&
                        cmdToKill.substr(cmdToKill.length() - ext.length()) == ext) {
                        cmdToKill = cmdToKill.substr(0, cmdToKill.length() - ext.length());
                        LOG(LogInfo) << "Stripped extension " << ext;
                        break;
                    }
                }
                LOG(LogInfo) << "After stripping extensions: '" << cmdToKill << "'";

                size_t coreNameEnd = cmdToKill.find_first_of(" -(");
                if (coreNameEnd != std::string::npos) {
                    LOG(LogInfo) << "Found core name delimiter at position " << coreNameEnd;
                    cmdToKill = cmdToKill.substr(0, coreNameEnd);
                }
                LOG(LogInfo) << "After extracting core name: '" << cmdToKill << "'";

                std::string cmdToKillBase = cmdToKill;
                size_t appImagePos = cmdToKillBase.find(".AppImage");
                if (appImagePos != std::string::npos) {
                    cmdToKillBase = cmdToKillBase.substr(0, appImagePos);
                }

                LOG(LogInfo) << "Killing processes matching: " << cmdToKill;
                if (cmdToKillBase != cmdToKill) {
                    LOG(LogInfo) << "Also searching for AppImage base name: " << cmdToKillBase;
                }

                std::vector<pid_t> matchingPids;
                pid_t myPid = getpid();

                if (!cmdToKill.empty()) {
                    std::string escapedCmd = escapeRegex(cmdToKill);
                    std::string findCmd = "pgrep -f '" + escapedCmd + "'";
                    LOG(LogInfo) << "Running command: " << findCmd;
                    FILE* pipe = popen(findCmd.c_str(), "r");
                    if (pipe) {
                        char buffer[128];
                        while (fgets(buffer, sizeof(buffer), pipe)) {
                            pid_t pid = std::atoi(buffer);
                            LOG(LogInfo) << "pgrep returned PID: " << pid << " (myPid=" << myPid << ")";
                            if (pid > 0 && pid != myPid) {
                                matchingPids.push_back(pid);
                                LOG(LogInfo) << "Added PID " << pid << " to kill list";
                            } else {
                                LOG(LogInfo) << "Skipped PID " << pid << " (same as ES-DE or invalid)";
                            }
                        }
                        pclose(pipe);
                    } else {
                        LOG(LogWarning) << "Failed to execute pgrep command";
                    }
                }

                if (!cmdToKillBase.empty() && cmdToKillBase != cmdToKill) {
                    std::string escapedBase = escapeRegex(cmdToKillBase);
                    std::string findCmd = "pgrep -f '" + escapedBase + "'";
                    FILE* pipe = popen(findCmd.c_str(), "r");
                    if (pipe) {
                        char buffer[128];
                        while (fgets(buffer, sizeof(buffer), pipe)) {
                            pid_t pid = std::atoi(buffer);
                            if (pid > 0 && pid != myPid &&
                                std::find(matchingPids.begin(), matchingPids.end(), pid) == matchingPids.end()) {
                                matchingPids.push_back(pid);
                            }
                        }
                        pclose(pipe);
                    }
                }

                LOG(LogInfo) << "Found " << matchingPids.size() << " process(es) matching " << cmdToKill;

                std::vector<pid_t> allPidsToKill;
                for (pid_t pid : matchingPids) {
                    allPidsToKill.push_back(pid);

                    std::function<void(pid_t)> collectDescendants = [&](pid_t parent) {
                        std::vector<pid_t> children = getChildProcesses(parent);
                        for (pid_t child : children) {
                            allPidsToKill.push_back(child);
                            collectDescendants(child);  // Recurse
                        }
                    };
                    collectDescendants(pid);
                }

                LOG(LogInfo) << "Total PIDs to kill (including descendants): " << allPidsToKill.size();

                for (pid_t pid : allPidsToKill) {
                    if (kill(pid, 0) == 0) {  // Check if exists
                        LOG(LogInfo) << "Sending SIGTERM to PID: " << pid;
                        kill(pid, SIGTERM);
                    }
                }

                usleep(500000);  // 500ms

                for (pid_t pid : allPidsToKill) {
                    if (kill(pid, 0) == 0) {  // Check if still exists
                        LOG(LogInfo) << "Force killing PID: " << pid;
                        kill(pid, SIGKILL);
                    }
                }

                std::vector<pid_t> children = getChildProcesses(myPid);
                for (pid_t child : children) {
                    killProcessTree(child, true);
                }
            };
            
            GameHotkeyManager::getInstance().setGameExitCallback(exitCallback);
            
#if defined(__linux__)
            LinuxInputMonitor::getInstance().start(exitCallback);
#endif

            if (!(commandPipe = reinterpret_cast<FILE*>(popen(command.c_str(), "r")))) {
                LOG(LogError) << "Couldn't open pipe to command";
                GameHotkeyManager::getInstance().reset();
#if defined(__linux__)
                LinuxInputMonitor::getInstance().stop();
#endif
                return -1;
            }

            int fd {fileno(commandPipe)};
            fd_set readfds;
            struct timeval timeout;

            FD_ZERO(&readfds);
            FD_SET(fd, &readfds);
            timeout.tv_sec = 0;
            timeout.tv_usec = 10000;

            SDL_Event event {};

            // We're not completely suspended when launching a game, instead we'll continue to
            // poll events. As part of this we'll handle adding and removal of controllers, all
            // other events are discarded.
            LOG(LogInfo) << "PlatformUtil: Entering event loop while game is running";
            while (true) {
                // Check if pipe is available for reading.
                if (select(fd + 1, &readfds, nullptr, nullptr, &timeout) != 0) {
                    if (fgets(buffer.data(), buffer.size(), commandPipe) != nullptr)
                        commandOutput.append(
                            commandOutput.length() < MAX_GAME_LOG_OUTPUT ? buffer.data() : "");
                    else
                        break;
                }
                FD_SET(fd, &readfds);
                timeout.tv_sec = 0;
                timeout.tv_usec = 10000;
                // Drop all events except those for adding and removing controllers.
                // Also process controller button events for hotkey detection.
                while (SDL_PollEvent(&event)) {
                    LOG(LogInfo) << "PlatformUtil: Received SDL event type: " << event.type;
                    if (event.type == SDL_CONTROLLERDEVICEADDED ||
                        event.type == SDL_CONTROLLERDEVICEREMOVED) {
                        InputManager::getInstance().parseEvent(event);
                    }
                    else if (event.type == SDL_CONTROLLERBUTTONDOWN ||
                             event.type == SDL_CONTROLLERBUTTONUP ||
                             event.type == SDL_CONTROLLERAXISMOTION) {
                        // Process hotkey events for game exit
                        LOG(LogInfo) << "PlatformUtil: Passing controller event " << event.type << " to hotkey manager";
                        GameHotkeyManager::getInstance().processControllerEvent(event);
                    }
                    else if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
                        // Also handle keyboard events for hotkey (fallback when controllers are grabbed)
                        LOG(LogInfo) << "PlatformUtil: Passing keyboard event " << event.type << " to hotkey manager";
                        GameHotkeyManager::getInstance().processControllerEvent(event);
                    }
                }
                
                // Check if game exit was requested via hotkey
                if (gameExitRequested) {
                    LOG(LogInfo) << "Game exit requested via hotkey, terminating";
                    break;
                }
            }

            returnValue = pclose(commandPipe);
            
            // Reset hotkey manager
            GameHotkeyManager::getInstance().reset();
            
#if defined(__linux__)
            // Stop Linux input monitoring
            LinuxInputMonitor::getInstance().stop();
#endif

#if defined(RASPBERRY_PI)
            // Hack to avoid that the application window occasionally loses focus when returning
            // from a game, which only seems to happen on Raspberry Pi OS 10.
            SDL_Delay(50);
            SDL_SetWindowInputFocus(Renderer::getInstance()->getSDLWindow());
#endif

            // We need to shift the return value as it contains some flags (which we don't need).
            returnValue >>= 8;

            const size_t commandOutputSize {commandOutput.size()};

            // Remove any trailing newline from the command output.
            if (commandOutput.size()) {
                if (commandOutput.back() == '\n')
                    commandOutput.pop_back();
            }

            if (returnValue) {
                LOG(LogError) << "launchGameUnix - return value "
                              << std::to_string(returnValue) + ":";
                if (commandOutput.size())
                    LOG(LogError) << commandOutput;
                else
                    LOG(LogError) << "No error output provided by game or emulator";
            }
            else if (commandOutput.size()) {
                LOG(LogDebug) << "Platform::launchGameUnix():";
                LOG(LogDebug) << "Output from launched game:\n" << commandOutput;
                if (commandOutputSize >= MAX_GAME_LOG_OUTPUT) {
                    LOG(LogWarning) << "Output was capped to " << commandOutputSize << " bytes";
                }
            }

            return returnValue;

#else
            return 0;
#endif
        }

        int launchGameWindows(const std::wstring& cmd_utf16,
                              const std::wstring& startDirectory,
                              bool runInBackground,
                              bool hideWindow)
        {
#if defined(_WIN64)
            STARTUPINFOW si {};
            PROCESS_INFORMATION pi;

            si.cb = sizeof(si);
            if (hideWindow) {
                // Optionally hide the window. This is intended primarily for hiding console windows
                // when launching scripts (used for example by Steam games and source ports).
                si.dwFlags = STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
            }
            bool processReturnValue {true};
            DWORD errorCode {0};

            std::wstring startDirectoryTemp {startDirectory};
            wchar_t* startDir {startDirectory == L"" ? nullptr : &startDirectoryTemp[0]};

            // clang-format off
            processReturnValue = CreateProcessW(
                nullptr,                         // No application name (use command line).
                const_cast<wchar_t*>(cmd_utf16.c_str()), // Command line.
                nullptr,                         // Process attributes.
                nullptr,                         // Thread attributes.
                FALSE,                           // Handles inheritance.
                0,                               // Creation flags.
                nullptr,                         // Use parent's environment block.
                startDir,                        // Starting directory, possibly the same as parent.
                &si,                             // Pointer to the STARTUPINFOW structure.
                &pi);                            // Pointer to the PROCESS_INFORMATION structure.
            // clang-format on

            if (!runInBackground) {
                int width {};
                int height {};

                // Hack to make the emulator window render correctly when launching games while
                // running in full screen mode. If not done, the emulator window will simply be
                // black although the game actually works and outputs sounds, accepts input etc.
                // There is sometimes a white flash the first time an emulator is started during
                // the program session and possibly some other brief screen flashing on game
                // launch but it's at least a tolerable workaround.
                SDL_GetWindowSize(Renderer::getInstance()->getSDLWindow(), &width, &height);
                SDL_SetWindowSize(Renderer::getInstance()->getSDLWindow(), width + 1, height);
                SDL_Delay(100);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                Renderer::getInstance()->swapBuffers();
                SDL_Event event {};

                // We're not completely suspended when launching a game, instead we'll continue to
                // poll events. As part of this we'll handle adding and removal of controllers, all
                // other events are discarded.
                while (true) {
                    if (WaitForSingleObject(pi.hProcess, 10) == 0)
                        break;
                    // Drop all events except those for adding and removing controllers.
                    while (SDL_PollEvent(&event)) {
                        if (event.type == SDL_CONTROLLERDEVICEADDED ||
                            event.type == SDL_CONTROLLERDEVICEREMOVED)
                            InputManager::getInstance().parseEvent(event);
                    }
                }

                SDL_SetWindowSize(Renderer::getInstance()->getSDLWindow(), width, height);
            }

            // If the return value is false, then something failed.
            if (!processReturnValue) {
                LPWSTR pBuffer {nullptr};

                FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER, nullptr,
                               GetLastError(), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                               reinterpret_cast<LPWSTR>(&pBuffer), 0, nullptr);

                errorCode = GetLastError();

                std::string errorMessage {Utils::String::wideStringToString(pBuffer)};
                // Remove trailing newline from the error message.
                if (errorMessage.size()) {
                    if (errorMessage.back() == '\n')
                        errorMessage.pop_back();
                    if (errorMessage.size()) {
                        if (errorMessage.back() == '\r')
                            errorMessage.pop_back();
                    }
                }

                LOG(LogError) << "launchGameWindows - system error code " << errorCode << ": "
                              << errorMessage;
            }

            // Close process and thread handles.
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);

            return errorCode;

#else // _WIN64
            return 0;
#endif
        }

        unsigned int getTaskbarState()
        {
#if defined(_WIN64)
            APPBARDATA barData;
            barData.cbSize = sizeof(APPBARDATA);
            return static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE, &barData));
#else
            return 0;
#endif
        }

        void hideTaskbar()
        {
#if defined(_WIN64)
            APPBARDATA barData;
            barData.cbSize = sizeof(APPBARDATA);
            barData.lParam = ABS_AUTOHIDE;
            SHAppBarMessage(ABM_SETSTATE, &barData);
#endif
        }

        void revertTaskbarState(unsigned int& state)
        {
#if defined(_WIN64)
            APPBARDATA barData;
            barData.cbSize = sizeof(APPBARDATA);
            barData.lParam = state;
            SHAppBarMessage(ABM_SETSTATE, &barData);
#endif
        }

        int quitES(QuitMode mode)
        {
            sQuitMode = mode;

            SDL_Event quit {};
            quit.type = SDL_QUIT;
            SDL_PushEvent(&quit);
            return 0;
        }

        void processQuitMode()
        {
            switch (sQuitMode) {
                case QuitMode::REBOOT: {
                    LOG(LogInfo) << "Rebooting system";
                    Scripting::fireEvent("reboot");
                    Scripting::fireEvent("quit");
                    runRebootCommand();
                    break;
                }
                case QuitMode::POWEROFF: {
                    LOG(LogInfo) << "Powering off system";
                    Scripting::fireEvent("poweroff");
                    Scripting::fireEvent("quit");
                    runPoweroffCommand();
                    break;
                }
                default: {
                    Scripting::fireEvent("quit");
                    break;
                }
            }
        }

        void emergencyShutdown()
        {
            LOG(LogError) << "Critical - Performing emergency shutdown...";
            Scripting::fireEvent("quit");

            while (Window::getInstance()->getGuiStackSize() > 1 &&
                   Window::getInstance()->peekGui() != nullptr)
                delete Window::getInstance()->peekGui();
            Window::getInstance()->deinit();
            Log::flush();

            exit(EXIT_FAILURE);
        }

    } // namespace Platform

} // namespace Utils
