// CTools - small Windows tools in one program (Windows 10/11).
//
//   Spotify:     global keybinds for toggle, play, stop, next and previous, with
//                an overlay that shows the song. Only controls the Spotify app.
//   Mixer:       hold a key to see every app that makes sound at the top of the
//                screen. Point at one, or tap Ctrl to go to the next one, and
//                scroll to change its volume.
//   Screenshots: saves every screenshot you make as a PNG, with a notification.
//
// Everything you choose is saved in C:\ctools\settings.ini.
// CTools lives as an icon next to the clock. Click it for the settings.
//
// Build (MSYS2 g++):
//   g++ ctools.cpp -o ctools.exe -std=c++17 -O2 -Wall -static -mwindows -lgdiplus -lole32
//
// Adding a new tool: give it a section like the ones below, options in Settings,
// a line in loadSettings and writeSettings, and controls in createControls.

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600 // for notifications
#endif
#include <windows.h>
#include <commctrl.h> // for the HOTKEYF_ numbers
#include <shellapi.h>
#include <shlobj.h>
#include <gdiplus.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <atomic>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

// ---------- constants ----------

const wchar_t* const APP_NAME     = L"CTools";
const wchar_t* const SETTINGS_FOLDER = L"C:\\ctools";
const wchar_t* const SETTINGS_FILE   = L"C:\\ctools\\settings.ini";
const wchar_t* const STARTUP_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

constexpr UINT WM_TRAY          = WM_APP + 1; // sent by our tray icon
constexpr UINT WM_SHOW_SETTINGS = WM_APP + 2; // sent when the exe is started twice

constexpr UINT_PTR TIMER_ID   = 1; // waits until Ctrl/Shift/Alt are released
constexpr UINT_PTR OPEN_TIMER = 2; // runs while Spotify is starting

constexpr UINT_PTR OVERLAY_TIMER = 3; // hides the overlay again
constexpr UINT_PTR MIXER_TIMER = 4;   // runs while you hold the mixer key
constexpr UINT WM_SONG = WM_APP + 3;       // the reader thread has new song info
constexpr UINT WM_SAVED = WM_APP + 4;      // the screenshot thread saved a file
constexpr UINT WM_MIXER = WM_APP + 6;      // the mixer thread has new volumes
constexpr UINT WM_NEW_CONFIG = WM_APP + 5; // tells that thread about new settings

constexpr int ID_SAVE     = IDOK;     // Enter presses this button
constexpr int ID_CANCEL   = IDCANCEL; // Escape presses this button
constexpr int ID_KEYBOX   = 100; // 100, 101, ...: one box per action
constexpr int ID_BROWSE     = 150;
constexpr int MENU_SETTINGS = 201;
constexpr int MENU_FOLDER   = 202;
constexpr int MENU_QUIT     = 203;

// ---------- settings ----------

struct Settings {
    bool startup = true;       // start with Windows
    bool spotify = true;       // the Spotify keybinds
    bool overlay = true;       // show the song after using one
    bool mixer = true;         // the volume mixer
    bool screenshots = true;   // save screenshots
    bool notify = true;        // show a notification for each one
    std::wstring folder = L"D:\\Screenshots";
};
Settings g_settings;

// ---------- the actions ----------

enum class Command { Toggle, Play, Stop, Next, Previous, Mixer };

struct Action {
    const wchar_t* label;        // text in the settings window
    const wchar_t* settingName; // its name in settings.ini
    Command command;             // what it does in Spotify
    WORD keybind;                // low byte = key, high byte = Ctrl/Shift/Alt, 0 = none
    int  pending;                // presses waiting until Ctrl/Shift/Alt are released
    HWND keyBox;                 // its box in the settings window
    WORD chosen;                 // what that box shows now, not saved yet
};

Action g_actions[] = {
    {L"Toggle",         L"Toggle",   Command::Toggle,   0, 0, nullptr, 0},
    {L"Play",           L"Play",     Command::Play,     0, 0, nullptr, 0},
    {L"Stop",           L"Stop",     Command::Stop,     0, 0, nullptr, 0}, // pauses
    {L"Next track",     L"Next",     Command::Next,     0, 0, nullptr, 0},
    {L"Previous track", L"Previous", Command::Previous, 0, 0, nullptr, 0},
    {L"Volume mixer",   L"Key",      Command::Mixer,    0, 0, nullptr, 0},
};
constexpr int ACTION_COUNT = ARRAYSIZE(g_actions);
constexpr int MIXER_ACTION = ACTION_COUNT - 1; // the ones before it are for Spotify

bool isTurnedOn(int action, const Settings& settings) {
    return action == MIXER_ACTION ? settings.mixer : settings.spotify;
}

// In which part of settings.ini its keybind is.
const wchar_t* sectionOf(const Action& action) {
    return action.command == Command::Mixer ? L"Mixer" : L"Spotify";
}

HWND g_window = nullptr;
HHOOK g_mouseHook = nullptr;           // only set while a mouse button is in use
WORD g_mouseBinds[ACTION_COUNT] = {}; // the mouse keybinds that are active now
WNDPROC g_editProc = nullptr;          // the normal behaviour of a text box
UINT g_taskbarCreated = 0; // Windows broadcasts this when the taskbar (re)starts

// ---------- the settings file ----------

int readNumber(const wchar_t* section, const wchar_t* name, int standard) {
    return static_cast<int>(GetPrivateProfileIntW(section, name, standard, SETTINGS_FILE));
}

bool writeText(const wchar_t* section, const wchar_t* name, const std::wstring& text) {
    return WritePrivateProfileStringW(section, name, text.c_str(), SETTINGS_FILE) != 0;
}

bool settingsFileExists() {
    return GetFileAttributesW(SETTINGS_FILE) != INVALID_FILE_ATTRIBUTES;
}

void loadSettings() {
    g_settings.startup     = readNumber(L"General", L"Startup", 1) != 0;
    g_settings.spotify     = readNumber(L"Spotify", L"Enabled", 1) != 0;
    g_settings.overlay     = readNumber(L"Spotify", L"Overlay", 1) != 0;
    g_settings.mixer       = readNumber(L"Mixer", L"Enabled", 1) != 0;
    g_settings.screenshots = readNumber(L"Screenshots", L"Enabled", 1) != 0;
    g_settings.notify      = readNumber(L"Screenshots", L"Notification", 1) != 0;

    wchar_t folder[MAX_PATH] = L"";
    GetPrivateProfileStringW(L"Screenshots", L"Folder", g_settings.folder.c_str(),
                             folder, MAX_PATH, SETTINGS_FILE);
    g_settings.folder = folder;

    for (Action& action : g_actions) {
        action.keybind = static_cast<WORD>(readNumber(sectionOf(action), action.settingName, 0));
    }
}

bool writeSettings() {
    if (!settingsFileExists()) {
        CreateDirectoryW(SETTINGS_FOLDER, nullptr); // does nothing if it exists
        HANDLE file = CreateFileW(SETTINGS_FILE, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        // Starting with this mark makes it a Unicode file, so that folder names
        // may contain any letter.
        const wchar_t start[] = L"\xFEFF; Settings of CTools\r\n";
        DWORD written = 0;
        WriteFile(file, start, sizeof(start) - sizeof(wchar_t), &written, nullptr);
        CloseHandle(file);
    }

    auto yesNo = [](bool value) { return std::wstring(value ? L"1" : L"0"); };
    bool ok = writeText(L"General", L"Startup", yesNo(g_settings.startup));
    ok = writeText(L"Spotify", L"Enabled", yesNo(g_settings.spotify)) && ok;
    ok = writeText(L"Spotify", L"Overlay", yesNo(g_settings.overlay)) && ok;
    for (const Action& action : g_actions) {
        ok = writeText(sectionOf(action), action.settingName, std::to_wstring(action.keybind)) && ok;
    }
    ok = writeText(L"Mixer", L"Enabled", yesNo(g_settings.mixer)) && ok;
    ok = writeText(L"Screenshots", L"Enabled", yesNo(g_settings.screenshots)) && ok;
    ok = writeText(L"Screenshots", L"Notification", yesNo(g_settings.notify)) && ok;
    ok = writeText(L"Screenshots", L"Folder", g_settings.folder) && ok;
    return ok;
}

// ---------- running at Windows startup ----------

bool startupEnabled() {
    return RegGetValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME,
                        RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

bool setStartup(bool enable) {
    if (!enable) {
        return RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME) == ERROR_SUCCESS;
    }

    // The path goes between quotes, because it may contain spaces.
    wchar_t command[MAX_PATH + 3] = L"\"";
    DWORD length = GetModuleFileNameW(nullptr, command + 1, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    command[length + 1] = L'"';
    command[length + 2] = L'\0';

    DWORD bytes = (length + 3) * sizeof(wchar_t);
    return RegSetKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, APP_NAME,
                           REG_SZ, command, bytes) == ERROR_SUCCESS;
}

// ---------- replacing MusicKey and ScreenshotSaver ----------

// Takes over the keybinds you already chose in MusicKey.
void importMusicKey() {
    for (Action& action : g_actions) {
        DWORD value = 0;
        DWORD size = sizeof(value);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\MusicKey", action.settingName,
                         RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
            action.keybind = static_cast<WORD>(value);
        }
    }
}

// The old programs would grab the same keys and save every screenshot twice. So
// close them and take them out of startup. Their files stay where they are.
void replaceOldPrograms() {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, L"MusicKey");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, STARTUP_KEY, L"ScreenshotSaver");

    HWND musicKey = FindWindowW(L"MusicKeyWindow", nullptr);
    HWND saver = FindWindowW(L"ScreenshotSaverWindow", nullptr);
    if (musicKey) PostMessageW(musicKey, WM_COMMAND, 203, 0); // its Quit menu item
    if (saver) PostMessageW(saver, WM_CLOSE, 0, 0);
    for (int i = 0; i < 30; i++) { // wait at most 3 seconds until they are gone
        if (!(musicKey && IsWindow(musicKey)) && !(saver && IsWindow(saver))) break;
        Sleep(100);
    }
}

// ---------- mouse buttons ----------

// RegisterHotKey only knows keyboard keys. For mouse buttons we use a "hook":
// Windows then shows us every mouse event before other programs get it.

bool isMouseButton(BYTE key) {
    return key == VK_MBUTTON || key == VK_XBUTTON1 || key == VK_XBUTTON2;
}

BYTE heldModifiers() {
    BYTE flags = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) flags |= HOTKEYF_CONTROL;
    if (GetAsyncKeyState(VK_SHIFT)   & 0x8000) flags |= HOTKEYF_SHIFT;
    if (GetAsyncKeyState(VK_MENU)    & 0x8000) flags |= HOTKEYF_ALT; // VK_MENU is Alt
    return flags;
}

bool g_swallowed[256] = {}; // mouse buttons we kept for ourselves and that are still down

// These are in the mixer section. They return true if the mouse event was for the
// mixer, so that other programs shouldn't get it.
bool mixerWheel(int delta);
bool mixerMove(POINT to);

LRESULT CALLBACK mouseHook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        const auto* info = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if (wParam == WM_MOUSEWHEEL && mixerWheel(static_cast<short>(HIWORD(info->mouseData)))) return 1;
        if (wParam == WM_MOUSEMOVE && mixerMove(info->pt)) return 1;

        BYTE sideButton = HIWORD(info->mouseData) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2;
        BYTE button = 0;
        bool down = false;
        switch (wParam) {
        case WM_MBUTTONDOWN: button = VK_MBUTTON; down = true; break;
        case WM_MBUTTONUP:   button = VK_MBUTTON; break;
        case WM_XBUTTONDOWN: button = sideButton; down = true; break;
        case WM_XBUTTONUP:   button = sideButton; break;
        }

        if (button != 0 && down) {
            WORD pressed = MAKEWORD(button, heldModifiers());
            for (int i = 0; i < ACTION_COUNT; i++) {
                if (g_mouseBinds[i] != pressed) continue;
                g_swallowed[button] = true;
                PostMessageW(g_window, WM_HOTKEY, i, 0); // same route as a keyboard keybind
                return 1; // other programs don't get this click
            }
        } else if (button != 0 && g_swallowed[button]) {
            g_swallowed[button] = false;
            return 1; // hide the matching "up" as well
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

// ---------- the keybinds themselves ----------

bool startMouseHook() {
    if (!g_mouseHook) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseHook, GetModuleHandleW(nullptr), 0);
    }
    return g_mouseHook != nullptr;
}

void stopMouseHook() {
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    g_mouseHook = nullptr;
}

void unregisterAll() {
    for (int i = 0; i < ACTION_COUNT; i++) {
        UnregisterHotKey(g_window, i);
        g_mouseBinds[i] = 0;
    }
    stopMouseHook();
}

// Returns the index of the first keybind that another program already uses,
// or -1 if everything worked.
int registerAll(const WORD (&keybinds)[ACTION_COUNT]) {
    unregisterAll();
    for (int i = 0; i < ACTION_COUNT; i++) {
        if (keybinds[i] == 0) continue; // no keybind for this action

        if (isMouseButton(LOBYTE(keybinds[i]))) {
            if (!startMouseHook()) {
                unregisterAll();
                return i;
            }
            g_mouseBinds[i] = keybinds[i];
            continue;
        }

        // The key box and RegisterHotKey use different numbers for Ctrl/Shift/Alt.
        BYTE flags = HIBYTE(keybinds[i]);
        UINT modifiers = MOD_NOREPEAT; // holding the key counts as one press
        if (flags & HOTKEYF_CONTROL) modifiers |= MOD_CONTROL;
        if (flags & HOTKEYF_SHIFT)   modifiers |= MOD_SHIFT;
        if (flags & HOTKEYF_ALT)     modifiers |= MOD_ALT;

        if (!RegisterHotKey(g_window, i, modifiers, LOBYTE(keybinds[i]))) {
            unregisterAll();
            return i;
        }
    }
    return -1;
}

int registerCurrent() {
    WORD keybinds[ACTION_COUNT];
    for (int i = 0; i < ACTION_COUNT; i++) {
        keybinds[i] = isTurnedOn(i, g_settings) ? g_actions[i].keybind : 0;
    }
    return registerAll(keybinds);
}

// A global keybind is taken away from every other program. So a bare "P", or
// Shift+P, would mean you can never type that letter again.
bool blocksTyping(WORD keybind) {
    if (HIBYTE(keybind) & (HOTKEYF_CONTROL | HOTKEYF_ALT)) return false;
    BYTE key = LOBYTE(keybind);
    bool letterOrDigit = (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z');
    bool numpad        = key >= VK_NUMPAD0 && key <= VK_DIVIDE;
    bool punctuation   = (key >= VK_OEM_1 && key <= VK_OEM_3) ||
                         (key >= VK_OEM_4 && key <= VK_OEM_102);
    bool arrows        = key >= VK_LEFT && key <= VK_DOWN;
    return letterOrDigit || numpad || punctuation || arrows || key == VK_SPACE ||
           key == VK_MBUTTON;
}

bool modifierHeld() { return heldModifiers() != 0; }

// ---------- controlling Spotify ----------

// A real media key goes to whichever player Windows picks, which can be YouTube.
// So we look up Spotify's own window and send the command only there.

// The full path of the exe of a program, or an empty text if Windows won't say.
std::wstring programPath(DWORD processId) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (!process) return L"";
    wchar_t path[1024] = L"";
    DWORD size = ARRAYSIZE(path);
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    return ok ? path : L"";
}

std::wstring fileName(const std::wstring& path) { // the part after the last backslash
    size_t slash = path.rfind(L'\\');
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

bool belongsToSpotify(HWND window) {
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    return lstrcmpiW(fileName(programPath(processId)).c_str(), L"Spotify.exe") == 0;
}

struct SpotifyWindows { HWND visible; HWND hidden; };

// Windows calls this once for every open window.
BOOL CALLBACK checkWindow(HWND window, LPARAM lParam) {
    auto* found = reinterpret_cast<SpotifyWindows*>(lParam);

    // Spotify also has invisible helper windows. The main one is a Chromium
    // window (Spotify is built on Chrome's engine) that has a title.
    wchar_t type[64] = L"";
    GetClassNameW(window, type, ARRAYSIZE(type));
    type[16] = L'\0'; // compare only the first 16 letters
    if (lstrcmpW(type, L"Chrome_WidgetWin") != 0) return TRUE;
    if (GetWindowTextLengthW(window) == 0 || !belongsToSpotify(window)) return TRUE;

    if (IsWindowVisible(window)) {
        found->visible = window;
        return FALSE; // found it, stop searching
    }
    if (!found->hidden) found->hidden = window; // e.g. closed to the tray
    return TRUE;
}

HWND findSpotify() {
    SpotifyWindows found = {};
    EnumWindows(checkWindow, reinterpret_cast<LPARAM>(&found));
    return found.visible ? found.visible : found.hidden;
}

ULONGLONG g_changedAt = 0; // when we last started or paused the music
bool g_changedTo = false;  // and what we changed it to

// While music plays, Spotify's title is "Artist - Song". Otherwise it is just
// "Spotify Premium" or "Spotify Free".
bool isPlaying(HWND spotify) {
    // The title needs a moment to change, so trust our own last action first.
    if (g_changedAt != 0 && GetTickCount64() - g_changedAt < 1500) return g_changedTo;

    wchar_t title[512] = L"";
    GetWindowTextW(spotify, title, ARRAYSIZE(title));
    for (const wchar_t* c = title; *c; c++) {
        if (c[0] == L' ' && c[1] == L'-' && c[2] == L' ') return true;
    }
    return false;
}

void sendToSpotify(HWND spotify, WORD command) {
    PostMessageW(spotify, WM_APPCOMMAND, 0, MAKELPARAM(0, command));
}

void setPlaying(HWND spotify, bool play) {
    if (isPlaying(spotify) == play) return;
    sendToSpotify(spotify, APPCOMMAND_MEDIA_PLAY_PAUSE);
    g_changedAt = GetTickCount64();
    g_changedTo = play;
}

// ---------- reading the current song ----------

// Windows knows which song every player plays: you see it in the volume popup.
// That is a "WinRT" interface. g++ has no headers for it, so we call it by hand:
// an object starts with a pointer to a table of functions, and "slot" is the
// position in that table. Slots 0-5 are the same for every WinRT object.

struct Song {
    wchar_t title[200] = L"";
    wchar_t artist[200] = L"";
    bool playing = false;
    LONGLONG position = 0; // in units of 100 nanoseconds
    LONGLONG length = 0;   // 0 = unknown
};

const GUID IID_MANAGER_STATICS = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
const GUID IID_ASYNC_INFO      = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

template <typename... Args>
bool callSlot(IUnknown* object, int slot, Args... args) {
    using Function = HRESULT(STDMETHODCALLTYPE*)(IUnknown*, Args...);
    void** table = *reinterpret_cast<void***>(object);
    return SUCCEEDED(reinterpret_cast<Function>(table[slot])(object, args...));
}

// Owns an object and releases it automatically at the end of the scope.
struct Object {
    IUnknown* pointer = nullptr;
    Object() = default;
    Object(const Object&) = delete;
    Object& operator=(const Object&) = delete;
    ~Object() { if (pointer) pointer->Release(); }
};

using HStr = void*; // WinRT's own string type
HRESULT (WINAPI* roInitialize)(int);
HRESULT (WINAPI* roGetFactory)(HStr, const GUID&, void**);
HRESULT (WINAPI* createString)(const wchar_t*, UINT32, HStr*);
HRESULT (WINAPI* deleteString)(HStr);
const wchar_t* (WINAPI* stringText)(HStr, UINT32*);

template <typename Function>
bool loadFunction(HMODULE library, const char* name, Function& function) {
    function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library, name)));
    return function != nullptr;
}

bool loadWinRT() {
    HMODULE library = LoadLibraryW(L"combase.dll");
    return library &&
           loadFunction(library, "RoInitialize", roInitialize) &&
           loadFunction(library, "RoGetActivationFactory", roGetFactory) &&
           loadFunction(library, "WindowsCreateString", createString) &&
           loadFunction(library, "WindowsDeleteString", deleteString) &&
           loadFunction(library, "WindowsGetStringRawBuffer", stringText) &&
           SUCCEEDED(roInitialize(1)); // 1 = multithreaded
}

bool readText(IUnknown* object, int slot, wchar_t (&text)[200]) {
    HStr value = nullptr;
    if (!callSlot(object, slot, &value)) return false;
    lstrcpynW(text, stringText(value, nullptr), 200);
    deleteString(value);
    return true;
}

// Waits (at most a second) until an operation is done and gets its result.
bool waitForResult(IUnknown* operation, IUnknown** result) {
    Object info;
    if (FAILED(operation->QueryInterface(IID_ASYNC_INFO, reinterpret_cast<void**>(&info.pointer)))) return false;
    for (int i = 0; i < 100; i++) {
        int status = 0;
        if (!callSlot(info.pointer, 7, &status)) return false;
        if (status == 1) return callSlot(operation, 8, result) && *result; // completed
        if (status != 0) return false; // cancelled or failed
        Sleep(10);
    }
    return false;
}

bool getManager(IUnknown** manager) {
    const wchar_t name[] = L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager";
    HStr className = nullptr;
    if (FAILED(createString(name, ARRAYSIZE(name) - 1, &className))) return false;
    Object factory, operation;
    HRESULT result = roGetFactory(className, IID_MANAGER_STATICS, reinterpret_cast<void**>(&factory.pointer));
    deleteString(className);
    return SUCCEEDED(result) &&
           callSlot(factory.pointer, 6, &operation.pointer) && // RequestAsync
           operation.pointer && waitForResult(operation.pointer, manager);
}

bool containsSpotify(const wchar_t* text) {
    for (; *text; text++) {
        wchar_t part[8] = L"";
        lstrcpynW(part, text, 8); // the next 7 letters
        if (lstrcmpiW(part, L"spotify") == 0) return true;
    }
    return false;
}

LONGLONG utcNow() { // same units and starting point as WinRT's times
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    return (static_cast<LONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool readSong(IUnknown* manager, Song& song) {
    Object sessions;
    if (!callSlot(manager, 7, &sessions.pointer) || !sessions.pointer) return false; // GetSessions
    UINT32 count = 0;
    callSlot(sessions.pointer, 7, &count);

    for (UINT32 i = 0; i < count; i++) {
        Object session;
        if (!callSlot(sessions.pointer, 6, i, &session.pointer) || !session.pointer) continue;
        wchar_t app[200] = L"";
        if (!readText(session.pointer, 6, app) || !containsSpotify(app)) continue;

        Object operation, properties;
        if (!callSlot(session.pointer, 7, &operation.pointer) || !operation.pointer ||
            !waitForResult(operation.pointer, &properties.pointer)) return false;
        readText(properties.pointer, 6, song.title);
        readText(properties.pointer, 9, song.artist);

        Object playback;
        int status = 0;
        if (callSlot(session.pointer, 9, &playback.pointer) && playback.pointer) {
            callSlot(playback.pointer, 7, &status);
        }
        song.playing = status == 4;

        Object timeline;
        if (callSlot(session.pointer, 8, &timeline.pointer) && timeline.pointer) {
            LONGLONG updated = 0;
            callSlot(timeline.pointer, 7, &song.length);
            callSlot(timeline.pointer, 10, &song.position);
            callSlot(timeline.pointer, 11, &updated);
            // Spotify reports the position only now and then, so add the time since.
            LONGLONG passed = utcNow() - updated;
            if (song.playing && passed > 0 && passed < song.length) song.position += passed;
            if (song.position > song.length) song.position = song.length;
            if (song.position < 0) song.position = 0;
        }
        return song.title[0] != 0;
    }
    return false;
}

// Plan B if Windows tells us nothing: the title of Spotify's window.
bool readWindowTitle(Song& song) {
    wchar_t text[400] = L"";
    HWND spotify = findSpotify();
    if (spotify) GetWindowTextW(spotify, text, ARRAYSIZE(text));
    for (wchar_t* c = text; *c; c++) {
        if (c[0] == L' ' && c[1] == L'-' && c[2] == L' ') {
            *c = L'\0';
            lstrcpynW(song.artist, text, 200);
            lstrcpynW(song.title, c + 3, 200);
            song.playing = true;
            return true;
        }
    }
    return false;
}

HANDLE g_wantSong = nullptr; // "on" while the overlay is showing

// Runs on its own thread, because reading can take a moment, and the main
// thread must stay fast: every mouse movement passes through our mouse hook.
DWORD WINAPI readerThread(void*) {
    bool ready = loadWinRT();
    IUnknown* manager = nullptr; // kept until the program closes
    while (true) {
        WaitForSingleObject(g_wantSong, INFINITE); // sleeps until the overlay is needed
        if (ready && !manager) getManager(&manager);

        Song* song = new Song;
        if ((manager && readSong(manager, *song)) || readWindowTitle(*song)) {
            // The main thread gets the song and deletes it.
            if (!PostMessageW(g_window, WM_SONG, 0, reinterpret_cast<LPARAM>(song))) delete song;
        } else {
            delete song;
        }
        Sleep(250);
    }
}

// ---------- the overlay ----------

constexpr int OVERLAY_WIDTH = 360;
constexpr int OVERLAY_HEIGHT = 100;
constexpr int OVERLAY_MARGIN = 20;  // distance from the corner of the screen
constexpr UINT OVERLAY_TIME = 5000; // how long it stays, in milliseconds

HWND g_overlay = nullptr;
Song g_song;
bool g_overlayActive = false;
wchar_t g_titleBefore[512] = L""; // Spotify's window title before a skip
ULONGLONG g_skipUntil = 0;        // how long we wait for the new song

void formatTime(LONGLONG time, wchar_t (&text)[32]) {
    int seconds = static_cast<int>(time / 10000000);
    wsprintfW(text, L"%d:%02d", seconds / 60, seconds % 60);
}

void drawText(HDC dc, HFONT font, COLORREF color, const wchar_t* text, RECT area, UINT align) {
    SelectObject(dc, font);
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &area, align | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
}

void fill(HDC dc, RECT area, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &area, brush);
    DeleteObject(brush);
}

void drawOverlay(HDC dc) {
    static HFONT big = CreateFontW(-18, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                   CLEARTYPE_QUALITY, 0, L"Segoe UI");
    static HFONT small_ = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                      CLEARTYPE_QUALITY, 0, L"Segoe UI");
    const COLORREF white = RGB(255, 255, 255), grey = RGB(180, 180, 180), green = RGB(30, 215, 96);
    const int left = 16, right = OVERLAY_WIDTH - 16;

    fill(dc, {0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT}, RGB(24, 24, 24));
    SetBkMode(dc, TRANSPARENT);
    drawText(dc, big, white, g_song.title, {left, 10, right, 34}, DT_LEFT);
    drawText(dc, small_, grey, g_song.artist, {left, 35, right, 54}, DT_LEFT);
    if (!g_song.playing) drawText(dc, small_, grey, L"Paused", {left, 72, right, 92}, DT_CENTER);
    if (g_song.length <= 0) return; // no times known

    int filled = static_cast<int>((right - left) * g_song.position / g_song.length);
    fill(dc, {left, 62, right, 66}, RGB(70, 70, 70));
    fill(dc, {left, 62, left + filled, 66}, green);

    wchar_t time[32];
    formatTime(g_song.position, time);
    drawText(dc, small_, grey, time, {left, 72, right, 92}, DT_LEFT);
    formatTime(g_song.length, time);
    drawText(dc, small_, grey, time, {left, 72, right, 92}, DT_RIGHT);
}

// Draws on a hidden picture first and copies it in one go: no flicker.
void paintWindow(HWND window, int width, int height, void (*draw)(HDC)) {
    PAINTSTRUCT paint;
    HDC screen = BeginPaint(window, &paint);
    HDC memory = CreateCompatibleDC(screen);
    HBITMAP picture = CreateCompatibleBitmap(screen, width, height);
    HGDIOBJ oldPicture = SelectObject(memory, picture);
    HGDIOBJ oldFont = GetCurrentObject(memory, OBJ_FONT);
    draw(memory);
    BitBlt(screen, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, oldFont);
    SelectObject(memory, oldPicture);
    DeleteObject(picture);
    DeleteDC(memory);
    EndPaint(window, &paint);
}

LRESULT CALLBACK overlayProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1; // we draw everything ourselves
    if (message == WM_PAINT) {
        paintWindow(window, OVERLAY_WIDTH, OVERLAY_HEIGHT, drawOverlay);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// A window on top of everything, for the song overlay and the volume mixer.
HWND createTopWindow(HINSTANCE instance, const wchar_t* name, WNDPROC procedure, int width, int height) {
    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = procedure;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = name;
    RegisterClassW(&windowClass);

    // TOPMOST: above other windows. NOACTIVATE: never takes the focus from your
    // game. LAYERED + TRANSPARENT: see-through, and clicks go through it.
    // TOOLWINDOW: not in the taskbar or Alt+Tab.
    HWND window = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW,
        name, L"", WS_POPUP, 0, 0, width, height, nullptr, nullptr, instance, nullptr);
    if (window) SetLayeredWindowAttributes(window, 0, 235, LWA_ALPHA); // 255 = not see-through
    return window;
}

void createOverlay(HINSTANCE instance) {
    g_overlay = createTopWindow(instance, L"CToolsOverlay", overlayProc, OVERLAY_WIDTH, OVERLAY_HEIGHT);
    if (!g_overlay) return;
    SetWindowRgn(g_overlay, CreateRoundRectRgn(0, 0, OVERLAY_WIDTH + 1, OVERLAY_HEIGHT + 1, 16, 16), FALSE);

    g_wantSong = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_wantSong) return;
    HANDLE thread = CreateThread(nullptr, 0, readerThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread); // the thread itself keeps running
}

// Asks for the overlay. It appears as soon as the reader thread has the song.
void showOverlay(HWND spotify, bool skipping) {
    if (!g_settings.overlay || !g_overlay || !g_wantSong) return;
    g_skipUntil = 0;
    if (skipping) {
        GetWindowTextW(spotify, g_titleBefore, ARRAYSIZE(g_titleBefore));
        g_skipUntil = GetTickCount64() + 1000;
    }
    g_overlayActive = true;
    SetTimer(g_window, OVERLAY_TIMER, OVERLAY_TIME, nullptr); // restarts if it was running
    SetEvent(g_wantSong);
}

void hideOverlay() {
    KillTimer(g_window, OVERLAY_TIMER);
    g_overlayActive = false;
    if (g_wantSong) ResetEvent(g_wantSong);
    if (g_overlay) ShowWindow(g_overlay, SW_HIDE);
}

void songArrived(const Song& song) {
    if (!g_overlayActive) return;

    // Just after a skip Spotify still reports the old song: wait for the new one.
    if (GetTickCount64() < g_skipUntil) {
        wchar_t title[512] = L"";
        HWND spotify = findSpotify();
        if (spotify) GetWindowTextW(spotify, title, ARRAYSIZE(title));
        if (lstrcmpW(title, g_titleBefore) == 0) return;
    }
    g_song = song;

    // Top left of the monitor you are using now. Doing this on every update also
    // puts it back on top if a game moved itself above it.
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY), &monitor);
    SetWindowPos(g_overlay, HWND_TOPMOST,
                 monitor.rcMonitor.left + OVERLAY_MARGIN, monitor.rcMonitor.top + OVERLAY_MARGIN,
                 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_overlay, nullptr, FALSE);
}

// ---------- volume mixer: talking to Windows ----------

// Windows gives every program its own volume (you see them in the volume mixer).
// We reach them with "COM" objects. That can take a few milliseconds, so it runs
// on its own thread and the mouse stays smooth.

const GUID ID_DEVICE_ENUMERATOR       = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
const GUID IID_DEVICE_ENUMERATOR      = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
const GUID IID_AUDIO_SESSION_MANAGER2 = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
const GUID IID_AUDIO_SESSION_CONTROL2 = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
const GUID IID_SIMPLE_AUDIO_VOLUME    = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
const GUID IID_AUDIO_METER            = {0xC02216F6, 0x8C67, 0x4B5B, {0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64}};

// Tells how loud something is. g++ doesn't have the full definition of Windows'
// IAudioMeterInformation, so this is the part of it that we use.
struct AudioMeter : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float* peak) = 0;
};

// Owns a COM object of type T and releases it automatically.
template <typename T>
struct Com {
    T* pointer = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { if (pointer) pointer->Release(); }
    T* operator->() const { return pointer; }
    void** any() { return reinterpret_cast<void**>(&pointer); }
};

struct MixerApp {
    std::wstring key;    // the path of its exe
    std::wstring name;
    HICON icon = nullptr;
    float volume = 1;    // 0 to 1
    bool audible = false;
};

struct VolumeChange {
    std::wstring key;
    float volume;
};

struct MixerSnapshot {
    int changesDone = 0; // how many of your changes these volumes include
    std::vector<MixerApp> apps;
};

std::atomic<bool> g_mixerOpen{false};
HANDLE g_mixerWork = nullptr;           // "on" when the thread has something to do
SRWLOCK g_mixerLock = SRWLOCK_INIT;     // protects the two below
std::vector<VolumeChange> g_volumeChanges;
int g_changesMade = 0;

// From version.dll, for reading the name that is stored in an exe.
DWORD (WINAPI* versionSize)(const wchar_t*, DWORD*);
BOOL (WINAPI* versionRead)(const wchar_t*, DWORD, DWORD, void*);
BOOL (WINAPI* versionFind)(const void*, const wchar_t*, void**, UINT*);

bool loadVersionFunctions() {
    HMODULE library = LoadLibraryW(L"version.dll");
    return library &&
           loadFunction(library, "GetFileVersionInfoSizeW", versionSize) &&
           loadFunction(library, "GetFileVersionInfoW", versionRead) &&
           loadFunction(library, "VerQueryValueW", versionFind);
}

// "Google Chrome" instead of "chrome.exe", if the exe tells us.
std::wstring programName(const std::wstring& path) {
    DWORD unused = 0;
    static bool ready = loadVersionFunctions();
    DWORD size = ready ? versionSize(path.c_str(), &unused) : 0;
    std::vector<BYTE> data(size);
    if (size > 0 && versionRead(path.c_str(), 0, size, data.data())) {
        void* found = nullptr;
        UINT length = 0;
        if (versionFind(data.data(), L"\\VarFileInfo\\Translation", &found, &length) && length >= 4) {
            const WORD* language = static_cast<const WORD*>(found);
            wchar_t query[64];
            wsprintfW(query, L"\\StringFileInfo\\%04x%04x\\FileDescription", language[0], language[1]);
            if (versionFind(data.data(), query, &found, &length) && length > 1) {
                return static_cast<const wchar_t*>(found);
            }
        }
    }
    std::wstring name = fileName(path);
    size_t dot = name.rfind(L'.');
    return dot == std::wstring::npos ? name : name.substr(0, dot);
}

// Finds out what one sound session belongs to.
MixerApp identify(IAudioSessionControl2* control) {
    MixerApp app;
    DWORD processId = 0;
    control->GetProcessId(&processId);
    if (control->IsSystemSoundsSession() == S_OK || processId == 0) {
        app.key = app.name = L"System sounds";
        return app;
    }
    app.key = programPath(processId);
    if (app.key.empty()) {
        app.key = app.name = L"Program " + std::to_wstring(processId);
        return app;
    }

    // Reading the name and icon from the exe is slow, so do it once per program.
    static std::map<std::wstring, MixerApp> known;
    auto found = known.find(app.key);
    if (found != known.end()) return found->second;
    app.name = programName(app.key);
    ExtractIconExW(app.key.c_str(), 0, &app.icon, nullptr, 1);
    known[app.key] = app;
    return app;
}

void readSession(IAudioSessionControl* session, const std::vector<VolumeChange>& changes,
                 std::vector<MixerApp>& apps) {
    Com<IAudioSessionControl2> control;
    Com<ISimpleAudioVolume> volume;
    Com<AudioMeter> meter;
    if (FAILED(session->QueryInterface(IID_AUDIO_SESSION_CONTROL2, control.any())) ||
        FAILED(session->QueryInterface(IID_SIMPLE_AUDIO_VOLUME, volume.any())) ||
        FAILED(session->QueryInterface(IID_AUDIO_METER, meter.any()))) return;

    AudioSessionState state = AudioSessionStateInactive;
    session->GetState(&state);
    if (state == AudioSessionStateExpired) return; // that program has stopped

    MixerApp app = identify(control.pointer);
    for (const VolumeChange& change : changes) {
        if (change.key != app.key) continue;
        volume->SetMasterVolume(change.volume, nullptr);
        if (change.volume > 0) volume->SetMute(FALSE, nullptr);
    }

    BOOL muted = FALSE;
    float peak = 0; // how loud it is at this very moment
    volume->GetMasterVolume(&app.volume);
    volume->GetMute(&muted);
    meter->GetPeakValue(&peak);
    if (muted) app.volume = 0;
    // An app at 0% is silent, but must stay in the list: otherwise you could never
    // turn it up again.
    bool active = state == AudioSessionStateActive;
    app.audible = active && (peak > 0.0005f || app.volume < 0.005f);

    // One program can have several sessions. Show it once.
    for (MixerApp& other : apps) {
        if (other.key != app.key) continue;
        if (app.audible && !other.audible) other.volume = app.volume;
        other.audible = other.audible || app.audible;
        return;
    }
    apps.push_back(app);
}

// Goes through all sound of all speakers and headsets. Sets the volumes you
// changed and collects the current ones.
void readMixer(const std::vector<VolumeChange>& changes, std::vector<MixerApp>& apps) {
    Com<IMMDeviceEnumerator> enumerator;
    Com<IMMDeviceCollection> devices;
    if (FAILED(CoCreateInstance(ID_DEVICE_ENUMERATOR, nullptr, CLSCTX_ALL,
                                IID_DEVICE_ENUMERATOR, enumerator.any())) ||
        FAILED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices.pointer))) return;

    UINT deviceCount = 0;
    devices->GetCount(&deviceCount);
    for (UINT d = 0; d < deviceCount; d++) {
        Com<IMMDevice> device;
        Com<IAudioSessionManager2> manager;
        Com<IAudioSessionEnumerator> sessions;
        if (FAILED(devices->Item(d, &device.pointer)) ||
            FAILED(device->Activate(IID_AUDIO_SESSION_MANAGER2, CLSCTX_ALL, nullptr, manager.any())) ||
            FAILED(manager->GetSessionEnumerator(&sessions.pointer))) continue;

        int sessionCount = 0;
        sessions->GetCount(&sessionCount);
        for (int i = 0; i < sessionCount; i++) {
            Com<IAudioSessionControl> session;
            if (SUCCEEDED(sessions->GetSession(i, &session.pointer))) {
                readSession(session.pointer, changes, apps);
            }
        }
    }
}

// One round of work: apply your changes and, if the mixer is open, report back.
void mixerRound() {
    std::vector<VolumeChange> changes;
    auto* snapshot = new MixerSnapshot;
    AcquireSRWLockExclusive(&g_mixerLock);
    changes.swap(g_volumeChanges);
    snapshot->changesDone = g_changesMade;
    ReleaseSRWLockExclusive(&g_mixerLock);

    readMixer(changes, snapshot->apps);
    if (!PostMessageW(g_window, WM_MIXER, 0, reinterpret_cast<LPARAM>(snapshot))) delete snapshot;
}

DWORD WINAPI mixerThread(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (true) {
        WaitForSingleObject(g_mixerWork, INFINITE); // sleeps while the mixer is closed
        // Switch it off before looking, so that a change made meanwhile isn't missed.
        ResetEvent(g_mixerWork);
        bool open = g_mixerOpen;
        mixerRound();
        if (open) {
            SetEvent(g_mixerWork); // go again; the round after closing is the last
            Sleep(50);
        }
    }
}

// ---------- volume mixer: the window ----------

constexpr int MIXER_WIDTH = 440;
constexpr int MIXER_ROW = 44;       // height of one app
constexpr int MIXER_PADDING = 8;
constexpr int MIXER_MAX_ROWS = 12;
constexpr float MIXER_STEP = 0.05f; // 5% for each step of the scroll wheel

HWND g_mixer = nullptr;
std::vector<MixerApp> g_mixerRows;
RECT g_mixerMonitor = {};
bool g_mixerShown = false;
int g_mixerHover = -1;          // the selected row, or -1
int g_mouseRow = -1;            // the row the mouse is on, or -1
bool g_ctrlSelected = false;    // you selected the row with Ctrl, not with the mouse
bool g_ctrlWasDown = false;
int g_wheelRest = 0;            // some mice scroll in smaller steps
bool g_mouseHidden = false;     // a game has hidden the mouse
int g_pointerY = 0;             // then this is our own invisible mouse
ULONGLONG g_mixerOpenedAt = 0;

int mixerHeight() {
    int rows = g_mixerRows.empty() ? 1 : static_cast<int>(g_mixerRows.size());
    return 2 * MIXER_PADDING + rows * MIXER_ROW;
}

void drawMixer(HDC dc) {
    static HFONT font = CreateFontW(-16, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0,
                                    CLEARTYPE_QUALITY, 0, L"Segoe UI");
    const COLORREF white = RGB(255, 255, 255), green = RGB(30, 215, 96);
    fill(dc, {0, 0, MIXER_WIDTH, mixerHeight()}, RGB(24, 24, 24));
    SetBkMode(dc, TRANSPARENT);
    if (g_mixerRows.empty()) {
        drawText(dc, font, white, L"Nothing is making sound", {0, 0, MIXER_WIDTH, mixerHeight()},
                 DT_CENTER | DT_VCENTER);
        return;
    }

    int y = MIXER_PADDING;
    for (int i = 0; i < static_cast<int>(g_mixerRows.size()); i++, y += MIXER_ROW) {
        const MixerApp& app = g_mixerRows[i];
        const int middle = y + MIXER_ROW / 2;
        if (i == g_mixerHover) fill(dc, {6, y + 2, MIXER_WIDTH - 6, y + MIXER_ROW - 2}, RGB(60, 60, 60));

        HICON icon = app.icon ? app.icon : LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
        DrawIconEx(dc, 16, middle - 12, icon, 24, 24, 0, nullptr, DI_NORMAL);
        drawText(dc, font, white, app.name.c_str(), {52, y, 210, y + MIXER_ROW}, DT_LEFT | DT_VCENTER);

        const int left = 222, right = 374;
        int filled = static_cast<int>((right - left) * app.volume + 0.5f);
        fill(dc, {left, middle - 3, right, middle + 3}, RGB(90, 90, 90));
        fill(dc, {left, middle - 3, left + filled, middle + 3}, green);

        wchar_t percent[16];
        wsprintfW(percent, L"%d%%", static_cast<int>(app.volume * 100 + 0.5f));
        drawText(dc, font, white, percent, {376, y, MIXER_WIDTH - 14, y + MIXER_ROW}, DT_RIGHT | DT_VCENTER);
    }
}

LRESULT CALLBACK mixerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT) {
        paintWindow(window, MIXER_WIDTH, mixerHeight(), drawMixer);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void createMixer(HINSTANCE instance) {
    g_mixer = createTopWindow(instance, L"CToolsMixer", mixerProc, MIXER_WIDTH, MIXER_ROW);
    g_mixerWork = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_mixer || !g_mixerWork) return;
    HANDLE thread = CreateThread(nullptr, 0, mixerThread, nullptr, 0, nullptr);
    if (thread) CloseHandle(thread); // the thread itself keeps running
}

int mixerLeft() { return (g_mixerMonitor.left + g_mixerMonitor.right - MIXER_WIDTH) / 2; }
int mixerTop()  { return g_mixerMonitor.top + 8; }

// Shows the window, or adjusts it to the number of rows.
void showMixer() {
    int height = mixerHeight();
    SetWindowRgn(g_mixer, CreateRoundRectRgn(0, 0, MIXER_WIDTH + 1, height + 1, 16, 16), FALSE);
    SetWindowPos(g_mixer, HWND_TOPMOST, mixerLeft(), mixerTop(), MIXER_WIDTH, height,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(g_mixer, nullptr, FALSE);
    g_mixerShown = true;
}

bool mixerKeyHeld() {
    BYTE key = LOBYTE(g_actions[MIXER_ACTION].keybind);
    // Our hook hides our mouse buttons from Windows, so ask the hook about those.
    return isMouseButton(key) ? g_swallowed[key] : (GetAsyncKeyState(key) & 0x8000) != 0;
}

void openMixer() {
    if (g_mixerOpen || !g_mixer || !g_mixerWork) return;
    g_mixerRows.clear();
    g_mixerShown = false;
    g_mixerHover = -1;
    g_mouseRow = -1;
    g_ctrlSelected = false;
    g_ctrlWasDown = true; // Ctrl is part of the keybind: only count new presses
    g_wheelRest = 0;
    g_mixerOpenedAt = GetTickCount64();

    CURSORINFO cursor = {};
    cursor.cbSize = sizeof(cursor);
    g_mouseHidden = GetCursorInfo(&cursor) && !(cursor.flags & CURSOR_SHOWING);
    g_pointerY = MIXER_PADDING + MIXER_ROW / 2; // starts at the first app

    // The monitor your mouse is on, or the one with the game that has hidden it.
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(g_mouseHidden ? MonitorFromWindow(GetForegroundWindow(), MONITOR_DEFAULTTOPRIMARY)
                                  : MonitorFromPoint(cursor.ptScreenPos, MONITOR_DEFAULTTOPRIMARY), &monitor);
    g_mixerMonitor = monitor.rcMonitor;

    startMouseHook(); // to get the scroll wheel
    g_mixerOpen = true;
    SetEvent(g_mixerWork);
    SetTimer(g_window, MIXER_TIMER, 15, nullptr);
}

void closeMixer() {
    if (!g_mixerOpen) return;
    KillTimer(g_window, MIXER_TIMER);
    g_mixerOpen = false;
    ShowWindow(g_mixer, SW_HIDE);

    bool hookNeeded = false; // are there keybinds with mouse buttons?
    for (WORD keybind : g_mouseBinds) hookNeeded = hookNeeded || keybind != 0;
    if (!hookNeeded) stopMouseHook();
}

void selectRow(int row) {
    if (row == g_mixerHover) return;
    g_mixerHover = row;
    g_wheelRest = 0;
    InvalidateRect(g_mixer, nullptr, FALSE);
}

// Each tap on Ctrl goes to the next app: first, second, ... and then the first again.
void checkCtrl() {
    bool down = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    bool tapped = down && !g_ctrlWasDown;
    g_ctrlWasDown = down;
    if (!tapped || g_mixerRows.empty()) return;
    int next = g_ctrlSelected ? g_mixerHover + 1 : 0;
    g_ctrlSelected = true;
    selectRow(next % static_cast<int>(g_mixerRows.size()));
}

void updateHover() {
    if (g_mouseHidden && g_ctrlSelected) return; // in a game, Ctrl takes over from the mouse
    int x = MIXER_PADDING, y = g_pointerY;
    if (!g_mouseHidden) {
        POINT mouse = {};
        GetCursorPos(&mouse);
        x = mouse.x - mixerLeft();
        y = mouse.y - mixerTop();
    }
    int row = -1;
    if (x >= 0 && x < MIXER_WIDTH && y >= MIXER_PADDING) row = (y - MIXER_PADDING) / MIXER_ROW;
    if (row >= static_cast<int>(g_mixerRows.size())) row = -1;
    if (row == g_mouseRow) return; // the mouse didn't go to another row
    g_mouseRow = row;
    if (row < 0 && g_ctrlSelected) return; // moving away keeps what Ctrl selected
    g_ctrlSelected = false;
    selectRow(row);
}

void mixerTick() { // every 15 ms while the mixer is open
    if (!mixerKeyHeld()) {
        closeMixer();
        return;
    }
    // Give the list a moment before saying that nothing makes sound.
    if (!g_mixerShown && GetTickCount64() - g_mixerOpenedAt >= 300) showMixer();
    if (!g_mixerShown) return;
    updateHover();
    checkCtrl();
}

bool mixerMove(POINT to) {
    if (!g_mixerOpen || !g_mouseHidden || g_ctrlSelected) return false;
    POINT from = {};
    GetPhysicalCursorPos(&from); // where the mouse is before this movement
    int last = mixerHeight() - MIXER_PADDING - 1;
    g_pointerY += to.y - from.y;
    if (g_pointerY < MIXER_PADDING) g_pointerY = MIXER_PADDING;
    if (g_pointerY > last) g_pointerY = last;
    return true;
}

bool mixerWheel(int delta) {
    if (!g_mixerOpen || g_mixerHover < 0 || g_mixerHover >= static_cast<int>(g_mixerRows.size())) return false;
    g_wheelRest += delta;
    int steps = g_wheelRest / WHEEL_DELTA;
    g_wheelRest -= steps * WHEEL_DELTA;
    if (steps == 0) return true;

    MixerApp& app = g_mixerRows[g_mixerHover];
    app.volume += steps * MIXER_STEP;
    if (app.volume < 0.001f) app.volume = 0; // also catches rounding errors
    if (app.volume > 1) app.volume = 1;

    AcquireSRWLockExclusive(&g_mixerLock);
    g_volumeChanges.push_back({app.key, app.volume});
    g_changesMade++;
    ReleaseSRWLockExclusive(&g_mixerLock);
    SetEvent(g_mixerWork);
    InvalidateRect(g_mixer, nullptr, FALSE);
    return true;
}

void mixerArrived(const MixerSnapshot& snapshot) {
    if (!g_mixerOpen) return;
    size_t before = g_mixerRows.size();
    for (const MixerApp& app : snapshot.apps) {
        MixerApp* row = nullptr;
        for (MixerApp& existing : g_mixerRows) {
            if (existing.key == app.key) row = &existing;
        }
        if (row) {
            // Skip a volume from before your last scroll: the bar would jump back.
            if (snapshot.changesDone == g_changesMade) row->volume = app.volume;
        } else if (app.audible && g_mixerRows.size() < MIXER_MAX_ROWS) {
            // New ones go at the bottom, and none leave until you let go of the
            // key. So nothing moves while you are pointing at it.
            g_mixerRows.push_back(app);
        }
    }
    if (g_mixerRows.size() != before) showMixer();
    else if (g_mixerShown) InvalidateRect(g_mixer, nullptr, FALSE);
}

// ---------- opening Spotify first ----------

bool    g_opening = false;
Command g_openCommand = Command::Play; // what to do once Spotify is ready
int     g_openTicks = 0;               // half seconds since we opened it
int     g_nextTry = 0;                 // tick of the next attempt to play
int     g_tries = 0;

void openSpotify(Command command) {
    // "spotify:" is a link that Windows opens with Spotify, wherever it's installed.
    auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) { // that's how ShellExecute reports an error
        MessageBoxW(nullptr, L"Could not open Spotify. Is the desktop app installed?",
                    APP_NAME, MB_OK | MB_ICONWARNING);
        return;
    }
    g_opening = true;
    g_openCommand = command;
    g_openTicks = g_nextTry = g_tries = 0;
    SetTimer(g_window, OPEN_TIMER, 500, nullptr);
}

void stopOpening() {
    g_opening = false;
    KillTimer(g_window, OPEN_TIMER);
}

// Runs every half second. Spotify's window appears before its player is ready,
// so press play, look whether music started, and try again if it didn't.
void continueOpening() {
    if (!g_opening) return; // one last timer message can still be waiting
    g_openTicks++;
    if (g_openTicks > 120) { // give up after a minute
        stopOpening();
        return;
    }
    HWND spotify = findSpotify();
    if (!spotify) return;
    if (g_nextTry == 0) g_nextTry = g_openTicks + 6; // window is there, wait 3 seconds

    if (isPlaying(spotify) && (g_changedAt == 0 || GetTickCount64() - g_changedAt >= 1500)) {
        showOverlay(spotify, g_openCommand == Command::Next || g_openCommand == Command::Previous);
        if (g_openCommand == Command::Next) sendToSpotify(spotify, APPCOMMAND_MEDIA_NEXTTRACK);
        if (g_openCommand == Command::Previous) sendToSpotify(spotify, APPCOMMAND_MEDIA_PREVIOUSTRACK);
        stopOpening();
    } else if (g_openTicks >= g_nextTry) {
        if (g_tries == 5) {
            stopOpening();
            return;
        }
        g_tries++;
        g_nextTry = g_openTicks + 10; // look again for 5 seconds
        setPlaying(spotify, true);
    }
}

void run(Command command) {
    if (g_opening) {
        if (command == Command::Stop) stopOpening(); // changed your mind
        return; // already starting, so extra presses do nothing
    }

    HWND spotify = findSpotify();
    if (!spotify) {
        if (command != Command::Stop) openSpotify(command); // nothing to stop
        return;
    }

    showOverlay(spotify, command == Command::Next || command == Command::Previous);
    switch (command) {
    case Command::Toggle:   setPlaying(spotify, !isPlaying(spotify)); break;
    case Command::Play:     setPlaying(spotify, true);  break;
    case Command::Stop:     setPlaying(spotify, false); break;
    case Command::Next:     sendToSpotify(spotify, APPCOMMAND_MEDIA_NEXTTRACK); break;
    case Command::Previous: sendToSpotify(spotify, APPCOMMAND_MEDIA_PREVIOUSTRACK); break;
    case Command::Mixer:    break; // not for Spotify
    }
}

void pressPending() {
    for (Action& action : g_actions) {
        for (; action.pending > 0; action.pending--) run(action.command);
    }
}

// ---------- screenshots ----------

// This runs on its own thread, because making a PNG can take a moment and the
// main thread must stay fast for the mouse hook.

struct ScreenshotConfig {
    bool enabled;
    std::wstring folder;
};

HWND g_clipboardWindow = nullptr; // made by the screenshot thread
std::wstring g_lastScreenshot;    // opened when you click the notification

bool isFolder(const std::wstring& path) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool makeFolder(const std::wstring& path) {
    if (path.empty()) return false;
    SHCreateDirectoryExW(nullptr, path.c_str(), nullptr); // also makes the folders above it
    return isFolder(path);
}

// Your folder, or Pictures\AutoScreenshots if that's not available (for example
// when the drive isn't connected).
std::wstring screenshotFolder(const std::wstring& wanted) {
    if (makeFolder(wanted)) return wanted;
    wchar_t pictures[MAX_PATH] = L"";
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_MYPICTURES, nullptr, 0, pictures))) return L"";
    std::wstring folder = std::wstring(pictures) + L"\\AutoScreenshots";
    return makeFolder(folder) ? folder : L"";
}

bool findPngEncoder(CLSID& id) {
    UINT count = 0, bytes = 0;
    Gdiplus::GetImageEncodersSize(&count, &bytes);
    if (bytes == 0) return false;
    std::vector<BYTE> buffer(bytes);
    auto* encoders = reinterpret_cast<Gdiplus::ImageCodecInfo*>(buffer.data());
    Gdiplus::GetImageEncoders(count, bytes, encoders);
    for (UINT i = 0; i < count; i++) {
        if (lstrcmpW(encoders[i].MimeType, L"image/png") == 0) {
            id = encoders[i].Clsid;
            return true;
        }
    }
    return false;
}

// A number that is practically unique for the image on the clipboard.
unsigned long long hashClipboardImage() {
    HANDLE data = GetClipboardData(CF_DIB);
    if (!data) return 0;
    SIZE_T size = GlobalSize(data);
    const BYTE* bytes = static_cast<const BYTE*>(GlobalLock(data));
    if (!bytes) return 0;
    unsigned long long hash = 14695981039346656037ULL;
    for (SIZE_T i = 0; i < size; i++) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    GlobalUnlock(data);
    return hash;
}

// Returns the path of the saved file, or an empty text if nothing was saved.
std::wstring saveClipboardImage(HWND window, const std::wstring& wantedFolder, const CLSID& png) {
    if (!IsClipboardFormatAvailable(CF_BITMAP)) return L""; // not an image

    // An image copied from a browser comes with HTML. A screenshot doesn't.
    static UINT html = RegisterClipboardFormatW(L"HTML Format");
    if (IsClipboardFormatAvailable(html)) return L"";

    bool opened = false; // another program may still be using the clipboard
    for (int i = 0; i < 10 && !opened; i++) {
        opened = OpenClipboard(window) != 0;
        if (!opened) Sleep(50);
    }
    if (!opened) return L"";

    // Win+Shift+S puts the same image on the clipboard twice: save it once.
    static unsigned long long lastHash = 0;
    unsigned long long hash = hashClipboardImage();
    std::wstring saved;
    if (hash == 0 || hash != lastHash) {
        std::wstring folder = screenshotFolder(wantedFolder);
        // The clipboard owns this picture, so we must not delete it.
        HBITMAP picture = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        if (picture && !folder.empty()) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t name[80];
            wsprintfW(name, L"\\Screenshot_%04d-%02d-%02d_%02d-%02d-%02d-%03d.png", t.wYear, t.wMonth,
                      t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
            std::wstring path = folder + name;
            Gdiplus::Bitmap image(picture, nullptr);
            if (image.Save(path.c_str(), &png, nullptr) == Gdiplus::Ok) {
                saved = path;
                lastHash = hash;
            }
        }
    }
    CloseClipboard();
    return saved;
}

LRESULT CALLBACK clipboardProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    static ScreenshotConfig config = {false, L""};
    static DWORD lastChange = 0;
    static CLSID png = {};
    static bool havePng = findPngEncoder(png);

    if (message == WM_NEW_CONFIG) {
        auto* received = reinterpret_cast<ScreenshotConfig*>(lParam);
        config = *received;
        delete received;
        return 0;
    }
    if (message == WM_CLIPBOARDUPDATE) {
        DWORD change = GetClipboardSequenceNumber();
        if (!config.enabled || !havePng || change == lastChange) return 0;
        lastChange = change;
        std::wstring path = saveClipboardImage(window, config.folder, png);
        if (!path.empty()) {
            // The main thread shows the notification and deletes the text.
            auto* text = new std::wstring(path);
            if (!PostMessageW(g_window, WM_SAVED, 0, reinterpret_cast<LPARAM>(text))) delete text;
        }
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

DWORD WINAPI screenshotThread(void* readyEvent) {
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok) {
        WNDCLASSW windowClass = {};
        windowClass.lpfnWndProc = clipboardProc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"CToolsClipboard";
        RegisterClassW(&windowClass);
        // HWND_MESSAGE: a window that is never visible and only gets messages.
        HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"", 0, 0, 0, 0, 0,
                                      HWND_MESSAGE, nullptr, windowClass.hInstance, nullptr);
        if (window && AddClipboardFormatListener(window)) g_clipboardWindow = window;
    }
    SetEvent(static_cast<HANDLE>(readyEvent)); // the main thread waits for this
    if (!g_clipboardWindow) return 1;

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) DispatchMessageW(&message);
    return 0;
}

bool startScreenshots() {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return false;
    HANDLE thread = CreateThread(nullptr, 0, screenshotThread, ready, 0, nullptr);
    if (thread) {
        WaitForSingleObject(ready, INFINITE);
        CloseHandle(thread); // the thread itself keeps running
    }
    CloseHandle(ready);
    return g_clipboardWindow != nullptr;
}

void configureScreenshots() {
    if (!g_clipboardWindow) return;
    auto* config = new ScreenshotConfig{g_settings.screenshots, g_settings.folder};
    if (!PostMessageW(g_clipboardWindow, WM_NEW_CONFIG, 0, reinterpret_cast<LPARAM>(config))) {
        delete config;
    }
}

void openScreenshotFolder() {
    std::wstring folder = screenshotFolder(g_settings.folder);
    ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void showLastScreenshot() {
    if (g_lastScreenshot.empty()) return;
    std::wstring arguments = L"/select,\"" + g_lastScreenshot + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
}

// ---------- tray icon ----------

void addTrayIcon() {
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    icon.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    icon.uCallbackMessage = WM_TRAY;
    icon.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
    lstrcpynW(icon.szTip, L"CTools - click for settings", ARRAYSIZE(icon.szTip));
    Shell_NotifyIconW(NIM_ADD, &icon);
}

void removeTrayIcon() {
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &icon);
}

void notifySaved(const std::wstring& path) {
    g_lastScreenshot = path;
    if (!g_settings.notify) return;
    NOTIFYICONDATAW icon = {};
    icon.cbSize = sizeof(icon);
    icon.hWnd = g_window;
    icon.uID = 1;
    icon.uFlags = NIF_INFO;
    icon.dwInfoFlags = NIIF_INFO;
    lstrcpynW(icon.szInfoTitle, L"Screenshot saved", ARRAYSIZE(icon.szInfoTitle));
    lstrcpynW(icon.szInfo, path.c_str(), ARRAYSIZE(icon.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &icon);
}

void showTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, MENU_SETTINGS, L"Settings...");
    AppendMenuW(menu, MF_STRING, MENU_FOLDER, L"Open screenshots folder");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, MENU_QUIT, L"Quit");

    POINT mouse;
    GetCursorPos(&mouse);
    SetForegroundWindow(g_window); // otherwise the menu won't close when you click away
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, mouse.x, mouse.y, 0, g_window, nullptr);
    DestroyMenu(menu);
}

// ---------- the box where you press a keybind ----------

void showKeybind(HWND box, WORD keybind) {
    wchar_t text[100] = L"";
    BYTE key = LOBYTE(keybind);
    BYTE flags = HIBYTE(keybind);

    if (key != 0) {
        if (flags & HOTKEYF_CONTROL) lstrcatW(text, L"Ctrl + ");
        if (flags & HOTKEYF_SHIFT)   lstrcatW(text, L"Shift + ");
        if (flags & HOTKEYF_ALT)     lstrcatW(text, L"Alt + ");

        wchar_t name[50] = L"";
        if (key == VK_MBUTTON)       lstrcpynW(name, L"Middle mouse button", 50);
        else if (key == VK_XBUTTON1) lstrcpynW(name, L"Mouse side button 1", 50);
        else if (key == VK_XBUTTON2) lstrcpynW(name, L"Mouse side button 2", 50);
        else {
            LONG scanCode = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
            if (flags & HOTKEYF_EXT) scanCode |= 1 << 24; // e.g. arrows, not the numpad
            if (GetKeyNameTextW(scanCode, name, 50) == 0) wsprintfW(name, L"Key %d", key);
        }
        lstrcatW(text, name);
    }
    SetWindowTextW(box, text);
}

void chooseKeybind(HWND box, WORD keybind) {
    for (Action& action : g_actions) {
        if (action.keyBox == box) action.chosen = keybind;
    }
    showKeybind(box, keybind);
}

// A normal text box, except that pressing something shows its name.
LRESULT CALLBACK keyBoxProc(HWND box, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: { // SYSKEYDOWN is used when Alt is held
        BYTE key = static_cast<BYTE>(wParam);
        if (key == VK_CONTROL || key == VK_SHIFT || key == VK_MENU ||
            key == VK_LWIN || key == VK_RWIN) return 0; // wait for the real key

        BYTE flags = heldModifiers();
        if (flags == 0 && (key == VK_BACK || key == VK_DELETE)) {
            chooseKeybind(box, 0); // clear the box
            return 0;
        }
        if (lParam & (1 << 24)) flags |= HOTKEYF_EXT;
        chooseKeybind(box, MAKEWORD(key, flags));
        return 0;
    }

    case WM_MBUTTONDOWN:
        SetFocus(box);
        chooseKeybind(box, MAKEWORD(VK_MBUTTON, heldModifiers()));
        return 0;

    case WM_XBUTTONDOWN:
        SetFocus(box);
        chooseKeybind(box, MAKEWORD(HIWORD(wParam) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2,
                                    heldModifiers()));
        return TRUE;

    case WM_LBUTTONDOWN:
        SetFocus(box);
        return 0;

    // Block everything else a text box does with keys and clicks.
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_SYSKEYUP:
    case WM_MBUTTONUP:
    case WM_XBUTTONUP:
    case WM_LBUTTONDBLCLK:
    case WM_CONTEXTMENU:
    case WM_PASTE:
        return 0;
    }
    return CallWindowProcW(g_editProc, box, message, wParam, lParam);
}

// ---------- settings window ----------

HWND g_startupCheck, g_spotifyCheck, g_overlayCheck, g_mixerCheck, g_screenshotsCheck, g_notifyCheck;
HWND g_folderBox;

void setCheck(HWND box, bool on) {
    SendMessageW(box, BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0);
}

bool isChecked(HWND box) {
    return SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void showSettings() {
    closeMixer();
    // Switch the keybinds off meanwhile, so you can press the same keys again.
    unregisterAll();
    for (const Action& action : g_actions) chooseKeybind(action.keyBox, action.keybind);
    setCheck(g_startupCheck, g_settings.startup);
    setCheck(g_spotifyCheck, g_settings.spotify);
    setCheck(g_overlayCheck, g_settings.overlay);
    setCheck(g_mixerCheck, g_settings.mixer);
    setCheck(g_screenshotsCheck, g_settings.screenshots);
    setCheck(g_notifyCheck, g_settings.notify);
    SetWindowTextW(g_folderBox, g_settings.folder.c_str());
    ShowWindow(g_window, SW_SHOWNORMAL);
    SetForegroundWindow(g_window);
    SetFocus(g_actions[0].keyBox);
}

void warn(const wchar_t* text) {
    MessageBoxW(g_window, text, APP_NAME, MB_OK | MB_ICONWARNING);
}

// Same, but names the action it is about and puts the cursor in its box.
void warnAbout(int index, const wchar_t* text) {
    wchar_t message[300];
    wsprintfW(message, L"%s: %s", g_actions[index].label, text);
    warn(message);
    SetFocus(g_actions[index].keyBox);
}

void browseFolder() {
    BROWSEINFOW info = {};
    info.hwndOwner = g_window;
    info.lpszTitle = L"Save screenshots in:";
    info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST chosen = SHBrowseForFolderW(&info);
    if (!chosen) return; // cancelled
    wchar_t path[MAX_PATH] = L"";
    if (SHGetPathFromIDListW(chosen, path)) SetWindowTextW(g_folderBox, path);
    CoTaskMemFree(chosen);
}

// Checks the keybinds of the tools that are on. Shows what's wrong and returns
// false if they can't be used.
bool checkKeybinds(const WORD (&chosen)[ACTION_COUNT], const Settings& settings) {
    bool anySpotify = false;
    for (int i = 0; i < ACTION_COUNT; i++) {
        if (chosen[i] == 0) continue; // empty box: this action gets no keybind
        if (i != MIXER_ACTION) anySpotify = true;
        if (blocksTyping(chosen[i])) {
            warnAbout(i, L"you could no longer use that key or button normally.\n"
                         L"Add Ctrl or Alt, or pick something like F8.");
            return false;
        }
        for (int j = 0; j < i; j++) {
            if (chosen[j] == chosen[i]) {
                warnAbout(i, L"you already use that keybind for something else.");
                return false;
            }
        }
    }
    if (settings.spotify && !anySpotify) {
        warn(L"Click a box and press the key or mouse button you want, or turn the Spotify keybinds off.");
        return false;
    }
    if (settings.mixer && chosen[MIXER_ACTION] == 0) {
        warnAbout(MIXER_ACTION, L"click its box and press Ctrl with the key or mouse button you want to hold, or turn the mixer off.");
        return false;
    }
    if (settings.mixer && !(HIBYTE(chosen[MIXER_ACTION]) & HOTKEYF_CONTROL)) {
        warnAbout(MIXER_ACTION, L"use Ctrl together with another key or mouse button.");
        return false;
    }
    return true;
}

void saveSettings() {
    Settings changed;
    changed.startup     = isChecked(g_startupCheck);
    changed.spotify     = isChecked(g_spotifyCheck);
    changed.overlay     = isChecked(g_overlayCheck);
    changed.mixer       = isChecked(g_mixerCheck);
    changed.screenshots = isChecked(g_screenshotsCheck);
    changed.notify      = isChecked(g_notifyCheck);
    wchar_t folder[MAX_PATH] = L"";
    GetWindowTextW(g_folderBox, folder, MAX_PATH);
    changed.folder = folder;

    WORD active[ACTION_COUNT]; // only the keybinds of tools that are on
    for (int i = 0; i < ACTION_COUNT; i++) {
        active[i] = isTurnedOn(i, changed) ? g_actions[i].chosen : 0;
    }

    // First check everything, so that a mistake changes nothing.
    if (!checkKeybinds(active, changed)) return;
    if (changed.screenshots && !makeFolder(changed.folder)) {
        warn(L"That screenshots folder can't be used. Pick a different one.");
        SetFocus(g_folderBox);
        return;
    }
    int failed = registerAll(active);
    if (failed >= 0) {
        warnAbout(failed, L"another program already uses that keybind. Pick a different one.");
        return;
    }

    g_settings = changed;
    for (Action& action : g_actions) action.keybind = action.chosen;
    ShowWindow(g_window, SW_HIDE);
    configureScreenshots();
    if (!writeSettings()) {
        warn(L"The settings work now, but could not be saved in C:\\ctools\\settings.ini.");
    }
    if (startupEnabled() != g_settings.startup && !setStartup(g_settings.startup)) {
        warn(L"Could not change the startup setting.");
    }
}

// Switches the saved keybinds on, or opens the settings if one is taken.
void activateKeybinds() {
    int failed = registerCurrent();
    if (failed >= 0) {
        showSettings();
        warnAbout(failed, L"another program already uses that keybind. Pick a different one.");
    }
}

void cancelSettings() {
    ShowWindow(g_window, SW_HIDE);
    activateKeybinds();
}

void createControls(HWND window) {
    HINSTANCE instance = GetModuleHandleW(nullptr);
    auto add = [&](const wchar_t* type, const wchar_t* text, DWORD style,
                   int x, int y, int width, int height, int id) {
        HWND control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
                                       x, y, width, height, window,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                       instance, nullptr);
        SendMessageW(control, WM_SETFONT,
                     reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        return control;
    };

    add(L"BUTTON", L"Spotify", BS_GROUPBOX, 10, 8, 320, 252, 0);
    g_spotifyCheck = add(L"BUTTON", L"Use these keybinds", BS_AUTOCHECKBOX | WS_TABSTOP,
                         22, 28, 290, 20, 0);
    add(L"STATIC", L"Click a box, then press a key or mouse button.", 0, 22, 52, 290, 18, 0);
    int y = 72;
    auto addKeyBox = [&](int action, const wchar_t* label, int top) {
        add(L"STATIC", label, 0, 22, top + 4, 90, 18, 0);
        HWND box = add(L"EDIT", L"", WS_BORDER | WS_TABSTOP, 116, top, 200, 24, ID_KEYBOX + action);
        g_editProc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(box, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(keyBoxProc)));
        g_actions[action].keyBox = box;
    };
    for (int i = 0; i < MIXER_ACTION; i++, y += 32) addKeyBox(i, g_actions[i].label, y);
    g_overlayCheck = add(L"BUTTON", L"Show the song on screen", BS_AUTOCHECKBOX | WS_TABSTOP,
                         22, 233, 290, 20, 0);

    add(L"BUTTON", L"Volume mixer", BS_GROUPBOX, 10, 268, 320, 82, 0);
    g_mixerCheck = add(L"BUTTON", L"Hold a key to change the volume of apps",
                       BS_AUTOCHECKBOX | WS_TABSTOP, 22, 288, 290, 20, 0);
    addKeyBox(MIXER_ACTION, L"Ctrl + hold", 314);

    add(L"BUTTON", L"Screenshots", BS_GROUPBOX, 10, 358, 320, 106, 0);
    g_screenshotsCheck = add(L"BUTTON", L"Save screenshots automatically",
                             BS_AUTOCHECKBOX | WS_TABSTOP, 22, 378, 290, 20, 0);
    g_notifyCheck = add(L"BUTTON", L"Show a notification", BS_AUTOCHECKBOX | WS_TABSTOP,
                        22, 402, 290, 20, 0);
    g_folderBox = add(L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 22, 429, 210, 24, 0);
    add(L"BUTTON", L"Browse...", WS_TABSTOP, 240, 428, 76, 26, ID_BROWSE);

    g_startupCheck = add(L"BUTTON", L"Run at startup", BS_AUTOCHECKBOX | WS_TABSTOP,
                         14, 476, 130, 20, 0);
    add(L"BUTTON", L"Save", BS_DEFPUSHBUTTON | WS_TABSTOP, 160, 473, 80, 26, ID_SAVE);
    add(L"BUTTON", L"Cancel", WS_TABSTOP, 250, 473, 80, 26, ID_CANCEL);
}

// ---------- window messages ----------

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == g_taskbarCreated && g_taskbarCreated != 0) {
        addTrayIcon();
        return 0;
    }

    switch (message) {
    case WM_CREATE:
        createControls(window);
        return 0;

    case WM_HOTKEY: { // wParam is the index of the action
        int index = static_cast<int>(wParam);
        if (index < 0 || index >= ACTION_COUNT) return 0;
        if (index == MIXER_ACTION) {
            openMixer();
            return 0;
        }
        g_actions[index].pending++;
        // With Ctrl or Alt still down, Spotify could see "Ctrl+Play" and ignore
        // it. So check every 10 ms and send the command once they are released.
        if (modifierHeld()) SetTimer(window, TIMER_ID, 10, nullptr);
        else pressPending();
        return 0;
    }

    case WM_TIMER:
        if (wParam == OPEN_TIMER) continueOpening();
        else if (wParam == OVERLAY_TIMER) hideOverlay();
        else if (wParam == MIXER_TIMER) mixerTick();
        else if (!modifierHeld()) {
            KillTimer(window, TIMER_ID);
            pressPending();
        }
        return 0;

    case WM_SONG: {
        Song* song = reinterpret_cast<Song*>(lParam);
        songArrived(*song);
        delete song;
        return 0;
    }

    case WM_MIXER: {
        auto* snapshot = reinterpret_cast<MixerSnapshot*>(lParam);
        mixerArrived(*snapshot);
        delete snapshot;
        return 0;
    }

    case WM_SAVED: {
        auto* path = reinterpret_cast<std::wstring*>(lParam);
        notifySaved(*path);
        delete path;
        return 0;
    }

    case WM_TRAY:
        if (LOWORD(lParam) == NIN_BALLOONUSERCLICK) showLastScreenshot();
        if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_RBUTTONUP) showTrayMenu();
        return 0;

    case WM_SHOW_SETTINGS:
        showSettings();
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_SAVE:     saveSettings();   break;
        case ID_CANCEL:   cancelSettings(); break;
        case ID_BROWSE:     browseFolder(); break;
        case MENU_SETTINGS: showSettings(); break;
        case MENU_FOLDER:   openScreenshotFolder(); break;
        case MENU_QUIT:     DestroyWindow(window); break;
        }
        return 0;

    case WM_CLOSE: // the X only hides the window, the program keeps running
        cancelSettings();
        return 0;

    case WM_DESTROY:
        unregisterAll();
        removeTrayIcon();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// ---------- start ----------

int WINAPI WinMain(HINSTANCE instance, HINSTANCE, LPSTR, int) {
    // Only one copy may run. Starting it again just opens the settings window.
    CreateMutexW(nullptr, FALSE, L"CTools_single_instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND running = FindWindowW(L"CToolsWindow", nullptr);
        if (running) {
            DWORD process = 0;
            GetWindowThreadProcessId(running, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(running, WM_SHOW_SETTINGS, 0, 0);
        }
        return 0;
    }

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); // for the "Browse..." window
    replaceOldPrograms();

    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    windowClass.lpszClassName = L"CToolsWindow";
    RegisterClassW(&windowClass);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT size = {0, 0, 340, 510}; // the inside; this adds the title bar and borders
    AdjustWindowRect(&size, style, FALSE);
    g_window = CreateWindowExW(0, windowClass.lpszClassName, APP_NAME,
                               style, CW_USEDEFAULT, CW_USEDEFAULT,
                               size.right - size.left, size.bottom - size.top,
                               nullptr, nullptr, instance, nullptr);
    if (!g_window) return 1;
    addTrayIcon();
    createOverlay(instance);
    createMixer(instance);

    bool firstRun = !settingsFileExists();
    if (firstRun) {
        importMusicKey();
        if (!writeSettings()) warn(L"Could not create C:\\ctools\\settings.ini.");
    } else {
        loadSettings();
    }
    // Done at every start, so it stays right if you move the exe.
    if (g_settings.startup) setStartup(true);

    if (!startScreenshots()) warn(L"Saving screenshots doesn't work right now.");
    configureScreenshots();

    if (firstRun) showSettings();
    else activateKeybinds();

    // GetMessage sleeps until something happens, so this uses no CPU while waiting.
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(g_window, &message)) continue; // Tab, Enter, Escape
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return 0;
}
