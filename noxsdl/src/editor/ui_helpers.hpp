// Small ImGui pieces the map editor's panels share: the hover help, a wrapping button row, a colour
// from its bytes, an SDL texture as ImGui's texture id, a held number field, and the system file
// dialog's answer kept for the next frame.
#pragma once

#include "editor/file_pick.hpp"
#include "editor/held_edit.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h> // (FocusWindow's RestoreFocusedChild: focusCurrentWindow)

#include <algorithm>
#include <cstdint>
#include <optional>

namespace noxsdl::editor {

/// The last item's tooltip, shown after the hover delay `flags` asks for (nothing for no text).
inline void help(const char* text, ImGuiHoveredFlags flags = ImGuiHoveredFlags_DelayNormal)
{
    if (text && *text && ImGui::IsItemHovered(flags)) {
        ImGui::SetTooltip("%s", text);
    }
}
inline void help(const std::string& text, ImGuiHoveredFlags flags = ImGuiHoveredFlags_DelayNormal)
{
    help(text.c_str(), flags);
}

/// Help shown over a disabled field too: a panel takes these as its own help() with
/// `using editor::disabled_too::help;`.
namespace disabled_too {
inline void help(const char* text)
{
    editor::help(text, ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled);
}
inline void help(const std::string& text)
{
    help(text.c_str());
}
} // namespace disabled_too

/// A property row's label (dim, on the fields' baseline; its help when hovered), the field after it
/// from `fieldX` to the row's end.
inline void labelRow(const char* label, float fieldX, const char* helpText = nullptr, ImGuiHoveredFlags helpFlags = ImGuiHoveredFlags_DelayNormal)
{
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", label);
    help(helpText, helpFlags);
    ImGui::SameLine(fieldX);
    ImGui::SetNextItemWidth(-FLT_MIN);
}

/// SameLine when a button labelled `next` still fits on the line, else the next item starts a new
/// row: a row of buttons wraps in a narrow (docked) panel instead of running off its edge.
inline void flow(const char* next)
{
    const ImGuiStyle& st = ImGui::GetStyle();
    const float w = ImGui::CalcTextSize(next, nullptr, true).x + st.FramePadding.x * 2;
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    if (ImGui::GetItemRectMax().x + st.ItemSpacing.x + w <= right) ImGui::SameLine();
}

/// The window just begun focused as a click on it would: the child that last had the keyboard in it
/// (a code editor) keeps it. A panel bringing itself to the front over a few frames (a docked tab
/// picked once its node is up) uses this, not ImGui::SetNextWindowFocus, which focuses the window
/// itself every time and so takes the keyboard from its code editor after a go-to-line.
inline void focusCurrentWindow()
{
    ImGui::FocusWindow(ImGui::GetCurrentWindow(), ImGuiFocusRequestFlags_RestoreFocusedChild);
}

inline ImU32 col(int r, int g, int b, int a = 255)
{
    return IM_COL32(r, g, b, a);
}

inline ImTextureID texId(SDL_Texture* t)
{
    return static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(t));
}

/// An InputInt (with - / +) whose value is committed as an op (held_edit.hpp's HeldValue): its own
/// count while typed into or held, kept in [lo, hi]; then the value to commit, once. `keepStored`: a
/// stored value out of range is shown as it is till it's changed.
inline std::optional<int> heldInputInt(HeldValue<int>& held, const char* id, int current, int lo, int hi, bool keepStored)
{
    int& v = held.show(current);
    ImGui::InputInt(id, &v);
    if (!keepStored || v != current) v = std::clamp(v, lo, hi);
    return held.after(ImGui::IsItemActive(), ImGui::IsItemDeactivatedAfterEdit(), current);
}

/// The system's file dialog's answer, into the FilePick that asked (file_pick.hpp: it may come from
/// another thread, and after the panel that opened the dialog is gone).
inline void SDLCALL storePickedFile(void* userdata, const char* const* files, int /*filter*/)
{
    FilePick::answer(userdata, files);
}

/// The system's dialog for a file to open (one), its answer for `pick.take()` on a later frame.
/// `filters` must outlive the dialog (a static table).
inline void openFileDialog(FilePick& pick, SDL_Window* window, const SDL_DialogFileFilter* filters, int filterCount,
                           const char* start = nullptr)
{
    SDL_ShowOpenFileDialog(storePickedFile, pick.ask(), window, filters, filterCount, start, false);
}

/// The system's dialog for a file to save as, its answer for `pick.take()` on a later frame.
inline void saveFileDialog(FilePick& pick, SDL_Window* window, const SDL_DialogFileFilter* filters, int filterCount,
                           const char* start = nullptr)
{
    SDL_ShowSaveFileDialog(storePickedFile, pick.ask(), window, filters, filterCount, start);
}

/// The system's dialog for a folder, its answer for `pick.take()` on a later frame.
inline void openFolderDialog(FilePick& pick, SDL_Window* window, const char* start = nullptr)
{
    const auto answered = [](void* userdata, const char* const* folders, int) { FilePick::answer(userdata, folders); };
    SDL_ShowOpenFolderDialog(answered, pick.ask(), window, start, false);
}

} // namespace noxsdl::editor
