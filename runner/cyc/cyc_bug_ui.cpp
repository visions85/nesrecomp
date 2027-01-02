// cyc_bug_ui.cpp - the bug report's text box, over the frozen game (cyc_bug_report.h).
#include "cyc_bug_report.h"
#include "cyc_settings.h"
#include "cyc_state_ui.h"
#include "imgui.h"
#include <SDL.h>
#include <algorithm>
#include <cstdio>
#include <string>

namespace {
bool is_open, wanted, focus, at_end, online_match;
int result, openings;
int *states;
bool *to_send;                   // null: this title has nowhere to send it
char *github;                    // the player's name there, 40 bytes; null with to_send
char text[8192];                 // kept when cancelled: reopening goes on with it
char who[128];                   // the name as it is typed: an address fits too
std::string folder, message;

void take_name() {
    if (!github) return;
    cyc_settings_github_name(who, github, 40);
    std::snprintf(who, sizeof(who), "%s", github);
}
void finish(int how) {
    take_name();                 // remembered either way
    is_open = false;
    result = how;
    message.clear();
#if defined(__ANDROID__)
    SDL_StopTextInput();             // puts the system's keyboard away
#endif
}
bool sending() { return to_send && *to_send; }
void send() {
    char out[1300] = "", err[1400] = "";
    take_name();
    if (cyc_bug_send(text, github, *states, out, sizeof(out), err, sizeof(err))) {
        folder = out;
        text[0] = 0;
        finish(1);
    } else message = std::string("Not saved: ") + err;
}
// a kept draft: go on at its end
int to_end(ImGuiInputTextCallbackData *d) {
    bool *once = static_cast<bool *>(d->UserData);
    if (*once) { d->CursorPos = d->SelectionStart = d->SelectionEnd = d->BufTextLen; *once = false; }
    return 0;
}
void cancel() { cyc_bug_discard(); finish(2); }
}

#if defined(__SWITCH__)
// The system's keyboard, over the whole screen, until it is done: HEAD says what for, TEXT is kept when the player cancels. By the program.
extern "C" bool recomp_switch_keyboard(const char *head, char *text, size_t cap);
static int write_text;                // pictures until it opens for the text
// The field just drawn was touched: write in it. It is a new widget then, which shows what was written.
static void write_here(const char *head, char *to, size_t cap) {
    if (!ImGui::IsItemActivated()) return;
    recomp_switch_keyboard(head, to, cap);
    ++openings;
}
#endif

extern "C" void cyc_bug_ui_request(void) { wanted = true; }
extern "C" bool cyc_bug_ui_take_request(void) { bool w = wanted; wanted = false; return w; }
extern "C" bool cyc_bug_ui_is_open(void) { return is_open; }
extern "C" void cyc_bug_ui_open(int *count, bool *send_too, char *name, bool online) {
    states = count;
    to_send = send_too;
    github = send_too ? name : nullptr;
    std::snprintf(who, sizeof(who), "%s", github ? github : "");
    online_match = online;
    is_open = focus = at_end = true;
    result = 0;
    ++openings;
    message.clear();
#if defined(__SWITCH__)
    write_text = 3;                  // when the box has been on the screen: its keyboard covers it
#else
    SDL_StartTextInput();
#endif
}
extern "C" bool cyc_bug_ui_type(const char *utf8) {
    if (!is_open) return false;
    ImGui::GetIO().AddInputCharactersUTF8(utf8);
    return true;
}
extern "C" int cyc_bug_ui_result(char *out, size_t n) {
    const int r = result;
    result = 0;
    if (r == 1) std::snprintf(out, n, "%s", folder.c_str());
    return r;
}
extern "C" void cyc_bug_ui_event(const void *event) {
    if (!is_open) return;
    const SDL_Event *ev = static_cast<const SDL_Event *>(event);
    if (ev->type == SDL_KEYDOWN && !ev->key.repeat) {
        const auto key = ev->key.keysym.scancode;
        if (key == SDL_SCANCODE_ESCAPE) cancel();
        else if ((key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) &&
                 (ev->key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) send();
    } else if (ev->type == SDL_CONTROLLERBUTTONDOWN) {
        if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_START) send();
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_B) cancel();
#if defined(__SWITCH__)
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_A) write_text = 1;
#endif
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_X && to_send) *to_send = !*to_send;
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) *states = std::max(1, *states - 1);
        else if (ev->cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) *states = std::min(CYC_BUG_STATES_MAX, *states + 1);
    }
}
extern "C" void cyc_bug_ui_render(void) {
    if (!is_open) return;
#if defined(__SWITCH__)
    if (write_text && !--write_text && recomp_switch_keyboard("What went wrong?", text, sizeof(text))) ++openings;
    focus = false;
#endif
    ImFont *font = static_cast<ImFont *>(cyc_state_ui_font());
    if (font) ImGui::PushFont(font);
    const ImGuiViewport *vp = ImGui::GetMainViewport();
#if defined(__ANDROID__) || defined(__SWITCH__)
    const float scale = std::max(1.f, vp->WorkSize.y / 480.f);       // for a finger; at the top, over the system's keyboard
    const float at = 0.f;
#else
    const float scale = std::max(1.f, vp->WorkSize.y / 900.f);       // readable on a 4K screen
    const float at = .5f;
#endif
    const ImVec2 size(std::min(vp->WorkSize.x * .94f, 900.f * scale), std::min(vp->WorkSize.y * .8f, 560.f * scale));
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x / 2, vp->WorkPos.y + vp->WorkSize.y * at),
                            ImGuiCond_Always, ImVec2(.5f, at));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(.055f, .07f, .10f, 1));
    ImGui::Begin("Report a bug", nullptr, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    ImGui::SetWindowFontScale(scale);
    ImGui::TextWrapped(online_match ? "What went wrong? The match goes on behind this box."
                                    : "The game is paused. What went wrong?");
    const float row = ImGui::GetFrameHeightWithSpacing();
    const float below = row * (to_send ? 5.4f : 3.4f) + ImGui::GetTextLineHeightWithSpacing() * ((to_send ? 5.f : 2.f) + (message.empty() ? 0.f : 2.f));
    if (focus) { ImGui::SetKeyboardFocusHere(); focus = false; }
    ImGui::PushID(openings);         // a new widget each time: ImGui keeps an active one's old text
    ImGui::InputTextMultiline("##text", text, sizeof(text), ImVec2(-1, std::max(row * 2, ImGui::GetContentRegionAvail().y - below)),
                              ImGuiInputTextFlags_CallbackAlways, to_end, &at_end);
#if defined(__SWITCH__)
    write_here("What went wrong?", text, sizeof(text));
#endif
    if (github) {
        ImGui::SetNextItemWidth(size.x * .4f);
        ImGui::InputTextWithHint("GitHub username", "optional", who, sizeof(who), ImGuiInputTextFlags_CharsNoBlank);
#if defined(__SWITCH__)
        write_here("GitHub username", who, sizeof(who));
#endif
        if (ImGui::IsItemDeactivated()) take_name();             // shows what goes with the report
        ImGui::TextWrapped("So the developer can find your issue there. It is remembered.");
    }
    ImGui::PopID();
    const int have = std::min(cyc_bug_states_available(), *states);
    ImGui::SetNextItemWidth(size.x * .4f);
    ImGui::SliderInt("save states", states, 1, CYC_BUG_STATES_MAX);
    ImGui::TextWrapped("The last %d save state%s (ten seconds apart) and the picture go with it.", have, have == 1 ? "" : "s");
    if (to_send) {
        ImGui::Checkbox("Send it to the developer", to_send);
        if (*to_send) ImGui::TextWrapped("Your text, %sthe picture, the save states and your settings go there over the internet. "
                                         "A copy stays in the folder bug-reports.", who[0] ? "your GitHub username, " : "");
        else ImGui::TextWrapped("Nothing is sent. The report stays in the folder bug-reports.");
    }
    if (ImGui::Button(sending() ? "Send report" : "Save report", ImVec2(190 * scale, 36 * scale))) send();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120 * scale, 36 * scale))) cancel();
#if defined(__SWITCH__)
    ImGui::TextWrapped("A: write    +: %s    B: cancel%s", sending() ? "send" : "save", to_send ? "    X: send it or not" : "");
#elif !defined(__ANDROID__)
    ImGui::TextWrapped("Ctrl+Enter / Start: %s    Escape / B: cancel%s", sending() ? "send" : "save", to_send ? "    X: send it or not" : "");
#endif
    if (!message.empty()) ImGui::TextWrapped("%s", message.c_str());
    ImGui::End();
    ImGui::PopStyleColor();
    if (font) ImGui::PopFont();
}
