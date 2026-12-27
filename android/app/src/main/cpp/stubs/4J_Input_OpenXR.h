// ==============================================================================
// 4J_Input_OpenXR.h - Bridge mapping Meta Quest Touch Plus Controllers to 4J Input
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include "Common/App_enums.h"
#include <openxr/openxr.h>

void AndroidShowKeyboard(const wchar_t *initialText, UINT maxChars);
void AndroidShowChatKeyboard(const wchar_t *initialText, UINT maxChars);

#define MAP_STYLE_0 0
#define MAP_STYLE_1 1
#define MAP_STYLE_2 2

#define _360_JOY_BUTTON_A           0x00000001
#define _360_JOY_BUTTON_B           0x00000002
#define _360_JOY_BUTTON_X           0x00000004
#define _360_JOY_BUTTON_Y           0x00000008
#define _360_JOY_BUTTON_START       0x00000010
#define _360_JOY_BUTTON_BACK        0x00000020
#define _360_JOY_BUTTON_RB          0x00000040
#define _360_JOY_BUTTON_LB          0x00000080
#define _360_JOY_BUTTON_RTHUMB      0x00000100
#define _360_JOY_BUTTON_LTHUMB      0x00000200
#define _360_JOY_BUTTON_DPAD_UP     0x00000400
#define _360_JOY_BUTTON_DPAD_DOWN   0x00000800
#define _360_JOY_BUTTON_DPAD_LEFT   0x00001000
#define _360_JOY_BUTTON_DPAD_RIGHT  0x00002000
#define _360_JOY_BUTTON_LSTICK_RIGHT 0x00004000
#define _360_JOY_BUTTON_LSTICK_LEFT  0x00008000
#define _360_JOY_BUTTON_RSTICK_DOWN  0x00010000
#define _360_JOY_BUTTON_RSTICK_UP    0x00020000
#define _360_JOY_BUTTON_RSTICK_RIGHT 0x00040000
#define _360_JOY_BUTTON_RSTICK_LEFT  0x00080000
#define _360_JOY_BUTTON_LSTICK_DOWN  0x00100000
#define _360_JOY_BUTTON_LSTICK_UP    0x00200000
#define _360_JOY_BUTTON_RT          0x00400000
#define _360_JOY_BUTTON_LT          0x00800000

#define AXIS_MAP_LX 0
#define AXIS_MAP_LY 1
#define AXIS_MAP_RX 2
#define AXIS_MAP_RY 3

#define TRIGGER_MAP_0 0
#define TRIGGER_MAP_1 1

enum EKeyboardResult
{
    EKeyboard_Pending,
    EKeyboard_Cancelled,
    EKeyboard_ResultAccept,
    EKeyboard_ResultDecline,
};

typedef struct _STRING_VERIFY_RESPONSE
{
    WORD wNumStrings;
    HRESULT *pStringResult;
} STRING_VERIFY_RESPONSE;

class C_4JInput {
public:
    enum EKeyboardMode
    {
        EKeyboardMode_Default,
        EKeyboardMode_Numeric,
        EKeyboardMode_Password,
        EKeyboardMode_Alphabet,
        EKeyboardMode_Full,
        EKeyboardMode_Alphabet_Extended,
        EKeyboardMode_IP_Address,
        EKeyboardMode_Phone
    };

    static C_4JInput& Instance() {
        static C_4JInput s_input;
        return s_input;
    }

    C_4JInput() : m_buttonState(0), m_prevButtonState(0), m_menuDisplayed(false), m_swappedCircleCross(false),
        m_keyboardCallback(nullptr), m_keyboardParam(nullptr), m_keyboardLength(0), m_keyboardMaxChars(0) {
        for (int i = 0; i < 4; ++i) m_axes[i] = 0.0f;
        m_keyboardText[0] = 0;
    }

    void Initialise(int iInputStateC, unsigned char ucMapC, unsigned char ucActionC, unsigned char ucMenuActionC) {}
    void Tick() {}
    void SetDeadzoneAndMovementRange(unsigned int uiDeadzone, unsigned int uiMovementRangeMax) {}
    void SetGameJoypadMaps(unsigned char ucMap, unsigned char ucAction, unsigned int uiActionVal) {}
    unsigned int GetGameJoypadMaps(unsigned char ucMap, unsigned char ucAction) { return 1; }
    void SetJoypadMapVal(int iPad, unsigned char ucMap) {}
    unsigned char GetJoypadMapVal(int iPad) { return 0; }
    void SetJoypadSensitivity(int iPad, float fSensitivity) {}
    DWORD ActionToButtonMask(unsigned char ucAction) const {
        switch (ucAction) {
            case ACTION_MENU_A:
            case ACTION_MENU_OK:
                return _360_JOY_BUTTON_A | _360_JOY_BUTTON_RT;
            case ACTION_MENU_B:
            case ACTION_MENU_CANCEL:
                return _360_JOY_BUTTON_B;
            case ACTION_MENU_X:
                return _360_JOY_BUTTON_X;
            case ACTION_MENU_Y:
                return _360_JOY_BUTTON_Y;
            case ACTION_MENU_UP:
                return _360_JOY_BUTTON_DPAD_UP | _360_JOY_BUTTON_LSTICK_UP;
            case ACTION_MENU_DOWN:
                return _360_JOY_BUTTON_DPAD_DOWN | _360_JOY_BUTTON_LSTICK_DOWN;
            case ACTION_MENU_LEFT:
                return _360_JOY_BUTTON_DPAD_LEFT | _360_JOY_BUTTON_LSTICK_LEFT;
            case ACTION_MENU_RIGHT:
                return _360_JOY_BUTTON_DPAD_RIGHT | _360_JOY_BUTTON_LSTICK_RIGHT;
            case ACTION_MENU_PAGEUP:
            case ACTION_MENU_LEFT_SCROLL:
                return _360_JOY_BUTTON_LB;
            case ACTION_MENU_PAGEDOWN:
            case ACTION_MENU_RIGHT_SCROLL:
                return _360_JOY_BUTTON_RB;
            case ACTION_MENU_STICK_PRESS:
                return _360_JOY_BUTTON_LTHUMB;
            case ACTION_MENU_OTHER_STICK_PRESS:
                return _360_JOY_BUTTON_RTHUMB;
            case ACTION_MENU_PAUSEMENU:
            case MINECRAFT_ACTION_PAUSEMENU:
                return _360_JOY_BUTTON_START;

            case MINECRAFT_ACTION_JUMP:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_A;
            case MINECRAFT_ACTION_ACTION: // Niszczenie / atak (Right Trigger)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_RT;
            case MINECRAFT_ACTION_USE: // Użycie / stawianie (Left Trigger)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_LT;
            case MINECRAFT_ACTION_INVENTORY: // Ekwipunek (przycisk Y)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_Y;
            case MINECRAFT_ACTION_CRAFTING: // Crafting (przycisk X)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_X;
            case MINECRAFT_ACTION_DROP: // Upuszczenie przedmiotu (przycisk B)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_B;
            case MINECRAFT_ACTION_SNEAK_TOGGLE: // Skradanie (wciśnięcie prawego gałki R3)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_RTHUMB;
            case MINECRAFT_ACTION_RENDER_THIRD_PERSON: // Zmiana widoku (wciśnięcie lewej gałki L3)
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_LTHUMB;
            case MINECRAFT_ACTION_LEFT_SCROLL:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_LB;
            case MINECRAFT_ACTION_RIGHT_SCROLL:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_RB;
            case MINECRAFT_ACTION_DPAD_UP:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_DPAD_UP;
            case MINECRAFT_ACTION_DPAD_DOWN:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_DPAD_DOWN;
            case MINECRAFT_ACTION_DPAD_LEFT:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_DPAD_LEFT;
            case MINECRAFT_ACTION_DPAD_RIGHT:
                return m_menuDisplayed ? 0 : _360_JOY_BUTTON_DPAD_RIGHT;
            default:
                return 0;
        }
    }

    bool ButtonPressed(int iPad, unsigned char ucAction = 255) {
        if (iPad != 0) return false;
        if (ucAction == 255) return (m_buttonState != 0) && (m_prevButtonState == 0);
        DWORD mask = ActionToButtonMask(ucAction);
        if (mask == 0) return false;
        return ((m_buttonState & mask) != 0) && ((m_prevButtonState & mask) == 0);
    }
    bool ButtonReleased(int iPad, unsigned char ucAction) {
        if (iPad != 0) return false;
        DWORD mask = ActionToButtonMask(ucAction);
        if (mask == 0) return false;
        return ((m_buttonState & mask) == 0) && ((m_prevButtonState & mask) != 0);
    }
    bool ButtonDown(int iPad, unsigned char ucAction = 255) {
        if (iPad != 0) return false;
        if (ucAction == 255) return (m_buttonState != 0);
        DWORD mask = ActionToButtonMask(ucAction);
        if (mask == 0) return false;
        return (m_buttonState & mask) != 0;
    }
    unsigned int GetValue(int iPad, unsigned char ucAction, bool bRepeat = false) {
        return ButtonDown(iPad, ucAction) ? 1 : 0;
    }
    void SetJoypadStickAxisMap(int iPad, unsigned int uiFrom, unsigned int uiTo) {}
    void SetJoypadStickTriggerMap(int iPad, unsigned int uiFrom, unsigned int uiTo) {}
    void SetKeyRepeatRate(float fRepeatDelaySecs, float fRepeatRateSecs) {}
    void SetDebugSequence(const char *chSequenceA, int (*Func)(LPVOID), LPVOID lpParam) {}
    FLOAT GetIdleSeconds(int iPad) { return 0.0f; }
    bool IsPadConnected(int iPad) { return iPad == 0; }
    void SetCircleCrossSwapped(bool swapped) { m_swappedCircleCross = swapped; }
    bool IsCircleCrossSwapped() { return m_swappedCircleCross; }
    void MapTouchInput(int iPad, unsigned int uiActionVal) {}

    float GetJoypadStick_LX(int iPad, bool bCheckMenuDisplay = true) { return m_axes[AXIS_MAP_LX]; }
    float GetJoypadStick_LY(int iPad, bool bCheckMenuDisplay = true) { return m_axes[AXIS_MAP_LY]; }
    float GetJoypadStick_RX(int iPad, bool bCheckMenuDisplay = true) { return m_axes[AXIS_MAP_RX]; }
    float GetJoypadStick_RY(int iPad, bool bCheckMenuDisplay = true) { return m_axes[AXIS_MAP_RY]; }
    unsigned char GetJoypadLTrigger(int iPad, bool bCheckMenuDisplay = true) { return (m_buttonState & _360_JOY_BUTTON_LT) ? 255 : 0; }
    unsigned char GetJoypadRTrigger(int iPad, bool bCheckMenuDisplay = true) { return (m_buttonState & _360_JOY_BUTTON_RT) ? 255 : 0; }

    void SetMenuDisplayed(int iPad, bool bVal) { m_menuDisplayed = bVal; }
    bool GetMenuDisplayed(int iPad) { return m_menuDisplayed; }

    EKeyboardResult RequestKeyboard(LPCWSTR Title, LPCWSTR Text, DWORD dwPad, UINT uiMaxChars, int (*Func)(LPVOID, const bool), LPVOID lpParam, EKeyboardMode eMode) {
        m_keyboardCallback = Func;
        m_keyboardParam = lpParam;
        m_keyboardLength = 0;
        m_keyboardMaxChars = (uiMaxChars > 0 && uiMaxChars < 1024) ? uiMaxChars : 1023;
        m_keyboardText[0] = 0;
        if (Text) {
            for (const wchar_t *p = Text; *p && m_keyboardLength < m_keyboardMaxChars; ++p) {
                const uint32_t cp = static_cast<uint32_t>(*p);
                if (cp <= 0xffff && !(cp >= 0xd800 && cp <= 0xdfff)) {
                    m_keyboardText[m_keyboardLength++] = static_cast<uint16_t>(cp);
                } else if (cp <= 0x10ffff && m_keyboardLength + 1 < m_keyboardMaxChars) {
                    const uint32_t supplementary = cp - 0x10000;
                    m_keyboardText[m_keyboardLength++] = static_cast<uint16_t>(0xd800 + (supplementary >> 10));
                    m_keyboardText[m_keyboardLength++] = static_cast<uint16_t>(0xdc00 + (supplementary & 0x3ff));
                }
            }
            m_keyboardText[m_keyboardLength] = 0;
        }
        AndroidShowKeyboard(Text ? Text : L"", m_keyboardMaxChars);
        return EKeyboard_Pending;
    }
    void GetText(uint16_t *UTF16String) {
        if (!UTF16String) return;
        for (unsigned int i = 0; i <= m_keyboardLength; ++i)
            UTF16String[i] = m_keyboardText[i];
    }
    unsigned int GetKeyboardLength() const { return m_keyboardLength; }
    unsigned int GetKeyboardMaxChars() const { return m_keyboardMaxChars; }
    bool HasPendingKeyboard() const { return m_keyboardCallback != nullptr; }
    void UpdateKeyboardText(const uint16_t *text, unsigned int length) {
        m_keyboardLength = (length < m_keyboardMaxChars) ? length : m_keyboardMaxChars;
        if (text) {
            for (unsigned int i = 0; i < m_keyboardLength; ++i)
                m_keyboardText[i] = text[i];
        }
        m_keyboardText[m_keyboardLength] = 0;
    }
    void CompleteKeyboard(const uint16_t *text, unsigned int length, bool accepted) {
        UpdateKeyboardText(text, length);
        auto callback = m_keyboardCallback;
        LPVOID parameter = m_keyboardParam;
        m_keyboardCallback = nullptr;
        m_keyboardParam = nullptr;
        if (callback) callback(parameter, accepted);
    }
    bool VerifyStrings(WCHAR **pwStringA, int iStringC, int (*Func)(LPVOID, STRING_VERIFY_RESPONSE *), LPVOID lpParam) { return true; }
    void CancelQueuedVerifyStrings(int (*Func)(LPVOID, STRING_VERIFY_RESPONSE *), LPVOID lpParam) {}
    void CancelAllVerifyInProgress() {}
    bool IsVitaTV() { return false; }

    void UpdateFromOpenXR(DWORD buttons, float lx, float ly, float rx, float ry) {
        m_prevButtonState = m_buttonState;
        m_buttonState = buttons;
        m_axes[AXIS_MAP_LX] = lx;
        m_axes[AXIS_MAP_LY] = ly;
        m_axes[AXIS_MAP_RX] = rx;
        m_axes[AXIS_MAP_RY] = ry;
    }

    bool IsButtonPressed(int iPad, DWORD btn) {
        return (m_buttonState & btn) != 0;
    }

    bool WasButtonPressed(int iPad, DWORD btn) {
        return ((m_buttonState & btn) != 0) && ((m_prevButtonState & btn) == 0);
    }

    float GetAxis(int iPad, int axis) {
        if (axis >= 0 && axis < 4) return m_axes[axis];
        return 0.0f;
    }

private:
    DWORD m_buttonState;
    DWORD m_prevButtonState;
    float m_axes[4];
    bool m_menuDisplayed;
    bool m_swappedCircleCross;
    int (*m_keyboardCallback)(LPVOID, const bool);
    LPVOID m_keyboardParam;
    uint16_t m_keyboardText[1024];
    unsigned int m_keyboardLength;
    unsigned int m_keyboardMaxChars;
};

extern C_4JInput InputManager;
