// The inventory panel's scroll bar, as the game's own slider gadget behaves.
//
// The track is 16 x 91 at (524, 42) in the panel. Its knob is a 16 x 16 box on the track. The
// knob's picture (46 high) is drawn 15 pixels above the box, so near the bottom it runs down behind
// the down arrow, which is drawn over it.
//
//   set     a scroll given by the arrows, the wheel, the pad or a page change puts the box
//           at scroll * (91 - 10) / range down the track (the range spread over the track less a
//           10-pixel thumb, a float scale, truncated).
//   drag    a press on the box holds it: while held the box moves with the mouse (kept on the
//           track, 0-75), the scroll follows the mouse's height on the track (the same
//           scale), and above or below the track the box sits at its end and the scroll at 0 or
//           the most. Let go, the box stays where it was left.
//   click   a press elsewhere on the track does nothing until it's let go on the track: then
//           the box goes 5 pixels above the mouse (no lower than 76) and the scroll follows the
//           mouse as a drag's does.
// No SDL: noxsdl's Inventory draws it; the tests run it.
#pragma once

namespace noxsdl {

class InventorySlider {
public:
    static constexpr int kX = 524;          ///< the track's left, in the panel
    static constexpr int kTop = 42;         ///< the track's top, in the panel
    static constexpr int kWidth = 16;
    static constexpr int kLength = 91;      ///< the track's height
    static constexpr int kKnob = 16;        ///< the knob's box (its height and width)
    static constexpr int kImageLift = 15;   ///< the knob's picture drawn this far above its box
    static constexpr int kScaleThumb = 10;  ///< the thumb length the scale is worked out with

    /// The box put where `scroll` puts it on a range of 0-`most`.
    void set(int scroll, int most);
    /// The range the box was last put on (set's `most`).
    int most() const { return most_; }
    /// The box's top, down from the track's top.
    float knob() const { return knob_; }
    /// The top of the knob's picture, in the panel.
    float imageTop() const { return static_cast<float>(kTop) + knob_ - static_cast<float>(kImageLift); }

    /// Whether panel point (x, y) is on the track, and on the knob's box there.
    static bool onTrack(float x, float y);
    bool onKnob(float x, float y) const;

    /// A press on the box (at panel height y): held from here on. The scroll it gives at once.
    int grab(float y);
    /// The mouse at panel height y while the box is held: the scroll it gives.
    int drag(float y);
    /// Let go of the box.
    void release() { held_ = false; }
    bool held() const { return held_; }

    /// A press on the track off the box let go at panel height y on the track: the scroll it gives.
    int click(float y);

private:
    /// The scroll for the mouse at panel height y (the box placed as a drag places it).
    int fromMouse(float y);
    float scale() const;

    int most_ = 850;
    float knob_ = 0;
    bool held_ = false;
    float lastY_ = 0; ///< the mouse's height at the last drag step
};

} // namespace noxsdl
