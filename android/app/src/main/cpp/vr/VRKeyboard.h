// ==============================================================================
// VRKeyboard.h - Minecraft-style in-VR on-screen keyboard (laser driven)
// Replaces the unreliable Quest system IME for chat, nicknames and commands.
// Draws its own panel texture; the host composites it as a VR UI quad and
// raycasts the controller against the panel using the same math as VRGuiRaycast.
// ==============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"
#include "../stubs/RealGL.h"
#include "../stubs/VRFont8x8.h"
#include <algorithm>
#include <string>
#include <vector>
#include <cstring>
#include <cmath>
#include <android/log.h>

#define VRKB_LOG(...) __android_log_print(ANDROID_LOG_INFO, "VRKeyboard", __VA_ARGS__)

// What the keyboard is editing. The host polls ConsumeSubmitted/ConsumeCancelled
// and routes the resulting text to chat, nickname entry, commands, etc.
enum VRKeyboardMode {
    VRKB_MODE_HIDDEN = 0,
    VRKB_MODE_CHAT,       // <Enter> sends the line, <Cancel> closes
    VRKB_MODE_NICKNAME,   // <Enter> accepts, <Cancel> cancels
    VRKB_MODE_PLATFORM,   // <Enter> completes a C_4JInput::RequestKeyboard
};

// Key actions
enum {
    VRKB_ACTION_CHAR = 0,
    VRKB_ACTION_SPACE,
    VRKB_ACTION_BACKSPACE,
    VRKB_ACTION_ENTER,
    VRKB_ACTION_SHIFT,
    VRKB_ACTION_CANCEL,
    VRKB_ACTION_NEWLINE,
};

// A single key on the panel.
struct VRKey {
    const char* label;   // cap text ("A", "SPACE", "BACK", ...)
    const char* labelShift; // cap text when shift is active (nullptr = same)
    float width;         // width in units of one normal key
    int   action;        // VRKB_ACTION_*
    char  ch;            // character appended for VRKB_ACTION_CHAR
    char  shiftCh;       // character appended when shift is active (0 = none)
};

class VRKeyboard {
public:
    static VRKeyboard& Instance() {
        static VRKeyboard s;
        return s;
    }

    void Initialize(int texW = 1024, int texH = 512) {
        if (m_initialized) return;
        m_texW = texW;
        m_texH = texH;
        BuildLayout(false);
        m_pixels.assign((size_t)m_texW * m_texH, 0);
        m_initialized = true;
        VRKB_LOG("Initialized %dx%d, %d keys", m_texW, m_texH, (int)m_keys.size());
    }

    bool IsVisible() const { return m_mode != VRKB_MODE_HIDDEN; }
    VRKeyboardMode GetMode() const { return m_mode; }

    // Starts editing. initialText pre-fills the buffer (nickname flow).
    void Show(VRKeyboardMode mode, const std::string& initialText = std::string(), size_t maxLength = MAX_LEN) {
        if (m_hasNewlineKey != (mode == VRKB_MODE_PLATFORM))
            BuildLayout(mode == VRKB_MODE_PLATFORM);
        m_mode = mode;
        m_maxLen = std::max<size_t>(1, std::min(maxLength, MAX_LEN));
        m_buffer = initialText;
        if (m_buffer.size() > m_maxLen) m_buffer.resize(m_maxLen);
        m_shift = false;
        m_selectedKey = m_rows[2]; // home row, first key
        m_hoveredKey[0] = -1;
        m_hoveredKey[1] = -1;
        m_cursorValid[0] = false;
        m_cursorValid[1] = false;
        m_blink = 0;
        m_navCooldown = 0;
        m_prevClick[0] = true;
        m_prevClick[1] = true; // swallow the click that opened us
        m_submitted = false;
        m_cancelled = false;
        m_textChanged = false;
        RebuildTexture();
    }

    void Hide() {
        m_mode = VRKB_MODE_HIDDEN;
        m_cursorValid[0] = false;
        m_cursorValid[1] = false;
    }

    const std::string& GetText() const { return m_buffer; }

    // ---- Result polling (each consumes the flag) ---------------------------
    bool ConsumeSubmitted(std::string& out) {
        if (!m_submitted) return false;
        out = m_buffer;
        m_submitted = false;
        return true;
    }
    bool ConsumeCancelled() {
        if (!m_cancelled) return false;
        m_cancelled = false;
        return true;
    }
    bool ConsumeTextChanged() {
        if (!m_textChanged) return false;
        m_textChanged = false;
        return true;
    }

    // ---- World-space quad --------------------------------------------------
    void UpdateTransform(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp) {
        Vector3 fwd = Vector3(camForward.x, 0.0f, camForward.z);
        if (fwd.LengthSq() < 1e-4f) fwd = Vector3(0.0f, 0.0f, -1.0f);
        fwd = fwd.Normalized();
        const Vector3 up = Vector3(0.0f, 1.0f, 0.0f);
        const Vector3 right = fwd.Cross(up).Normalized();

        // The panel normal faces back toward the player so that a controller ray
        // (which travels forward) gives a negative dot and passes the front
        // check in Raycast(). Using +fwd here made the laser never hit the panel.
        m_normal = fwd * -1.0f;
        m_right = right;
        m_up = up;
        m_center = camPos + fwd * m_distance - up * m_drop;
    }

    // Ray vs panel. u in [0,1] left->right, v in [0,1] top->bottom.
    bool Raycast(const Vector3& rayOrigin, const Vector3& rayDir,
                 float& outU, float& outV, float* outDistance = nullptr) const {
        if (!IsVisible()) return false;
        const float denom = rayDir.Dot(m_normal);
        if (denom > -1e-4f) return false; // only from the front
        const float t = (m_center - rayOrigin).Dot(m_normal) / denom;
        if (t <= 0.0f) return false;

        const Vector3 hit = rayOrigin + rayDir * t;
        const Vector3 rel = hit - m_center;
        const float lx = rel.Dot(m_right);
        const float ly = rel.Dot(m_up);
        const float halfW = m_width * 0.5f;
        const float halfH = m_height * 0.5f;
        if (lx < -halfW || lx > halfW || ly < -halfH || ly > halfH) return false;

        outU = (lx + halfW) / m_width;
        outV = (halfH - ly) / m_height;
        if (outDistance) *outDistance = t;
        return true;
    }

    void SetCursor(int controllerIndex, bool valid, float u, float v) {
        if (controllerIndex < 0 || controllerIndex > 1) return;
        m_cursorValid[controllerIndex] = valid;
        m_cursorU[controllerIndex] = u;
        m_cursorV[controllerIndex] = v;
    }

    // Both controller rays can target keys; the left stick remains available for navigation.
    // Returns true if a key produced an action this frame (host plays SFX).
    bool UpdateInput(float stickX, float stickY, bool leftClickRaw, bool rightClickRaw,
                     bool leftUseSelected, bool rightUseSelected) {
        if (!IsVisible()) return false;
        const bool clickEdge[2] = {
            leftClickRaw && !m_prevClick[0],
            rightClickRaw && !m_prevClick[1]
        };
        m_prevClick[0] = leftClickRaw;
        m_prevClick[1] = rightClickRaw;
        bool didAction = false;

        const int previousHover[2] = {m_hoveredKey[0], m_hoveredKey[1]};
        for (int i = 0; i < 2; ++i)
            m_hoveredKey[i] = m_cursorValid[i] ? HitTestKey(m_cursorU[i], m_cursorV[i]) : -1;
        bool textureChanged = previousHover[0] != m_hoveredKey[0] ||
                              previousHover[1] != m_hoveredKey[1];

        if (m_navCooldown > 0) --m_navCooldown;
        if (m_navCooldown == 0) {
            const int oldSelected = m_selectedKey;
            if (stickX > 0.6f)       { m_selectedKey = MoveCursor(1, 0);  m_navCooldown = 12; }
            else if (stickX < -0.6f) { m_selectedKey = MoveCursor(-1, 0); m_navCooldown = 12; }
            else if (stickY > 0.6f)  { m_selectedKey = MoveCursor(0, -1); m_navCooldown = 12; }
            else if (stickY < -0.6f) { m_selectedKey = MoveCursor(0, 1);  m_navCooldown = 12; }
            textureChanged = textureChanged || oldSelected != m_selectedKey;
        }

        // A click (trigger or A) activates whichever key is targeted: the key
        // under the controller laser if it is aiming at the panel, otherwise the
        // key selected with the left stick. This lets the player type with either
        // the laser or stick+A.
        for (int i = 0; i < 2; ++i) {
            if (!clickEdge[i]) continue;
            const bool useSelected = i == 0 ? leftUseSelected : rightUseSelected;
            const int target = (m_hoveredKey[i] >= 0) ? m_hoveredKey[i] :
                               (useSelected ? m_selectedKey : -1);
            if (target >= 0) {
                ApplyKey(target);
                textureChanged = true;
                didAction = true;
            }
        }
        if (textureChanged && IsVisible()) RebuildTexture();
        return didAction;
    }

    // Host maps the confirm button (A) to "press the highlighted key".
    bool ActivateSelected() {
        if (!IsVisible()) return false;
        const int key = (m_hoveredKey[1] >= 0) ? m_hoveredKey[1] :
                        (m_hoveredKey[0] >= 0) ? m_hoveredKey[0] : m_selectedKey;
        if (key < 0) return false;
        ApplyKey(key);
        if (IsVisible()) RebuildTexture();
        return true;
    }

    // Animates the caret. Safe to call every visible frame.
    void Tick() {
        if (IsVisible() && (++m_blink % 30) == 0) RebuildTexture();
    }

    GLuint GetTexture() const { return m_texture; }
    float  GetWidthMeters()  const { return m_width; }
    float  GetHeightMeters() const { return m_height; }

    // CPU pixel buffer (RGBA, row 0 = top). The launcher composites this into its
    // own UI texture so the keyboard appears as part of the same quad the player
    // sees (an OpenXR quad layer always draws above eye-buffer content, so drawing
    // the keyboard into the eye buffer would leave it behind the launcher).
    int GetTexWidth()  const { return m_texW; }
    int GetTexHeight() const { return m_texH; }
    const uint32_t* GetPixels() const { return m_pixels.data(); }
    uint32_t GetPixelRevision() const { return m_pixelRevision; }

private:
    VRKeyboard() {}

    static constexpr size_t MAX_LEN = 1023;
    static constexpr int ROW_COUNT = 5;

    // A key placed on the panel. x/y/w are in key-units within its row; the row
    // is stretched to the full panel width at draw and hit-test time.
    struct KeyCell {
        int   keyIndex;
        int   row;
        int   col;
        float x;   // left edge, key-units
        float w;   // width, key-units
    };

    // World-space quad
    Vector3 m_center = Vector3(0, 0, -1);
    Vector3 m_normal = Vector3(0, 0, -1);
    Vector3 m_right  = Vector3(1, 0, 0);
    Vector3 m_up     = Vector3(0, 1, 0);
    float m_width    = 0.92f;  // meters
    float m_height   = 0.50f;  // meters
    float m_distance = 1.05f;
    float m_drop     = 0.28f;

    bool  m_initialized = false;
    bool  m_hasNewlineKey = false;
    int   m_texW = 1024, m_texH = 512;
    GLuint m_texture = 0;
    std::vector<uint32_t> m_pixels;
    uint32_t m_pixelRevision = 0;

    VRKeyboardMode m_mode = VRKB_MODE_HIDDEN;
    std::string m_buffer;
    size_t m_maxLen = MAX_LEN;
    bool m_shift = false;
    int  m_selectedKey = -1;
    unsigned int m_blink = 0;
    int  m_navCooldown = 0;
    bool m_prevClick[2] = {false, false};
    bool m_cursorValid[2] = {false, false};
    float m_cursorU[2] = {0.0f, 0.0f};
    float m_cursorV[2] = {0.0f, 0.0f};
    int m_hoveredKey[2] = {-1, -1};

    bool m_submitted = false;
    bool m_cancelled = false;
    bool m_textChanged = false;

    std::vector<VRKey> m_keys;
    std::vector<KeyCell> m_cells;
    int m_rows[ROW_COUNT] = {0, 0, 0, 0, 0};
    int m_rowCount[ROW_COUNT] = {0, 0, 0, 0, 0};
    float m_rowWidth[ROW_COUNT] = {0, 0, 0, 0, 0};

    // ---- Layout ------------------------------------------------------------
    void AddChar(const char* label, const char* labelShift, char c, char sc) {
        m_keys.push_back({label, labelShift, 1.0f, VRKB_ACTION_CHAR, c, sc});
    }
    void AddWide(const char* label, int action, float w) {
        m_keys.push_back({label, nullptr, w, action, 0, 0});
    }

    void BuildLayout(bool withNewline) {
        m_keys.clear();
        m_cells.clear();
        m_hasNewlineKey = withNewline;

        // Row 0: digits + a few symbols
        m_rows[0] = (int)m_keys.size();
        AddChar("1", "!", '1', '!');
        AddChar("2", "@", '2', '@');
        AddChar("3", "#", '3', '#');
        AddChar("4", "$", '4', '$');
        AddChar("5", "%", '5', '%');
        AddChar("6", "^", '6', '^');
        AddChar("7", "&", '7', '&');
        AddChar("8", "*", '8', '*');
        AddChar("9", "(", '9', '(');
        AddChar("0", ")", '0', ')');
        AddChar("-", "_", '-', '_');
        AddChar("=", "+", '=', '+');
        m_rowCount[0] = (int)m_keys.size() - m_rows[0];

        // Row 1: qwertyuiop + [ ]
        m_rows[1] = (int)m_keys.size();
        AddChar("q", nullptr, 'q', 'Q'); AddChar("w", nullptr, 'w', 'W');
        AddChar("e", nullptr, 'e', 'E'); AddChar("r", nullptr, 'r', 'R');
        AddChar("t", nullptr, 't', 'T'); AddChar("y", nullptr, 'y', 'Y');
        AddChar("u", nullptr, 'u', 'U'); AddChar("i", nullptr, 'i', 'I');
        AddChar("o", nullptr, 'o', 'O'); AddChar("p", nullptr, 'p', 'P');
        AddChar("[", "{", '[', '{');
        AddChar("]", "}", ']', '}');
        m_rowCount[1] = (int)m_keys.size() - m_rows[1];

        // Row 2: asdfghjkl + ; ' backslash
        m_rows[2] = (int)m_keys.size();
        AddChar("a", nullptr, 'a', 'A'); AddChar("s", nullptr, 's', 'S');
        AddChar("d", nullptr, 'd', 'D'); AddChar("f", nullptr, 'f', 'F');
        AddChar("g", nullptr, 'g', 'G'); AddChar("h", nullptr, 'h', 'H');
        AddChar("j", nullptr, 'j', 'J'); AddChar("k", nullptr, 'k', 'K');
        AddChar("l", nullptr, 'l', 'L');
        AddChar(";", ":", ';', ':');
        AddChar("'", "\"", '\'', '"');
        AddChar("\\", "|", '\\', '|');
        m_rowCount[2] = (int)m_keys.size() - m_rows[2];

        // Row 3: SHIFT + zxcvbnm + , . /
        m_rows[3] = (int)m_keys.size();
        AddWide("SHIFT", VRKB_ACTION_SHIFT, 1.6f);
        AddChar("z", nullptr, 'z', 'Z'); AddChar("x", nullptr, 'x', 'X');
        AddChar("c", nullptr, 'c', 'C'); AddChar("v", nullptr, 'v', 'V');
        AddChar("b", nullptr, 'b', 'B'); AddChar("n", nullptr, 'n', 'N');
        AddChar("m", nullptr, 'm', 'M');
        AddChar(",", "<", ',', '<');
        AddChar(".", ">", '.', '>');
        AddChar("/", "?", '/', '?');
        m_rowCount[3] = (int)m_keys.size() - m_rows[3];

        // Row 4: SPACE + BACK + ENTER + CANCEL
        m_rows[4] = (int)m_keys.size();
        if (withNewline) {
            AddWide("SPACE", VRKB_ACTION_SPACE, 5.2f);
            AddWide("NL", VRKB_ACTION_NEWLINE, 1.8f);
            AddWide("BACK", VRKB_ACTION_BACKSPACE, 1.6f);
            AddWide("ENTER", VRKB_ACTION_ENTER, 1.6f);
            AddWide("CANCEL", VRKB_ACTION_CANCEL, 1.6f);
        } else {
            AddWide("SPACE", VRKB_ACTION_SPACE, 6.0f);
            AddWide("BACK", VRKB_ACTION_BACKSPACE, 1.8f);
            AddWide("ENTER", VRKB_ACTION_ENTER, 1.8f);
            AddWide("CANCEL", VRKB_ACTION_CANCEL, 1.8f);
        }
        m_rowCount[4] = (int)m_keys.size() - m_rows[4];

        // Place cells. Each row is left-indented so it reads like a keyboard.
        const float gap = 0.06f;
        const float indents[ROW_COUNT] = {0.0f, 0.4f, 0.7f, 1.1f, 0.0f};
        for (int r = 0; r < ROW_COUNT; ++r) {
            float x = indents[r];
            for (int c = 0; c < m_rowCount[r]; ++c) {
                const int ki = m_rows[r] + c;
                const float w = m_keys[ki].width;
                m_cells.push_back({ki, r, c, x, w});
                x += w + gap;
            }
            m_rowWidth[r] = x - gap; // total width incl. indent, excl. trailing gap
        }
    }

    // ---- Hit-testing -------------------------------------------------------
    // Panel (u,v) -> key index or -1. Uses the same row normalisation as drawing.
    int HitTestKey(float u, float v) const {
        if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return -1;
        const int row = RowFromV(v);
        if (row < 0) return -1;
        if (m_rowWidth[row] <= 0.0f) return -1;

        const float px = u * m_rowWidth[row]; // key-units along this row
        for (const KeyCell& c : m_cells) {
            if (c.row != row) continue;
            if (px >= c.x && px <= c.x + c.w) return c.keyIndex;
        }
        return -1;
    }

    // Row index from vertical position. Rows occupy a band with padding.
    int RowFromV(float v) const {
        // Vertical layout: a top text-field band, then equal rows.
        // Keep this in sync with RebuildTexture (FIELD_BAND / total rows).
        const float topBand = FIELD_BAND;
        const float rowsArea = 1.0f - topBand - BOTTOM_BAND;
        if (v < topBand || v > 1.0f - BOTTOM_BAND) return -1;
        const float t = (v - topBand) / rowsArea;
        int row = (int)(t * (float)ROW_COUNT);
        if (row < 0) row = 0;
        if (row >= ROW_COUNT) row = ROW_COUNT - 1;
        return row;
    }

    int MoveCursor(int dx, int dy) {
        int row = 2, col = 0;
        FindKeyRC(m_selectedKey, row, col);
        row = std::max(0, std::min(ROW_COUNT - 1, row + dy));
        col = std::max(0, std::min(m_rowCount[row] - 1, col + dx));
        return m_rows[row] + col;
    }

    bool FindKeyRC(int keyIndex, int& row, int& col) const {
        if (keyIndex < 0) return false;
        for (int r = 0; r < ROW_COUNT; ++r) {
            if (keyIndex >= m_rows[r] && keyIndex < m_rows[r] + m_rowCount[r]) {
                row = r;
                col = keyIndex - m_rows[r];
                return true;
            }
        }
        return false;
    }

    // ---- Editing -----------------------------------------------------------
    void ApplyKey(int keyIndex) {
        if (keyIndex < 0 || keyIndex >= (int)m_keys.size()) return;
        const VRKey& k = m_keys[keyIndex];
        switch (k.action) {
            case VRKB_ACTION_CHAR: {
                char c = k.ch;
                if (m_shift && k.shiftCh) c = k.shiftCh;
                if (m_buffer.size() < m_maxLen) { m_buffer.push_back(c); m_textChanged = true; }
                m_shift = false;
                break;
            }
            case VRKB_ACTION_SPACE:
                if (m_buffer.size() < m_maxLen) { m_buffer.push_back(' '); m_textChanged = true; }
                break;
            case VRKB_ACTION_NEWLINE:
                if (m_buffer.size() < m_maxLen) { m_buffer.push_back('\n'); m_textChanged = true; }
                break;
            case VRKB_ACTION_BACKSPACE:
                if (!m_buffer.empty()) {
                    size_t start = m_buffer.size() - 1;
                    while (start > 0 && (static_cast<unsigned char>(m_buffer[start]) & 0xc0) == 0x80) --start;
                    m_buffer.resize(start);
                    m_textChanged = true;
                }
                break;
            case VRKB_ACTION_SHIFT:
                m_shift = !m_shift;
                break;
            case VRKB_ACTION_ENTER:
                m_submitted = true;
                break;
            case VRKB_ACTION_CANCEL:
                m_cancelled = true;
                break;
        }
    }

    // ---- Texture -----------------------------------------------------------
    static uint32_t Pack(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
    }

    void FillRect(int x, int y, int rw, int rh, uint32_t color) {
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(m_texW, x + rw), y1 = std::min(m_texH, y + rh);
        for (int py = y0; py < y1; ++py)
            std::fill(m_pixels.begin() + (size_t)py * m_texW + x0,
                      m_pixels.begin() + (size_t)py * m_texW + x1, color);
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
        return maxX - minX + 2;
    }

    static int MeasureTextWidth(const char* text, int scale) {
        if (!text || scale <= 0 || !*text) return 0;

        int width = 0;
        for (const unsigned char* p = (const unsigned char*)text; *p; ++p)
            width += GlyphAdvance(*p) * scale;
        return width - scale;
    }

    void DrawText(int x, int y, const char* text, uint32_t color, int scale) {
        if (!text || scale <= 0) return;

        for (const unsigned char* p = (const unsigned char*)text; *p; ++p) {
            int minX, maxX;
            if (GetGlyphBounds(*p, minX, maxX)) {
                const uint8_t* glyph = s_vrFont8x8[*p - 32];
                for (int gy = 0; gy < 8; ++gy) {
                    for (int gx = minX; gx <= maxX; ++gx) {
                        if (glyph[gy] & (0x80 >> gx))
                            FillRect(x + (gx - minX) * scale, y + gy * scale,
                                     scale, scale, color);
                    }
                }
            }
            x += GlyphAdvance(*p) * scale;
        }
    }

    // Fraction of panel height used by the text field + hint (keep in sync with RowFromV).
    static constexpr float FIELD_BAND  = 0.24f;
    static constexpr float BOTTOM_BAND = 0.02f;

    void RebuildTexture() {
        ++m_pixelRevision;
        if (m_texture == 0) {
            RealGLES::GenTextures(1, &m_texture);
            RealGLES::BindTexture(GL_TEXTURE_2D, m_texture);
            RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_texW, m_texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }

        std::fill(m_pixels.begin(), m_pixels.end(), Pack(0, 0, 0, 0));
        FillRect(0, 0, m_texW, m_texH, Pack(24, 24, 24, 235));

        // Border
        const uint32_t edge = Pack(130, 130, 130, 255);
        FillRect(0, 0, m_texW, 4, edge);
        FillRect(0, m_texH - 4, m_texW, 4, edge);
        FillRect(0, 0, 4, m_texH, edge);
        FillRect(m_texW - 4, 0, 4, m_texH, edge);

        // Text field
        const int fieldTop = 16;
        const int fieldH = (int)(FIELD_BAND * m_texH) - 30;
        FillRect(16, fieldTop, m_texW - 32, fieldH, Pack(10, 10, 10, 255));
        FillRect(16, fieldTop, m_texW - 32, 2, Pack(80, 80, 80, 255));

        std::string shown = m_buffer;
        if (shown.size() > 44) shown = shown.substr(shown.size() - 44);
        const bool caret = ((m_blink / 15) & 1) == 0;
        std::string fieldText = shown + (caret ? "_" : " ");
        DrawText(28, fieldTop + fieldH / 2 - 16, fieldText.c_str(), Pack(245, 245, 245, 255), 4);

        const char* hint = (m_mode == VRKB_MODE_NICKNAME)
            ? "ENTER accept   CANCEL back"
            : (m_mode == VRKB_MODE_PLATFORM)
                ? "ENTER accept   NEWLINE line break   CANCEL back"
                : "ENTER send   CANCEL close";
        DrawText(20, fieldTop + fieldH + 6, hint, Pack(150, 150, 150, 255), 2);

        // Keys
        const float rowsArea = 1.0f - FIELD_BAND - BOTTOM_BAND;
        const int keysTopPx = (int)(FIELD_BAND * m_texH);
        const float rowPxH = rowsArea * m_texH / (float)ROW_COUNT;

        for (const KeyCell& c : m_cells) {
            const int r = c.row;
            if (m_rowWidth[r] <= 0.0f) continue;

            const int px = (int)((c.x / m_rowWidth[r]) * (float)m_texW) + 2;
            const int pw = (int)((c.w / m_rowWidth[r]) * (float)m_texW) - 6;
            const int py = keysTopPx + (int)((float)r * rowPxH) + 3;
            const int ph = (int)rowPxH - 6;
            if (pw <= 4 || ph <= 4) continue;

            const bool isSelected = (c.keyIndex == m_selectedKey);
            const bool isHovered  = (c.keyIndex == m_hoveredKey[0] || c.keyIndex == m_hoveredKey[1]);
            const bool shiftKey   = (m_keys[c.keyIndex].action == VRKB_ACTION_SHIFT);
            const bool shiftOn    = shiftKey && m_shift;

            uint32_t fill = Pack(58, 58, 58, 255);
            uint32_t ke   = Pack(115, 115, 115, 255);
            if (isHovered)  { fill = Pack(88, 88, 88, 255);   ke = Pack(170, 170, 170, 255); }
            if (isSelected) { fill = Pack(68, 100, 68, 255);  ke = Pack(130, 205, 130, 255); }
            if (shiftOn)    { fill = Pack(58, 92, 132, 255);  ke = Pack(120, 175, 235, 255); }

            FillRect(px, py, pw, ph, fill);
            FillRect(px, py, pw, 2, ke);
            FillRect(px, py + ph - 2, pw, 2, ke);
            FillRect(px, py, 2, ph, ke);
            FillRect(px + pw - 2, py, 2, ph, ke);

            const VRKey& key = m_keys[c.keyIndex];
            char shiftedLetter[2] = {0, 0};
            const char* label = key.label;
            if (m_shift && key.action == VRKB_ACTION_CHAR) {
                if (key.labelShift) {
                    label = key.labelShift;
                } else if (key.label[0] >= 'a' && key.label[0] <= 'z' && key.label[1] == '\0') {
                    shiftedLetter[0] = (char)(key.label[0] - 'a' + 'A');
                    label = shiftedLetter;
                }
            }
            const int len = (int)strlen(label);
            const int scale = (len <= 1) ? 4 : (len <= 4 ? 3 : 2);
            const int tw = MeasureTextWidth(label, scale);
            const int tx = px + (pw - tw) / 2;
            const int ty = py + (ph - 8 * scale) / 2;
            DrawText(tx, ty, label, Pack(245, 245, 245, 255), scale);
        }

        RealGLES::BindTexture(GL_TEXTURE_2D, m_texture);
        RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m_texW, m_texH, GL_RGBA, GL_UNSIGNED_BYTE, m_pixels.data());
    }
};
