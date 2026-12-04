// A mod's own pictures on its folder's page (panels.hpp's ModBagPage): a folder of PNGs listed with
// their names, sizes, types and draw offsets; a picture's type and offsets edited over a preview
// (kept in its sidecar, the .json beside its PNG); built into the mod's data\video.bag and video.idx
// (editor/mod_bag.hpp).
#include "gui/panels.hpp"

#include "editor/theme_colours.hpp"
#include "gui/textures.hpp"

#include "common/image.hpp"

#include "noxcore/io/file.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/video/video_bag.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <system_error>

namespace fs = std::filesystem;

namespace videotools::gui {

ModBagPage::~ModBagPage()
{
    dropPreview();
}

void ModBagPage::dropPreview()
{
    if (tex_) {
        destroyTexture(tex_);
        tex_ = nullptr;
    }
    texFor_ = -1;
}

void ModBagPage::readBag()
{
    // (What the mod's data\ holds now: its video.idx's pictures.)
    bagPictures_ = 0;
    bagError_.clear();
    const fs::path idx = nox::findNoCase(mod_ / "data", "video.idx");
    std::error_code ec;
    if (!fs::exists(idx, ec)) {
        return;
    }
    try {
        const auto bytes = nox::readFileBytes(idx);
        bagPictures_ = nox::video::VideoBag(nullptr, bytes).images().size();
    } catch (const std::exception& ex) {
        bagError_ = ex.what();
    }
}

void ModBagPage::scan()
{
    dropPreview();
    frames_.clear();
    edited_.clear();
    error_.clear();
    buildError_.clear();
    warnings_.clear();
    built_.clear();
    selected_ = -1;
    if (folder_.empty()) {
        return;
    }
    try {
        frames_ = editor::scanModBagFolder(folder_);
        edited_.assign(frames_.size(), false);
        selected_ = frames_.empty() ? -1 : 0;
        if (frames_.empty()) {
            error_ = NOX_TR("content.modbag.no_png", "No PNG in this folder.");
        }
    } catch (const std::exception& ex) {
        error_ = ex.what();
    }
}

void ModBagPage::draw(const fs::path& modFolder)
{
    const auto& theme = noxsdl::editor::themeColours();
    const float scale = ws_.session.scale();
    if (modFolder != mod_) {
        mod_ = modFolder;
        std::error_code ec;
        const auto kept = folders_.find(mod_);
        folder_ = kept != folders_.end() ? kept->second : fs::is_directory(mod_ / "pictures", ec) ? mod_ / "pictures" : fs::path();
        scan();
        readBag();
    }
    if (const auto picked = ws_.session.dialogs().take(kDialogModBagFolder)) {
        folder_ = fs::path(reinterpret_cast<const char8_t*>(picked->c_str()));
        folders_[mod_] = folder_;
        scan();
    }
    ImGui::PushID("modbag");
    ImGui::SeparatorText(NOX_TRI("content.modbag.title", "Pictures (data\\video.bag)"));
    if (!bagError_.empty()) {
        ImGui::TextColored(theme.error, "%s", nox::l10n::format(NOX_TR("content.modbag.bag_bad", "data\\video.idx can't be read: {error}"), {{"error", bagError_}}).c_str());
    } else if (bagPictures_ > 0) {
        ImGui::TextUnformatted(nox::l10n::format(NOX_TR("content.modbag.bag_has", "data\\video.bag holds {n} pictures (thing.patch names them mod:<name>)."),
                                                 {{"n", std::to_string(bagPictures_)}})
                                   .c_str());
    } else {
        ImGui::TextDisabled("%s", NOX_TRC("content.modbag.bag_none", "No data\\video.bag yet: build one from a folder of PNGs."));
    }
    ImGui::TextUnformatted(NOX_TRC("content.modbag.folder", "PNG folder:"));
    ImGui::SameLine();
    if (folder_.empty()) {
        ImGui::TextDisabled("%s", NOX_TRC("content.modbag.no_folder", "(none picked)"));
    } else {
        ImGui::TextDisabled("%s", nox::pathUtf8(folder_).c_str());
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(NOX_TRI("content.modbag.pick", "Pick folder..."))) {
        ws_.session.dialogs().request(kDialogModBagFolder, Dialogs::Folder, ws_.session.window(), nox::pathUtf8(folder_.empty() ? mod_ : folder_));
    }
    if (!folder_.empty()) {
        ImGui::SameLine();
        if (ImGui::SmallButton(NOX_TRI("content.modbag.reload", "Read again"))) {
            scan();
        }
    }
    if (!error_.empty()) {
        ImGui::TextColored(theme.error, "%s", error_.c_str());
    }
    if (frames_.empty()) {
        ImGui::PopID();
        return;
    }

    // The frames: name, size, type, offsets (a * for one changed and not saved).
    const float rowH = ImGui::GetTextLineHeightWithSpacing();
    const float listH = std::min<float>(static_cast<float>(frames_.size()) + 1.5f, 10.0f) * rowH;
    if (ImGui::BeginTable("frames", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                          ImVec2(0, listH))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 36 * scale);
        ImGui::TableSetupColumn(NOX_TRC("content.modbag.col_name", "Name (mod:<name>)"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(NOX_TRC("content.modbag.col_size", "Size"), ImGuiTableColumnFlags_WidthFixed, 80 * scale);
        ImGui::TableSetupColumn(NOX_TRC("content.modbag.col_type", "Type"), ImGuiTableColumnFlags_WidthFixed, 140 * scale);
        ImGui::TableSetupColumn(NOX_TRC("content.modbag.col_x", "Offset X"), ImGuiTableColumnFlags_WidthFixed, 60 * scale);
        ImGui::TableSetupColumn(NOX_TRC("content.modbag.col_y", "Offset Y"), ImGuiTableColumnFlags_WidthFixed, 60 * scale);
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(frames_.size()));
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
                const editor::ModBagFrame& f = frames_[static_cast<std::size_t>(i)];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(i);
                if (ImGui::Selectable(std::to_string(i).c_str(), selected_ == i, ImGuiSelectableFlags_SpanAllColumns)) {
                    selected_ = i;
                }
                ImGui::PopID();
                ImGui::TableNextColumn();
                if (!f.error.empty()) {
                    ImGui::TextColored(theme.error, "%s", f.name.c_str());
                } else {
                    ImGui::Text("%s%s", f.name.c_str(), edited_[static_cast<std::size_t>(i)] ? " *" : "");
                }
                ImGui::TableNextColumn();
                ImGui::Text("%d x %d", f.width, f.height);
                ImGui::TableNextColumn();
                ImGui::Text("%d %s", f.type, imageTypeName(f.type));
                ImGui::TableNextColumn();
                ImGui::Text("%d", f.offsetX);
                ImGui::TableNextColumn();
                ImGui::Text("%d", f.offsetY);
            }
        }
        ImGui::EndTable();
    }

    // The picked frame: its preview (the cross: where the thing is; the offsets move the picture
    // from it), its type and offsets.
    if (selected_ >= 0 && selected_ < static_cast<int>(frames_.size())) {
        editor::ModBagFrame& f = frames_[static_cast<std::size_t>(selected_)];
        if (texFor_ != selected_) {
            dropPreview();
            texFor_ = selected_;
            if (f.error.empty()) {
                try {
                    const RgbaImage png = readPng(f.png);
                    tex_ = makeTexture(SDL_GetRenderer(ws_.session.window()), png.rgba, png.width, png.height);
                } catch (const std::exception& ex) {
                    f.error = ex.what();
                }
            }
        }
        const float box = 260 * scale;
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("preview", ImVec2(box, box));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        drawBackground(dl, p0, ImVec2(p0.x + box, p0.y + box), ws_.session.settings().background, scale);
        dl->PushClipRect(p0, ImVec2(p0.x + box, p0.y + box), true);
        const ImVec2 origin(std::floor(p0.x + box / 2), std::floor(p0.y + box / 2));
        const float z = static_cast<float>(zoom_);
        if (tex_) {
            const ImVec2 a(origin.x + static_cast<float>(f.offsetX) * z, origin.y + static_cast<float>(f.offsetY) * z);
            dl->AddImage(texRef(tex_), a, ImVec2(a.x + static_cast<float>(f.width) * z, a.y + static_cast<float>(f.height) * z));
            dl->AddRect(a, ImVec2(a.x + static_cast<float>(f.width) * z, a.y + static_cast<float>(f.height) * z), IM_COL32(255, 255, 255, 60));
        }
        const ImU32 cross = ImGui::GetColorU32(theme.highlight);
        dl->AddLine(ImVec2(origin.x - 12 * scale, origin.y), ImVec2(origin.x + 12 * scale, origin.y), cross, 1.5f);
        dl->AddLine(ImVec2(origin.x, origin.y - 12 * scale), ImVec2(origin.x, origin.y + 12 * scale), cross, 1.5f);
        dl->PopClipRect();
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted(f.name.c_str());
        ImGui::TextDisabled("%s", nox::pathUtf8(f.png.filename()).c_str());
        if (!f.error.empty()) {
            ImGui::TextColored(theme.error, "%s", f.error.c_str());
        }
        bool changed = false;
        ImGui::SetNextItemWidth(160 * scale);
        if (ImGui::BeginCombo(NOX_TRI("content.modbag.type", "Type"), (std::to_string(f.type) + " " + imageTypeName(f.type)).c_str())) {
            for (const int t : editor::kModBagTypes) {
                if (ImGui::Selectable((std::to_string(t) + " " + imageTypeName(t)).c_str(), t == f.type)) {
                    f.type = t;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(120 * scale);
        changed |= ImGui::InputInt(NOX_TRI("content.modbag.offset_x", "Offset X"), &f.offsetX);
        ImGui::SetNextItemWidth(120 * scale);
        changed |= ImGui::InputInt(NOX_TRI("content.modbag.offset_y", "Offset Y"), &f.offsetY);
        f.offsetX = std::clamp(f.offsetX, -4096, 4096);
        f.offsetY = std::clamp(f.offsetY, -4096, 4096);
        if (ImGui::SmallButton(NOX_TRI("content.modbag.centre", "Centre on the cross"))) {
            f.offsetX = -f.width / 2;
            f.offsetY = -f.height / 2;
            changed = true;
        }
        if (changed) {
            edited_[static_cast<std::size_t>(selected_)] = true;
        }
        ImGui::SetNextItemWidth(120 * scale);
        ImGui::SliderInt(NOX_TRI("content.modbag.zoom", "Zoom"), &zoom_, 1, 8);
        ImGui::TextWrapped("%s", NOX_TRC("content.modbag.cross_help", "The cross is where the thing stands: the offsets move the picture from it, "
                                                                      "in the game's pixels."));
        ImGui::EndGroup();
    }

    // Saving the changed offsets into their sidecars; building the mod's data\.
    const auto unsaved = static_cast<std::size_t>(std::ranges::count(edited_, true));
    ImGui::BeginDisabled(unsaved == 0);
    if (ImGui::Button(nox::l10n::format(NOX_TR("content.modbag.save", "Save offsets ({n})"), {{"n", std::to_string(unsaved)}}).append("###save").c_str())) {
        buildError_.clear();
        for (std::size_t i = 0; i < frames_.size(); ++i) {
            if (!edited_[i]) {
                continue;
            }
            try {
                editor::saveModBagSidecar(frames_[i]);
                frames_[i].sidecar = true;
                edited_[i] = false;
            } catch (const std::exception& ex) {
                buildError_ = frames_[i].name + ": " + ex.what();
                break;
            }
        }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", NOX_TRC("content.modbag.save_tip", "Writes each changed picture's type and offsets into the .json beside its PNG\n"
                                                                    "(read again whenever the folder is built)."));
    }
    ImGui::SameLine();
    if (ImGui::Button(NOX_TRI("content.modbag.build", "Build into data\\"))) {
        buildError_.clear();
        warnings_.clear();
        built_.clear();
        try {
            const editor::ModBagResult r = editor::buildModBag(frames_, mod_ / "data", ws_.session.gameDir());
            warnings_ = r.warnings;
            built_ = nox::l10n::format(NOX_TR("content.modbag.built", "Built data\\video.bag and video.idx: {n} pictures in {segments} segments."),
                                       {{"n", std::to_string(r.pictures)}, {"segments", std::to_string(r.segments)}});
            ws_.session.setStatus(built_, mod_ / "data");
        } catch (const std::exception& ex) {
            buildError_ = nox::l10n::format(NOX_TR("content.modbag.build_failed", "Not built: {error}"), {{"error", ex.what()}});
        }
        readBag();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        ImGui::SetTooltip("%s", NOX_TRC("content.modbag.build_tip", "Makes the mod's data\\video.bag and video.idx from these pictures, as they are here\n"
                                                                     "(changed offsets too, saved or not). NoX Core players of client level 18 and above see them."));
    }
    if (!buildError_.empty()) {
        ImGui::TextColored(theme.error, "%s", buildError_.c_str());
    }
    if (!built_.empty()) {
        ImGui::TextColored(theme.ok, "%s", built_.c_str());
    }
    for (const std::string& w : warnings_) {
        ImGui::TextColored(theme.warning, "%s", w.c_str());
    }
    ImGui::PopID();
}

} // namespace videotools::gui
