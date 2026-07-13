#pragma once
#include "types.h"
#include "process_manager.h"
#include "disassembler.h"
#include "patch_history.h"
#include "ui.h"
#include <vector>
#include <functional>

class MemoryViewer {
public:
    MemoryViewer();
    ~MemoryViewer();

    void Create(HWND parent, HINSTANCE hInst);
    void Show();
    void Hide();
    bool IsVisible() const { return m_hwnd && IsWindowVisible(m_hwnd); }
    bool IsCreated() const { return m_hwnd != nullptr; }

    void SetProcess(ProcessManager* pm) { if (m_pm != pm) { m_history.Clear(); m_historyPid = 0; } m_pm = pm; }
    void ClearPatchHistory();
    void SetDisassembler(Disassembler* dis) { m_dis = dis; }
    void SetAddToTableCallback(std::function<void(uintptr_t, ValueType)> cb) { m_addToTable = cb; }

    void GoToAddress(uintptr_t addr);
    void ProcessPendingActions();

    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

private:
    HWND m_hwnd = nullptr;
    ProcessManager* m_pm = nullptr;
    Disassembler* m_dis = nullptr;
    std::function<void(uintptr_t, ValueType)> m_addToTable;

    UIContext m_ui;

    uintptr_t m_hexAddr = 0x00400000;
    uintptr_t m_hexScrollBase = 0;  // Base address for the scrollbar window (64KB-aligned)
    uintptr_t m_disasmAddr = 0x00400000;
    char m_addrBuf[32] = "00400000";

    int m_hexLines = 16;
    int m_hexCols = 16;
    std::vector<DisasmInstruction> m_disasmView;
    uintptr_t m_selectedAddr = 0;

    // Inline hex byte editor state
    int m_hexSelLine = -1;
    int m_hexSelCol = -1;
    bool m_hexEditing = false;
    int m_hexNibble = 0; // 0=high nibble, 1=low nibble
    uint8_t m_hexPendingByte = 0;

    bool m_addrBarFocus = false;
    UINT_PTR m_caretTimer = 0;
    bool m_caretBlink = true;

    char m_patchBuf[256] = {};
    bool m_showPatchPopup = false;
    uintptr_t m_patchAddr = 0;
    size_t m_patchMaxLen = 0;

    // AOB Signature maker state
    bool m_showSigMaker = false;
    uintptr_t m_sigAddr = 0;
    static const int MAX_SIG_BYTES = 64;
    uint8_t m_sigBytes[MAX_SIG_BYTES] = {};
    bool m_sigWildcard[MAX_SIG_BYTES] = {};
    int m_sigLen = 16;
    char m_sigOutput[256] = {};

    // Assemble / patch-by-bytes dialog state
    char m_asmBuf[256] = {};
    bool m_showAsmPopup = false;
    uintptr_t m_asmAddr = 0;
    size_t m_asmMaxLen = 0;
    char m_asmError[256] = {};
    char m_asmCurrentInst[128] = {};

    PatchHistory m_history;
    DWORD m_historyPid = 0;
    char m_historyStatus[128] = "Undo/Redo: Ctrl+Z / Ctrl+Y";

    void OnPaint(Gdiplus::Graphics* g, int w, int h);
    void OnMouseDown(int x, int y, bool right, bool dbl);
    void OnMouseWheel(int delta);
    void OnChar(wchar_t ch);
    void OnKeyDown(WPARAM key);

    void RenderAddrBar(Gdiplus::Graphics* g, RECT& rc);
    void RenderDisasm(Gdiplus::Graphics* g, RECT& rc);
    void RenderHex(Gdiplus::Graphics* g, RECT& rc);
    void RenderPatchPopup(Gdiplus::Graphics* g, RECT& rc);
    void RenderSigMaker(Gdiplus::Graphics* g, RECT& rc);
    void RenderAsmPopup(Gdiplus::Graphics* g, RECT& rc);

    void RefreshDisasm();
    void ScrollHex(int lines);
    void ScrollDisasm(int lines);
    void DoNOP(uintptr_t addr, size_t len);
    void DoPatch(uintptr_t addr, const char* hexStr);
    bool ApplyPatch(uintptr_t addr, const uint8_t* replacement, size_t len, const char* label);
    void UndoPatch();
    void RedoPatch();
    void EnsureHistoryTarget();
    void ResetPendingHexNibble();
    void SetHistoryStatus(const char* status);
    void ParseAndGo();
    void ShowContextMenu(int x, int y, uintptr_t addr, bool isDisasm, size_t instSize);

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static const wchar_t* ClassName() { return L"MikuMemViewer"; }
};
