#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <string>

#pragma comment(lib, "gdiplus.lib")

// ============================================================
// Compact dark workspace theme
// ============================================================
namespace Theme {
    using Gdiplus::Color;

    // Backgrounds
    inline Color BG_MAIN()      { return Color(24, 27, 31); }       // #181B1F
    inline Color BG_PANEL()     { return Color(31, 35, 40); }       // #1F2328
    inline Color BG_CONTROL()   { return Color(40, 45, 51); }       // #282D33
    inline Color BG_HOVER()     { return Color(50, 57, 65); }       // #323941
    inline Color BG_ACTIVE()    { return Color(59, 68, 78); }       // #3B444E
    inline Color BG_SELECTED()  { return Color(31, 73, 105); }      // #1F4969
    inline Color BG_TITLE()     { return Color(20, 23, 27); }       // #14171B

    // Borders
    inline Color BORDER()       { return Color(61, 68, 76); }       // #3D444C
    inline Color BORDER_HOT()   { return Color(67, 151, 203); }     // #4397CB

    // Neon
    inline Color NEON()         { return Color(67, 151, 203); }    // #4397CB
    inline Color NEON_GLOW(int a) { return Color(a, 0, 168, 255); }

    // Text (avoid TEXT macro conflict from windows.h)
    inline Color CLR_TEXT()     { return Color(221, 226, 231); }
    inline Color CLR_DIM()      { return Color(151, 160, 170); }
    inline Color CLR_GREEN()    { return Color(100, 210, 164); }
    inline Color CLR_RED()      { return Color(241, 104, 104); }
    inline Color CLR_BLUE()     { return Color(105, 185, 235); }
    inline Color CLR_YELLOW()   { return Color(232, 202, 113); }

    // Accent
    inline Color ACCENT()       { return Color(45, 126, 177); }    // #2D7EB1
    inline Color ACCENT_LIGHT() { return Color(91, 180, 231); }    // #5BB4E7

    // Sizes
    constexpr int TITLE_H = 30;
    constexpr int MENU_H = 22;
    constexpr int ROW_H = 18;
    constexpr int BTN_H = 24;
    constexpr int PAD = 6;
}

// ============================================================
// UI Context — tracks input state for immediate-mode widgets
// ============================================================
struct UIContext {
    // Mouse
    POINT mouse = {0, 0};
    bool mouseDown = false;
    bool mousePressed = false;
    bool mouseReleased = false;
    bool mouseDoubleClicked = false;
    bool mouseRightPressed = false;
    int mouseWheel = 0;

    // Keyboard
    wchar_t charInput = 0;
    bool hasCharInput = false;
    int keyCode = 0;
    bool keyPressed = false;
    bool keyCtrl = false;
    bool keyShift = false;

    // Focus (for text inputs)
    int focusId = -1;
    int caretPos = 0;
    int caretAnchor = 0;
    bool caretBlink = true;

    // Rendering
    Gdiplus::Graphics* g = nullptr;
    HWND hwnd = nullptr;
    int width = 0, height = 0;

    // Pending combo (deferred from paint to avoid modal loop during WM_PAINT)
    // Must copy items array since the caller's stack array is gone after paint
    static const int MAX_COMBO_ITEMS = 32;
    int pendingComboId = -1;
    RECT pendingComboRc = {};
    const char* pendingComboItems[MAX_COMBO_ITEMS] = {};
    int pendingComboCount = 0;
    int pendingComboSelected = -1;  // value, not pointer
    int* pendingComboSelectedPtr = nullptr;  // where to write the result

    // Scrollbar drag state
    int scrollDragId = -1;
    int scrollDragOffset = 0;

    bool PtInRect(const RECT& rc) const {
        return mouse.x >= rc.left && mouse.x < rc.right &&
               mouse.y >= rc.top && mouse.y < rc.bottom;
    }
};

// ============================================================
// Widget declarations (immediate-mode, GDI+ rendered)
// ============================================================
namespace UI {

// Primitives
void FillRect(Gdiplus::Graphics* g, const RECT& rc, const Gdiplus::Color& color);
void DrawRect(Gdiplus::Graphics* g, const RECT& rc, const Gdiplus::Color& color, float width = 1.0f);
void DrawRoundedRect(Gdiplus::Graphics* g, int x, int y, int w, int h, int radius,
                     const Gdiplus::Pen& pen, const Gdiplus::Brush* fill = nullptr);
void DrawText(Gdiplus::Graphics* g, int x, int y, const char* text,
              const Gdiplus::Color& color, const Gdiplus::Font* font = nullptr);
void DrawTextW(Gdiplus::Graphics* g, int x, int y, const wchar_t* text,
               const Gdiplus::Color& color, const Gdiplus::Font* font = nullptr);
void MeasureText(Gdiplus::Graphics* g, const char* text,
                 const Gdiplus::Font* font, int* w, int* h);
void DrawNeonBorder(Gdiplus::Graphics* g, int x, int y, int w, int h, const Gdiplus::Color& color);
void DrawSeparator(Gdiplus::Graphics* g, int y, int x1, int x2);
void DrawSectionHeader(Gdiplus::Graphics* g, const RECT& rc, const char* title,
                       const char* detail = nullptr);

// Widgets
bool Button(UIContext& ctx, int id, const RECT& rc, const char* text);
bool Checkbox(UIContext& ctx, int id, const RECT& rc, const char* label, bool* value);
bool TextInput(UIContext& ctx, int id, const RECT& rc, char* buf, int bufSize);
bool ComboBox(UIContext& ctx, int id, const RECT& rc, const char** items, int count, int* selected);
void ProgressBar(UIContext& ctx, const RECT& rc, float progress);
void Label(UIContext& ctx, int x, int y, const char* text, const Gdiplus::Color& color);
bool Scrollbar(UIContext& ctx, int id, const RECT& rc, int thumbH, int total, int visible, int* scrollPos);

// Fonts
void InitFonts();
void CleanupFonts();
void RecreateFonts(int size);
extern Gdiplus::Font* g_font;
extern Gdiplus::Font* g_fontBold;
extern Gdiplus::Font* g_fontSmall;
extern int g_fontSize;

} // namespace UI
