// =============================================================================
// VRLauncher.h - Pre-game VR setup screen.
// Stands in for Xbox Live / console account services on Android: the player
// picks a nickname here (written into the profile that the 4J engine reads),
// and can import/export worlds to and from external storage. PLAY hands off to
// the original SWF main menu.
// =============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"
#include "../stubs/RealGL.h"
#include "../stubs/IggyStubs.h"
#include "../openxr/OpenXRContext.h"
#include "../audio/VRAudioPlayer.h"
#include "../stubs/VRFont8x8.h"
#include "VRKeyboard.h"
#include <string>
#include <cstring>
#include <vector>
#include <android/log.h>

// Implemented in main.cpp: open a native file/folder picker on the Java side.
void RequestWorldImport();
void RequestWorldExport();

enum VRLauncherState {
    LAUNCHER_ACTIVE,
    LAUNCHER_DONE
};

class VRLauncher {
public:
    static VRLauncher& Instance() {
        static VRLauncher s;
        return s;
    }

    void Initialize() {
        m_state         = LAUNCHER_ACTIVE;
        m_field         = FIELD_NICK;
        m_editingNick   = false;
        m_navCooldown   = m_clickCooldown = 0;
        m_blinkFrame    = 0;
        m_statusText.clear();
        m_statusUntilFrame = 0;
        m_renderedValid = false;
        strncpy(m_nickname, "Player", sizeof(m_nickname) - 1);
        m_nickname[sizeof(m_nickname) - 1] = '\0';
    }

    void InitGPU() {}

    bool IsActive()       const { return m_state == LAUNCHER_ACTIVE; }
    bool IsEditingNick()  const { return m_editingNick; }
    void SetEditingNick(bool v) { m_editingNick = v; }
    void SetNickname(const char* value) {
        if (!value || !*value) return;
        strncpy(m_nickname, value, sizeof(m_nickname) - 1);
        m_nickname[sizeof(m_nickname) - 1] = '\0';
    }
    const char* GetNickname() const { return m_nickname; }

    void Finish() { m_state = LAUNCHER_DONE; }

    // Transient status line shown under the buttons (import/export feedback).
    void SetStatus(const char* text) {
        m_statusText = text ? text : "";
        m_statusUntilFrame = m_frameCounter + 60 * 6; // ~6s at 60fps
    }

    // Cursor set by main.cpp from right-controller raycast.
    void SetCursor(int x, int y, bool clickRaw) {
        m_cursorX     = x;
        m_cursorY     = y;
        m_justClicked = clickRaw && !m_prevClick;
        m_prevClick   = clickRaw;
    }

    bool HandleInput(const ControllerPose& left, const ControllerPose& right) {
        if (m_state != LAUNCHER_ACTIVE) return false;
        if (m_clickCooldown > 0) --m_clickCooldown;
        if (m_navCooldown   > 0) --m_navCooldown;

        // Vertical field navigation on the left stick.
        if (m_navCooldown == 0) {
            if (left.stickY > 0.5f) {
                m_field = (m_field + FIELD_COUNT - 1) % FIELD_COUNT;
                m_navCooldown = 14;
                VRAudioPlayer::Instance().PlaySFX("sound/random/click.m4a", 0.4f, 1.2f);
            } else if (left.stickY < -0.5f) {
                m_field = (m_field + 1) % FIELD_COUNT;
                m_navCooldown = 14;
                VRAudioPlayer::Instance().PlaySFX("sound/random/click.m4a", 0.4f, 1.2f);
            }
        }

        bool clickedControl = false;
        if (m_justClicked && m_cursorX >= 0) {
            const float bW = 1080.f;
            const float bX = (1920.f - bW) * 0.5f;
            auto hit = [&](float y, float h) {
                return m_cursorX >= (int)bX && m_cursorX <= (int)(bX + bW) &&
                       m_cursorY >= (int)y  && m_cursorY <= (int)(y + h);
            };
            if (hit(FIELD_NICK_Y, 132.f))   { m_field = FIELD_NICK;   OnConfirm(); clickedControl = true; }
            if (hit(FIELD_IMPORT_Y, 96.f))  { m_field = FIELD_IMPORT; OnConfirm(); clickedControl = true; }
            if (hit(FIELD_EXPORT_Y, 96.f))  { m_field = FIELD_EXPORT; OnConfirm(); clickedControl = true; }
            if (hit(FIELD_PLAY_Y, 112.f))   { m_field = FIELD_PLAY;   Finish();     clickedControl = true; }
        }

        if (!clickedControl && m_clickCooldown == 0 && (right.trigger > 0.5f || right.buttonA)) {
            OnConfirm();
            m_clickCooldown = 20;
            VRAudioPlayer::Instance().PlaySFX("sound/random/click.m4a", 1.0f, 1.0f);
        }
        return true;
    }

    void RenderToFBO(int w, int h) {
        if (m_state != LAUNCHER_ACTIVE) return;
        ++m_frameCounter;
        auto& bridge = CRIggyVRBridge::Instance();

        if (w <= 0 || h <= 0 || bridge.m_fboTexture == 0) return;
        VRKeyboard& kb = VRKeyboard::Instance();
        const bool showStatus = m_frameCounter < m_statusUntilFrame && !m_statusText.empty();
        if (m_editingNick) ++m_blinkFrame;
        const int blinkPhase = m_editingNick ? (int)((m_blinkFrame / 30) & 1) : -1;
        const bool kbVisible = kb.IsVisible() && kb.GetPixels() != nullptr;
        const uint32_t kbRev = kbVisible ? kb.GetPixelRevision() : 0;

        // Avoid rebuilding and flipping 1920x1080 RGBA every frame when nothing changed.
        if (m_renderedValid &&
            m_renderedW == w && m_renderedH == h &&
            m_renderedField == m_field &&
            m_renderedEditingNick == m_editingNick &&
            m_renderedBlinkPhase == blinkPhase &&
            m_renderedShowStatus == showStatus &&
            m_renderedKbVisible == kbVisible &&
            m_renderedKbRev == kbRev &&
            m_renderedNickname == m_nickname &&
            (!showStatus || m_renderedStatusText == m_statusText)) {
            return;
        }
        m_renderedValid = true;
        m_renderedW = w;
        m_renderedH = h;
        m_renderedField = m_field;
        m_renderedEditingNick = m_editingNick;
        m_renderedBlinkPhase = blinkPhase;
        m_renderedShowStatus = showStatus;
        m_renderedKbVisible = kbVisible;
        m_renderedKbRev = kbRev;
        m_renderedNickname = m_nickname;
        m_renderedStatusText = showStatus ? m_statusText : "";

        m_pixels.assign((size_t)w * (size_t)h, Pack(12, 16, 22, 255));

        const int panelX = (w - 1380) / 2;
        FillRect(0, 0, w, 18, Pack(83, 155, 65, 255), w, h);
        FillRect(panelX, 100, 1380, 150, Pack(28, 36, 46, 255), w, h);
        FillRect(panelX, 100, 12, 150, Pack(83, 155, 65, 255), w, h);
        DrawText(panelX + 54, 124, "MINECRAFT LEGACY EDITION", Pack(245, 247, 240, 255), 4, w, h);
        DrawText(panelX + 58, 196, "CONSOLE EDITION  |  PLAYER SETUP", Pack(166, 181, 193, 255), 2, w, h);

        const int rowX = (w - 1080) / 2;
        DrawRow(rowX, FIELD_NICK_Y, 1080, 132, m_field == FIELD_NICK, "PLAYER NAME", m_nickname, w, h);
        if (m_editingNick && blinkPhase == 0)
            FillRect(rowX + 44 + MeasureTextWidth(m_nickname, 3), FIELD_NICK_Y + 67,
                     4, 34, Pack(246, 219, 91, 255), w, h);

        // World import / export as compact action rows.
        DrawActionRow(rowX, FIELD_IMPORT_Y, 1080, 96, m_field == FIELD_IMPORT,
                      "IMPORT WORLD", "Add a world from a .zip or save folder", w, h);
        DrawActionRow(rowX, FIELD_EXPORT_Y, 1080, 96, m_field == FIELD_EXPORT,
                      "EXPORT WORLD", "Copy the selected world out to storage", w, h);

        const bool playSelected = m_field == FIELD_PLAY;
        FillRect(rowX, FIELD_PLAY_Y, 1080, 112,
            playSelected ? Pack(69, 145, 54, 255) : Pack(38, 49, 59, 255), w, h);
        const int playWidth = MeasureTextWidth("PLAY", 4);
        DrawText(rowX + (1080 - playWidth) / 2, FIELD_PLAY_Y + 34,
                 "PLAY", Pack(255, 255, 255, 255), 4, w, h);

        // Status / hint bar.
        FillRect(0, h - 78, w, 78, Pack(20, 25, 32, 255), w, h);
        const char* hint;
        if (m_field == FIELD_NICK)        hint = m_editingNick ? "TYPE PLAYER NAME  |  ENTER: DONE" : "A: EDIT NAME    LEFT STICK: MOVE    A: SELECT";
        else if (m_field == FIELD_IMPORT) hint = "A: IMPORT A WORLD FROM FILE";
        else if (m_field == FIELD_EXPORT) hint = "A: EXPORT THE MOST RECENT WORLD";
        else                              hint = "A: START GAME";
        DrawText(94, h - 54, showStatus ? m_statusText.c_str() : hint, Pack(175, 188, 198, 255), 2, w, h);

        // Composite the in-VR keyboard on top of the launcher panel when it is
        // visible. Drawn here (not into the eye buffer) so it lives on the same
        // OpenXR quad layer as the rest of the launcher UI.
        if (kbVisible) {
                const int kw = kb.GetTexWidth();
                const int kh = kb.GetTexHeight();
                const int dstW = w * 3 / 4;              // keyboard occupies the lower 3/4 width
                const int dstH = (int)((float)dstW * (float)kh / (float)kw);
                const int dstX = (w - dstW) / 2;
                const int dstY = h - dstH - 12;          // anchored to the bottom edge
                const uint32_t* src = kb.GetPixels();
                for (int y = 0; y < dstH; ++y) {
                    const int sy = (int)((long long)y * kh / dstH);
                    const int py = dstY + y;
                    if (py < 0 || py >= h) continue;
                    for (int x = 0; x < dstW; ++x) {
                        const int sx = (int)((long long)x * kw / dstW);
                        const int px = dstX + x;
                        if (px < 0 || px >= w) continue;
                        const uint32_t s = src[(size_t)sy * kw + sx];
                        const uint8_t sa = (uint8_t)((s >> 24) & 0xff);
                        if (sa == 0) continue;
                        m_pixels[(size_t)py * w + px] = s;
                    }
                }
        }
        m_rgba.resize(m_pixels.size() * 4);
        // OpenXR's GLES layer uses a bottom-left origin; preserve Y and keep X unmirrored.
        for (int y = 0; y < h; ++y) {
            const uint32_t* srcRow = m_pixels.data() + (size_t)(h - 1 - y) * (size_t)w;
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(m_rgba.data()) + (size_t)y * (size_t)w;
            memcpy(dstRow, srcRow, (size_t)w * sizeof(uint32_t));
        }
        glBindTexture(GL_TEXTURE_2D, bridge.m_fboTexture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, m_rgba.data());
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    GLuint GetTexture() const {
        return CRIggyVRBridge::Instance().GetUITexture();
    }

    // Keyboard text entry for the nickname field (driven by VRKeyboard).
    void SetNicknameFull(const std::string& value) {
        SetNickname(value.empty() ? "Player" : value.c_str());
    }

private:
    VRLauncher() { Initialize(); }

    static constexpr int FIELD_NICK   = 0;
    static constexpr int FIELD_IMPORT = 1;
    static constexpr int FIELD_EXPORT = 2;
    static constexpr int FIELD_PLAY   = 3;
    static constexpr int FIELD_COUNT  = 4;

    static constexpr float FIELD_NICK_Y   = 300.f;
    static constexpr float FIELD_IMPORT_Y = 470.f;
    static constexpr float FIELD_EXPORT_Y = 590.f;
    static constexpr float FIELD_PLAY_Y   = 730.f;

    VRLauncherState m_state;
    int  m_field;
    bool m_editingNick;
    int  m_navCooldown, m_clickCooldown;
    char m_nickname[64];
    int  m_cursorX = -1, m_cursorY = -1;
    bool m_justClicked = false, m_prevClick = false;
    unsigned int m_blinkFrame = 0;
    unsigned int m_frameCounter = 0;
    std::string m_statusText;
    unsigned int m_statusUntilFrame = 0;
    std::vector<uint32_t> m_pixels;
    std::vector<uint8_t> m_rgba;
    bool m_renderedValid = false;
    int m_renderedW = 0, m_renderedH = 0, m_renderedField = -1, m_renderedBlinkPhase = -1;
    bool m_renderedEditingNick = false, m_renderedShowStatus = false, m_renderedKbVisible = false;
    uint32_t m_renderedKbRev = 0;
    std::string m_renderedNickname;
    std::string m_renderedStatusText;

    static uint32_t Pack(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
    }
    void FillRect(int x, int y, int rw, int rh, uint32_t color, int w, int h) {
        const int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
        const int x1 = x + rw > w ? w : x + rw, y1 = y + rh > h ? h : y + rh;
        for (int py = y0; py < y1; ++py)
            std::fill(m_pixels.begin() + (size_t)py * w + x0,
                      m_pixels.begin() + (size_t)py * w + x1, color);
    }

    static bool GetGlyphBounds(unsigned char ch, int& minX, int& maxX) {
        if (ch < 32 || ch > 126) return false;

        const uint8_t* glyph = s_vrFont8x8[ch - 32];
        minX = 8;
        maxX = -1;
        for (int gx = 0; gx < 8; ++gx) {
            for (int gy = 0; gy < 8; ++gy) {
                if (glyph[gy] & (0x80 >> gx)) {
                    if (gx < minX) minX = gx;
                    if (gx > maxX) maxX = gx;
                }
            }
        }
        return maxX >= minX;
    }

    static int GlyphAdvance(unsigned char ch) {
        if (ch == ' ') return 4;

        int minX, maxX;
        if (!GetGlyphBounds(ch, minX, maxX)) return 4;
        return maxX - minX + 2; // Ink width plus one pixel between glyphs.
    }

    static int MeasureTextWidth(const char* text, int scale) {
        if (!text || scale <= 0 || !*text) return 0;

        int width = 0;
        for (const unsigned char* p = (const unsigned char*)text; *p; ++p)
            width += GlyphAdvance(*p) * scale;
        return width - scale; // The final glyph has no trailing inter-letter gap.
    }

    void DrawText(int x, int y, const char* text, uint32_t color, int scale, int w, int h) {
        if (!text || scale <= 0) return;

        for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
            int minX, maxX;
            if (GetGlyphBounds(*p, minX, maxX)) {
                const uint8_t* glyph = s_vrFont8x8[*p - 32];
                for (int gy = 0; gy < 8; ++gy) {
                    for (int gx = minX; gx <= maxX; ++gx) {
                        if (glyph[gy] & (0x80 >> gx))
                            FillRect(x + (gx - minX) * scale, y + gy * scale,
                                     scale, scale, color, w, h);
                    }
                }
            }
            x += GlyphAdvance(*p) * scale;
        }
    }
    void DrawRow(int x, int y, int rw, int rh, bool selected, const char* label, const char* value, int w, int h) {
        FillRect(x, y, rw, rh, selected ? Pack(54, 77, 92, 255) : Pack(31, 40, 50, 255), w, h);
        FillRect(x, y, selected ? 8 : 3, rh, selected ? Pack(89, 169, 68, 255) : Pack(53, 66, 76, 255), w, h);
        DrawText(x + 42, y + 20, label, Pack(168, 187, 197, 255), 2, w, h);
        DrawText(x + 42, y + 66, value, selected ? Pack(255, 255, 255, 255) : Pack(224, 229, 230, 255), 3, w, h);
        FillRect(x + rw - 2, y, 2, rh, Pack(65, 79, 89, 255), w, h);
    }
    void DrawActionRow(int x, int y, int rw, int rh, bool selected,
                       const char* label, const char* sub, int w, int h) {
        FillRect(x, y, rw, rh, selected ? Pack(54, 77, 92, 255) : Pack(31, 40, 50, 255), w, h);
        FillRect(x, y, selected ? 8 : 3, rh, selected ? Pack(89, 169, 68, 255) : Pack(53, 66, 76, 255), w, h);
        DrawText(x + 42, y + 16, label, Pack(235, 240, 242, 255), 3, w, h);
        DrawText(x + 42, y + 58, sub, Pack(150, 165, 176, 255), 2, w, h);
        FillRect(x + rw - 2, y, 2, rh, Pack(65, 79, 89, 255), w, h);
    }

    void OnConfirm() {
        switch (m_field) {
            case FIELD_NICK:   m_editingNick = !m_editingNick; break;
            case FIELD_IMPORT: RequestWorldImport(); break;
            case FIELD_EXPORT: RequestWorldExport(); break;
            case FIELD_PLAY:   Finish(); break;
        }
    }
};
