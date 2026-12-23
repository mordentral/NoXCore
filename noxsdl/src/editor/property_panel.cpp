// The map editor's object properties (property_panel.hpp).
#include "editor/property_panel.hpp"

#include "editor/editor_text.hpp"
#include "editor/held_edit.hpp"
#include "editor/map_editor.hpp"
#include "editor/marker_tools.hpp"
#include "editor/name_label.hpp"
#include "editor/object_tools.hpp"
#include "editor/script_panel.hpp"
#include "editor/theme_colours.hpp"
#include "editor/ui_helpers.hpp"

#include "noxcore/mapedit/content.hpp"
#include "noxcore/mapedit/op_label.hpp"
#include "noxcore/mapedit/markers.hpp"
#include "noxcore/mapedit/object_edit.hpp"
#include "noxcore/mapedit/placement.hpp"
#include "noxcore/server/enchant.hpp"
#include "noxcore/strings/l10n.hpp"
#include "noxcore/strings/string_table.hpp"
#include "noxcore/things/object_class.hpp"
#include "noxcore/things/sound_sets.hpp"
#include "noxcore/things/thing_db.hpp"
#include "noxcore/util/text.hpp"

#include <imgui.h>
#include <imgui_internal.h> // (ImGuiItemFlags_MixedValue: the multi-select's mixed checkboxes)

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <sstream>
#include <unordered_map>

namespace me = nox::mapedit;
namespace ol = nox::mapedit::oplabels;
namespace xf = nox::map::xfer;

namespace noxsdl {

namespace {

using ObjId = me::ObjId;
using K = me::FieldKind;
using editor::col;
using editor::hexText;
using nox::util::lowered;

constexpr float kPi = std::numbers::pi_v<float>;

using editor::disabled_too::help; // (help shown over a disabled field too)

/// A colour picker committed once, when its picking ends (held_edit.hpp's PickedColour, as
/// MarkerTools::colourField). Whether `out` is a new colour.
bool colourPick(const char* id, std::array<std::uint8_t, 3> current, std::array<std::uint8_t, 3>& out, ImGuiColorEditFlags flags)
{
    static std::unordered_map<ImGuiID, editor::PickedColour> picks;
    editor::PickedColour& p = picks[ImGui::GetID(id)];
    const bool changed = ImGui::ColorEdit3(id, p.show(current).data(), flags | ImGuiColorEditFlags_Uint8);
    const auto picked = p.after(changed, !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left), current);
    if (picked) out = *picked;
    return picked.has_value();
}

/// A dial (the sentry's beam, a door's leaf): a needle dragged round, the mouse's angle snapped to
/// `step` radians (with Ctrl to `ctrlStep`; 0: free). `angle` (radians, 0 east, a quarter turn
/// south: the world's y grows down) is the needle shown (none when `needle` is false); while it's
/// dragged, the dragged angle. True when let go, the angle to set in `angle`. `ticks` marks round
/// the rim.
bool dial(float r, float& angle, bool needle, float step, float ctrlStep, int ticks)
{
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##dial", ImVec2(r * 2 + 4, r * 2 + 4));
    const ImVec2 c(at.x + r + 2, at.y + r + 2);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(c, r, col(30, 30, 36));
    dl->AddCircle(c, r, col(140, 140, 150), 0, 1.5f);
    for (int k = 0; k < ticks; ++k) {
        const float a = static_cast<float>(k) * 2 * kPi / static_cast<float>(ticks);
        dl->AddLine(ImVec2(c.x + std::cos(a) * (r - 4), c.y + std::sin(a) * (r - 4)), ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r), col(140, 140, 150));
    }
    static float dragging = 0; // (one dial is dragged at a time)
    if (ImGui::IsItemActive()) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        float a = std::atan2(m.y - c.y, m.x - c.x);
        const float snap = ImGui::GetIO().KeyCtrl ? ctrlStep : step;
        if (snap > 0) a = std::round(a / snap) * snap;
        dragging = a < 0 ? a + 2 * kPi : a;
        angle = dragging;
        needle = true;
    }
    if (needle) dl->AddLine(c, ImVec2(c.x + std::cos(angle) * (r - 2), c.y + std::sin(angle) * (r - 2)), col(255, 210, 90), 2.5f);
    if (ImGui::IsItemDeactivated()) {
        angle = dragging;
        return true;
    }
    return false;
}

/// A door's leaf from its hinge: direction 0 points up and left (north-west on the map), each of
/// the 32 an eighth of a quarter turn clockwise (the game's leaf table).
constexpr float kDoorZero = kPi * 5 / 4;
constexpr float kDoorStep = kPi / 16;

/// A checkbox showing a multi-selection's mixed value as such; a click on a mixed one sets it.
std::optional<bool> mixedCheck(const char* id, bool on, bool isMixed)
{
    bool b = on;
    if (isMixed) ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, true);
    const bool clicked = ImGui::Checkbox(id, &b);
    if (isMixed) ImGui::PopItemFlag();
    if (clicked) return isMixed ? true : b;
    return std::nullopt;
}

/// A field's value with its number or its text changed (what an edit commits).
me::FieldValue withInt(me::FieldValue v, std::int64_t i)
{
    v.i = i;
    return v;
}
me::FieldValue withText(me::FieldValue v, std::string s)
{
    v.s = std::move(s);
    return v;
}

/// "Pick" beside a field naming something on the map: the next click there answers `done` (`from`:
/// a line drawn from there to the mouse; `owner`: the field asking, whose next ask replaces this).
void pickButton(MapEditor& ed, MapEditor::PickRequest::Kind kind, std::string prompt, std::optional<me::WorldPoint> from, const std::string& owner,
                std::function<void(const MapEditor::PickResult&)> done)
{
    ImGui::SameLine();
    if (ImGui::SmallButton(NOX_TRI("editor.props.pick", "Pick"))) {
        MapEditor::PickRequest r;
        r.kind = kind;
        r.prompt = std::move(prompt);
        r.done = std::move(done);
        r.snap = kind == MapEditor::PickRequest::Kind::Point;
        r.from = from;
        r.owner = owner;
        ed.beginPick(std::move(r));
    }
    help(NOX_TRC("editor.props.pick_help", "Pick it on the map (right click or Escape cancels)."));
}

/// A direction button's label (0 east, clockwise on screen).
const char* compassLabel(int i)
{
    switch (i) {
    case 0: return NOX_TRI("editor.props.dir.e", "E");
    case 1: return NOX_TRI("editor.props.dir.se", "SE");
    case 2: return NOX_TRI("editor.props.dir.s", "S");
    case 3: return NOX_TRI("editor.props.dir.sw", "SW");
    case 4: return NOX_TRI("editor.props.dir.w", "W");
    case 5: return NOX_TRI("editor.props.dir.nw", "NW");
    case 6: return NOX_TRI("editor.props.dir.n", "N");
    default: return NOX_TRI("editor.props.dir.ne", "NE");
    }
}

/// `f` on an object's data when it's a monster or an NPC (their spells and enchantments are alike).
template <class Data, class F>
void ifCreature(Data& data, F&& f)
{
    std::visit(
        [&](auto& x) {
            using T = std::decay_t<decltype(x)>;
            if constexpr (std::is_same_v<T, xf::Monster> || std::is_same_v<T, xf::Npc>) f(x);
        },
        data);
}

/// The creatures' 8 grid steps in the field's order (0 east, clockwise on screen).
constexpr std::array<std::array<int, 2>, 8> kSteps = {{{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}}};

/// A light's key animation at `frame`, as the client runs it (light_cone.hpp's keySegment).
const auto keySeg = lightcone::keySegment;

/// The light's colour now (its colour keys animated; the client steps through as many of the
/// first keys as there are non-zero ones, colorLightClientLoad).
std::array<std::uint8_t, 3> lightColourNow(const xf::InvisibleLight& l, std::uint32_t frame)
{
    std::array<std::uint8_t, 3> c{static_cast<std::uint8_t>(std::clamp(l.color[0], 0, 255)), static_cast<std::uint8_t>(std::clamp(l.color[1], 0, 255)),
                                  static_cast<std::uint8_t>(std::clamp(l.color[2], 0, 255))};
    std::size_t n = 0;
    for (const auto& k : l.colorKeys) n += (k[0] | k[1] | k[2]) != 0 ? 1 : 0;
    if (const auto s = keySeg(n, l.colorStep, (l.animFlags & 1) != 0, frame)) {
        for (std::size_t k = 0; k < 3; ++k) {
            const float a = l.colorKeys[s->from][k], b = l.colorKeys[s->to][k];
            c[k] = static_cast<std::uint8_t>(std::clamp(a + (b - a) * s->along, 0.0f, 255.0f));
        }
    }
    return c;
}

float lightIntensityNow(const xf::InvisibleLight& l, std::uint32_t frame)
{
    std::size_t n = 0;
    for (const auto k : l.intensityKeys) n += k != 0 ? 1 : 0;
    if (const auto s = keySeg(n, l.intensityStep, (l.animFlags & 4) != 0, frame)) {
        const float a = l.intensityKeys[s->from], b = l.intensityKeys[s->to];
        return a + (b - a) * s->along;
    }
    return l.intensity;
}

} // namespace

std::optional<lightcone::Cone> lightConeNow(const me::MapDocument& doc, const nox::things::ThingDb& things, const me::DocObject& o,
                                            std::uint32_t frame)
{
    const auto* l = std::get_if<xf::InvisibleLight>(&o.data);
    if (!l) return std::nullopt;
    auto a = lightcone::coneAnim(*l);
    if ((a.flags & 0x40) != 0) {
        // Its target: a static (client-loaded) object with that extent (Cli_GetStaticDrawableByNetCode).
        constexpr std::uint32_t kStatic = nox::things::ObjectClass::ClientPersist | nox::things::ObjectClass::Immobile;
        for (const auto& [id, t] : doc.objects) {
            if (t.parent != 0 || t.header.extent != a.target) continue;
            const auto* def = things.findThing(t.type);
            if (def && (nox::things::thingClasses(*def) & kStatic) != 0) {
                a.targetAt = std::array<float, 2>{t.header.x, t.header.y};
                break;
            }
        }
    }
    return lightcone::coneAt(a, o.header.x, o.header.y, frame);
}

void drawLightCone(ImDrawList* dl, const std::function<ImVec2(float, float)>& toScreen, float x, float y, float radius, lightcone::Cone cone,
                   std::uint32_t colour, bool filled)
{
    const auto k = lightcone::kite(x, y, radius, cone);
    const auto P = [&](std::size_t i) { return toScreen(k[i][0], k[i][1]); };
    // Each of the kite's halves the game fills (both, for a cone under 180 degrees each side).
    const auto lit = [&](std::size_t a, std::size_t b, std::size_t c) {
        return (k[b][0] - k[a][0]) * (k[c][1] - k[a][1]) - (k[b][1] - k[a][1]) * (k[c][0] - k[a][0]) < 0;
    };
    const bool first = lit(0, 2, 1), second = lit(0, 1, 3);
    if (filled) {
        if (first) dl->AddTriangleFilled(P(0), P(2), P(1), (colour & 0x00FFFFFFu) | 0x2D000000u);
        if (second) dl->AddTriangleFilled(P(0), P(1), P(3), (colour & 0x00FFFFFFu) | 0x2D000000u);
    }
    if (first && second) {
        const ImVec2 q[4] = {P(0), P(3), P(1), P(2)};
        dl->AddPolyline(q, 4, colour, ImDrawFlags_Closed, 1.5f);
    }
    // Where it points.
    dl->AddLine(P(0), P(1), (colour & 0x00FFFFFFu) | 0x80000000u, 1.0f);
}

PropertyPanel::PropertyPanel(MapEditor& editor)
    : ed_(editor)
{
    ctx_.things = &ed_.things_;
    ctx_.modifiers = ed_.ctx_.modifiers;
    if (!ed_.ctx_.gameDir.empty()) {
        try {
            sounds_ = std::make_unique<nox::things::SoundSets>(nox::things::loadSoundSets(ed_.ctx_.gameDir / "soundset.bin"));
            ctx_.soundSets = sounds_.get();
        } catch (const std::exception&) {
            // (no sound sets: voices are typed)
        }
    }
}

PropertyPanel::~PropertyPanel() = default;

void PropertyPanel::registerCommands()
{
    auto& c = ed_.commands_;
    const char* tools = NOX_TRC("editor.category.tools", "Tools");
    c.add(editor::Command{"object.resetData", NOX_TR("editor.cmd.object.reset_data.label", "Reset Type Data"), tools, {},
          NOX_TR("editor.cmd.object.reset_data.help",
                 "The selected objects' type data back to what the game gives a new one (monster.bin's numbers...): the old editor's "
                 "Load Defaults."),
          [this] {
              if (!ed_.selection_.objects.empty()) ed_.perform(me::resetTypeDataOp(ed_.doc_, ed_.objects_->factory(), ed_.selection_.objects));
          },
          [this] { return !ed_.selection_.objects.empty(); }, {}});
    c.add(editor::Command{"object.changeType", NOX_TR("editor.cmd.object.change_type.label", "Change Type to the Browser's"), tools, {},
          NOX_TR("editor.cmd.object.change_type.help", "Changes the selected objects to the Content Browser's type, with the new type's fresh data."),
          [this] {
              const std::string t = ed_.objects_->browserType();
              if (t.empty() || ed_.selection_.objects.empty()) return;
              try {
                  ed_.perform(me::changeTypeOp(ed_.doc_, ed_.objects_->factory(), ed_.selection_.objects, t));
              } catch (const std::exception& ex) {
                  ed_.status(nox::l10n::format(NOX_TR("editor.props.status.change_type_failed", "Change type: {error}"), {{"error", ex.what()}}));
              }
          },
          [this] { return !ed_.selection_.objects.empty() && !ed_.objects_->browserType().empty(); }, {}});
    c.add(editor::Command{"extents.reorder", NOX_TR("editor.cmd.extents.reorder.label", "Reorder Extents"), tools, {},
          NOX_TR("editor.cmd.extents.reorder.help",
                 "Renumbers every object 1, 2, 3... in record order, rewriting every link (teleporters, elevators, movers) and object "
                 "group member to match (the old command broke groups)."),
          [this] { ed_.perform(me::reorderExtentsOp(ed_.doc_, 1)); }, {}, {}});
}

std::string PropertyPanel::label(const me::DocObject& o) const
{
    std::string s = o.type + " #" + std::to_string(o.header.extent);
    if (o.header.details && !o.header.details->scriptName.empty()) s += " \"" + me::fromMapText(o.header.details->scriptName) + "\"";
    return s;
}

// --- Links into the selection ------------------------------------------------------------------------------

const me::LinkIndex& PropertyPanel::links()
{
    if (linksRevision_ != ed_.history_.revision()) {
        links_.build(ed_.doc_); // (once per change: the panel and the waypoint panel look links up)
        linksRevision_ = ed_.history_.revision();
    }
    return links_;
}

std::string PropertyPanel::linkSource(const me::Link& l) const
{
    std::string s;
    if (l.source == me::Link::Source::Group) {
        const auto gi = ed_.doc_.groupIndex(l.from);
        if (!gi) return "?";
        s = nox::l10n::format(NOX_TR("editor.props.link.group", "Group \"{name}\""), {{"name", me::fromMapText(ed_.doc_.groups.groups[*gi].name)}});
    } else if (l.source == me::Link::Source::Waypoint) {
        const auto* w = me::findWaypoint(ed_.doc_, l.from);
        s = w && !w->name.empty() ? nox::l10n::format(NOX_TR("editor.props.link.waypoint_named", "Waypoint {n} \"{name}\""),
                                                      {{"n", l.from}, {"name", me::fromMapText(w->name)}})
                                  : nox::l10n::format(NOX_TR("editor.props.link.waypoint", "Waypoint {n}"), {{"n", l.from}});
    } else {
        const auto it = ed_.doc_.objects.find(l.from);
        if (it == ed_.doc_.objects.end()) return "?";
        s = label(it->second);
        if (const auto owner = ed_.doc_.objects.find(it->second.parent); owner != ed_.doc_.objects.end())
            s = nox::l10n::format(NOX_TR("editor.props.link.in_owner", "{item} in {owner}"), {{"item", s}, {"owner", label(owner->second)}});
    }
    return s + " (" + me::shownText(l.label) + ")";
}

void PropertyPanel::goToSource(const me::Link& l, bool add)
{
    if (l.source == me::Link::Source::Group) {
        // Groups aren't selected on the map: the Groups panel opens on it, its members highlighted.
        ed_.markers_->openGroup(l.from);
        return;
    }
    me::Selection s;
    if (add) s = ed_.selection_;
    float x = 0, y = 0;
    if (l.source == me::Link::Source::Waypoint) {
        const auto* w = me::findWaypoint(ed_.doc_, l.from);
        if (!w) return;
        s.waypoints.insert(w->id);
        x = w->x;
        y = w->y;
    } else {
        // An item's link: its owner in the world is what's selected and shown.
        ObjId root = l.from;
        while (ed_.doc_.objects.contains(root) && ed_.doc_.objects.at(root).parent != 0) root = ed_.doc_.objects.at(root).parent;
        const auto it = ed_.doc_.objects.find(root);
        if (it == ed_.doc_.objects.end()) return;
        s.objects.insert(root);
        x = it->second.header.x;
        y = it->second.header.y;
    }
    ed_.setSelection(std::move(s));
    ed_.camera_.x = x; // (centred, the zoom kept)
    ed_.camera_.y = y;
    ed_.flash_ = MapEditor::Flash{{x, y}, SDL_GetTicks()};
}

void PropertyPanel::linkedFrom(const std::vector<me::Link>& in, const char* id)
{
    if (in.empty()) return;
    if (!section(nox::l10n::format(NOX_TR("editor.props.linked_from", "Linked from ({n})"), {{"n", in.size()}}), id, ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn("from", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("go", ImGuiTableColumnFlags_WidthFixed);
    for (std::size_t k = 0; k < in.size(); ++k) {
        const me::Link& l = in[k];
        ImGui::PushID(static_cast<int>(k));
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextWrapped("%s", linkSource(l).c_str());
        const bool group = l.source == me::Link::Source::Group;
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
            help(group ? NOX_TR("editor.props.link.member_help", "This one is a member of the group.")
                       : nox::l10n::format(NOX_TR("editor.props.link.names_help", "Its \"{label}\" names this one ({field})."),
                                           {{"label", me::shownText(l.label)}, {"field", me::linkFieldText(l.field)}}));
        }
        ImGui::TableNextColumn();
        if (ImGui::SmallButton(NOX_TRI("editor.props.link.go_to", "Go to"))) goToSource(l, ImGui::GetIO().KeyShift);
        help(group ? NOX_TRC("editor.props.link.go_group_help", "Open the group in the Groups panel (its members highlighted on the map).")
                   : NOX_TRC("editor.props.link.go_help", "Select it and centre the view on it (Shift: add it to the selection)."));
        ImGui::PopID();
    }
    ImGui::EndTable();
}

std::vector<std::string> PropertyPanel::typesOfClass(std::uint32_t classes) const
{
    auto it = typesByClass_.find(classes);
    if (it != typesByClass_.end()) return it->second;
    std::vector<std::string> out;
    for (const auto& e : ed_.objects_->catalog().entries) {
        if (!e.placeable) continue;
        const auto* t = ed_.things_.findThing(e.name);
        if (!t) continue;
        if (classes == 0 || (nox::things::thingClasses(*t) & classes)) out.push_back(e.name);
    }
    std::ranges::sort(out);
    return typesByClass_.emplace(classes, std::move(out)).first->second;
}

const std::vector<std::string>& PropertyPanel::carriedTypes() const
{
    if (!carried_) carried_ = me::carriedTypes(ed_.things_);
    return *carried_;
}

const std::string& PropertyPanel::displayLower(const std::string& type) const
{
    if (displayLower_.empty()) {
        for (const auto& e : ed_.objects_->catalog().entries) {
            displayLower_.emplace(e.name, lowered(e.displayName));
        }
        displayLower_.emplace(std::string(), std::string()); // (built: never empty again)
    }
    static const std::string kNone;
    const auto it = displayLower_.find(type);
    return it == displayLower_.end() ? kNone : it->second;
}

bool PropertyPanel::nameCombo(const char* id, std::string& value, const std::vector<std::string>& names, bool allowNone, bool thumbs,
                              const std::vector<bool>* greyed)
{
    bool changed = false;
    const std::string preview = value.empty() ? NOX_TR("editor.props.none", "(none)") : value;
    bool opened = false;
    if (!openCombo_.empty() && openCombo_ == id) {
        // (A test's props-combo: step: the picker opened as a click opens it, BeginCombo's popup.)
        ImGui::OpenPopupEx(ImHashStr("##ComboPopup", 0, ImGui::GetID(id)));
        openCombo_.clear();
        opened = true;
    }
    if (ImGui::BeginCombo(id, preview.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::IsWindowAppearing()) {
            filter_[0] = 0;
            if (opened || !comboFilter_.empty()) {
                std::snprintf(filter_, sizeof filter_, "%s", comboFilter_.c_str());
                comboFilter_.clear();
            }
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##filter", NOX_TRC("editor.props.filter_hint", "filter"), filter_, sizeof filter_);
        const std::string f = lowered(filter_);
        if (allowNone && ImGui::Selectable(NOX_TRI("editor.props.none", "(none)"), value.empty())) {
            value.clear();
            changed = true;
        }
        // What the filter keeps, then only the rows in sight drawn (a list of a thousand types,
        // each with its icon, costs only what shows).
        std::vector<int> shown;
        shown.reserve(names.size());
        for (int i = 0; i < static_cast<int>(names.size()); ++i) {
            const std::string& n = names[static_cast<std::size_t>(i)];
            if (!f.empty()) {
                const std::string l = lowered(n);
                // (A type's game name matches too, as the Content Browser's search: "potion" finds RedPotion.)
                if (l.find(f) == std::string::npos && displayLower(n).find(f) == std::string::npos) continue;
            }
            shown.push_back(i);
        }
        if (shown.empty() && !names.empty())
            ImGui::TextDisabled("%s", nox::l10n::format(NOX_TR("editor.props.no_match", "Nothing matches \"{filter}\""), {{"filter", filter_}}).c_str());
        const float icon = 20 * ed_.imgui_->scale();
        ImGuiListClipper clip;
        clip.Begin(static_cast<int>(shown.size()), thumbs ? std::max(icon, ImGui::GetTextLineHeight()) + ImGui::GetStyle().ItemSpacing.y : -1.0f);
        while (clip.Step()) {
            for (int row = clip.DisplayStart; row < clip.DisplayEnd; ++row) {
                const int i = shown[static_cast<std::size_t>(row)];
                const std::string& n = names[static_cast<std::size_t>(i)];
                if (!thumbs) {
                    const bool grey = greyed && (*greyed)[static_cast<std::size_t>(i)];
                    if (grey) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    if (editor::verbatimSelectable(i, n, n == value)) { // (a map's name can hold '#')
                        value = n;
                        changed = true;
                    }
                    if (grey) ImGui::PopStyleColor();
                    continue;
                }
                // The inventory rows' mini icon, the name, the game's name greyed after it.
                ImGui::PushID(i);
                const ImVec2 at = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##row", n == value, ImGuiSelectableFlags_AllowOverlap, ImVec2(0, icon))) {
                    value = n;
                    changed = true;
                }
                ImGui::SetCursorScreenPos(at);
                ed_.objects_->drawThumbnail(n, icon);
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(n.c_str());
                if (const auto* e = ed_.objects_->catalog().find(n); e && !e->displayName.empty() && e->displayName != n) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("%s", e->displayName.c_str());
                }
                ImGui::PopID();
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

bool PropertyPanel::modifierCombo(const char* id, std::string& value, const std::string& itemType, int slot)
{
    if (!showAllModifiers_) return nameCombo(id, value, me::namesFor(K::Modifier, ctx_, itemType, slot));
    const auto choices = me::modifierChoices(ctx_, itemType, slot);
    std::vector<std::string> names;
    std::vector<bool> greyed;
    names.reserve(choices.size());
    greyed.reserve(choices.size());
    for (const auto& c : choices) {
        names.push_back(c.name);
        greyed.push_back(!c.takesHold);
    }
    return nameCombo(id, value, names, true, false, &greyed);
}

void PropertyPanel::showAllModifiersBox()
{
    ImGui::Checkbox(NOX_TRI("editor.props.mods_show_all", "Show all modifiers"), &showAllModifiers_);
    help(NOX_TRC("editor.props.mods_show_all_help",
                 "Each slot's list holds every modifier. Greyed: no effect on this item in this slot (it can still be picked; the game loads "
                 "it and it does nothing there). Unticked, the lists hold only those that do something."));
}

std::optional<int> PropertyPanel::intOnRelease(const char* id, int value, float width)
{
    ImGui::SetNextItemWidth(width * ed_.imgui_->scale());
    ImGui::InputInt(id, &value, 0);
    if (ImGui::IsItemDeactivatedAfterEdit()) return value;
    return std::nullopt;
}

std::optional<std::string> PropertyPanel::droppedThing(const char* label)
{
    ImGui::Button(label, ImVec2(-FLT_MIN, 0));
    std::optional<std::string> name;
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* p = ImGui::AcceptDragDropPayload("NOX_THING"); p && p->DataSize == sizeof(int)) {
            const int thing = *static_cast<const int*>(p->Data);
            if (thing >= 0 && static_cast<std::size_t>(thing) < ed_.things_.things.size()) name = ed_.things_.things[static_cast<std::size_t>(thing)].name;
        }
        ImGui::EndDragDropTarget();
    }
    return name;
}

void PropertyPanel::addItemRow(const std::function<void(const std::string&)>& add)
{
    const std::string browser = ed_.objects_->browserType();
    if (!browser.empty() && ImGui::Button(nox::l10n::format(NOX_TR("editor.props.add_type", "Add {type}"), {{"type", browser}}).c_str())) add(browser);
    help(NOX_TRC("editor.props.add_type_help", "Adds the Content Browser's selected type (or drag a thumbnail onto the list)."));
    if (!browser.empty()) ImGui::SameLine();
    std::string pick;
    ImGui::SetNextItemWidth(200 * ed_.imgui_->scale());
    if (nameCombo("##additem", pick, carriedTypes(), false, true) && !pick.empty()) add(pick);
    help(NOX_TRC("editor.props.add_item_help", "Add an item by name."));
    if (const auto dropped = droppedThing(NOX_TRI("editor.props.drop_item", "drop an item here"))) add(*dropped);
}

bool PropertyPanel::section(const std::string& title, const char* id, int flags)
{
    // (The theme's section colours: on Dark grey headers, the blue kept for what's selected.)
    const editor::ThemeColours& tc = editor::themeColours();
    ImGui::PushStyleColor(ImGuiCol_Header, tc.section);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, tc.sectionHovered);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, tc.sectionActive);
    const bool open = ImGui::CollapsingHeader((title + "###" + id).c_str(), flags);
    ImGui::PopStyleColor(3);
    if (!scrollTo_.empty() && title.starts_with(scrollTo_)) {
        ImGui::SetScrollHereY(0.0f); // (a test's step: this section at the panel's top)
        scrollTo_.clear();
    }
    return open;
}

bool PropertyPanel::edit(ObjId id, const std::string& label, const std::function<void(me::DocObject&)>& change)
{
    const auto it = ed_.doc_.objects.find(id);
    if (it == ed_.doc_.objects.end()) return false;
    me::DocObject c = it->second;
    change(c);
    try {
        return ed_.perform(me::editObjectsOp(ed_.doc_, {{id, std::move(c)}}, label));
    } catch (const std::exception& ex) {
        ed_.status(me::shownOpLabel(label) + ": " + ex.what());
        return false;
    }
}

PropertyPanel::Apply PropertyPanel::selectionApply(const std::vector<ObjId>& ids)
{
    return [this, ids](const me::FieldDesc& f, const me::FieldValue& v, std::uint64_t mask) {
        try {
            switch (f.special) {
            case me::FieldDesc::Special::Type:
                ed_.perform(me::changeTypeOp(ed_.doc_, ed_.objects_->factory(), std::set<ObjId>(ids.begin(), ids.end()), v.s));
                return;
            case me::FieldDesc::Special::Extent:
                if (ids.size() == 1) ed_.perform(me::setExtentOp(ed_.doc_, ids.front(), static_cast<std::uint32_t>(v.i)));
                return;
            case me::FieldDesc::Special::Details: {
                me::Op op;
                op.label = v.i ? me::opLabel(ol::kAddDetails) : me::opLabel(ol::kRemoveDetails);
                for (const ObjId id : ids) {
                    const me::Op one = me::setDetailsOp(ed_.doc_, id, v.i != 0, &ed_.objects_->factory());
                    for (const auto& p : one.parts) op.parts.push_back(p);
                }
                ed_.perform(op);
                return;
            }
            case me::FieldDesc::Special::None: break;
            }
            ed_.perform(me::setFieldOp(ed_.doc_, ids, f.id, v, ctx_, mask));
        } catch (const std::exception& ex) {
            ed_.status(std::string(me::shownText(f.label)) + ": " + ex.what());
        }
    };
}

// --- The panel -------------------------------------------------------------------------------------------

void PropertyPanel::objects(const std::set<ObjId>& set)
{
    std::vector<ObjId> ids;
    for (const ObjId id : set) {
        if (ed_.doc_.objects.contains(id)) ids.push_back(id);
    }
    if (ids.empty()) return;
    header(ids);
    const me::DocObject& first = ed_.doc_.objects.at(ids.front());
    const bool multi = ids.size() > 1;
    if (std::holds_alternative<xf::Raw>(first.data)) {
        ImGui::TextWrapped("%s", nox::l10n::format(NOX_TR("editor.props.raw_record",
                                                          "This record is older than the game's typed layouts (xfer version {version}): its type data is kept as stored "
                                                          "bytes and can't be edited."),
                                                   {{"version", hexText(first.xferVersion)}})
                                     .c_str());
    }
    const auto shared = multi ? sharedOf(ids).fields : me::sharedFields(ed_.doc_, ids, ctx_); // (a copy: an edit in the list makes them again)
    fieldList(shared, selectionApply(ids), first.type, multi ? std::nullopt : std::optional(me::WorldPoint{first.header.x, first.header.y}), multi,
              "sel");
    if (!multi) {
        linkedFrom(links().toObject(ed_.doc_, ids.front()), "linkedFrom");
        lists(ids.front());
        inventory(ids.front());
    } else {
        ImGui::Spacing();
        ImGui::TextDisabled("%s", NOX_TRC("editor.props.lists_single", "Lists (inventory, spells, shop, templates...) edit one object at a time."));
    }
}

bool PropertyPanel::oldRecord(ObjId id) const
{
    const auto& x = ed_.doc_.objects.at(id);
    const auto* e = ed_.objects_->catalog().find(x.type);
    return !std::holds_alternative<xf::Raw>(x.data) && e && (x.xferVersion < me::currentXferVersion(e->xfer) || x.header.version < 0x40);
}

const PropertyPanel::SharedKept& PropertyPanel::sharedOf(const std::vector<ObjId>& ids)
{
    // (Select All is thousands of objects: gathered once a change, not at every frame.)
    const std::uint64_t revision = ed_.history_.revision();
    const bool dragged = ed_.preview_.active(); // (a drag shown live changes the document with no change noted)
    if (!shared_ || dragged || shared_->revision != revision || shared_->ids != ids) {
        SharedKept k;
        k.ids = ids;
        k.revision = dragged ? ~std::uint64_t{0} : revision;
        k.fields = me::sharedFields(ed_.doc_, ids, ctx_);
        for (const ObjId id : ids) {
            ++k.types[ed_.doc_.objects.at(id).type];
            k.old = k.old || oldRecord(id);
        }
        shared_ = std::move(k);
    }
    return *shared_;
}

void PropertyPanel::forgetGameData()
{
    typesByClass_.clear();
    carried_.reset();
    displayLower_.clear();
    shared_.reset();
}

void PropertyPanel::header(const std::vector<ObjId>& ids)
{
    const me::DocObject& o = ed_.doc_.objects.at(ids.front());
    if (ids.size() == 1) {
        ed_.objects_->drawThumbnail(o.type, 40 * ed_.imgui_->scale());
        ImGui::SameLine();
        ImGui::BeginGroup();
        ImGui::TextUnformatted(label(o).c_str());
        const auto* e = ed_.objects_->catalog().find(o.type);
        char xv[16], hv[16];
        std::snprintf(xv, sizeof xv, "0x%X", static_cast<unsigned>(o.xferVersion));
        std::snprintf(hv, sizeof hv, "0x%X", static_cast<unsigned>(o.header.version));
        ImGui::TextDisabled("%s", nox::l10n::format(NOX_TR("editor.props.header_versions", "{folder}  |  {xfer} v{xfer_version}  |  header v{header_version}"),
                                                    {{"folder", e ? me::folderText(e->folder) : std::string("?")}, {"xfer", e ? e->xfer.c_str() : "?"}, {"xfer_version", xv},
                                                     {"header_version", hv}})
                                      .c_str());
        ImGui::EndGroup();
    } else {
        const auto types = sharedOf(ids).types; // (a copy: a button below may change the selection)
        std::string s;
        for (const auto& [t, n] : types) s += (s.empty() ? "" : ", ") + std::to_string(n) + " " + t;
        ImGui::TextUnformatted(nox::l10n::format(NOX_TR("editor.props.n_objects", "{n} objects"), {{"n", ids.size()}}).c_str());
        ImGui::TextWrapped("%s", s.c_str());
        if (types.size() > 1) {
            // Keep one type of them (their own fields show when they're all one kind). As many rows
            // as the panel's width needs.
            bool firstButton = true;
            for (const auto& [t, n] : types) {
                const std::string b = nox::l10n::format(NOX_TR("editor.props.only_type", "Only {type}"), {{"type", t}});
                if (!firstButton) editor::flow(b.c_str());
                firstButton = false;
                if (ImGui::SmallButton(b.c_str())) {
                    me::Selection only;
                    for (const ObjId id : ids) {
                        if (ed_.doc_.objects.at(id).type == t) only.objects.insert(id);
                    }
                    ed_.setSelection(std::move(only));
                    return;
                }
            }
        }
        ImGui::TextDisabled("%s", NOX_TRC("editor.props.shared_fields", "Fields they share; a mixed value shows \"-\". An edit applies to all as one op."));
    }
    // Records older than the current versions: the fields the newer ones add aren't stored.
    if (ids.size() > 1 ? sharedOf(ids).old : oldRecord(ids.front())) {
        if (ImGui::SmallButton(NOX_TRI("editor.props.upgrade", "Bring up to date"))) {
            std::vector<std::pair<ObjId, me::DocObject>> up;
            for (const ObjId id : ids) {
                const auto& x = ed_.doc_.objects.at(id);
                if (std::holds_alternative<xf::Raw>(x.data)) continue;
                try {
                    up.emplace_back(id, me::upgradedRecord(x, ed_.things_));
                } catch (const std::exception&) {
                }
            }
            ed_.perform(me::editObjectsOp(ed_.doc_, up, me::opLabel(ol::kUpgrade)));
        }
        help(NOX_TRC("editor.props.upgrade_help",
                     "The record is an older version: the fields newer versions add (shown only when stored) aren't in it. This writes it at "
                     "the versions the game writes now, the new fields at their fresh values."));
    }
}

void PropertyPanel::fieldList(const std::vector<me::SharedField>& fields, const Apply& apply, const std::string& itemType,
                              std::optional<me::WorldPoint> origin, bool multi, const std::string& scope)
{
    ImGui::PushID(scope.c_str());
    // Sections in their first field's order; advanced fields under each section's "Advanced".
    // (A section is known by its English, its ids' too; its title is in the language in use.)
    std::vector<nox::l10n::Key> groups;
    for (const auto& f : fields) {
        if (std::ranges::none_of(groups, [&](const nox::l10n::Key& k) { return std::string_view(k.en) == f.desc.group.en; })) groups.push_back(f.desc.group);
    }
    for (const auto& gk : groups) {
        const std::string g = gk.en;
        const bool open = section(me::shownText(gk), (g + scope).c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (!open) continue;
        std::vector<const me::SharedField*> normal, advanced;
        for (const auto& f : fields) {
            if (g != f.desc.group.en) continue;
            if (multi && (f.desc.id == "header.position" || f.desc.id == "header.extent")) continue; // (one object's)
            (f.desc.advanced ? advanced : normal).push_back(&f);
        }
        const auto table = [&](const std::vector<const me::SharedField*>& list, const char* tid) {
            if (list.empty()) return;
            if (!ImGui::BeginTable(tid, 2, ImGuiTableFlags_SizingStretchProp)) return;
            ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, 118 * ed_.imgui_->scale());
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
            for (const auto* f : list) {
                if (f->desc.kind == K::Modifier && f->desc.modifierSlot == 0 && ctx_.modifiers) {
                    // (Above an item's modifier slots: their lists' "show all".)
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TableNextColumn();
                    ImGui::PushID("modsAll");
                    showAllModifiersBox();
                    ImGui::PopID();
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const char* label = me::shownText(f->desc.label);
                if (f->mixed) ImGui::TextColored(editor::themeColours().warning, "%s", label);
                else if (f->desc.readOnly) ImGui::TextDisabled("%s", label);
                else ImGui::TextUnformatted(label);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
                    const char* fieldHelp = me::shownText(f->desc.help);
                    help(f->mixed ? fieldHelp + ("\n" + NOX_TR("editor.props.mixed_help", "(The selected objects differ here.)")) : std::string(fieldHelp));
                }
                ImGui::TableNextColumn();
                ImGui::PushID(f->desc.id.c_str());
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::BeginDisabled(f->desc.readOnly);
                fieldWidget(*f, apply, itemType, origin);
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        };
        table(normal, ("##t" + g).c_str());
        if (!advanced.empty()) {
            ImGui::Indent();
            if (ImGui::TreeNode((NOX_TR("editor.props.advanced", "Advanced") + "###adv" + g).c_str())) {
                table(advanced, ("##a" + g).c_str());
                ImGui::TreePop();
            }
            help(NOX_TRC("editor.props.advanced_help", "Fields whose meaning is partly known, or running state the game keeps (shown as stored; edit with care)."));
            ImGui::Unindent();
        }
    }
    ImGui::PopID();
}

void PropertyPanel::focusIfAsked(const std::string& fieldId)
{
    if (!focusField_.empty() && focusField_ == fieldId) {
        ImGui::SetKeyboardFocusHere(); // (a test's props-focus: step)
        focusField_.clear();
    }
}

std::optional<std::string> PropertyPanel::textInput(const char* id, const me::SharedField& sf, const std::string& now, std::size_t maxBytes, bool multiline)
{
    const ImGuiID key = ImGui::GetID(id);
    std::string& buf = textEdits_[key];
    if (ImGui::GetActiveID() != key) buf = sf.mixed ? std::string() : now;
    char b[1100];
    std::snprintf(b, sizeof b, "%s", buf.c_str());
    const std::size_t cap = std::min<std::size_t>(sizeof b, maxBytes * 2 + 1);
    focusIfAsked(sf.desc.id);
    if (multiline) {
        ImGui::InputTextMultiline(id, b, cap, ImVec2(-FLT_MIN, 70 * ed_.imgui_->scale()));
    } else {
        ImGui::InputTextWithHint(id, sf.mixed ? "-" : "", b, cap);
    }
    buf = b;
    if (ImGui::IsItemDeactivatedAfterEdit()) return buf;
    return std::nullopt;
}

std::optional<double> PropertyPanel::numberInput(const char* id, const me::SharedField& sf, double now, bool integer, double lo, double hi)
{
    const ImGuiID key = ImGui::GetID(id);
    double& val = numberEdits_[key];
    // (Held: its - / + button held down, repeating. Read back each frame, the repeats were
    // lost: held for a second, it still went up by one.)
    if (ImGui::GetActiveID() != key && heldNumber_ != key) val = now;
    focusIfAsked(sf.desc.id);
    if (sf.mixed && ImGui::GetActiveID() != key) {
        char b[40] = "";
        ImGui::InputTextWithHint(id, "-", b, sizeof b, ImGuiInputTextFlags_CharsDecimal);
        if (ImGui::IsItemDeactivatedAfterEdit() && b[0]) {
            const double typed = std::atof(b);
            return std::clamp(integer ? std::round(typed) : typed, lo, hi);
        }
        return std::nullopt;
    }
    if (integer) ImGui::InputDouble(id, &val, 1, 10, "%.0f");
    else ImGui::InputDouble(id, &val, 0, 0, "%.7g"); // (a float's digits: the text typed into is this)
    if (ImGui::IsItemActive()) heldNumber_ = key; // (the group's: the text or a button)
    else if (heldNumber_ == key) heldNumber_ = 0;
    if (ImGui::IsItemDeactivatedAfterEdit()) return std::clamp(integer ? std::round(val) : val, lo, hi);
    return std::nullopt;
}

void PropertyPanel::fieldWidget(const me::SharedField& sf, const Apply& apply, const std::string& itemType, std::optional<me::WorldPoint> origin)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    const bool mixed = sf.mixed;
    const auto commit = [&](me::FieldValue nv) { apply(f, nv, ~0ull); };
    if (!openCombo_.empty() && openCombo_ == f.id) openCombo_ = "##v"; // (props-combo:FIELD: the field's own picker)

    switch (f.kind) {
    case K::Int: {
        const float w = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(w);
        if (const auto n = numberInput("##v", sf, static_cast<double>(v.i), true, f.min, f.max)) commit(withInt(v, static_cast<std::int64_t>(*n)));
        break;
    }
    case K::Float: {
        if (const auto n = numberInput("##v", sf, v.f, false, f.min, f.max)) {
            me::FieldValue nv = v;
            nv.f = *n;
            commit(nv);
        }
        break;
    }
    case K::Bool:
        if (const auto b = mixedCheck("##v", v.i != 0, mixed)) commit(withInt(v, *b ? 1 : 0));
        break;
    case K::Flags: flagsField(sf, apply); break;
    case K::Enum: {
        std::string preview = mixed ? "-" : nox::l10n::format(NOX_TR("editor.props.enum_value", "value {n}"), {{"n", v.i}});
        for (const auto& n : f.names) {
            if (n.value == v.i && !mixed) preview = me::shownText(n.name);
        }
        if (ImGui::BeginCombo("##v", preview.c_str())) {
            for (const auto& n : f.names) {
                if (ImGui::Selectable(me::shownText(n.name), !mixed && n.value == v.i)) commit(withInt(v, n.value));
                help(me::shownText(n.help));
            }
            ImGui::EndCombo();
        }
        break;
    }
    case K::Text: {
        const std::string now = me::fromMapText(v.s);
        if (const auto t = textInput("##v", sf, now, static_cast<std::size_t>(f.max), false)) {
            bool lossy = false;
            std::string text = me::toMapText(*t, &lossy);
            if (text.size() > static_cast<std::size_t>(f.max)) {
                text.resize(static_cast<std::size_t>(f.max));
                ed_.status(nox::l10n::format(NOX_TR("editor.props.status.text_cut", "{field}: cut to {n} bytes"),
                                             {{"field", me::shownText(f.label)}, {"n", static_cast<int>(f.max)}}));
            }
            if (lossy)
                ed_.status(nox::l10n::format(NOX_TR("editor.props.status.text_lossy", "{field}: characters the game's text can't hold became '?'"),
                                             {{"field", me::shownText(f.label)}}));
            commit(withText(v, text));
        }
        break;
    }
    case K::Function: {
        std::string fn = mixed ? std::string() : v.s;
        if (ed_.scriptPanel_->functionPicker(f.label.en, fn)) commit(withText(v, fn)); // (the English: its id, and the new function's suggested name)
        break;
    }
    case K::Thing: {
        // The type (header): a searchable list of the placeable types.
        if (mixed) ImGui::TextDisabled("%s", NOX_TRC("editor.props.mixed_types", "(mixed types: a pick changes them all)"));
        std::string t = v.s;
        if (nameCombo("##v", t, typesOfClass(0), false)) commit(withText(v, t));
        if (!ed_.objects_->browserType().empty() && ed_.objects_->browserType() != v.s) {
            if (ImGui::SmallButton(
                    nox::l10n::format(NOX_TR("editor.props.use_browser_type", "Use the browser's: {type}"), {{"type", ed_.objects_->browserType()}}).c_str()))
                commit(withText(v, ed_.objects_->browserType()));
        }
        break;
    }
    case K::Spell:
    case K::Ability:
    case K::Creature:
    case K::Action:
    case K::Voice: {
        const auto names = me::namesFor(f.kind, ctx_, itemType, f.modifierSlot);
        std::string s2 = mixed ? std::string() : v.s;
        // (No list: typed.)
        if (names.empty()) {
            if (const auto t = textInput("##v", sf, s2, 255, false)) commit(withText(v, *t));
        } else if (nameCombo("##v", s2, names, f.kind != K::Action)) {
            commit(withText(v, s2));
        }
        // (SPELL_INVALID is spell 0's name, what the game's save writes for none: not a stray name.)
        if (!mixed && !v.s.empty() && std::ranges::find(names, v.s) == names.end() && !names.empty() &&
            !(f.kind == K::Spell && v.s == "SPELL_INVALID")) {
            ImGui::TextColored(editor::themeColours().unknown, "%s",
                               nox::l10n::format(NOX_TR("editor.props.unknown_name", "\"{name}\" isn't a known name: the game ignores it"), {{"name", v.s}}).c_str());
        }
        break;
    }
    case K::Modifier: {
        // The modifiers that take hold on this item in this slot (all of them, the rest greyed, with
        // "show all"); a slot where none does, a list of none. Never a warning: the game loads any
        // name in any slot, an unknown one as none (issue #69, the owner's call).
        std::string s2 = mixed ? std::string() : v.s;
        if (!ctx_.modifiers) {
            if (const auto t = textInput("##v", sf, s2, 255, false)) commit(withText(v, *t));
        } else if (modifierCombo("##v", s2, itemType, f.modifierSlot)) {
            commit(withText(v, s2));
        }
        break;
    }
    case K::MapName: {
        if (ed_.mapList_.empty()) ed_.refreshMapList();
        std::vector<std::string> names;
        for (const auto& m : ed_.mapList_) {
            if (std::ranges::find(names, m.name) == names.end()) names.push_back(m.name);
        }
        const std::string now = v.s.substr(0, v.s.find('\0'));
        std::string m = mixed ? std::string() : now;
        if (nameCombo("##v", m, names)) commit(withText(v, m));
        if (const auto t = textInput("##typed", sf, now, static_cast<std::size_t>(f.max), false)) {
            commit(withText(v, me::toMapText(*t).substr(0, static_cast<std::size_t>(f.max))));
        }
        help(NOX_TRC("editor.props.map_name_help", "Or type a map's name (one in the maps folder; the game's buffer holds 79 bytes)."));
        break;
    }
    case K::StringKey: stringKeyField(sf, apply); break;
    case K::Color: {
        if (me::FieldValue nv = v; colourPick("##v", v.rgb, nv.rgb, ImGuiColorEditFlags_DisplayRGB)) {
            commit(nv);
        }
        if (mixed) ImGui::TextDisabled("%s", NOX_TRC("editor.props.mixed", "(mixed)"));
        break;
    }
    case K::Extent: extentField(sf, apply, origin); break;
    case K::Waypoint: waypointField(sf, apply, origin); break;
    case K::Point: pointField(sf, apply, origin); break;
    case K::Angle: angleField(sf, apply); break;
    case K::Direction: directionField(sf, apply); break;
    case K::DoorDirection: doorDirectionField(sf, apply); break;
    }
}

void PropertyPanel::flagsField(const me::SharedField& sf, const Apply& apply)
{
    const me::FieldDesc& f = sf.desc;
    const auto bits = static_cast<std::uint64_t>(sf.value.i);
    std::uint64_t named = 0;
    const bool split = f.id == "header.flags"; // (the authoring bits apart from the runtime-only ones)
    bool inTable = ImGui::BeginTable("##bits", 2, ImGuiTableFlags_SizingStretchSame);
    for (std::size_t i = 0; i < f.names.size(); ++i) {
        const auto& n = f.names[i];
        named |= static_cast<std::uint64_t>(n.value);
        if (split && i == 8) {
            if (inTable) ImGui::EndTable();
            inTable = false;
            ImGui::Checkbox(NOX_TRI("editor.props.show_runtime_bits", "Show runtime-only bits"), &showRuntimeFlags_);
            help(NOX_TRC("editor.props.show_runtime_bits_help",
                         "Bits the game sets while it plays and never saves. A map that stores one has it set on load (the load ORs the "
                         "stored word in)."));
            if (!showRuntimeFlags_) break;
            inTable = ImGui::BeginTable("##bits2", 2, ImGuiTableFlags_SizingStretchSame);
        }
        const auto bit = static_cast<std::uint64_t>(n.value);
        if (inTable) ImGui::TableNextColumn();
        const bool isMixed = (sf.mixedBits & bit) != 0;
        ImGui::PushID(static_cast<int>(i));
        if (const auto b = mixedCheck(me::shownText(n.name), (bits & bit) != 0, isMixed)) {
            apply(f, withInt(sf.value, static_cast<std::int64_t>(*b ? (bits | bit) : (bits & ~bit))), bit);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) help(me::shownText(n.help) + ("  (" + hexText(bit) + ")"));
        ImGui::PopID();
    }
    if (inTable) ImGui::EndTable();
    if (split && !showRuntimeFlags_) {
        for (const auto& n : f.names) named |= static_cast<std::uint64_t>(n.value);
    }
    const std::uint64_t other = bits & ~named;
    ImGui::TextDisabled("%s%s", hexText(bits).c_str(),
                        other ? nox::l10n::format(NOX_TR("editor.props.unnamed_bits", "  (unnamed bits {bits} kept)"), {{"bits", hexText(other)}}).c_str() : "");
    if (split && !showRuntimeFlags_) {
        const std::uint64_t runtime = bits & ~static_cast<std::uint64_t>(me::kSavedObjectFlags);
        if (runtime) {
            ImGui::SameLine();
            ImGui::TextColored(editor::themeColours().unknown, "%s",
                               nox::l10n::format(NOX_TR("editor.props.runtime_bits", "runtime bits set: {bits}"), {{"bits", hexText(runtime)}}).c_str());
        }
    }
}

void PropertyPanel::stringKeyField(const me::SharedField& sf, const Apply& apply)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    if (const auto t = textInput("##v", sf, v.s, static_cast<std::size_t>(f.max), false)) apply(f, withText(v, *t), ~0ull);
    ImGui::SameLine();
    if (ImGui::SmallButton("...")) {
        ed_.markers_->browseStrings(v.s, [a = apply, copy = f, base = v](const std::string& key) { a(copy, withText(base, key), ~0ull); });
    }
    help(NOX_TRC("editor.props.browse_strings_help", "Browse the game's strings (nox.csf)."));
    // The text it shows, from the string table.
    if (!sf.mixed && ed_.markers_->strings()) {
        const std::string key = v.s.substr(0, v.s.find('\0'));
        if (const auto text = ed_.markers_->strings()->text(key)) {
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(editor::themeColours().note, "%s", nox::strings::toUtf8(*text).c_str());
            ImGui::PopTextWrapPos();
        } else if (!key.empty()) {
            ImGui::TextDisabled("%s", NOX_TRC("editor.props.no_such_key", "(no such key: the game shows the key itself)"));
        }
    }
}

void PropertyPanel::extentField(const me::SharedField& sf, const Apply& apply, std::optional<me::WorldPoint> origin)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 110 * ed_.imgui_->scale());
    if (const auto n = numberInput("##v", sf, static_cast<double>(v.i), true, f.min, f.max)) apply(f, withInt(v, static_cast<std::int64_t>(*n)), ~0ull);
    pickButton(ed_, MapEditor::PickRequest::Kind::Object, nox::l10n::format(NOX_TR("editor.props.pick_object", "Click the object for {field}"), {{"field", me::shownText(f.label)}}),
               origin, f.id,
               [this, a = apply, copy = f, base = v](const MapEditor::PickResult& r) {
                   if (r.object) a(copy, withInt(base, ed_.doc_.objects.at(*r.object).header.extent), ~0ull);
               });
    ImGui::SameLine();
    if (ImGui::SmallButton(NOX_TRI("editor.props.go", "Go")) && v.i != 0) {
        const auto ids = me::objectsWithExtent(ed_.doc_, static_cast<std::uint32_t>(v.i));
        if (!ids.empty()) {
            const auto& h = ed_.doc_.objects.at(ids.front()).header;
            ed_.frameWorld(h.x, h.y, h.x, h.y);
        }
    }
    if (!sf.mixed && v.i != 0) {
        const auto ids = me::objectsWithExtent(ed_.doc_, static_cast<std::uint32_t>(v.i));
        if (ids.empty())
            ImGui::TextColored(editor::themeColours().error, "%s",
                               nox::l10n::format(NOX_TR("editor.props.no_extent", "no object has extent {n}"), {{"n", static_cast<long long>(v.i)}}).c_str());
        else ImGui::TextDisabled("%s", label(ed_.doc_.objects.at(ids.front())).c_str());
    }
}

void PropertyPanel::waypointField(const me::SharedField& sf, const Apply& apply, std::optional<me::WorldPoint> origin)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 110 * ed_.imgui_->scale());
    if (const auto n = numberInput("##v", sf, static_cast<double>(v.i), true, f.min, f.max)) apply(f, withInt(v, static_cast<std::int64_t>(*n)), ~0ull);
    pickButton(ed_, MapEditor::PickRequest::Kind::Waypoint,
               nox::l10n::format(NOX_TR("editor.props.pick_waypoint", "Click the waypoint for {field}"), {{"field", me::shownText(f.label)}}), origin, f.id,
               [a = apply, copy = f, base = v](const MapEditor::PickResult& r) {
                   if (r.waypoint) a(copy, withInt(base, *r.waypoint), ~0ull);
               });
    ImGui::SameLine();
    if (ImGui::SmallButton(NOX_TRI("editor.props.go", "Go")) && v.i != 0) {
        if (const auto* w = me::findWaypoint(ed_.doc_, static_cast<std::uint32_t>(v.i))) ed_.frameWorld(w->x, w->y, w->x, w->y);
    }
    if (!sf.mixed && v.i != 0) {
        const auto* w = me::findWaypoint(ed_.doc_, static_cast<std::uint32_t>(v.i));
        if (!w)
            ImGui::TextColored(editor::themeColours().error, "%s",
                               nox::l10n::format(NOX_TR("editor.props.no_waypoint", "no waypoint {n}"), {{"n", static_cast<long long>(v.i)}}).c_str());
        else if (!w->name.empty()) ImGui::TextDisabled("\"%s\"", w->name.c_str());
    }
}

void PropertyPanel::pointField(const me::SharedField& sf, const Apply& apply, std::optional<me::WorldPoint> origin)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    // The stored point every frame, typed into or not: ImGui keeps the text being typed, and as a
    // part's typing ends (Tab to the other, Return, a click elsewhere) it writes that text's value
    // into p for the frame the pair reports the edit's end, so each part's edit commits on its own,
    // the other part as stored.
    float p[2] = {static_cast<float>(v.f), static_cast<float>(v.g)};
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 80 * ed_.imgui_->scale());
    focusIfAsked(sf.desc.id);
    ImGui::InputFloat2("##v", p, "%.1f");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        me::FieldValue nv = v;
        nv.f = std::clamp(static_cast<double>(p[0]), 0.0, static_cast<double>(me::kWorldSize - 1));
        nv.g = std::clamp(static_cast<double>(p[1]), 0.0, static_cast<double>(me::kWorldSize - 1));
        apply(f, nv, ~0ull);
    }
    pickButton(ed_, MapEditor::PickRequest::Kind::Point, nox::l10n::format(NOX_TR("editor.props.pick_point", "Click the point for {field}"), {{"field", me::shownText(f.label)}}),
               origin, f.id,
               [a = apply, copy = f, base = v](const MapEditor::PickResult& r) {
                   me::FieldValue nv = base;
                   nv.f = r.at.x;
                   nv.g = r.at.y;
                   a(copy, nv, ~0ull);
               });
    ImGui::SameLine();
    if (ImGui::SmallButton(NOX_TRI("editor.props.go", "Go"))) ed_.frameWorld(static_cast<float>(v.f), static_cast<float>(v.g), static_cast<float>(v.f), static_cast<float>(v.g));
}

void PropertyPanel::angleField(const me::SharedField& sf, const Apply& apply)
{
    const me::FieldDesc& f = sf.desc;
    const me::FieldValue& v = sf.value;
    const float s = ed_.imgui_->scale();
    // A dial: drag the needle (5-degree steps; Ctrl free), or type degrees.
    if (float angle = static_cast<float>(v.f); dial(26 * s, angle, !sf.mixed, kPi / 36, 0, 8)) {
        me::FieldValue nv = v;
        nv.f = angle;
        apply(f, nv, ~0ull);
    }
    help(NOX_TRC("editor.props.dial_help", "Drag the needle (5-degree steps; Ctrl: free). 0 points east, a quarter turn south (the world's y grows down)."));
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(90 * s);
    if (const auto n = numberInput("##deg", sf, v.f * 180.0 / std::numbers::pi, false, f.min * 180.0 / std::numbers::pi, f.max * 180.0 / std::numbers::pi)) {
        // (Degrees typed: the range in degrees. Clamped to the field's radians, 90 became 6.28.)
        me::FieldValue nv = v;
        nv.f = *n * std::numbers::pi / 180.0;
        apply(f, nv, ~0ull);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", NOX_TRC("editor.props.degrees", "degrees"));
    char rad[32];
    std::snprintf(rad, sizeof rad, "%.4f", v.f);
    ImGui::TextDisabled("%s", nox::l10n::format(NOX_TR("editor.props.radians", "{value} rad"), {{"value", rad}}).c_str());
    ImGui::EndGroup();
}

void PropertyPanel::directionField(const me::SharedField& sf, const Apply& apply)
{
    // The 8 steps as a 3 x 3 grid of buttons (the middle: none).
    const float b = 24 * ed_.imgui_->scale();
    for (int gy = -1; gy <= 1; ++gy) {
        for (int gx = -1; gx <= 1; ++gx) {
            if (gx != -1) ImGui::SameLine(0, 2);
            if (gx == 0 && gy == 0) {
                ImGui::Dummy(ImVec2(b, b));
                continue;
            }
            int idx = 0;
            for (int k = 0; k < 8; ++k) {
                if (kSteps[static_cast<std::size_t>(k)][0] == gx && kSteps[static_cast<std::size_t>(k)][1] == gy) idx = k;
            }
            const bool on = !sf.mixed && sf.value.i == idx;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
            ImGui::PushID(idx);
            if (ImGui::Button(compassLabel(idx), ImVec2(b, b))) apply(sf.desc, withInt(sf.value, idx), ~0ull);
            ImGui::PopID();
            if (on) ImGui::PopStyleColor();
        }
    }
}

void PropertyPanel::doorDirectionField(const me::SharedField& sf, const Apply& apply)
{
    // A dial with the leaf as its needle (the sentry's: 8 directions, Ctrl any of the 32), then
    // the quarter turns as buttons (the ways a door shuts a doorway, as the creatures' 8 steps
    // are) and any of the 32 on a slider; the dial and the slider set when let go (one undo step).
    const me::FieldDesc& f = sf.desc;
    if (float angle = kDoorZero + static_cast<float>(sf.value.i) * kDoorStep; dial(22 * ed_.imgui_->scale(), angle, !sf.mixed, kDoorStep * 4, kDoorStep, 8)) {
        const int d = static_cast<int>(std::lround((angle - kDoorZero) / kDoorStep)) & 31;
        apply(f, withInt(sf.value, d), ~0ull);
    }
    help(NOX_TRC("editor.props.door_dial_help", "Drag the leaf round: it snaps to the 8 directions (every 4); Ctrl: any of the 32."));
    ImGui::SameLine();
    ImGui::BeginGroup();
    // (The buttons share what's left of the row beside the dial.)
    const float gap = 2;
    const float b = f.names.empty() ? 0
                                    : std::min(32 * ed_.imgui_->scale(), (ImGui::GetContentRegionAvail().x - gap * static_cast<float>(f.names.size() - 1)) /
                                                                             static_cast<float>(f.names.size()));
    for (std::size_t k = 0; k < f.names.size(); ++k) {
        const me::NamedValue& n = f.names[k];
        if (k != 0) ImGui::SameLine(0, gap);
        const bool on = !sf.mixed && sf.value.i == n.value;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
        ImGui::PushID(static_cast<int>(k));
        if (ImGui::Button(std::to_string(n.value).c_str(), ImVec2(b, 0))) apply(f, withInt(sf.value, n.value), ~0ull);
        help(me::shownText(n.name));
        ImGui::PopID();
        if (on) ImGui::PopStyleColor();
    }
    const ImGuiID key = ImGui::GetID("##turn");
    double& held = numberEdits_[key];
    if (ImGui::GetActiveID() != key) held = sf.mixed ? f.min : static_cast<double>(sf.value.i);
    int turn = static_cast<int>(held);
    ImGui::SetNextItemWidth(-FLT_MIN);
    focusIfAsked(f.id);
    ImGui::SliderInt("##turn", &turn, static_cast<int>(f.min), static_cast<int>(f.max), sf.mixed ? "-" : "%d", ImGuiSliderFlags_AlwaysClamp);
    held = turn;
    help(NOX_TRC("editor.props.door_turn_help", "Any of the 32 directions (Ctrl+click to type one)."));
    if (ImGui::IsItemDeactivatedAfterEdit()) apply(f, withInt(sf.value, turn), ~0ull);
    ImGui::EndGroup();
}

// --- Lists ---------------------------------------------------------------------------------------------------

void PropertyPanel::lists(ObjId id)
{
    const me::DocObject& o = ed_.doc_.objects.at(id);
    linkTools(id);
    if (std::holds_alternative<xf::Monster>(o.data) || std::holds_alternative<xf::Npc>(o.data)) {
        monsterSpells(id);
        buffs(id);
        if (const auto* m = std::get_if<xf::Monster>(&o.data); m && m->shop) shop(id);
    } else if (std::holds_alternative<xf::Glyph>(o.data)) {
        glyphSpells(id);
    } else if (std::holds_alternative<xf::RewardMarker>(o.data)) {
        rewardLists(id);
    } else if (std::holds_alternative<xf::MonsterGenerator>(o.data)) {
        generator(id);
    } else if (std::holds_alternative<xf::InvisibleLight>(o.data)) {
        lightKeys(id);
    }
}

void PropertyPanel::linkTools(ObjId id)
{
    const me::DocObject& o = ed_.doc_.objects.at(id);
    // Two-way linking: a teleporter's partner, an elevator's shaft (and back).
    const bool linkable = std::holds_alternative<xf::Transporter>(o.data) || std::holds_alternative<xf::Elevator>(o.data) ||
                          std::holds_alternative<xf::ElevatorShaft>(o.data);
    if (!linkable) return;
    ImGui::SeparatorText(NOX_TRC("editor.props.link.heading", "Link"));
    ImGui::Checkbox(NOX_TRI("editor.props.link.both_ways", "Link both ways"), &twoWay_);
    help(NOX_TRC("editor.props.link.both_ways_help", "Picking the partner also links it back to this one (a teleporter pair, an elevator and its shaft)."));
    ImGui::SameLine();
    if (ImGui::Button(NOX_TRI("editor.props.link.pick_partner", "Pick the partner..."))) {
        MapEditor::PickRequest r;
        r.kind = MapEditor::PickRequest::Kind::Object;
        r.prompt = std::holds_alternative<xf::Transporter>(o.data) ? NOX_TR("editor.props.link.pick_teleporter", "Click the teleporter it leads to")
                   : std::holds_alternative<xf::Elevator>(o.data)  ? NOX_TR("editor.props.link.pick_shaft", "Click its elevator shaft")
                                                                   : NOX_TR("editor.props.link.pick_elevator", "Click its elevator");
        r.from = me::WorldPoint{o.header.x, o.header.y};
        r.owner = "link";
        r.done = [this, id](const MapEditor::PickResult& p) {
            if (!p.object || *p.object == id) return;
            const auto it = ed_.doc_.objects.find(id);
            const auto pt = ed_.doc_.objects.find(*p.object);
            if (it == ed_.doc_.objects.end() || pt == ed_.doc_.objects.end()) return;
            me::DocObject a = it->second, b = pt->second;
            const auto setLink = [](me::DocObject& x, std::uint32_t extent) {
                if (auto* t = std::get_if<xf::Transporter>(&x.data)) t->targetExtent = extent;
                else if (auto* e = std::get_if<xf::Elevator>(&x.data)) e->linkedExtent = extent;
                else if (auto* sh = std::get_if<xf::ElevatorShaft>(&x.data)) sh->linkedExtent = extent;
                else return false;
                return true;
            };
            if (!setLink(a, b.header.extent)) return;
            std::vector<std::pair<ObjId, me::DocObject>> changed{{id, a}};
            if (twoWay_ && setLink(b, a.header.extent)) changed.emplace_back(*p.object, b);
            ed_.perform(me::editObjectsOp(ed_.doc_, changed, me::opLabel(twoWay_ ? ol::kLinkBothWays : ol::kLink)));
        };
        ed_.beginPick(std::move(r));
    }
}

void PropertyPanel::monsterSpells(ObjId id)
{
    const me::DocObject& o = ed_.doc_.objects.at(id);
    const std::vector<xf::MonsterSpell>* spells = nullptr;
    ifCreature(o.data, [&](const auto& x) { spells = &x.spells; });
    if (!spells) return;
    if (!section(nox::l10n::format(NOX_TR("editor.props.spells.heading", "Spells ({n})"), {{"n", spells->size()}}), "spells", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const auto mutate = [&](const std::string& lbl, const std::function<void(std::vector<xf::MonsterSpell>&)>& f) {
        edit(id, lbl, [&](me::DocObject& c) { ifCreature(c.data, [&](auto& x) { f(x.spells); }); });
    };
    if (const auto* m = std::get_if<xf::Monster>(&o.data); m && m->unknown337[3]) {
        ImGui::TextColored(editor::themeColours().warning, "%s",
                           NOX_TRC("editor.props.spells.from_type", "\"Spells from its type\" is ticked: the game uses its type's spells, not these."));
    }
    const auto names = me::namesFor(K::Spell, ctx_);
    const auto& bits = me::spellUsageBits();
    std::vector<const char*> useNames; // (the uses' names as shown: looked up once, not per spell)
    for (const auto& u : me::spellUsageValues()) useNames.push_back(me::shownText(u.name));
    if (ImGui::BeginTable("##spells", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn(NOX_TRI("editor.props.spells.spell", "Spell"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn(NOX_TRI("editor.props.spells.used_for", "Used for"), ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 22 * ed_.imgui_->scale());
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < spells->size(); ++i) {
            const auto sp = (*spells)[i];
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            std::string n = sp.name;
            if (nameCombo("##name", n, names, false)) mutate(me::opLabel(ol::kSetSpell), [&](auto& v) { v[i].name = n; });
            ImGui::TableNextColumn();
            for (std::size_t b = 0; b < bits.size(); ++b) {
                if (b) ImGui::SameLine();
                bool on = (sp.flags & bits[b].bit) != 0;
                ImGui::PushID(static_cast<int>(b));
                if (ImGui::Checkbox(useNames[b], &on)) mutate(me::opLabel(ol::kSetSpellUse), [&](auto& v) { v[i].flags = on ? (v[i].flags | bits[b].bit) : (v[i].flags & ~bits[b].bit); });
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) help(me::shownText(me::spellUsageValues()[b].help));
                ImGui::PopID();
            }
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("x")) mutate(me::opLabel(ol::kRemoveSpell), [&](auto& v) { v.erase(v.begin() + static_cast<std::ptrdiff_t>(i)); });
            help(NOX_TRC("editor.props.remove_it", "Remove it."));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    std::string add;
    ImGui::SetNextItemWidth(220 * ed_.imgui_->scale());
    if (nameCombo("##addspell", add, names, false) && !add.empty())
        mutate(me::opLabel(ol::kAddSpell, {{"name", add}}), [&](auto& v) { v.push_back({add, 0x20000000u}); });
    ImGui::SameLine();
    ImGui::TextDisabled("%s", NOX_TRC("editor.props.spells.add_hint", "add a spell (used for Attack)"));
}

void PropertyPanel::buffs(ObjId id)
{
    const me::DocObject& o = ed_.doc_.objects.at(id);
    const xf::Buffs* bf = nullptr;
    ifCreature(o.data, [&](const auto& x) { bf = &x.buffs; });
    if (!bf) return;
    const bool stored = std::holds_alternative<xf::Monster>(o.data) ? o.xferVersion > 0x3D : o.xferVersion > 0x3C;
    if (!stored) return;
    if (!section(nox::l10n::format(NOX_TR("editor.props.buffs.heading", "Enchantments ({n})"), {{"n", bf->buffs.size()}}), "buffs", 0)) return;
    ImGui::TextDisabled("%s", NOX_TRC("editor.props.buffs.about", "Enchantments it starts with (the game puts them on at the load's end)."));
    const auto mutate = [&](const std::string& lbl, const std::function<void(xf::Buffs&)>& f) {
        edit(id, lbl, [&](me::DocObject& c) { ifCreature(c.data, [&](auto& x) { f(x.buffs); }); });
    };
    const auto names = me::enchantNames();
    for (std::size_t i = 0; i < bf->buffs.size(); ++i) {
        const auto b = bf->buffs[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::SetNextItemWidth(170 * ed_.imgui_->scale());
        std::string n = b.enchantment;
        if (nameCombo("##e", n, names, false)) mutate(me::opLabel(ol::kSetEnchantment), [&](auto& v) { v.buffs[i].enchantment = n; });
        ImGui::SameLine();
        const auto power = intOnRelease("##p", b.power, 60);
        help(NOX_TRC("editor.props.buffs.level_help", "Its level."));
        if (power)
            mutate(me::opLabel(ol::kSetEnchantmentLevel),
                   [&](auto& v) { v.buffs[i].power = static_cast<std::uint8_t>(std::clamp(*power, 0, 255)); });
        ImGui::SameLine();
        const auto timer = intOnRelease("##t", static_cast<int>(b.timer), 80);
        help(NOX_TRC("editor.props.buffs.time_help", "Frames it lasts (30 a second; 0 for ever)."));
        if (timer)
            mutate(me::opLabel(ol::kSetEnchantmentTime),
                   [&](auto& v) { v.buffs[i].timer = static_cast<std::uint32_t>(std::max(*timer, 0)); });
        if (b.enchantment == "ENCHANT_SHIELD" && bf->version >= 2) {
            ImGui::SameLine();
            const auto hp = intOnRelease("##h", static_cast<int>(b.shieldHealth), 70);
            help(NOX_TRC("editor.props.buffs.shield_help", "The shield's health."));
            if (hp)
                mutate(me::opLabel(ol::kSetShieldHealth),
                       [&](auto& v) { v.buffs[i].shieldHealth = static_cast<std::uint32_t>(std::max(*hp, 0)); });
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
            mutate(me::opLabel(ol::kRemoveEnchantment),
                   [&](auto& v) { v.buffs.erase(v.buffs.begin() + static_cast<std::ptrdiff_t>(i)); });
        ImGui::PopID();
    }
    std::string add;
    ImGui::SetNextItemWidth(200 * ed_.imgui_->scale());
    if (nameCombo("##addbuff", add, names, false) && !add.empty())
        mutate(me::opLabel(ol::kAddEnchantment, {{"name", add}}), [&](auto& v) { v.buffs.push_back({add, 1, 0, 0}); });
    ImGui::SameLine();
    ImGui::TextDisabled("%s", NOX_TRC("editor.props.add", "add"));
}

void PropertyPanel::shop(ObjId id)
{
    const auto& m = std::get<xf::Monster>(ed_.doc_.objects.at(id).data);
    if (!m.shop) return;
    const auto& items = m.shop->items;
    if (!section(nox::l10n::format(NOX_TR("editor.props.shop.heading", "Shop items ({n})"), {{"n", items.size()}}), "shop", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const auto mutate = [&](const std::string& lbl, const std::function<void(std::vector<xf::Shop::Item>&)>& f) {
        edit(id, lbl, [&](me::DocObject& c) {
            auto& x = std::get<xf::Monster>(c.data);
            if (x.shop) f(x.shop->items);
        });
    };
    const auto& pickups = carriedTypes();
    const float s = ed_.imgui_->scale();
    const auto modifiersOf = [&](const std::string& type) {
        const auto* def = ed_.things_.findThing(type);
        const auto xfer = def ? def->lastAttribute("XFER").value_or("") : std::string_view();
        return xfer == "WeaponXfer" || xfer == "ArmorXfer" || xfer == "AmmoXfer";
    };
    if (ctx_.modifiers && std::ranges::any_of(items, [&](const xf::Shop::Item& it) { return modifiersOf(it.type); })) showAllModifiersBox();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto it = items[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::Separator();
        ed_.objects_->drawThumbnail(it.type, 24 * s); // (the inventory rows' mini icon)
        ImGui::SameLine();
        const auto count = intOnRelease("##n", it.count, 46);
        help(NOX_TRC("editor.props.shop.count_help", "How many it has (1-255)."));
        if (count) mutate(me::opLabel(ol::kSetShopCount), [&](auto& v) { v[i].count = static_cast<std::uint8_t>(std::clamp(*count, 1, 255)); });
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170 * s);
        std::string type = it.type;
        if (nameCombo("##type", type, pickups, false, true)) {
            mutate(me::opLabel(ol::kSetShopItem), [&](auto& v) {
                v[i].type = type;
                v[i].parameter.clear();
                v[i].modifiers = {};
            });
        }
        ImGui::SameLine();
        if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0) mutate(me::opLabel(ol::kMoveShopItem), [&](auto& v) { std::swap(v[i], v[i - 1]); });
        ImGui::SameLine();
        if (ImGui::ArrowButton("##down", ImGuiDir_Down) && i + 1 < items.size())
            mutate(me::opLabel(ol::kMoveShopItem), [&](auto& v) { std::swap(v[i], v[i + 1]); });
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
            mutate(me::opLabel(ol::kRemoveShopItem), [&](auto& v) { v.erase(v.begin() + static_cast<std::ptrdiff_t>(i)); });
        // A book's spell, ability or creature; an item's modifiers.
        const auto* def = ed_.things_.findThing(it.type);
        const std::string xfer = def ? std::string(def->lastAttribute("XFER").value_or("")) : std::string();
        const K pk = xfer == "SpellRewardXfer" ? K::Spell : xfer == "AbilityRewardXfer" ? K::Ability : xfer == "FieldGuideXfer" ? K::Creature : K::Int;
        if (pk != K::Int) {
            ImGui::Indent();
            ImGui::SetNextItemWidth(200 * s);
            std::string p = it.parameter;
            if (nameCombo("##param", p, me::namesFor(pk, ctx_))) mutate(me::opLabel(ol::kSetShopBook), [&](auto& v) { v[i].parameter = p; });
            ImGui::Unindent();
        }
        if (modifiersOf(it.type)) {
            ImGui::Indent();
            for (int k = 0; k < 4; ++k) {
                ImGui::PushID(k);
                ImGui::SetNextItemWidth(150 * s);
                std::string mod = it.modifiers[static_cast<std::size_t>(k)];
                if (modifierCombo("##mod", mod, it.type, k))
                    mutate(me::opLabel(ol::kSetShopModifier),
                           [&](auto& v) { v[i].modifiers[static_cast<std::size_t>(k)] = mod; });
                help(k == 0   ? NOX_TRC("editor.props.shop.slot_effectiveness", "Effectiveness")
                     : k == 1 ? NOX_TRC("editor.props.shop.slot_material", "Material")
                     : k == 2 ? NOX_TRC("editor.props.shop.slot_enchantment1", "Enchantment 1")
                              : NOX_TRC("editor.props.shop.slot_enchantment2", "Enchantment 2"));
                if (k % 2 == 0) ImGui::SameLine();
                ImGui::PopID();
            }
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    ImGui::Separator();
    if (items.size() < 255) {
        std::string add = ed_.objects_->browserType();
        const bool canBrowser = std::ranges::find(pickups, add) != pickups.end();
        if (canBrowser && ImGui::Button(nox::l10n::format(NOX_TR("editor.props.add_type", "Add {type}"), {{"type", add}}).c_str()))
            mutate(me::opLabel(ol::kAddShopItem, {{"type", add}}), [&](auto& v) { v.push_back({1, add, {}, {}}); });
        if (canBrowser) ImGui::SameLine();
        std::string pick;
        ImGui::SetNextItemWidth(200 * s);
        if (nameCombo("##addshop", pick, pickups, false, true) && !pick.empty())
            mutate(me::opLabel(ol::kAddShopItem, {{"type", pick}}), [&](auto& v) { v.push_back({1, pick, {}, {}}); });
        help(NOX_TRC("editor.props.shop.add_help", "Add an item to what it sells."));
    }
}

void PropertyPanel::glyphSpells(ObjId id)
{
    const auto& g = std::get<xf::Glyph>(ed_.doc_.objects.at(id).data);
    if (!section(nox::l10n::format(NOX_TR("editor.props.glyph.heading", "Glyph spells ({n})"), {{"n", g.spells.size()}}), "glyph", ImGuiTreeNodeFlags_DefaultOpen)) return;
    const auto mutate = [&](const std::string& lbl, const std::function<void(std::vector<std::string>&)>& f) {
        edit(id, lbl, [&](me::DocObject& c) { f(std::get<xf::Glyph>(c.data).spells); });
    };
    const auto names = me::namesFor(K::Spell, ctx_);
    for (std::size_t i = 0; i < g.spells.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        std::string n = g.spells[i];
        ImGui::SetNextItemWidth(220 * ed_.imgui_->scale());
        if (nameCombo("##s", n, names, false)) mutate(me::opLabel(ol::kSetGlyphSpell), [&](auto& v) { v[i] = n; });
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
            mutate(me::opLabel(ol::kRemoveGlyphSpell), [&](auto& v) { v.erase(v.begin() + static_cast<std::ptrdiff_t>(i)); });
        ImGui::PopID();
    }
    if (g.spells.size() > 5) {
        ImGui::TextColored(editor::themeColours().error, "%s", NOX_TRC("editor.props.glyph.too_many", "The game's glyph holds 5 spells: more run over its other data."));
    }
    std::string add;
    ImGui::SetNextItemWidth(220 * ed_.imgui_->scale());
    if (g.spells.size() < 5 && nameCombo("##add", add, names, false) && !add.empty())
        mutate(me::opLabel(ol::kAddGlyphSpell, {{"name", add}}), [&](auto& v) { v.push_back(add); });
}

void PropertyPanel::rewardLists(ObjId id)
{
    const auto& r = std::get<xf::RewardMarker>(ed_.doc_.objects.at(id).data);
    if (!section(NOX_TR("editor.props.rewards.heading", "Reward lists"), "rlists", ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::TextDisabled("%s", NOX_TRC("editor.props.rewards.about", "Books come from these when \"Use the map's lists\" ticks their kind."));
    // (`listId` the list's own id and English name, `title` its heading in the language in use.)
    const auto list = [&](const char* listId, const std::string& title, const std::vector<std::string>& v, K kind,
                          std::vector<std::string> xf::RewardMarker::*m) {
        ImGui::PushID(listId);
        ImGui::TextUnformatted(title.c_str());
        const auto names = me::namesFor(kind, ctx_);
        for (std::size_t i = 0; i < v.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            ImGui::Bullet();
            ImGui::TextUnformatted(v[i].c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                edit(id, me::opLabel(ol::kRemoveFromList, {{"list", listId}}), [&](me::DocObject& c) {
                    auto& l = std::get<xf::RewardMarker>(c.data).*m;
                    l.erase(l.begin() + static_cast<std::ptrdiff_t>(i));
                });
            }
            ImGui::PopID();
        }
        std::string add;
        ImGui::SetNextItemWidth(200 * ed_.imgui_->scale());
        if (nameCombo("##add", add, names, false) && !add.empty() && std::ranges::find(v, add) == v.end()) {
            edit(id, me::opLabel(ol::kAddToList, {{"list", listId}}),
                 [&](me::DocObject& c) { (std::get<xf::RewardMarker>(c.data).*m).push_back(add); });
        }
        ImGui::PopID();
    };
    list(ol::kRewardSpells.en, NOX_TR("editor.props.rewards.spells", "Spells"), r.spells, K::Spell, &xf::RewardMarker::spells);
    list(ol::kRewardAbilities.en, NOX_TR("editor.props.rewards.abilities", "Abilities"), r.abilities, K::Ability, &xf::RewardMarker::abilities);
    list(ol::kRewardFieldGuides.en, NOX_TR("editor.props.rewards.field_guides", "Field guides"), r.creatures, K::Creature, &xf::RewardMarker::creatures);
}

void PropertyPanel::generator(ObjId id)
{
    const auto& g = std::get<xf::MonsterGenerator>(ed_.doc_.objects.at(id).data);
    if (!section(NOX_TR("editor.props.generator.heading", "Monsters"), "gen", ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::TextWrapped("%s", NOX_TRC("editor.props.generator.about",
                                     "Up to 4 monsters a variant, one picked at random each spawn. Outside quests the game uses variant 1; a quest "
                                     "picks a variant at random each time the map loads."));
    const auto monsters = typesOfClass(nox::things::ObjectClass::Monster);
    const auto mutate = [&](const std::string& lbl, const std::function<void(xf::MonsterGenerator&)>& f) {
        edit(id, lbl, [&](me::DocObject& c) {
            auto& x = std::get<xf::MonsterGenerator>(c.data);
            f(x);
        });
    };
    if (ImGui::BeginTabBar("##variants")) {
        for (int k = 0; k < 3; ++k) {
            const std::size_t kk = static_cast<std::size_t>(k);
            const std::size_t n = kk < g.groups.size() ? g.groups[kk].size() : 0;
            if (!ImGui::BeginTabItem(nox::l10n::format(NOX_TR("editor.props.generator.variant", "Variant {k} ({n})"), {{"k", k + 1}, {"n", n}}).c_str())) continue;
            for (std::size_t i = 0; i < n; ++i) {
                const auto& t = g.groups[kk][i];
                ImGui::PushID(static_cast<int>(i));
                ed_.objects_->drawThumbnail(t.type, 28 * ed_.imgui_->scale());
                ImGui::SameLine();
                std::string type = t.type;
                ImGui::SetNextItemWidth(170 * ed_.imgui_->scale());
                if (nameCombo("##type", type, monsters, false) && type != t.type) {
                    // (A slot whose type changes starts over with the new type's fresh monster.)
                    try {
                        auto fresh = me::freshTemplate(ed_.objects_->factory(), type);
                        mutate(me::opLabel(ol::kSetGeneratorMonster, {{"type", type}}),
                               [&](auto& x) { x.groups[kk][i] = fresh; });
                    } catch (const std::exception& ex) {
                        ed_.status(ex.what());
                    }
                }
                ImGui::SameLine();
                const bool open = templatesOpen_.contains({k, static_cast<int>(i)});
                if (ImGui::SmallButton(open ? NOX_TRI("editor.props.generator.hide", "Hide") : NOX_TRI("editor.props.generator.fields", "Fields"))) {
                    if (open) templatesOpen_.erase({k, static_cast<int>(i)});
                    else templatesOpen_.insert({k, static_cast<int>(i)});
                }
                help(NOX_TRC("editor.props.generator.fields_help", "Its monster's own fields, here (the template the generator copies)."));
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) mutate(me::opLabel(ol::kRemoveGeneratorMonster), [&](auto& x) { x.groups[kk].erase(x.groups[kk].begin() + static_cast<std::ptrdiff_t>(i)); });
                if (open) {
                    if (const auto obj = me::templateObject(t, ed_.things_)) {
                        me::MapDocument one; // (the template alone, for its shared fields)
                        one.objects.emplace(1, *obj);
                        auto fields = me::sharedFields(one, {1}, ctx_);
                        std::erase_if(fields, [](const me::SharedField& f) { return std::string_view(f.desc.group.en) == "Header"; });
                        const Apply apply = [this, id, kk, i](const me::FieldDesc& f, const me::FieldValue& v, std::uint64_t mask) {
                            const auto& gen = std::get<xf::MonsterGenerator>(ed_.doc_.objects.at(id).data);
                            if (kk >= gen.groups.size() || i >= gen.groups[kk].size()) return;
                            const auto keep = gen.groups[kk][i];
                            auto obj2 = me::templateObject(keep, ed_.things_);
                            if (!obj2) return;
                            me::FieldValue nv = v;
                            if (f.kind == K::Flags) {
                                const auto now = static_cast<std::uint64_t>(f.get(*obj2).i);
                                nv.i = static_cast<std::int64_t>((now & ~mask) | (static_cast<std::uint64_t>(v.i) & mask));
                            }
                            f.set(*obj2, nv);
                            const auto t2 = me::makeTemplate(*obj2, ed_.things_, &keep);
                            edit(id, me::opLabel(ol::kSetGeneratorField, {{"field", f.label.en}}),
                                 [&](me::DocObject& c) { std::get<xf::MonsterGenerator>(c.data).groups[kk][i] = t2; });
                        };
                        ImGui::Indent();
                        templateInventory(id, kk, i); // (what it carries first: the fields list is long)
                        ImGui::SeparatorText(NOX_TRC("editor.props.generator.fields", "Fields"));
                        fieldList(fields, apply, t.type, std::nullopt, false, "tpl" + std::to_string(k) + "_" + std::to_string(i));
                        ImGui::Unindent();
                    } else {
                        ImGui::TextDisabled("%s", NOX_TRC("editor.props.generator.unreadable", "(its record can't be read)"));
                    }
                }
                ImGui::PopID();
            }
            if (n < 4) {
                std::string add = ed_.objects_->browserType();
                const bool canBrowser = std::ranges::find(monsters, add) != monsters.end();
                const auto addMonster = [&](const std::string& type) {
                    try {
                        auto fresh = me::freshTemplate(ed_.objects_->factory(), type);
                        mutate(me::opLabel(ol::kAddGeneratorMonster, {{"type", type}}),
                               [&](auto& x) {
                                   if (x.groups.size() < 3) x.groups.resize(3);
                                   x.groups[kk].push_back(fresh);
                               });
                    } catch (const std::exception& ex) {
                        ed_.status(ex.what());
                    }
                };
                if (canBrowser && ImGui::Button(nox::l10n::format(NOX_TR("editor.props.add_type", "Add {type}"), {{"type", add}}).c_str())) addMonster(add);
                if (canBrowser) ImGui::SameLine();
                std::string pick;
                ImGui::SetNextItemWidth(200 * ed_.imgui_->scale());
                if (nameCombo("##add", pick, monsters, false) && !pick.empty()) addMonster(pick);
                help(NOX_TRC("editor.props.generator.add_help", "Add a monster to this variant."));
                // A monster dragged from the content browser.
                if (const auto name = droppedThing(NOX_TRI("editor.props.generator.drop", "drop a monster here")); name && std::ranges::find(monsters, *name) != monsters.end())
                    addMonster(*name);
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void PropertyPanel::templateInventory(ObjId id, std::size_t group, std::size_t slot)
{
    // The template's monster and items as a document of their own (ids by stream position): the
    // ordinary inventory ops on it, each turned into one op on the generator.
    const me::TemplateSlot where{id, group, slot};
    const auto one = me::templateDocument(ed_.doc_, where, ed_.things_);
    const int k = static_cast<int>(group), sl = static_cast<int>(slot);
    if (!one) {
        ImGui::TextDisabled("%s", NOX_TRC("editor.props.template.items_unreadable", "(its items' records can't be read: they're kept as stored)"));
        return;
    }
    const auto items = one->childrenOf(1);
    ImGui::PushID(("tinv" + std::to_string(k) + "_" + std::to_string(sl)).c_str());
    ImGui::SeparatorText(nox::l10n::format(NOX_TR("editor.props.inventory.heading", "Inventory ({n})"), {{"n", items.size()}}).c_str());
    help(NOX_TRC("editor.props.template.inventory_help",
                 "What this monster carries. Each monster the generator makes gets copies of these (an NPC wears the worn ones)."));
    const auto& f = ed_.objects_->factory();
    const float s = ed_.imgui_->scale();
    // Performs an edit of the template's document (made by `inner` from a fresh copy of it).
    const auto perform = [this, where](const std::function<me::Op(const me::MapDocument&)>& inner) {
        try {
            const auto d = me::templateDocument(ed_.doc_, where, ed_.things_);
            if (!d) return false;
            return ed_.perform(me::templateEditOp(ed_.doc_, where, inner(*d), ed_.things_));
        } catch (const std::exception& ex) {
            ed_.status(ex.what());
            return false;
        }
    };
    if (!one->objects.at(1).header.details && items.empty())
        ImGui::TextDisabled("%s", NOX_TRC("editor.props.inventory.adds_details", "(adding an item gives it the header details that hold an inventory)"));
    for (std::size_t i = 0; i < items.size(); ++i) {
        const ObjId item = items[i];
        const me::DocObject& it = one->objects.at(item);
        ImGui::PushID(static_cast<int>(item));
        ed_.objects_->drawThumbnail(it.type, 24 * s);
        ImGui::SameLine();
        const auto key = std::tuple(k, sl, static_cast<int>(item));
        const bool open = templateItemsOpen_.contains(key);
        const auto nested = one->childrenOf(item).size();
        const std::string text = label(it) + (nested ? " (+" + std::to_string(nested) + ")" : "") + "##sel";
        if (ImGui::Selectable(text.c_str(), open, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 215 * s), 0))) {
            if (open) templateItemsOpen_.erase(key);
            else templateItemsOpen_.insert(key);
        }
        help(NOX_TRC("editor.props.inventory.click_help", "Click: its own fields, here."));
        ImGui::SameLine();
        bool done = false;
        bool worn = it.header.details && (it.header.details->flags & me::ObjectFlag::Equipped);
        if (ImGui::Checkbox(NOX_TRI("editor.props.inventory.worn", "Worn"), &worn)) done = perform([&](const me::MapDocument& d) { return me::setEquippedOp(d, item, worn, &f); });
        help(NOX_TRC("editor.props.template.worn_help", "Worn (EQUIPPED): the monster wears or wields it (an NPC the generator makes wears it too)."));
        ImGui::SameLine();
        if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0) done = perform([&](const me::MapDocument& d) { return me::moveItemOp(d, item, i - 1); });
        ImGui::SameLine();
        if (ImGui::ArrowButton("##dn", ImGuiDir_Down) && i + 1 < items.size()) done = perform([&](const me::MapDocument& d) { return me::moveItemOp(d, item, i + 1); });
        ImGui::SameLine();
        if (ImGui::SmallButton(NOX_TRI("editor.props.inventory.clone", "Clone"))) done = perform([&](const me::MapDocument& d) { return me::cloneItemOp(d, item); });
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            done = perform([&](const me::MapDocument&) {
                me::Op op;
                op.label = me::opLabel(ol::kRemoveItem, {{"type", it.type}});
                op.parts.push_back(me::RemoveObjects{{item}});
                return op;
            });
        }
        if (done) {
            // (Stream positions moved: the open rows start over.)
            std::erase_if(templateItemsOpen_, [&](const auto& e) { return std::get<0>(e) == k && std::get<1>(e) == sl; });
            ImGui::PopID();
            break;
        }
        if (open) {
            ImGui::Indent();
            std::vector<me::SharedField> shown;
            for (const auto& sf : me::sharedFields(*one, {item}, ctx_)) {
                if (sf.desc.id != "header.position") shown.push_back(sf); // (an item is where its owner is)
            }
            const Apply apply = [this, perform, item](const me::FieldDesc& fd, const me::FieldValue& v, std::uint64_t mask) {
                perform([&](const me::MapDocument& d) {
                    switch (fd.special) {
                    case me::FieldDesc::Special::Type: return me::changeTypeOp(d, ed_.objects_->factory(), {item}, v.s);
                    case me::FieldDesc::Special::Extent: return me::setExtentOp(d, item, static_cast<std::uint32_t>(v.i));
                    case me::FieldDesc::Special::Details: return me::setDetailsOp(d, item, v.i != 0, &ed_.objects_->factory());
                    case me::FieldDesc::Special::None: break;
                    }
                    return me::setFieldOp(d, {item}, fd.id, v, ctx_, mask);
                });
            };
            fieldList(shown, apply, it.type, std::nullopt, false, "titem" + std::to_string(k) + "_" + std::to_string(sl) + "_" + std::to_string(item));
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    if (items.size() < 255) {
        addItemRow([&](const std::string& type) { perform([&](const me::MapDocument& d) { return me::addItemOp(d, f, 1, type); }); });
    }
    ImGui::PopID();
}

void PropertyPanel::lightKeys(ObjId id)
{
    const auto& l = std::get<xf::InvisibleLight>(ed_.doc_.objects.at(id).data);
    if (!section(NOX_TR("editor.props.light.heading", "Light keys"), "lkeys", ImGuiTreeNodeFlags_DefaultOpen)) return;
    // A live preview: the colour and intensity as they animate.
    const std::uint32_t frame = static_cast<std::uint32_t>(SDL_GetTicks() * 30 / 1000);
    const auto c = lightColourNow(l, frame);
    const float i = lightIntensityNow(l, frame);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const float r = 22 * ed_.imgui_->scale();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float glow = std::clamp(std::fabs(i) / 31.0f, 0.1f, 1.0f);
    dl->AddRectFilled(at, ImVec2(at.x + r * 2, at.y + r * 2), col(10, 10, 12));
    dl->AddCircleFilled(ImVec2(at.x + r, at.y + r), r * glow, IM_COL32(c[0], c[1], c[2], l.isAnti ? 90 : 220));
    ImGui::Dummy(ImVec2(r * 2, r * 2));
    ImGui::SameLine();
    char intensity[32];
    std::snprintf(intensity, sizeof intensity, "%.1f", i);
    ImGui::TextDisabled("%s", nox::l10n::format(l.isAnti ? NOX_TR("editor.props.light.now_anti", "now: colour {r} {g} {b}, intensity {intensity}, reach {reach} (anti-light)")
                                                         : NOX_TR("editor.props.light.now", "now: colour {r} {g} {b}, intensity {intensity}, reach {reach}"),
                                                {{"r", c[0]}, {"g", c[1]}, {"b", c[2]}, {"intensity", intensity}, {"reach", lightcone::radiusOf(i)}})
                                  .c_str());
    if (const auto cone = lightConeNow(ed_.doc_, ed_.things_, ed_.doc_.objects.at(id), frame)) {
        // (whole degrees, as the game turns them; a cone never darkens: the game's cone path ignores "anti")
        const bool dark = cone->width == 0 || cone->width >= 0x8000;
        ImGui::TextDisabled("%s", nox::l10n::format(dark ? NOX_TR("editor.props.light.cone_dark", "cone: facing {facing}, {width} either side (lights nothing)")
                                                         : NOX_TR("editor.props.light.cone", "cone: facing {facing}, {width} either side"),
                                                    {{"facing", lightcone::degreesFromAngle(cone->direction)}, {"width", lightcone::degreesFromAngle(cone->width)}})
                                      .c_str());
    }
    if ((l.animFlags & 0xC0) != 0 && !lightcone::coneAnim(l).updates) {
        // (ColorLightUpdateDraw drops itself at its first run for a light with no keys at all)
        ImGui::TextColored(editor::themeColours().unknown, "%s",
                           NOX_TRC("editor.props.light.no_keys", "It won't turn or aim without a colour, intensity or cone key."));
    }
    const auto mutate = [&](const std::string& lbl, const std::function<void(xf::InvisibleLight&)>& f) {
        edit(id, lbl, [&](me::DocObject& x) { f(std::get<xf::InvisibleLight>(x.data)); });
    };
    // Colour keys: a black key ends the list (the client counts the keys before it).
    std::size_t n = 0;
    while (n < 16 && (l.colorKeys[n][0] | l.colorKeys[n][1] | l.colorKeys[n][2]) != 0) ++n;
    ImGui::TextUnformatted(NOX_TRC("editor.props.light.colour_sequence", "Colour sequence"));
    help(NOX_TRC("editor.props.light.colour_sequence_help", "The colours it fades through, a colour step apart; black ends the list. Fewer than 2: no animation."));
    for (std::size_t k = 0; k < std::min<std::size_t>(n + 1, 16); ++k) {
        ImGui::PushID(static_cast<int>(k));
        if (k % 8) ImGui::SameLine();
        if (std::array<std::uint8_t, 3> v{}; colourPick("##ck", l.colorKeys[k], v, ImGuiColorEditFlags_NoInputs)) {
            if ((v[0] | v[1] | v[2]) == 0) v = {1, 1, 1}; // (black would end the list here)
            mutate(me::opLabel(ol::kSetColourKey), [&](auto& x) { x.colorKeys[k] = v; });
        }
        help(k < n ? NOX_TRC("editor.props.light.key_help", "A key (right click: remove it)") : NOX_TRC("editor.props.light.add_key", "Add a key"));
        if (k < n && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            mutate(me::opLabel(ol::kRemoveColourKey), [&](auto& x) {
                for (std::size_t j = k; j + 1 < 16; ++j) x.colorKeys[j] = x.colorKeys[j + 1];
                x.colorKeys[15] = {};
            });
        }
        ImGui::PopID();
    }
    // Intensity and cone keys: 0 ends each list.
    // (`keysId` the list's own; `title` its heading, `setLabel` its edit's, `tip` its help, in the language in use.)
    const auto keys = [&](const char* keysId, const char* title, const std::string& setLabel, const char* tip, const std::array<std::uint8_t, 16>& arr,
                          std::array<std::uint8_t, 16> xf::InvisibleLight::*m) {
        ImGui::PushID(keysId);
        std::size_t len = 0;
        while (len < 16 && arr[len] != 0) ++len;
        ImGui::TextUnformatted(title);
        help(tip);
        for (std::size_t k = 0; k < std::min<std::size_t>(len + 1, 16); ++k) {
            ImGui::PushID(static_cast<int>(k));
            if (k % 8) ImGui::SameLine();
            if (const auto v = intOnRelease("##k", arr[k], 34)) {
                const int nv = std::clamp(*v, 0, 255);
                mutate(setLabel, [&](auto& x) {
                    auto& a = x.*m;
                    a[k] = static_cast<std::uint8_t>(nv);
                    if (nv == 0) {
                        for (std::size_t j = k; j < 16; ++j) a[j] = 0; // (0 ends it: the rest go)
                    }
                });
            }
            ImGui::PopID();
        }
        ImGui::PopID();
    };
    keys("Intensity keys", NOX_TRC("editor.props.light.intensity_keys", "Intensity keys"), me::opLabel(ol::kSetIntensityKeys),
         NOX_TRC("editor.props.light.intensity_keys_help", "Intensities it pulses through, an intensity step apart (0 ends the list)."), l.intensityKeys,
         &xf::InvisibleLight::intensityKeys);
    keys("Cone keys", NOX_TRC("editor.props.light.cone_keys", "Cone keys"), me::opLabel(ol::kSetConeKeys),
         NOX_TRC("editor.props.light.cone_keys_help",
                 "Cone widths in degrees it sweeps through, a cone step apart (0 ends the list). (The old editor took these for radius keys.)"),
         l.coneKeys, &xf::InvisibleLight::coneKeys);
}

void PropertyPanel::inventory(ObjId owner)
{
    const auto items = ed_.doc_.childrenOf(owner);
    const me::DocObject& o = ed_.doc_.objects.at(owner);
    if (!section(nox::l10n::format(NOX_TR("editor.props.inventory.heading", "Inventory ({n})"), {{"n", items.size()}}), ("inv" + std::to_string(owner)).c_str(),
                 items.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen))
        return;
    if (!o.header.details)
        ImGui::TextDisabled("%s", NOX_TRC("editor.props.inventory.adds_details", "(adding an item gives it the header details that hold an inventory)"));
    const auto& f = ed_.objects_->factory();
    const float s = ed_.imgui_->scale();
    for (std::size_t i = 0; i < items.size(); ++i) {
        const ObjId item = items[i];
        const me::DocObject& it = ed_.doc_.objects.at(item);
        ImGui::PushID(static_cast<int>(item));
        ed_.objects_->drawThumbnail(it.type, 24 * s);
        ImGui::SameLine();
        const bool open = itemsOpen_.contains(item);
        if (ImGui::Selectable((label(it) + "##sel").c_str(), open, ImGuiSelectableFlags_AllowOverlap, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 215 * s), 0))) {
            if (open) itemsOpen_.erase(item);
            else itemsOpen_.insert(item);
        }
        help(NOX_TRC("editor.props.inventory.click_help", "Click: its own fields, here."));
        ImGui::SameLine();
        bool worn = it.header.details && (it.header.details->flags & me::ObjectFlag::Equipped);
        if (ImGui::Checkbox(NOX_TRI("editor.props.inventory.worn", "Worn"), &worn)) ed_.perform(me::setEquippedOp(ed_.doc_, item, worn, &f));
        help(NOX_TRC("editor.props.inventory.worn_help", "Worn (EQUIPPED): a creature wears or wields it."));
        ImGui::SameLine();
        if (ImGui::ArrowButton("##up", ImGuiDir_Up) && i > 0) ed_.perform(me::moveItemOp(ed_.doc_, item, i - 1));
        ImGui::SameLine();
        if (ImGui::ArrowButton("##dn", ImGuiDir_Down) && i + 1 < items.size()) ed_.perform(me::moveItemOp(ed_.doc_, item, i + 1));
        ImGui::SameLine();
        if (ImGui::SmallButton(NOX_TRI("editor.props.inventory.clone", "Clone"))) {
            try {
                ed_.perform(me::cloneItemOp(ed_.doc_, item));
            } catch (const std::exception& ex) {
                ed_.status(ex.what());
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            me::Op op;
            op.label = me::opLabel(ol::kRemoveItem, {{"type", it.type}});
            op.parts.push_back(me::RemoveObjects{{item}});
            ed_.perform(op);
            itemsOpen_.erase(item);
            ImGui::PopID();
            break;
        }
        if (open) {
            ImGui::Indent();
            const auto fields = me::sharedFields(ed_.doc_, {item}, ctx_);
            std::vector<me::SharedField> shown;
            for (const auto& sf : fields) {
                if (sf.desc.id != "header.position") shown.push_back(sf); // (an item is where its owner is)
            }
            fieldList(shown, selectionApply({item}), it.type, std::nullopt, false, "item" + std::to_string(item));
            lists(item);
            if (!ed_.doc_.childrenOf(item).empty()) inventory(item); // (what it carries in turn)
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    if (items.size() < 255) {
        addItemRow([&](const std::string& type) {
            try {
                ed_.perform(me::addItemOp(ed_.doc_, f, owner, type));
            } catch (const std::exception& ex) {
                ed_.status(ex.what());
            }
        });
    }
}

// --- The map's overlays: links, previews, gizmos -----------------------------------------------------------

void PropertyPanel::drawOverlay(ImDrawList* dl, const ImVec2& origin)
{
    const auto& cam = ed_.camera_;
    const float z = cam.zoom;
    const auto S = [&](float x, float y) { return ImVec2(origin.x + (x - cam.left()) * z, origin.y + (y - cam.top()) * z); };
    const auto& doc = ed_.doc_;
    const auto arrow = [&](ImVec2 a, ImVec2 b, ImU32 c, float thick = 1.5f) {
        dl->AddLine(a, b, c, thick);
        const float dx = b.x - a.x, dy = b.y - a.y, len = std::hypot(dx, dy);
        if (len < 16) return;
        const float ux = dx / len, uy = dy / len;
        const ImVec2 tip(b.x - ux * 6, b.y - uy * 6);
        dl->AddTriangleFilled(tip, ImVec2(tip.x - ux * 9 - uy * 4.5f, tip.y - uy * 9 + ux * 4.5f), ImVec2(tip.x - ux * 9 + uy * 4.5f, tip.y - uy * 9 - ux * 4.5f), c);
    };
    const auto& sel = ed_.selection_.objects;
    if (ed_.settings_.layers.links && ed_.settings_.layers.objects) {
        if (worldByExtentRevision_ != ed_.history_.revision()) {
            worldByExtentRevision_ = ed_.history_.revision();
            worldByExtent_.clear();
            for (const auto& [id, o] : doc.objects) {
                if (o.parent == 0) worldByExtent_.try_emplace(o.header.extent, id);
            }
        }
        // A link is drawn hot when either end is selected (the selected object's incoming links too).
        bool srcHot = false;
        const me::DocObject* linked = nullptr;
        const auto target = [&](std::uint32_t e) -> const me::DocObject* {
            const auto it = e ? worldByExtent_.find(e) : worldByExtent_.end();
            const auto o = it == worldByExtent_.end() ? doc.objects.end() : doc.objects.find(it->second);
            linked = o == doc.objects.end() ? nullptr : &o->second;
            return linked;
        };
        const auto linkHot = [&](std::uint32_t e) {
            const auto it = worldByExtent_.find(e);
            return srcHot || (e && it != worldByExtent_.end() && sel.contains(it->second));
        };
        for (const auto& [id, o] : doc.objects) {
            if (o.parent != 0) continue;
            srcHot = sel.contains(id);
            const ImVec2 p = S(o.header.x, o.header.y);
            std::visit(
                [&](const auto& x) {
                    using T = std::decay_t<decltype(x)>;
                    const bool hot = srcHot;
                    const int a = hot ? 255 : 150;
                    const auto linkTo = [&](std::uint32_t e, ImU32 c) {
                        if (!target(e)) return;
                        const bool h = linkHot(e);
                        arrow(p, S(linked->header.x, linked->header.y), (c & ~IM_COL32_A_MASK) | (static_cast<ImU32>(h ? 255 : 150) << IM_COL32_A_SHIFT), h ? 2.5f : 1.5f);
                    };
                    if constexpr (std::is_same_v<T, xf::Transporter>) {
                        linkTo(x.targetExtent, col(190, 120, 255));
                    } else if constexpr (std::is_same_v<T, xf::Elevator> || std::is_same_v<T, xf::ElevatorShaft>) {
                        linkTo(x.linkedExtent, col(120, 200, 255));
                    } else if constexpr (std::is_same_v<T, xf::InvisibleLight>) {
                        linkTo(x.target, col(255, 240, 150));
                    } else if constexpr (std::is_same_v<T, xf::Mover>) {
                        linkTo(x.movedExtent, col(255, 170, 80));
                        // Its path: the first waypoint, then each one's first link (a preview of where it goes).
                        const auto* w = me::findWaypoint(doc, x.waypoint);
                        const bool pathHot = hot || (w && ed_.selection_.waypoints.contains(w->id));
                        ImVec2 from = p;
                        std::set<std::uint32_t> seen;
                        for (int step = 0; w && step < 64 && seen.insert(w->id).second; ++step) {
                            const ImVec2 to = S(w->x, w->y);
                            arrow(from, to, col(255, 200, 80, pathHot ? 220 : 110), pathHot ? 2.0f : 1.0f);
                            from = to;
                            w = w->links.empty() ? nullptr : me::findWaypoint(doc, w->links.front().target);
                        }
                    } else if constexpr (std::is_same_v<T, xf::Glyph>) {
                        if (x.targetX != 0 || x.targetY != 0) {
                            const ImVec2 t = S(x.targetX, x.targetY);
                            arrow(p, t, col(255, 90, 90, a));
                            dl->AddCircle(t, 4, col(255, 90, 90, a));
                        }
                    } else if constexpr (std::is_same_v<T, xf::Exit>) {
                        if (hot && (x.x != 0 || x.y != 0)) {
                            const ImVec2 t = S(x.x, x.y);
                            arrow(p, t, col(120, 255, 200, a));
                            dl->AddText(ImVec2(t.x + 5, t.y - 7), col(120, 255, 200, a), NOX_TRC("editor.props.overlay.return_point", "return point"));
                        }
                    } else if constexpr (std::is_same_v<T, xf::Hole>) {
                        if (x.fallX != 0 || x.fallY != 0) {
                            const ImVec2 t = S(static_cast<float>(x.fallX), static_cast<float>(x.fallY));
                            arrow(p, t, col(200, 160, 110, a));
                            dl->AddCircle(t, 5, col(200, 160, 110, a));
                        }
                    }
                },
                o.data);
        }
    }
    // The selected light's reach and colour, the selected sentry's beam.
    const std::uint32_t frame = static_cast<std::uint32_t>(SDL_GetTicks() * 30 / 1000);
    for (const ObjId id : sel) {
        const auto it = doc.objects.find(id);
        if (it == doc.objects.end()) continue;
        const auto& o = it->second;
        const ImVec2 p = S(o.header.x, o.header.y);
        if (const auto* l = std::get_if<xf::InvisibleLight>(&o.data)) {
            const auto c = lightColourNow(*l, frame);
            // (The game's radius for the intensity: whole, as the drawable's LightRadius holds it.)
            const auto reach = static_cast<float>(lightcone::radiusOf(lightIntensityNow(*l, frame)));
            const float r = reach * z;
            if (const auto cone = lightConeNow(doc, ed_.things_, o, frame)) {
                // A cone: the kite the game lights (as it turns, sweeps or aims), and its reach faintly.
                dl->AddCircle(p, r, IM_COL32(c[0], c[1], c[2], 70), 0, 1.0f);
                drawLightCone(dl, S, o.header.x, o.header.y, reach, *cone, IM_COL32(c[0], c[1], c[2], 220), true);
            } else {
                dl->AddCircleFilled(p, r, IM_COL32(c[0], c[1], c[2], l->isAnti ? 30 : 45));
                dl->AddCircle(p, r, IM_COL32(c[0], c[1], c[2], 200), 0, 1.5f);
            }
        } else if (const auto* sn = std::get_if<xf::Sentry>(&o.data)) {
            const float a = sn->basePosition + sn->rotateSpeed * static_cast<float>(frame % 100000);
            dl->AddLine(p, ImVec2(p.x + std::cos(sn->basePosition) * 80 * z, p.y + std::sin(sn->basePosition) * 80 * z), col(255, 80, 200, 220), 2);
            dl->AddLine(p, ImVec2(p.x + std::cos(a) * 80 * z, p.y + std::sin(a) * 80 * z), col(255, 80, 200, 90), 1.5f);
        }
    }

    // The gizmos: arrows along the floor's two diagonals, a centre square, and the ring for facing.
    gizmoVisible_ = false;
    if (ed_.tool_ != MapEditor::Tool::Select || ed_.selection_.empty() || ed_.pick_) return;
    const auto b = me::bounds(doc, ed_.selection_);
    if (!b) return;
    gizmoVisible_ = true;
    gizmoCentre_ = {(b->first.x + b->second.x) / 2, (b->first.y + b->second.y) / 2};
    gizmoTurns_ = false;
    for (const ObjId id : sel) {
        if (const auto it = doc.objects.find(id); it != doc.objects.end() && me::facingKind(it->second) != me::FacingKind::None) gizmoTurns_ = true;
    }
    // (Dragged: the selection is shown moved already while the preview is up, its bounds with it.)
    const bool offset = gizmo_ != Gizmo::None && !ed_.preview_.active();
    const float dx = offset ? gizmoDx_ : 0, dy = offset ? gizmoDy_ : 0;
    const ImVec2 c = S(gizmoCentre_.x + dx, gizmoCentre_.y + dy);
    const float L = 52 * ed_.imgui_->scale();
    const float k = 0.70710678f;
    const ImU32 ca = gizmo_ == Gizmo::MoveA ? col(255, 240, 120) : col(240, 90, 90);
    const ImU32 cb = gizmo_ == Gizmo::MoveB ? col(255, 240, 120) : col(90, 200, 90);
    arrow(c, ImVec2(c.x + L * k, c.y + L * k), ca, 3);
    arrow(c, ImVec2(c.x + L * k, c.y - L * k), cb, 3);
    const float q = 6 * ed_.imgui_->scale();
    dl->AddRectFilled(ImVec2(c.x - q, c.y - q), ImVec2(c.x + q, c.y + q), gizmo_ == Gizmo::MoveFree ? col(255, 240, 120) : col(220, 220, 240, 200));
    if (gizmoTurns_) {
        const float R = 74 * ed_.imgui_->scale();
        dl->AddCircle(c, R, gizmo_ == Gizmo::Rotate ? col(255, 240, 120) : col(120, 170, 255, 200), 64, 2.5f);
        if (gizmo_ == Gizmo::Rotate) {
            char t[32];
            std::snprintf(t, sizeof t, "%+.0f", gizmoTurn_);
            dl->AddText(ImVec2(c.x + R + 6, c.y - 8), col(255, 240, 120),
                        nox::l10n::format(NOX_TR("editor.props.overlay.turn_degrees", "{n} deg"), {{"n", t}}).c_str());
            const float a0 = std::atan2(gizmoStart_.y - gizmoCentre_.y, gizmoStart_.x - gizmoCentre_.x);
            const float a1 = a0 + gizmoTurn_ * kPi / 180;
            dl->AddLine(c, ImVec2(c.x + std::cos(a0) * R, c.y + std::sin(a0) * R), col(255, 240, 120, 120), 1.5f);
            dl->AddLine(c, ImVec2(c.x + std::cos(a1) * R, c.y + std::sin(a1) * R), col(255, 240, 120), 2.0f);
        }
    }
}

bool PropertyPanel::gizmoInput(const me::WorldPoint& w, bool hovered)
{
    if (!gizmoVisible_ && gizmo_ == Gizmo::None) return false;
    const float z = ed_.camera_.zoom;
    const float s = ed_.imgui_->scale();
    // In screen pixels from the gizmo's centre.
    const float px = (w.x - gizmoCentre_.x) * z, py = (w.y - gizmoCentre_.y) * z;
    const float k = 0.70710678f;
    if (gizmo_ == Gizmo::None) {
        if (!hovered || !ImGui::IsMouseClicked(ImGuiMouseButton_Left)) return false;
        const float L = 52 * s;
        const auto nearSeg = [&](float ux, float uy) {
            const float t = px * ux + py * uy;
            const float d = std::fabs(px * uy - py * ux);
            return t > 10 * s && t < L + 6 && d < 7 * s;
        };
        Gizmo g = Gizmo::None;
        if (std::fabs(px) <= 7 * s && std::fabs(py) <= 7 * s) g = Gizmo::MoveFree;
        else if (nearSeg(k, k)) g = Gizmo::MoveA;
        else if (nearSeg(k, -k)) g = Gizmo::MoveB;
        else if (gizmoTurns_ && std::fabs(std::hypot(px, py) - 74 * s) < 7 * s) g = Gizmo::Rotate;
        if (g == Gizmo::None) return false;
        gizmo_ = g;
        gizmoStart_ = w;
        gizmoDx_ = gizmoDy_ = gizmoTurn_ = 0;
        return true;
    }
    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float ddx = w.x - gizmoStart_.x, ddy = w.y - gizmoStart_.y;
        switch (gizmo_) {
        case Gizmo::MoveFree:
            gizmoDx_ = ed_.snapValue(ddx);
            gizmoDy_ = ed_.snapValue(ddy);
            break;
        case Gizmo::MoveA: {
            const float d = ed_.snapValue((ddx + ddy) / 2);
            gizmoDx_ = gizmoDy_ = d;
            break;
        }
        case Gizmo::MoveB: {
            const float d = ed_.snapValue((ddx - ddy) / 2);
            gizmoDx_ = d;
            gizmoDy_ = -d;
            break;
        }
        case Gizmo::Rotate: {
            const float a0 = std::atan2(gizmoStart_.y - gizmoCentre_.y, gizmoStart_.x - gizmoCentre_.x);
            const float a1 = std::atan2(w.y - gizmoCentre_.y, w.x - gizmoCentre_.x);
            float t = (a1 - a0) * 180 / kPi;
            while (t > 180) t -= 360;
            while (t < -180) t += 360;
            gizmoTurn_ = ImGui::GetIO().KeyCtrl ? t : std::round(t / 5) * 5;
            break;
        }
        case Gizmo::None: break;
        }
        // Live: the move or the turn the release will make, snapped the same.
        ed_.previewDrag({gizmo_ == Gizmo::Rotate ? 5.0f : 4.0f, gizmoDx_, gizmoDy_, gizmoTurn_}, [this](std::optional<me::Selection>& moved) {
            return gizmo_ == Gizmo::Rotate ? turnOp() : moveOp(moved);
        });
        return true;
    }
    // Let go: one op.
    const Gizmo was = gizmo_;
    gizmo_ = Gizmo::None;
    ed_.endPreview(); // (the document as it was: the drag's one op from it)
    if (was == Gizmo::Rotate) {
        if (gizmoTurn_ != 0) ed_.perform(turnOp());
    } else if (gizmoDx_ != 0 || gizmoDy_ != 0) {
        std::optional<me::Selection> moved;
        if (ed_.perform(moveOp(moved)) && moved) ed_.setSelection(std::move(*moved), true);
    }
    gizmoDx_ = gizmoDy_ = gizmoTurn_ = 0;
    return true;
}

me::Op PropertyPanel::turnOp() const
{
    // The selection's things that turn, by the ring's angle (nothing for no turn).
    if (gizmoTurn_ == 0) return {};
    std::vector<std::pair<ObjId, me::DocObject>> turned;
    for (const ObjId id : ed_.selection_.objects) {
        me::DocObject o = ed_.doc_.objects.at(id);
        if (const auto deg = me::facingDegrees(o); deg && me::setFacingDegrees(o, *deg + gizmoTurn_)) turned.emplace_back(id, std::move(o));
    }
    char deg[24];
    std::snprintf(deg, sizeof deg, "%+.0f", gizmoTurn_);
    return me::editObjectsOp(ed_.doc_, turned, me::opLabel(ol::kTurn, {{"n", deg}}));
}

me::Op PropertyPanel::moveOp(std::optional<me::Selection>& moved) const
{
    // The selection moved by the arrows' or the square's offset; `moved` the selection after.
    if (gizmoDx_ == 0 && gizmoDy_ == 0) return {};
    me::Selection after;
    me::Op op = me::moveOp(ed_.doc_, ed_.selection_, gizmoDx_, gizmoDy_, &after);
    moved = std::move(after);
    return op;
}

// --- Test steps --------------------------------------------------------------------------------------------

bool PropertyPanel::runStep(const std::string& step)
{
    // "select-extent:N" selects the object with that extent; "prop:FIELD=VALUE" sets a field on the
    // selection (VALUE: a number, a name, "x,y" for a point, "r,g,b" for a colour, "+0xBITS" /
    // "-0xBITS" to set / clear flag bits); "change-type:T"; "add-item:T"; "item-open:N" shows the
    // Nth inventory item's fields; "template-add:V,T"; "template-open:V,S"; "template-item-add:V,S,T",
    // "template-item-open:V,S,N", "template-item-equip:V,S,N" (a template's inventory); "reorder-extents";
    // "linked-from-go:N" ("+N" with Shift) the Nth "Linked from" row's Go to.
    if (step.starts_with("select-extent:")) {
        const auto e = static_cast<std::uint32_t>(std::strtoul(step.c_str() + 14, nullptr, 10));
        me::Selection s;
        for (const auto id : me::objectsWithExtent(ed_.doc_, e)) {
            if (ed_.doc_.objects.at(id).parent == 0) s.objects.insert(id);
        }
        ed_.setSelection(std::move(s));
        return true;
    }
    if (step.starts_with("prop:")) {
        const auto eq = step.find('=');
        if (eq == std::string::npos) return true;
        const std::string field = step.substr(5, eq - 5), value = step.substr(eq + 1);
        const std::vector<ObjId> ids(ed_.selection_.objects.begin(), ed_.selection_.objects.end());
        if (ids.empty()) return true;
        const auto shared = me::sharedFields(ed_.doc_, ids, ctx_);
        const auto f = std::ranges::find(shared, field, [](const me::SharedField& s2) { return s2.desc.id; });
        if (f == shared.end()) {
            ed_.status("No field " + field);
            return true;
        }
        me::FieldValue v = f->value;
        std::uint64_t mask = ~0ull;
        if (f->desc.kind == K::Flags && (value[0] == '+' || value[0] == '-')) {
            mask = std::strtoull(value.c_str() + 1, nullptr, 0);
            v.i = value[0] == '+' ? static_cast<std::int64_t>(mask) : 0;
        } else if (f->desc.kind == K::Point) {
            std::sscanf(value.c_str(), "%lf,%lf", &v.f, &v.g);
        } else if (f->desc.kind == K::Color) {
            int r = 0, g = 0, b = 0;
            std::sscanf(value.c_str(), "%d,%d,%d", &r, &g, &b);
            v.rgb = {static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b)};
        } else if (f->desc.kind == K::Float || f->desc.kind == K::Angle) {
            v.f = std::atof(value.c_str());
        } else if (f->desc.kind == K::Int || f->desc.kind == K::Enum || f->desc.kind == K::Bool || f->desc.kind == K::Flags || f->desc.kind == K::Extent ||
                   f->desc.kind == K::Waypoint || f->desc.kind == K::Direction || f->desc.kind == K::DoorDirection) {
            v.i = std::strtoll(value.c_str(), nullptr, 0);
        } else {
            v.s = value;
        }
        selectionApply(ids)(f->desc, v, mask);
        return true;
    }
    if (step.starts_with("light-key:")) {
        // "light-key:KIND,I=V": the selected invisible light's key I of colour ("r g b"), intensity or cone, as the keys' inputs set it.
        char kind[16] = {};
        int index = 0, a = 0, b = 0, c = 0;
        if (ed_.selection_.objects.size() != 1 ||
            std::sscanf(step.c_str() + 10, "%15[^,],%d=%d %d %d", kind, &index, &a, &b, &c) < 3 || index < 0 || index > 15)
            return true;
        const ObjId id = *ed_.selection_.objects.begin();
        if (!std::holds_alternative<xf::InvisibleLight>(ed_.doc_.objects.at(id).data)) return true;
        const std::string k = kind;
        const auto i = static_cast<std::size_t>(index);
        const auto byte = [](int v) { return static_cast<std::uint8_t>(std::clamp(v, 0, 255)); };
        edit(id, me::opLabel(ol::kSetLightKey), [&](me::DocObject& x) {
            auto& l = std::get<xf::InvisibleLight>(x.data);
            if (k == "colour") l.colorKeys[i] = {byte(a), byte(b), byte(c)};
            else if (k == "intensity") l.intensityKeys[i] = byte(a);
            else if (k == "cone") l.coneKeys[i] = byte(a);
        });
        return true;
    }
    if (step.starts_with("change-type:")) {
        if (!ed_.selection_.objects.empty()) ed_.perform(me::changeTypeOp(ed_.doc_, ed_.objects_->factory(), ed_.selection_.objects, step.substr(12)));
        return true;
    }
    if (step.starts_with("add-item:")) {
        if (ed_.selection_.objects.size() == 1) ed_.perform(me::addItemOp(ed_.doc_, ed_.objects_->factory(), *ed_.selection_.objects.begin(), step.substr(9)));
        return true;
    }
    if (step.starts_with("item-open:")) {
        if (ed_.selection_.objects.size() == 1) {
            const auto items = ed_.doc_.childrenOf(*ed_.selection_.objects.begin());
            const auto n = static_cast<std::size_t>(std::atoi(step.c_str() + 10));
            if (n < items.size()) itemsOpen_.insert(items[n]);
        }
        return true;
    }
    if (step.starts_with("template-add:")) {
        const auto comma = step.find(',');
        if (ed_.selection_.objects.size() == 1 && comma != std::string::npos) {
            const auto k = static_cast<std::size_t>(std::atoi(step.c_str() + 13));
            const std::string type = step.substr(comma + 1);
            const ObjId id = *ed_.selection_.objects.begin();
            try {
                auto fresh = me::freshTemplate(ed_.objects_->factory(), type);
                edit(id, me::opLabel(ol::kAddGeneratorMonster, {{"type", type}}), [&](me::DocObject& c) {
                    if (auto* g = std::get_if<xf::MonsterGenerator>(&c.data); g && k < 3) {
                        if (g->groups.size() < 3) g->groups.resize(3);
                        if (g->groups[k].size() < 4) g->groups[k].push_back(fresh);
                    }
                });
            } catch (const std::exception& ex) {
                ed_.status(ex.what());
            }
        }
        return true;
    }
    if (step.starts_with("template-open:")) {
        int k = 0, sl = 0;
        std::sscanf(step.c_str() + 14, "%d,%d", &k, &sl);
        templatesOpen_.insert({k, sl});
        return true;
    }
    if (step.starts_with("template-item-add:") || step.starts_with("template-item-open:") || step.starts_with("template-item-equip:")) {
        // "template-item-add:V,S,T" adds an item of type T to the selected generator's variant V
        // slot S monster; "template-item-open:V,S,N" shows its Nth item's fields;
        // "template-item-equip:V,S,N" marks its Nth item worn.
        const auto colon = step.find(':');
        const std::string verb = step.substr(14, colon - 14), args = step.substr(colon + 1);
        int k = 0, sl = 0;
        std::sscanf(args.c_str(), "%d,%d", &k, &sl);
        const auto second = args.find(',', args.find(',') + 1);
        const std::string last = second == std::string::npos ? std::string() : args.substr(second + 1);
        if (ed_.selection_.objects.size() != 1 || k < 0 || sl < 0) return true;
        const me::TemplateSlot where{*ed_.selection_.objects.begin(), static_cast<std::size_t>(k), static_cast<std::size_t>(sl)};
        const auto one = me::templateDocument(ed_.doc_, where, ed_.things_);
        if (!one) {
            ed_.status("No readable generator template there");
            return true;
        }
        const auto items = one->childrenOf(1);
        const auto n = static_cast<std::size_t>(std::atoi(last.c_str()));
        try {
            if (verb == "add") {
                ed_.perform(me::templateEditOp(ed_.doc_, where, me::addItemOp(*one, ed_.objects_->factory(), 1, last), ed_.things_));
            } else if (verb == "open" && n < items.size()) {
                templatesOpen_.insert({k, sl});
                templateItemsOpen_.insert({k, sl, static_cast<int>(items[n])});
            } else if (verb == "equip" && n < items.size()) {
                ed_.perform(me::templateEditOp(ed_.doc_, where, me::setEquippedOp(*one, items[n], true, &ed_.objects_->factory()), ed_.things_));
            }
        } catch (const std::exception& ex) {
            ed_.status(ex.what());
        }
        return true;
    }
    if (step.starts_with("props-scroll:")) {
        scrollTo_ = step.substr(13);
        return true;
    }
    if (step.starts_with("props-focus:")) {
        // (Tests) "props-focus:FIELD": the field's text box takes the keyboard (as a click in it),
        // for text: and key: steps to type into; a click elsewhere ends the typing.
        focusField_ = step.substr(12);
        return true;
    }
    if (step.starts_with("prop-dump:")) {
        // (Tests) "prop-dump:FIELD": each selected object's value of the field, logged
        // ("prop-dump: Skeleton #3 monster.sight = 321").
        const std::string field = step.substr(10);
        for (const ObjId id : ed_.selection_.objects) {
            const me::DocObject& o = ed_.doc_.objects.at(id);
            for (const auto& fd : me::objectFields(o, ctx_)) {
                if (fd.id != field) continue;
                const me::FieldValue v = fd.get(o);
                char b[96];
                std::snprintf(b, sizeof b, "i %lld f %.6f g %.6f rgb %d,%d,%d", static_cast<long long>(v.i), v.f, v.g, v.rgb[0], v.rgb[1], v.rgb[2]);
                SDL_Log("prop-dump: %s %s = %s s \"%s\"", label(o).c_str(), field.c_str(), b, v.s.c_str());
            }
        }
        return true;
    }
    if (step.starts_with("props-modifiers-all:")) {
        // (Tests) the modifier pickers' "Show all modifiers" ticked (1) or not (0).
        showAllModifiers_ = step.substr(20) == "1";
        return true;
    }
    if (step.starts_with("props-combo:")) {
        // (Tests) a name picker opened, as a click on it: "props-combo:##addshop[,filter]", or a
        // field's own by its id ("props-combo:item.mod0").
        const std::string rest = step.substr(12);
        const auto comma = rest.find(',');
        openCombo_ = rest.substr(0, comma);
        comboFilter_ = comma == std::string::npos ? std::string() : rest.substr(comma + 1);
        return true;
    }
    if (step == "reorder-extents") {
        ed_.perform(me::reorderExtentsOp(ed_.doc_, 1));
        return true;
    }
    if (step.starts_with("linked-from-go:")) {
        // The selected object's Nth "Linked from" row's Go to ("+N": with Shift, added to the selection).
        const bool add = step.size() > 15 && step[15] == '+';
        const auto n = static_cast<std::size_t>(std::atoi(step.c_str() + 15 + (add ? 1 : 0)));
        if (ed_.selection_.objects.size() == 1) {
            const auto& in = links().toObject(ed_.doc_, *ed_.selection_.objects.begin());
            if (n < in.size()) goToSource(me::Link(in[n]), add);
        }
        return true;
    }
    if (step.starts_with("link-pick:")) {
        // The selected object's link picker armed, as its button does ("link-pick:" then "pick:x,y").
        if (ed_.selection_.objects.size() == 1) {
            const ObjId id = *ed_.selection_.objects.begin();
            const auto& o = ed_.doc_.objects.at(id);
            MapEditor::PickRequest r;
            r.kind = MapEditor::PickRequest::Kind::Object;
            r.prompt = "Click the partner";
            r.from = me::WorldPoint{o.header.x, o.header.y};
            r.done = [this, id](const MapEditor::PickResult& p) {
                if (!p.object || *p.object == id) return;
                me::DocObject a = ed_.doc_.objects.at(id), b = ed_.doc_.objects.at(*p.object);
                auto* ta = std::get_if<xf::Transporter>(&a.data);
                auto* tb = std::get_if<xf::Transporter>(&b.data);
                if (!ta) return;
                ta->targetExtent = b.header.extent;
                std::vector<std::pair<ObjId, me::DocObject>> changed{{id, a}};
                if (twoWay_ && tb) {
                    tb->targetExtent = a.header.extent;
                    changed.emplace_back(*p.object, b);
                }
                ed_.perform(me::editObjectsOp(ed_.doc_, changed, me::opLabel(ol::kLinkBothWays)));
            };
            ed_.beginPick(std::move(r));
        }
        return true;
    }
    return false;
}

} // namespace noxsdl
