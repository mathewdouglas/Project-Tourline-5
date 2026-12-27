// Every question, message and long task of the launcher goes through here. While its window is open
// (launcher/ui) they are shown in it, so they work with a controller; without it they are the plain
// Windows dialogs of before (PT5_LAUNCHER_UI=0, the .cmd files, F1 > Game > Mods).
#pragma once
namespace dialogs {
// "Project Tourline 5 - game setup" -> "Game setup"
inline std::wstring topic(const wchar_t* window_title) {
    std::wstring t = window_title ? window_title : L"";
    const auto dash = t.find(L" - ");
    t = dash == std::wstring::npos ? L"Project Tourline 5" : t.substr(dash + 3);
    if (!t.empty()) t[0] = static_cast<wchar_t>(towupper(t[0]));
    return t;
}
// "Label\nWhat it does" -> the row's label and the smaller line under it.
inline ui::Choice choice(int id, const wchar_t* text) {
    const std::wstring t = text ? text : L""; const auto cut = t.find(L'\n');
    return {id, t.substr(0, cut), cut == std::wstring::npos ? L"" : t.substr(cut + 1), L""};
}
}
static HRESULT task_dialog(const TASKDIALOGCONFIG* td, int* button, int* radio, BOOL* verified) {
    if (!ui::is_open()) return TaskDialogIndirect(td, button, radio, verified);
    constexpr int never = 0x7001;
    ui::Question q; q.head = dialogs::topic(td->pszWindowTitle);
    q.title = td->pszMainInstruction ? td->pszMainInstruction : L""; q.text = td->pszContent ? td->pszContent : L"";
    if (td->pszFooter) q.text += L"\n\n" + std::wstring(td->pszFooter);
    const auto add = [&](ui::Choice c, bool chosen) { if (chosen) q.chosen = static_cast<int>(q.choices.size()); q.choices.push_back(std::move(c)); };
    for (UINT i = 0; i < td->cRadioButtons; ++i) add(dialogs::choice(td->pRadioButtons[i].nButtonID, td->pRadioButtons[i].pszButtonText), td->pRadioButtons[i].nButtonID == td->nDefaultRadioButton);
    if (!td->cRadioButtons) for (UINT i = 0; i < td->cButtons; ++i) add(dialogs::choice(td->pButtons[i].nButtonID, td->pButtons[i].pszButtonText), td->pButtons[i].nButtonID == td->nDefaultButton);
    if (td->pszVerificationText && verified) { *verified = FALSE; add({never, td->pszVerificationText, L"", L""}, false); }
    static const struct { int flag, id; const wchar_t* text; } common[] = {{TDCBF_OK_BUTTON, IDOK, L"OK"}, {TDCBF_CANCEL_BUTTON, IDCANCEL, L"Cancel"}, {TDCBF_CLOSE_BUTTON, IDCLOSE, L"Close"}};
    for (const auto& c : common) if (td->dwCommonButtons & c.flag) add({c.id, c.text, L"", L""}, false);
    if (q.choices.empty()) add({IDOK, L"OK", L"", L""}, true);
    q.cancel = IDCANCEL;
    int id = ui::ask(q).id;
    if (id == never) { *verified = TRUE; id = IDCANCEL; }
    if (radio) *radio = 0;
    for (UINT i = 0; i < td->cRadioButtons; ++i) if (id == td->pRadioButtons[i].nButtonID) { if (radio) *radio = id; id = td->cButtons ? td->pButtons[0].nButtonID : IDOK; break; }
    if (button) *button = id;
    return S_OK;
}
static int message_box(const wchar_t* text, const wchar_t* caption, UINT type) {
    if (!ui::is_open()) return MessageBoxW(nullptr, text, caption, type);
    ui::Question q; q.head = dialogs::topic(caption); q.text = text;
    // The first line is the title when it is short enough to be one.
    const auto cut = q.text.find(L"\n\n"); const auto first = q.text.substr(0, cut);
    if (first.size() <= 70 && first.find(L'\n') == std::wstring::npos) {
        q.title = first; q.text = cut == std::wstring::npos ? L"" : q.text.substr(cut + 2);
        if (!q.title.empty() && q.title.back() == L'.') q.title.pop_back();
        if (!q.title.empty() && q.title.back() == L':') q.title.pop_back();
    } else q.title = type & MB_ICONERROR ? L"That did not work" : q.head;
    switch (type & MB_TYPEMASK) {
    case MB_OKCANCEL: q.choices = {{IDOK, L"Yes"}, {IDCANCEL, L"Cancel"}}; q.cancel = IDCANCEL; break;
    case MB_YESNO: q.choices = {{IDYES, L"Yes"}, {IDNO, L"No"}}; q.cancel = IDNO; break;
    case MB_YESNOCANCEL: q.choices = {{IDYES, L"Yes"}, {IDNO, L"No"}, {IDCANCEL, L"Cancel"}}; q.cancel = IDCANCEL; break;
    default: q.choices = {{IDOK, L"OK"}}; q.cancel = IDOK;
    }
    return ui::ask(q).id;
}
