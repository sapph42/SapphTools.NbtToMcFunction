#include <windows.h>
#include <commdlg.h>

#include "converter.hpp"
#include "resource.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace {
// Public Notepad++ plugin ABI, matching the official plugin template.
struct NppData { HWND npp, primaryScintilla, secondaryScintilla; };
struct ShortcutKey;
struct FuncItem {
    wchar_t name[64];
    void (__cdecl *callback)();
    int commandId;
    bool checked;
    ShortcutKey* shortcut;
};
NppData host{};
HINSTANCE module{};

std::wstring readText(HWND dialog, int id) {
    const auto control = GetDlgItem(dialog, id);
    std::wstring value(GetWindowTextLengthW(control) + 1, L'\0');
    value.resize(GetWindowTextW(control, value.data(), static_cast<int>(value.size())));
    return value;
}

std::string readAscii(HWND dialog, int id) {
    const auto wide = readText(dialog, id);
    for (auto character : wide) {
        if (character > 127) throw std::runtime_error("Function, tag and numeric fields require ASCII characters");
    }
    return {wide.begin(), wide.end()};
}

template<class T>
T number(HWND dialog, int id, const char* label) {
    auto value = readAscii(dialog, id);
    T result{};
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size())
        throw std::runtime_error(std::string("Invalid number for ") + label);
    return result;
}

struct DialogState {
    std::string commands;
    std::string defaultName;
};

void chooseFile(HWND dialog, DialogState& state, bool save) {
    std::vector<wchar_t> path(32768);
    if (save) std::copy(state.defaultName.begin(), state.defaultName.end(), path.begin());
    OPENFILENAMEW picker{};
    picker.lStructSize = sizeof(picker);
    picker.hwndOwner = dialog;
    picker.lpstrFilter = save ? L"Minecraft functions (*.mcfunction)\0*.mcfunction\0\0"
                              : L"Minecraft structures (*.nbt)\0*.nbt\0\0";
    picker.lpstrFile = path.data();
    picker.nMaxFile = static_cast<DWORD>(path.size());
    picker.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
        (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save) picker.lpstrDefExt = L"mcfunction";
    if (!(save ? GetSaveFileNameW(&picker) : GetOpenFileNameW(&picker))) {
        if (CommDlgExtendedError()) throw std::runtime_error("Could not open the file dialog");
        return;
    }
    if (!save) {
        SetDlgItemTextW(dialog, IDC_SOURCE, path.data());
        return;
    }
    std::filesystem::path destination(path.data());
    std::error_code comparisonError;
    if (std::filesystem::equivalent(destination, readText(dialog, IDC_SOURCE), comparisonError))
        throw std::runtime_error("Choose an output file other than the input structure");
    std::ofstream file(destination, std::ios::binary);
    file.write(state.commands.data(), static_cast<std::streamsize>(state.commands.size()));
    file.close();
    if (!file) throw std::runtime_error("Could not save the complete function file");
    MessageBoxW(dialog, L"Function saved.", L"Minecraft Animation Tools", MB_OK | MB_ICONINFORMATION);
}

Operation selectedOperation(HWND dialog) {
    return static_cast<Operation>(SendDlgItemMessageW(dialog, IDC_OPERATION, CB_GETCURSEL, 0, 0));
}

Timing selectedTiming(HWND dialog) {
    return static_cast<Timing>(SendDlgItemMessageW(dialog, IDC_TIMING, CB_GETCURSEL, 0, 0));
}

struct Fields {
    bool merge, summon, origin, offset, target, group;
};

Fields fieldsFor(Operation operation) {
    const bool merge = operation == Operation::MergeTranslated || operation == Operation::MergeFixed;
    const bool summon = operation == Operation::SummonTranslated || operation == Operation::SummonPlaced;
    const bool block = operation == Operation::SetBlock || operation == Operation::RemoveBlock;
    return {merge, summon, summon || block || operation == Operation::TeleportOffset,
            merge || operation == Operation::SummonTranslated, operation == Operation::TeleportExact, !block};
}

void updateFields(HWND dialog) {
    const auto fields = fieldsFor(selectedOperation(dialog));
    auto enable = [&](int id, bool enabled) { EnableWindow(GetDlgItem(dialog, id), enabled); };
    for (auto id : {IDC_ORIGIN_X, IDC_ORIGIN_Y, IDC_ORIGIN_Z}) enable(id, fields.origin);
    for (auto id : {IDC_X, IDC_Y, IDC_Z}) enable(id, fields.offset);
    for (auto id : {IDC_TARGET_X, IDC_TARGET_Y, IDC_TARGET_Z}) enable(id, fields.target);
    enable(IDC_TAG, fields.group);
    enable(IDC_SCALE, fields.merge || fields.summon);
    enable(IDC_INTERPOLATION, fields.merge);
    enable(IDC_TELEPORT_DURATION, fields.summon);
    enable(IDC_EXPRESSION, selectedTiming(dialog) == Timing::Custom);
}

void preview(HWND dialog, DialogState& state) {
    Settings settings;
    settings.function = readAscii(dialog, IDC_FUNCTION);
    settings.operation = selectedOperation(dialog);
    settings.timing = selectedTiming(dialog);
    const auto fields = fieldsFor(settings.operation);
    if (fields.group) settings.tag = readAscii(dialog, IDC_TAG);
    if (fields.origin) {
        settings.originX = number<double>(dialog, IDC_ORIGIN_X, "world origin X");
        settings.originY = number<double>(dialog, IDC_ORIGIN_Y, "world origin Y");
        settings.originZ = number<double>(dialog, IDC_ORIGIN_Z, "world origin Z");
    }
    if (fields.offset) {
        settings.x = number<double>(dialog, IDC_X, "translation X");
        settings.y = number<double>(dialog, IDC_Y, "translation Y");
        settings.z = number<double>(dialog, IDC_Z, "translation Z");
    }
    if (fields.target) {
        settings.teleportX = number<double>(dialog, IDC_TARGET_X, "teleport X");
        settings.teleportY = number<double>(dialog, IDC_TARGET_Y, "teleport Y");
        settings.teleportZ = number<double>(dialog, IDC_TARGET_Z, "teleport Z");
    }
    if (fields.merge || fields.summon) settings.scale = number<double>(dialog, IDC_SCALE, "scale");
    if (fields.merge) settings.interpolation = number<int>(dialog, IDC_INTERPOLATION, "interpolation");
    if (fields.summon) settings.teleportDuration = number<int>(dialog, IDC_TELEPORT_DURATION, "teleport duration");
    if (settings.timing == Timing::Custom) settings.expression = readAscii(dialog, IDC_EXPRESSION);

    state.defaultName = outputName(settings.function);
    state.commands = generate(readText(dialog, IDC_SOURCE), settings);
    std::wstring display;
    size_t lineCount = 0;
    for (size_t index = 0; index < state.commands.size(); ++index) {
        char character = state.commands[index];
        if (character == '\n') {
            display += L"\r";
            ++lineCount;
        }
        display += static_cast<wchar_t>(character);
        if (character == '\n' && lineCount == 50 && index + 1 < state.commands.size()) {
            display += L"[Preview shows the first 50 lines. Save As writes the full function.]";
            break;
        }
    }
    SetDlgItemTextW(dialog, IDC_PREVIEW, display.c_str());
    EnableWindow(GetDlgItem(dialog, IDC_SAVE), TRUE);
}

INT_PTR CALLBACK dialogProc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);
        SendDlgItemMessageW(dialog, IDC_FUNCTION, EM_SETLIMITTEXT, 255, 0);
        SetDlgItemTextW(dialog, IDC_FUNCTION, L"minecraft:animate");
        for (auto id : {IDC_X, IDC_Y, IDC_Z, IDC_ORIGIN_X, IDC_ORIGIN_Y, IDC_ORIGIN_Z,
                        IDC_TARGET_X, IDC_TARGET_Y, IDC_TARGET_Z, IDC_TELEPORT_DURATION})
            SetDlgItemTextW(dialog, id, L"0");
        SetDlgItemTextW(dialog, IDC_SCALE, L"1");
        SetDlgItemTextW(dialog, IDC_INTERPOLATION, L"100");
        SendDlgItemMessageW(dialog, IDC_EXPRESSION, EM_SETLIMITTEXT, 256, 0);
        SetDlgItemTextW(dialog, IDC_EXPRESSION, L"floor(sqrt(x*x + y*y + z*z) + random(0, 2))");
        for (auto label : {L"Merge transformations (with block position)", L"Merge transformations (fixed translation)",
                           L"Summon displays (at origin, translated)", L"Summon displays (at block positions)",
                           L"Set blocks", L"Remove blocks", L"Teleport displays (origin plus block position)",
                           L"Teleport displays (exact destination)", L"Kill displays"})
            SendDlgItemMessageW(dialog, IDC_OPERATION, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        for (auto label : {L"Immediate (score 0)", L"Bottom up (sheet default)", L"Top down", L"Radial distance",
                           L"Custom expression", L"No timing"})
            SendDlgItemMessageW(dialog, IDC_TIMING, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        SendDlgItemMessageW(dialog, IDC_OPERATION, CB_SETCURSEL, 0, 0);
        SendDlgItemMessageW(dialog, IDC_TIMING, CB_SETCURSEL, 1, 0);
        updateFields(dialog);
        EnableWindow(GetDlgItem(dialog, IDC_SAVE), FALSE);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& state = *reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    auto id = LOWORD(wparam);
    auto event = HIWORD(wparam);
    if (id == IDCANCEL) {
        EndDialog(dialog, 0);
        return TRUE;
    }
    try {
        if (id == IDC_GENERATE) {
            state.commands.clear();
            SetDlgItemTextW(dialog, IDC_PREVIEW, L"");
            EnableWindow(GetDlgItem(dialog, IDC_SAVE), FALSE);
            preview(dialog, state);
        }
        else if (id == IDC_SAVE && !state.commands.empty()) chooseFile(dialog, state, true);
        else if (id == IDC_BROWSE) chooseFile(dialog, state, false);
        else if ((event == EN_CHANGE && id != IDC_PREVIEW) ||
                 ((id == IDC_TIMING || id == IDC_OPERATION) && event == CBN_SELCHANGE)) {
            if (event == CBN_SELCHANGE) updateFields(dialog);
            if (!state.commands.empty()) {
                state.commands.clear();
                SetDlgItemTextW(dialog, IDC_PREVIEW, L"");
                EnableWindow(GetDlgItem(dialog, IDC_SAVE), FALSE);
            }
        } else return FALSE;
    } catch (const std::exception& error) {
        MessageBoxA(dialog, error.what(), "Minecraft Animation Tools", MB_OK | MB_ICONERROR);
    }
    return TRUE;
}

void __cdecl showDialog() {
    DialogState state;
    if (DialogBoxParamW(module, MAKEINTRESOURCEW(IDD_CONVERT), host.npp, dialogProc,
                        reinterpret_cast<LPARAM>(&state)) == -1)
        MessageBoxW(host.npp, L"Could not open the conversion dialog.", L"Minecraft Animation Tools", MB_OK | MB_ICONERROR);
}

FuncItem commands[] = {{L"Generate MCFunction...", showDialog, 0, false, nullptr}};
}

BOOL APIENTRY DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) module = instance;
    return TRUE;
}

extern "C" {
__declspec(dllexport) void setInfo(NppData info) { host = info; }
__declspec(dllexport) const wchar_t* getName() { return L"Minecraft Animation Tools"; }
__declspec(dllexport) FuncItem* getFuncsArray(int* count) { *count = 1; return commands; }
__declspec(dllexport) void beNotified(void*) {}
__declspec(dllexport) LRESULT messageProc(UINT, WPARAM, LPARAM) { return TRUE; }
__declspec(dllexport) BOOL isUnicode() { return TRUE; }
}
