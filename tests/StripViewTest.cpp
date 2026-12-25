// The console strips on screen: on every desk, at every height from the shortest up, the knobs, keys, labels and fader
// keep clear of each other, every knob can be reached with the mouse, and the labels fit. Then the knob pictures:
// strips share them, they follow the zoom, and they stay within their memory limit.
#include <JuceHeader.h>
#include "app/StripView.h"
#include <cstdio>

static int fails = 0;
#define CHECK(c, ...) do { if (! (c)) { std::printf ("FAIL: "); std::printf (__VA_ARGS__); std::printf ("\n"); ++fails; } } while (0)

struct Channel
{
    mdaw::GraphiteStrip strip; InsertRack rack; mdaw::PlainChannel dsp; mdaw::SendNode sends; Transport transport; TapeTrack tape { transport };
    std::unique_ptr<StripView> view;
    Channel (int model, bool bus, int height)
    {
        strip.model = model;
        view = std::make_unique<StripView> ("1", strip, rack, dsp, bus ? nullptr : &tape, bus ? nullptr : &sends);
        if (! bus) view->setScribble ([] { return juce::String ("Kick"); }, [] (const juce::String&) {});
        view->setSize (StripView::kWidth, height);
        view->setVisible (true);
    }
};

static bool circleHits (juce::Rectangle<float> dial, juce::Rectangle<float> box)
{
    const auto c = dial.getCentre();
    return c.getDistanceFrom (box.getConstrainedPoint (c)) < dial.getWidth() * 0.5f * knobart::kBaseR - 0.5f;
}

static void layout (int model, bool bus, int height)
{
    Channel ch (model, bus, height);
    auto& v = *ch.view;
    const auto where = graphite::theme (model).name + (bus ? " bus " : " channel ") + juce::String (height);
    const char* at = where.toRawUTF8();
    const auto& dials = v.knobSquares();
    const auto area = v.getLocalBounds();

    // what is printed or stands on the panel, apart from the knobs
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> things;
    const juce::Font font (juce::FontOptions (9.5f, juce::Font::bold));
    for (auto& [r, t] : v.knobLegends())
    {
        const float w = juce::GlyphArrangement::getStringWidth (font, t);
        CHECK (w * 0.8f <= (float) r.getWidth(), "%s: the label %s is cut off", at, t.toRawUTF8());
        things.push_back ({ r.withSizeKeepingCentre (std::min (r.getWidth(), (int) w), 8), "label " + t });
    }
    for (auto& [r, t] : v.sectionHeaders()) things.push_back ({ r, "header " + t });
    int knobs = 0;
    for (auto* c : v.getChildren())
    {
        if (! c->isVisible()) continue;
        if (auto* k = dynamic_cast<graphite::Knob*> (c))
        {
            ++knobs;
            CHECK (area.contains (k->getBounds()), "%s: knob %s leaves the strip", at, k->getTooltip().toRawUTF8());
            CHECK (v.getComponentAt (k->getBounds().getCentre()) == k, "%s: knob %s is covered", at, k->getTooltip().toRawUTF8());
            CHECK (k->getWidth() >= 17, "%s: knob %s is only %d across", at, k->getTooltip().toRawUTF8(), k->getWidth());
            continue;
        }
        if (dynamic_cast<graphite::StepRing*> (c) != nullptr)   // a double knob's ring: the gain knob sits in its middle
        {
            CHECK (area.contains (c->getBounds()), "%s: a frequency ring leaves the strip", at);
            things.push_back ({ c->getBounds(), "ring" });
            continue;
        }
        if (dynamic_cast<juce::Slider*> (c) != nullptr) { CHECK (c->getHeight() >= StripView::kMinFader, "%s: the fader is only %d tall", at, c->getHeight()); }
        CHECK (! c->getBounds().isEmpty() && area.contains (c->getBounds()), "%s: something leaves the strip", at);
        auto* b = dynamic_cast<juce::Button*> (c);
        things.push_back ({ c->getBounds(), b != nullptr ? "key " + b->getButtonText() : juce::String ("fader, title or tape") });
    }
    CHECK (knobs > 0 && (int) dials.size() >= knobs, "%s: %d knobs but %d drawn", at, knobs, (int) dials.size());

    for (size_t i = 0; i < things.size(); ++i)
        for (size_t j = i + 1; j < things.size(); ++j)
            CHECK (! things[i].first.intersects (things[j].first), "%s: %s overlaps %s", at, things[i].second.toRawUTF8(), things[j].second.toRawUTF8());
    for (size_t i = 0; i < (size_t) knobs; ++i)
    {
        for (size_t j = i + 1; j < (size_t) knobs; ++j)
            CHECK (dials[i].getCentre().getDistanceFrom (dials[j].getCentre()) >= (dials[i].getWidth() + dials[j].getWidth()) * 0.5f * knobart::kBaseR - 0.5f,
                   "%s: knobs %d and %d touch", at, (int) i, (int) j);
        for (auto& t : things)
        {
            if (t.second == "ring" && t.first.toFloat().getCentre().getDistanceFrom (dials[i].getCentre()) < 1.0f) continue;
            CHECK (! circleHits (dials[i], t.first.toFloat()), "%s: knob %d touches %s", at, (int) i, t.second.toRawUTF8());
        }
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (int model = 0; model < mdaw::GraphiteStrip::kModels; ++model)
        for (bool bus : { false, true })
            for (int h : { 808, StripView::kMinHeight, 930, 1040, 1300 }) layout (model, bus, h);

    // bus strips line up with the channels: the same knob size
    for (int model = 0; model < mdaw::GraphiteStrip::kModels; ++model)
        for (int h : { StripView::kMinHeight, 930 })
        {
            Channel a (model, false, h), b (model, true, h);
            CHECK (a.view->knobSize() == b.view->knobSize(), "desk %d at %d: channel knobs %d, bus knobs %d", model, h, a.view->knobSize(), b.view->knobSize());
        }

    // a second strip set the same way draws from the pictures the first one made; another zoom makes its own
    auto& shelf = knobart::shelf();
    auto paint = [] (Channel& c, float scale) { c.view->createComponentSnapshot (c.view->getLocalBounds(), true, scale); };
    Channel one (0, false, 860), two (0, false, 860);
    paint (one, 1.0f);
    auto made = shelf.rendered;
    CHECK (made > 0, "no knob pictures were made");
    paint (two, 1.0f); paint (one, 1.0f);
    CHECK (shelf.rendered == made, "a second strip rendered %d pictures again", (int) (shelf.rendered - made));
    paint (one, 2.0f);
    CHECK (shelf.rendered > made, "zooming in did not make sharper pictures");
    for (int deg = -144; deg <= 144; ++deg) shelf.get (knobart::eSeries, graphite::red, 220, juce::degreesToRadians ((float) deg));
    CHECK (shelf.bytesHeld() <= knobart::Shelf::kMaxBytes, "the knob pictures hold %d bytes", (int) shelf.bytesHeld());

    std::printf (fails == 0 ? "StripViewTest passed\n" : "StripViewTest: %d failed\n", fails);
    return fails == 0 ? 0 : 1;
}
