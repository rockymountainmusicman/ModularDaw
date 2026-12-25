#pragma once

// TheUmbrella, part 3: the panel. Everything about how it looks is in umbrella::look and in the paint functions; what it
// does is in the other two files, so the panel can be redrawn without touching a capture.
//   Source   real gear on a cable (outboard), or a plugin chain
//   Check    twelve seconds of the signal: level, delay, noise
//   Capture  the whole 3:10, checked again and saved
//   Train    in Google Colab, with the notebook that is saved beside the recording
//   Listen   the trained .nam against the original, on playing it never heard
#include "UmbrellaCapture.h"
#include "DarkTitle.h"
#include "MdawAssets.h"

namespace umbrella
{
    namespace look
    {
        inline const juce::Colour ground { 0xff17181a }, card { 0xff232528 }, ink { 0xffece9e1 }, amber { 0xffefbe4e }, dim { 0xffb3b1aa },
                                  line { 0xff45474b }, well { 0xff0e0f10 }, edge { 0xff84868a }, red { 0xffe8806c };
        inline constexpr int kWidth = 1080, kHeight = 640, kHead = 72, kFoot = 92, kMargin = 24, kLeft = 256, kRight = 268;

        inline juce::Font text (float size, bool bold = false) { return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain)); }
        inline juce::Font title (float size) { return juce::Font (juce::FontOptions (juce::Font::getDefaultSerifFontName(), size, juce::Font::bold)); }

        struct Style final : juce::LookAndFeel_V4
        {
            Style()
            {
                setColour (juce::TextButton::buttonColourId, card);      setColour (juce::TextButton::buttonOnColourId, ink);
                setColour (juce::TextButton::textColourOffId, ink);      setColour (juce::TextButton::textColourOnId, ground);
                setColour (juce::ComboBox::backgroundColourId, well);    setColour (juce::ComboBox::textColourId, ink);
                setColour (juce::ComboBox::outlineColourId, line);       setColour (juce::ComboBox::arrowColourId, dim);
                setColour (juce::TextEditor::backgroundColourId, well);  setColour (juce::TextEditor::textColourId, ink);
                setColour (juce::TextEditor::outlineColourId, edge);     setColour (juce::TextEditor::focusedOutlineColourId, amber);
                setColour (juce::TextEditor::highlightColourId, amber.withAlpha (0.4f));
                setColour (juce::CaretComponent::caretColourId, amber);
                setColour (juce::Slider::thumbColourId, amber);          setColour (juce::Slider::trackColourId, amber.darker (0.3f));
                setColour (juce::Slider::backgroundColourId, well);      setColour (juce::Slider::textBoxTextColourId, ink);
                setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                setColour (juce::ToggleButton::textColourId, dim);       setColour (juce::ToggleButton::tickColourId, amber);
                setColour (juce::ToggleButton::tickDisabledColourId, edge);
                setColour (juce::PopupMenu::backgroundColourId, card);   setColour (juce::PopupMenu::textColourId, ink);
                setColour (juce::PopupMenu::headerTextColourId, dim);
                setColour (juce::PopupMenu::highlightedBackgroundColourId, amber); setColour (juce::PopupMenu::highlightedTextColourId, ground);
            }
            void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& c, bool over, bool down) override
            {
                auto r = b.getLocalBounds().toFloat().reduced (0.5f);
                const float round = std::min (r.getHeight() / 2, b.getProperties().contains ("pill") ? 100.0f : 7.0f);
                g.setColour (down ? c.darker (0.15f) : over ? c.brighter (0.08f) : c);
                g.fillRoundedRectangle (r, round);
                if (b.hasKeyboardFocus (false)) { g.setColour (amber); g.drawRoundedRectangle (r, round, 1.5f); }
                else if (c == card) { g.setColour (line); g.drawRoundedRectangle (r, round, 1.0f); }
            }
            juce::Font getTextButtonFont (juce::TextButton& b, int) override { return text (b.getProperties().contains ("pill") ? 18.0f : 14.0f, true); }
            void drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool) override
            {
                g.setFont (getTextButtonFont (b, b.getHeight()));
                g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId).withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.45f));
                g.drawFittedText (b.getButtonText(), b.getLocalBounds().reduced (10, 0), b.getProperties().contains ("left") ? juce::Justification::centredLeft : juce::Justification::centred, 1);
            }
        };
    }

    class View final : public juce::Component, private juce::Timer
    {
    public:
        // tracks: the console's tracks with something in their inserts, to copy a chain from
        struct Track { juce::String name; InsertRack* rack; };
        std::function<std::vector<Track>()> tracks;
        std::function<void()> stopTape;

        View (InsertHost& h, juce::AudioDeviceManager& d, DevicePass& p) : host (h), devices (d), io (p)
        {
            setLookAndFeel (&style);
            logo = juce::ImageCache::getFromMemory (MdawAssets::umberfield_png, MdawAssets::umberfield_pngSize);

            for (auto* b : { &outboardB, &pluginsB }) { b->setClickingTogglesState (true); b->setRadioGroupId (1); addAndMakeVisible (*b); }
            outboardB.setTooltip ("Real gear: out of the interface, through your amp or pedal, and back in");
            pluginsB.setTooltip ("Plugins, NAMs and IRs, played through inside the app");
            outboardB.onClick = [this] { setFrom (From::outboard); };
            pluginsB.onClick = [this] { setFrom (From::plugins); };

            for (auto* c : { &sendC, &returnC }) { c->onChange = [this] { changed(); }; addChildComponent (*c); }
            sendC.setTooltip ("The output your gear is plugged into");
            returnC.setTooltip ("The input that brings your gear's sound back");
            sendDb.setRange (-40.0, 0.0, 0.5);
            sendDb.setValue (-20.0, juce::dontSendNotification);
            sendDb.setDoubleClickReturnValue (true, -20.0);
            sendDb.setTextValueSuffix (" dB");
            sendDb.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
            sendDb.setTooltip ("How loud the test signal leaves the interface. Start low and come up.");
            sendDb.onValueChange = [this] { changed(); };
            addChildComponent (sendDb);

            for (int s = 0; s < Chain::kSlots; ++s)
            {
                auto& b = slots[(size_t) s];
                b.getProperties().set ("left", true);
                b.setTooltip ("Load a VST3 plugin, NAM, IR or one of our own units. They run from top to bottom.");
                b.onClick = [this, s] { host.showMenu (chain.rackOf (s), Chain::within (s), slots[(size_t) s]); };
                addChildComponent (b);
            }
            copyB.setTooltip ("Copies a track's inserts with their settings. The track itself isn't touched.");
            copyB.onClick = [this] { copyMenu(); };
            addChildComponent (copyB);
            rights.setTooltip ("Some amp plugins don't allow captures of them to be made or shared. Check their license.");
            rights.onClick = [this] { refresh(); };
            addChildComponent (rights);

            nameE.setFont (look::text (15.0f));
            nameE.setText ("My amp", juce::dontSendNotification);
            nameE.setIndents (10, 8);
            addAndMakeVisible (nameE);

            mainB.getProperties().set ("pill", true);
            mainB.setColour (juce::TextButton::buttonColourId, look::amber);
            mainB.setColour (juce::TextButton::textColourOffId, look::ground);
            mainB.onClick = [this] { mainAction(); };
            addAndMakeVisible (mainB);
            otherB.onClick = [this] { otherAction(); };
            addAndMakeVisible (otherB);

            colabB.onClick = [] { juce::URL ("https://colab.research.google.com/").launchInDefaultBrowser(); };
            filesB.onClick = [this] { if (package.folder.exists()) package.recording().revealToUser(); };
            for (auto* b : { &originalB, &capturedB }) { b->setClickingTogglesState (true); b->setRadioGroupId (2); }
            originalB.setToggleState (true, juce::dontSendNotification);
            originalB.onClick = [this] { io.choose (false); };
            capturedB.onClick = [this] { io.choose (true); };
            for (auto* b : { &colabB, &filesB, &originalB, &capturedB }) addChildComponent (*b);

            setFrom (From::outboard);
            setSize (look::kWidth, look::kHeight);
            startTimerHz (15);
            if (TestSignal::file().existsAsFile()) loadSignal();
            refresh();
        }

        ~View() override
        {
            stopTimer();
            cancel = true;
            io.stop();
            worker.removeAllJobs (true, 60000);
            for (int s = 0; s < Chain::kSlots; s += InsertRack::kSlots) host.forget (chain.rackOf (s));   // their windows go before the plugins do
            setLookAndFeel (nullptr);
        }

        // the window was closed: nothing may go on sounding
        void leave() { if (busy != Busy::no) stopEverything(); io.stop(); refresh(); }

        // ---- for the app's own checks (and a session of the panel without a mouse) ----
        Chain& pluginChain() { return chain; }
        void setFrom (From f)
        {
            from = f;
            (f == From::outboard ? outboardB : pluginsB).setToggleState (true, juce::dontSendNotification);
            changed();
            resized();
            repaint();
        }

        // an earlier capture, on Train, or on Listen once its .nam is there
        void openPackage (const Package& p)
        {
            later (Busy::loading, "Opening " + p.name() + "...", [this, p]
            {
                double rate = 0;
                auto r = std::make_shared<const Mono> (readWav (p.recording(), rate));
                const auto bands = bandsOf (*r, at (12), at (50));
                return [this, p, r, rate, bands]
                {
                    if (std::abs (rate - kRate) > 0.01 || r->size() != (size_t) kSignalLength) { fail ("That capture's recording is damaged."); return; }
                    busy = Busy::no; package = p; recording = r; nameE.setText (p.name(), juce::dontSendNotification); report = {}; report.bands = bands; step = Step::train;
                    if (p.model().existsAsFile()) loadModel (p.model()); else refresh();
                };
            });
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (look::ground);
            paintHead (g);
            paintLeft (g);
            paintUmbrella (g, middle());
            paintRight (g);
            paintFoot (g);
        }

        void resized() override
        {
            auto l = left();
            l.removeFromTop (30);
            const bool out = from == From::outboard;
            auto pick = l.removeFromTop (38);
            outboardB.setBounds (pick.removeFromLeft (pick.getWidth() / 2).withTrimmedRight (4));
            pluginsB.setBounds (pick.withTrimmedLeft (4));
            l.removeFromTop (12);
            cardArea = l.removeFromTop (out ? 200 : 212);
            auto c = cardArea.reduced (14, 12);
            for (auto* x : std::initializer_list<juce::Component*> { &sendC, &returnC, &sendDb }) x->setVisible (out);
            for (auto& b : slots) b.setVisible (! out);
            copyB.setVisible (! out); rights.setVisible (! out);
            if (out)
            {
                c.removeFromTop (18); sendC.setBounds (c.removeFromTop (30)); c.removeFromTop (8);
                c.removeFromTop (18); sendDb.setBounds (c.removeFromTop (26)); c.removeFromTop (8);
                c.removeFromTop (18); returnC.setBounds (c.removeFromTop (30));
            }
            else
            {
                for (auto& b : slots) { b.setBounds (c.removeFromTop (24)); c.removeFromTop (3); }
                copyB.setBounds (c.withTrimmedTop (2).withHeight (25));
            }
            l.removeFromTop (12);
            nameLabel = l.removeFromTop (20);
            nameE.setBounds (l.removeFromTop (36));
            l.removeFromTop (8);
            rights.setBounds (l.withHeight (24).translated (-4, 0));
            hintArea = l.withTrimmedTop (out ? 0 : 26);

            auto r = right();
            r.removeFromTop (30);
            auto buttons = r.removeFromBottom (86);
            colabB.setBounds (buttons.removeFromTop (38)); buttons.removeFromTop (8); filesB.setBounds (buttons.removeFromTop (38));
            auto ab = colabB.getBounds();
            originalB.setBounds (ab.removeFromLeft (ab.getWidth() / 2).withTrimmedRight (4)); capturedB.setBounds (ab.withTrimmedLeft (4));

            auto f = foot().reduced (16);
            mainB.setBounds (f.removeFromLeft (190).withSizeKeepingCentre (190, 50));
            otherB.setBounds (f.removeFromRight (180).withSizeKeepingCentre (180, 38));
            footText = f.reduced (20, 0);
        }

    private:
        enum class Step { source, check, capture, train, listen };
        enum class Busy { no, loading, downloading, checking, capturing, analysing, scoring };

        InsertHost& host;
        juce::AudioDeviceManager& devices;
        DevicePass& io;
        look::Style style;
        juce::Image logo;
        Chain chain;
        juce::TooltipWindow tips { this, 600 };

        From from = From::outboard;
        Step step = Step::source;
        Busy busy = Busy::no;
        std::shared_ptr<const Mono> signal;    // NAM's test signal, once it is here
        Report report;                         // of the last check or capture
        Package package;
        std::shared_ptr<const Mono> recording; // the capture's, for scoring the .nam
        Score result;
        juce::String message;                  // the line at the bottom, and whether it is bad news
        bool bad = false;

        juce::ThreadPool worker { 1 };
        std::atomic<bool> cancel { false };
        std::atomic<double> progress { 0.0 };
        size_t lastPosition = 0;
        int stalled = 0, dropouts = 0;
        juce::String deviceNow, chainNow;
        float returnDb = -100.0f;

        juce::TextButton outboardB { "Outboard" }, pluginsB { "Plugin chain" }, copyB { "Copy from a track..." }, mainB, otherB,
                         colabB { "Open Google Colab" }, filesB { "Show the files" }, originalB { "Original" }, capturedB { "Capture" };
        std::array<juce::TextButton, Chain::kSlots> slots;
        juce::ComboBox sendC, returnC;
        juce::Slider sendDb { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::ToggleButton rights { "Its license lets me capture it" };
        juce::TextEditor nameE;
        std::unique_ptr<juce::FileChooser> chooser;
        juce::Rectangle<int> cardArea, nameLabel, hintArea, footText;

        // ---- layout ----
        juce::Rectangle<int> body() const { return getLocalBounds().withTrimmedTop (look::kHead + 18).withTrimmedBottom (look::kFoot + look::kMargin + 12).reduced (look::kMargin, 0); }
        juce::Rectangle<int> left() const { return body().withWidth (look::kLeft); }
        juce::Rectangle<int> right() const { return body().withLeft (body().getRight() - look::kRight); }
        juce::Rectangle<int> middle() const { return body().withTrimmedLeft (look::kLeft + 20).withTrimmedRight (look::kRight + 20); }
        juce::Rectangle<int> foot() const { return getLocalBounds().withTrimmedTop (getHeight() - look::kFoot - look::kMargin).withTrimmedBottom (look::kMargin).reduced (look::kMargin, 0); }

        // ---- drawing ----
        void paintHead (juce::Graphics& g)
        {
            auto r = getLocalBounds().removeFromTop (look::kHead);
            g.setColour (look::line); g.fillRect (r.removeFromBottom (1));
            r.reduce (look::kMargin, 0);
            g.setColour (look::ink); g.setFont (look::title (32.0f));
            g.drawText ("TheUmbrella", r, juce::Justification::centredLeft);
            if (logo.isValid()) g.drawImage (logo, r.removeFromRight (130).toFloat().reduced (0, 11), juce::RectanglePlacement::xRight);
            const char* names[] { "Source", "Check", "Capture", "Train", "Listen" };
            auto s = getLocalBounds().removeFromTop (look::kHead).withSizeKeepingCentre (5 * 106, 38);
            for (int i = 0; i < 5; ++i)
            {
                auto b = s.removeFromLeft (106);
                const bool on = i == (int) step, done = i < (int) step;
                if (on) { g.setColour (look::amber); g.fillRoundedRectangle (b.reduced (2, 0).toFloat(), 19.0f); }
                const auto c = on ? look::ground : done ? look::ink : look::dim;
                g.setColour (c); g.setFont (look::text (14.5f, on || done));
                auto mark = b.removeFromLeft (34).withTrimmedLeft (14);
                if (done)
                {
                    juce::Path tick; const auto m = mark.toFloat().getCentre();
                    tick.startNewSubPath (m.x - 5, m.y); tick.lineTo (m.x - 1.5f, m.y + 4); tick.lineTo (m.x + 5, m.y - 4);
                    g.strokePath (tick, juce::PathStrokeType (2.0f));
                }
                else g.drawText (juce::String (i + 1), mark, juce::Justification::centred);
                g.drawText (names[i], b.withTrimmedLeft (4), juce::Justification::centredLeft);
            }
        }

        static void heading (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s)
        {
            g.setColour (look::ink); g.setFont (look::text (17.0f, true));
            g.drawText (s, r.removeFromTop (22), juce::Justification::centredLeft);
        }

        static void paragraph (juce::Graphics& g, juce::Rectangle<int> r, const juce::String& s, juce::Colour c = look::dim, float size = 13.5f)
        {
            juce::AttributedString a; a.append (s, look::text (size), c); a.setLineSpacing (2.0f);
            a.draw (g, r.toFloat());
        }

        void paintLeft (juce::Graphics& g)
        {
            heading (g, left(), "Source");
            g.setColour (look::card); g.fillRoundedRectangle (cardArea.toFloat(), 10.0f);
            auto label = [&] (juce::Component& c, const juce::String& t) { g.setColour (look::dim); g.setFont (look::text (13.0f)); g.drawText (t, c.getBounds().translated (0, -18).withHeight (16), juce::Justification::centredLeft); };
            if (from == From::outboard) { label (sendC, "Send to your gear"); label (sendDb, "Send level"); label (returnC, "Return from your gear"); }
            g.setColour (look::dim); g.setFont (look::text (13.0f));
            g.drawText ("Capture name", nameLabel, juce::Justification::centredLeft);
            if (from == From::outboard && sendC.getSelectedItemIndex() >= 0 && sendC.getSelectedItemIndex() < 2)
                paragraph (g, hintArea, "This output is usually your speakers. Turn them down, or pick another output.", look::amber);
            else paragraph (g, hintArea, "Turn off reverb, delay and modulation before you capture.");
        }

        void paintUmbrella (juce::Graphics& g, juce::Rectangle<int> area)
        {
            const auto caption = area.removeFromBottom (22);
            // drawn in a 560 x 430 space, then fitted
            juce::Graphics::ScopedSaveState keep (g);
            g.addTransform (juce::RectanglePlacement (juce::RectanglePlacement::centred).getTransformToFit ({ 0, 10, 560, 415 }, area.toFloat()));
            const float cx = 280, top = 44, by = 286;
            auto edge = [&] (int i) { return 40.0f + 60.0f * (float) i; };
            const bool known = report.bands != Bands {};
            for (int i = 0; i < 8; ++i)
            {
                const float a = edge (i), b = edge (i + 1), da = a - cx, db = b - cx;
                juce::Path p;
                p.startNewSubPath (cx, top);
                p.cubicTo (cx + da * 0.62f, top, a, top + 96, a, by);
                p.quadraticTo ((a + b) / 2, by - 30, b, by);
                p.cubicTo (b, top + 96, cx + db * 0.62f, top, cx, top);
                p.closeSubPath();
                g.setColour (known ? look::amber.withAlpha (0.10f + 0.68f * report.bands[(size_t) i]) : look::card.brighter (0.06f));
                g.fillPath (p);
                g.setColour (look::ground); g.strokePath (p, juce::PathStrokeType (3.0f));
                g.setColour (look::dim); g.setFont (look::text (15.0f));
                g.drawText (kBandNames[(size_t) i], juce::Rectangle<float> (a, by + 8, 60, 20), juce::Justification::centred);
            }
            g.setColour (look::ink); g.drawLine (cx, 24, cx, top, 4.0f);
            juce::Path pole; pole.startNewSubPath (cx, by - 12); pole.lineTo (cx, 385); pole.addCentredArc (cx + 26, 385, 26, 26, 0, -juce::MathConstants<float>::halfPi, -3 * juce::MathConstants<float>::halfPi); pole.lineTo (cx + 52, 370);
            const auto round = juce::PathStrokeType::rounded; const auto curved = juce::PathStrokeType::curved;
            g.setColour (look::ink); g.strokePath (pole, juce::PathStrokeType (16.0f, curved, round));
            g.setColour (look::amber); g.strokePath (pole, juce::PathStrokeType (9.0f, curved, round));
            keepCaption = caption; known_ = known;
        }
        juce::Rectangle<int> keepCaption;
        bool known_ = false;

        void paintRight (juce::Graphics& g)
        {
            g.setColour (look::ink); g.setFont (look::text (13.5f));
            g.drawText (known_ ? "What comes back, by frequency (Hz). Brighter is stronger." : "The canopy lights up with what comes back.", keepCaption, juce::Justification::centred);

            auto r = right();
            if (step == Step::train)
            {
                heading (g, r, "Train it"); r.removeFromTop (32);
                paragraph (g, r.withTrimmedBottom (92), "Your recording is saved. Google's free computers can train it:\n\n"
                              "1. Open Google Colab, choose Upload, and pick TheUmbrella.ipynb from this capture's folder.\n\n"
                              "2. Run its steps from the top. When it asks for a recording, give it recording.wav from the same folder.\n\n"
                              "3. Come back here with the .nam it gives you.\n\n"
                              "You can close this and come back later: Earlier captures keeps your place.");
                return;
            }
            if (step == Step::listen)
            {
                heading (g, r, "Match"); r.removeFromTop (36);
                g.setColour (look::amber); g.setFont (look::title (44.0f));
                g.drawText (juce::String (result.error * 100.0, result.error < 0.1 ? 2 : 1) + "%", r.removeFromTop (50), juce::Justification::centredLeft);
                paragraph (g, r, juce::String (result.words()) + ". This is how much of the original the capture misses, on playing it never heard in training. Lower is better.\n\n"
                                 "Press Play, then switch between the two while it plays. The console is silent meanwhile.");
                return;
            }
            heading (g, r, "Checks"); r.removeFromTop (30);
            if (report.checks.empty())
            {
                paragraph (g, r, busy == Busy::no || busy == Busy::loading || busy == Busy::downloading
                                     ? "Press Check to play twelve seconds of the test signal. Level, delay and noise show up here."
                                     : "The results show up here as soon as the signal has played.");
                return;
            }
            for (auto& c : report.checks)
            {
                g.setColour (look::line); g.fillRect (r.removeFromTop (1)); r.removeFromTop (8);
                auto top = r.removeFromTop (18);
                g.setFont (look::text (14.5f, true));
                g.setColour (look::ink); g.drawText (c.name, top, juce::Justification::centredLeft);
                g.setColour (c.state == Check::problem ? look::red : look::amber); g.drawText (c.value, top, juce::Justification::centredRight);
                juce::AttributedString a; a.append (c.text, look::text (13.0f), c.state == Check::problem ? look::ink : look::dim);
                juce::TextLayout t; t.createLayout (a, (float) r.getWidth());
                const int h = (int) std::ceil (t.getHeight());
                t.draw (g, r.removeFromTop (h + 4).toFloat()); r.removeFromTop (8);
            }
        }

        void paintFoot (juce::Graphics& g)
        {
            g.setColour (look::card); g.fillRoundedRectangle (foot().toFloat(), 12.0f);
            auto r = footText;
            const bool bar = busy != Busy::no;
            auto words = bar ? r.removeFromTop (r.getHeight() - 20) : r;
            juce::String side;
            if (busy == Busy::capturing || busy == Busy::checking)
            {
                const double total = busy == Busy::capturing ? 190.0 : kQuickTo - kQuickFrom, now = std::min (total, progress.load() * (total + 1.5));
                auto clock = [] (double s) { return juce::String ((int) s / 60) + ":" + juce::String ((int) s % 60).paddedLeft ('0', 2); };
                if (from == From::outboard) side = (returnDb > -99.0f ? "Return " + juce::String (juce::roundToInt (returnDb)) + " dB    " : juce::String()) + clock (now) + " of " + clock (total);
            }
            if (side.isNotEmpty()) { g.setColour (look::dim); g.setFont (look::text (13.5f)); g.drawText (side, words.removeFromRight (190), juce::Justification::centredRight); }
            g.setColour (bad ? look::red : look::ink); g.setFont (look::text (14.5f, true));
            g.drawFittedText (message, words, juce::Justification::centredLeft, 3, 1.0f);
            if (bar)
            {
                auto b = r.withSizeKeepingCentre (r.getWidth(), 8).toFloat();
                g.setColour (look::well); g.fillRoundedRectangle (b, 4.0f);
                g.setColour (look::amber); g.fillRoundedRectangle (b.withWidth (std::max (8.0f, b.getWidth() * (float) juce::jlimit (0.0, 1.0, progress.load()))), 4.0f);
            }
        }

        // ---- what the two buttons at the bottom do now ----
        bool deviceReady() const { return devices.getCurrentAudioDevice() != nullptr && sendC.getSelectedItemIndex() >= 0 && returnC.getSelectedItemIndex() >= 0; }
        bool sourceReady() const { return from == From::outboard ? deviceReady() : ! chain.empty() && rights.getToggleState(); }

        void refresh()
        {
            const bool free = busy == Busy::no, setup = free && step <= Step::capture;
            for (auto* c : std::initializer_list<juce::Component*> { &outboardB, &pluginsB, &sendC, &returnC, &sendDb, &copyB, &rights, &nameE }) c->setEnabled (setup);
            for (auto& b : slots) b.setEnabled (setup);
            colabB.setVisible (step == Step::train);
            filesB.setVisible (step >= Step::train);
            originalB.setVisible (step == Step::listen); capturedB.setVisible (step == Step::listen);
            mainB.setEnabled (true); otherB.setEnabled (free); otherB.setVisible (true);

            if (! free) { mainB.setButtonText ("Stop"); mainB.setEnabled (busy != Busy::loading && busy != Busy::scoring && busy != Busy::analysing); otherB.setVisible (false); }
            else if (step == Step::train) { mainB.setButtonText ("Load the .nam"); otherB.setButtonText ("New capture"); }
            else if (step == Step::listen) { mainB.setButtonText (io.active() ? "Stop" : "Play"); otherB.setButtonText ("New capture"); }
            else if (signal == nullptr) { mainB.setButtonText ("Get the signal"); otherB.setButtonText ("Choose the file..."); }
            else if (step == Step::source) { mainB.setButtonText ("Check"); mainB.setEnabled (sourceReady()); otherB.setButtonText ("Earlier captures..."); }
            else { mainB.setButtonText ("Capture"); mainB.setEnabled (sourceReady()); otherB.setButtonText ("Check again"); }

            if (free && ! bad)
            {
                if (step == Step::train) message = package.name() + " is captured and saved. Train it, then load the .nam here.";
                else if (step == Step::listen) message = package.name() + ": the capture against the original.";
                else if (signal == nullptr) message = "First, NAM's test signal: a 27 MB download, once. After that, capturing needs no internet.";
                else if (step == Step::source)
                    message = from == From::outboard ? (devices.getCurrentAudioDevice() == nullptr ? "Turn on your interface in Audio settings first."
                                                       : deviceReady() ? "Plug the output into your gear and your gear into the input, then Check."
                                                                       : "Turn on an input and an output in Audio settings first.")
                                                     : chain.empty() ? "Load the plugins to capture, or copy them from a track."
                                                     : rights.getToggleState() ? "Ready to check the chain." : "Tick the license box when you know you may capture these plugins.";
                else message = from == From::outboard ? "All good. The capture plays for 3:10. Leave the gear alone while it runs." : "All good. Ready to capture.";
            }
            repaint();
        }

        void changed()   // the source isn't what was checked any more
        {
            if (busy != Busy::no || step > Step::capture) return;
            step = Step::source; bad = false; report = {};
            refresh();
        }

        void mainAction()
        {
            if (busy != Busy::no) { stopEverything(); return; }
            bad = false;
            if (step == Step::train) chooseModel();
            else if (step == Step::listen) togglePlay();
            else if (signal == nullptr) download();
            else run (step != Step::source);
        }

        void otherAction()
        {
            bad = false;
            if (step >= Step::train) { io.stop(); package = {}; recording = nullptr; result = {}; report = {}; step = Step::source; refresh(); }
            else if (signal == nullptr) chooseSignal();
            else if (step == Step::source) earlierMenu();
            else run (false);
        }

        void fail (const juce::String& why) { busy = Busy::no; message = why; bad = true; refresh(); }

        void stopEverything()
        {
            cancel = true;
            const bool wasDevice = io.isRecording();
            io.stop();
            if (wasDevice) { busy = Busy::no; message = "Stopped. Nothing was saved."; bad = true; }
            refresh();
        }

        // work on the background thread, then `then` here
        void later (Busy b, const juce::String& say, std::function<std::function<void()>()> work)
        {
            busy = b; bad = false; message = say; progress = 0.0; cancel = false;
            worker.addJob ([work = std::move (work), safe = juce::Component::SafePointer<View> (this)]
            {
                auto then = work();
                juce::MessageManager::callAsync ([then = std::move (then), safe] { if (safe != nullptr && then) then(); });
            });
            refresh();
        }

        // ---- the test signal ----
        void loadSignal()
        {
            later (Busy::loading, "Getting the test signal ready...", [this]
            {
                auto s = std::make_shared<const Mono> (TestSignal::load (TestSignal::file()));
                return [this, s] { busy = Busy::no; if (! s->empty()) signal = s; refresh(); };
            });
        }

        void download()
        {
            later (Busy::downloading, "Downloading NAM's test signal...", [this]
            {
                juce::String err;
                const bool ok = TestSignal::download ([this] (double p) { progress = p; return ! cancel.load(); }, err);
                return [this, ok, err] { busy = Busy::no; if (ok) loadSignal(); else fail (err.isEmpty() ? juce::String ("Stopped.") : err); };
            });
        }

        void chooseSignal()
        {
            chooser = std::make_unique<juce::FileChooser> ("NAM's test signal (input.wav, v3_0_0)", juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                if (f == juce::File()) return;
                later (Busy::loading, "Checking the file...", [this, f]
                {
                    const bool ok = TestSignal::adopt (f);
                    return [this, ok] { busy = Busy::no; if (ok) loadSignal(); else fail ("That isn't NAM's test signal (input.wav, version 3_0_0). The trainer only works with that one."); };
                });
            });
        }

        // ---- checking and capturing ----
        juce::String sourceText() const
        {
            return from == From::plugins ? chain.names().joinIntoString (" > ")
                                         : sendC.getText() + " at " + juce::String (sendDb.getValue(), 1) + " dB, back on " + returnC.getText();
        }

        void run (bool whole)
        {
            const double start = whole ? 0.0 : kQuickFrom;
            auto play = whole ? signal : std::make_shared<const Mono> (signal->begin() + (long) at (kQuickFrom), signal->begin() + (long) at (kQuickTo));
            step = whole ? Step::capture : Step::check;
            report = {};
            const auto what = whole ? Busy::capturing : Busy::checking;
            if (from == From::plugins)
            {
                chain.begin();
                later (what, whole ? "Capturing the chain..." : "Checking the chain...", [this, play, start, whole]
                {
                    auto y = std::make_shared<Mono>(); bool stereo = false;
                    const bool ok = chain.render (*play, *y, stereo, [this] (double p) { progress = p; return ! cancel.load(); });
                    auto r = std::make_shared<Report>();
                    if (ok) *r = analyse (*play, *y, From::plugins, start);
                    if (ok && stereo) r->add (Check::note, "Stereo", "One side", "The chain is stereo and a NAM is mono, so the louder side is captured.");
                    return [this, ok, r, whole] { chain.end(); if (ok) done (*r, whole); else { step = Step::source; fail ("Stopped. Nothing was saved."); } };
                });
                return;
            }
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { step = Step::source; fail ("The interface is off. Turn it on in Audio settings."); return; }
            if (stopTape) stopTape();
            const double rate = d->getCurrentSampleRate();
            const int out = sendC.getSelectedItemIndex(), in = returnC.getSelectedItemIndex();
            const float db = (float) sendDb.getValue();
            dropouts = std::max (0, d->getXRunCount());
            lastPosition = 0; stalled = 0; returnDb = -100.0f;
            started = false;
            later (what, whole ? "Capturing. Please don't touch the gear." : "Checking. You should hear it in your gear.", [this, play, rate, out, in, db]
            {
                io.record (*play, rate, out, { in }, db);
                return [this] { started = true; if (cancel.load()) stopEverything(); };
            });
            playing = play; playingStart = start; playingWhole = whole;
        }
        std::shared_ptr<const Mono> playing;
        double playingStart = 0;
        bool playingWhole = false, started = false;

        void deviceFinished()
        {
            started = false;
            auto* d = devices.getCurrentAudioDevice();
            const int lost = d != nullptr ? std::max (0, d->getXRunCount()) - dropouts : 0;
            later (Busy::analysing, "Looking at what came back...", [this, play = playing, start = playingStart, whole = playingWhole, lost]
            {
                auto r = std::make_shared<Report> (analyse (*play, io.results()[0], From::outboard, start));
                if (lost > 0)
                {
                    r->add (Check::problem, "Dropouts", juce::String (lost), "The computer couldn't keep up. Choose a bigger buffer in Audio settings.");
                    r->usable = false;
                }
                return [this, r, whole] { done (*r, whole); };
            });
        }

        void done (const Report& r, bool whole)
        {
            busy = Busy::no;
            report = r;
            if (! r.usable)
            {
                juce::StringArray names;
                for (auto& c : r.checks) if (c.state == Check::problem) names.addIfNotAlreadyThere (c.name.toLowerCase());
                step = Step::source;
                fail ("Not yet: look at " + names.joinIntoString (" and ") + " on the right, fix it, and check again.");
                return;
            }
            if (! whole) { step = Step::capture; refresh(); return; }
            juce::String err;
            package = Package::save (Package::home(), nameE.getText(), r, from, sourceText(), err);
            if (err.isNotEmpty()) { fail (err); return; }
            package.notebook().replaceWithData (MdawAssets::TheUmbrella_ipynb, (size_t) MdawAssets::TheUmbrella_ipynbSize);
            recording = std::make_shared<const Mono> (r.aligned);
            step = Step::train;
            refresh();
        }

        // ---- the .nam back, and listening ----
        void earlierMenu()
        {
            juce::PopupMenu m;
            const auto all = Package::all();
            if (all.empty()) m.addItem ("No captures yet", false, false, [] {});
            for (size_t i = 0; i < std::min<size_t> (all.size(), 30); ++i)
                m.addItem (all[i].name() + (all[i].model().existsAsFile() ? "   (trained)" : ""), [this, p = all[i]] { openPackage (p); });
            m.addSeparator();
            m.addItem ("Open the captures folder", [] { Package::home().createDirectory(); Package::home().revealToUser(); });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (otherB));
        }

        void chooseModel()
        {
            chooser = std::make_unique<juce::FileChooser> ("The trained capture", juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), "*.nam");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc)
            { if (fc.getResult() != juce::File()) loadModel (fc.getResult()); });
        }

        void loadModel (const juce::File& f)
        {
            later (Busy::scoring, "Playing the capture against the original...", [this, f, s = signal, r = recording]
            {
                auto sc = std::make_shared<Score> (score (f, *s, *r));
                return [this, f, sc]
                {
                    if (sc->problem.isNotEmpty()) { fail (sc->problem); return; }
                    busy = Busy::no; result = *sc; step = Step::listen;
                    if (f != package.model() && ! f.copyFileTo (package.model())) { fail ("Couldn't copy the .nam into the capture's folder."); return; }
                    refresh();
                };
            });
        }

        void togglePlay()
        {
            if (io.active()) { io.stop(); refresh(); return; }
            auto* d = devices.getCurrentAudioDevice();
            if (d == nullptr) { fail ("The interface is off. Turn it on in Audio settings."); return; }
            if (stopTape) stopTape();
            io.choose (capturedB.getToggleState());
            // both at the same gain, brought to a comfortable level
            const float db = std::min (-1.0f - toDb (std::max (peakOf (result.original), peakOf (result.captured))), -20.0f - toDb (rmsOf (result.original)));
            io.audition (result.original, result.captured, d->getCurrentSampleRate(), 0, 1, db);
            refresh();
        }

        void copyMenu()
        {
            juce::PopupMenu m;
            const auto all = tracks ? tracks() : std::vector<Track>();
            if (all.empty()) m.addItem ("No track has anything in its inserts", false, false, [] {});
            for (auto& t : all) m.addItem (t.name, [this, name = t.name]
            {
                for (auto& now : tracks()) if (now.name == name)   // looked up again: the console may have changed while the menu was open
                {
                    const auto err = chain.copyFrom (host, *now.rack);
                    changed();
                    if (err.isNotEmpty()) fail (err);
                    return;
                }
            });
            m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (copyB));
        }

        // ---- the clock ----
        void timerCallback() override
        {
            chain.collect();
            // the interface's channels, when it changes
            juce::String now;
            auto* d = devices.getCurrentAudioDevice();
            auto names = [] (const juce::StringArray& all, const juce::BigInteger& on) { juce::StringArray v; for (int i = 0; i < all.size(); ++i) if (on[i]) v.add (all[i]); return v; };
            juce::StringArray outs, ins;
            if (d != nullptr)
            {
                outs = names (d->getOutputChannelNames(), d->getActiveOutputChannels());
                ins = names (d->getInputChannelNames(), d->getActiveInputChannels());
                now = d->getName() + "|" + outs.joinIntoString ("|") + "||" + ins.joinIntoString ("|");
            }
            if (now != deviceNow)
            {
                deviceNow = now;
                sendC.clear (juce::dontSendNotification); returnC.clear (juce::dontSendNotification);
                for (int i = 0; i < outs.size(); ++i) sendC.addItem (outs[i], i + 1);
                for (int i = 0; i < ins.size(); ++i) returnC.addItem (ins[i], i + 1);
                sendC.setSelectedItemIndex (outs.size() > 2 ? 2 : outs.size() - 1, juce::dontSendNotification);   // not the speakers, if there is another
                returnC.setSelectedItemIndex (ins.isEmpty() ? -1 : 0, juce::dontSendNotification);
                if (io.active() && step == Step::listen) io.stop();
                changed(); refresh();
            }
            // the chain as loaded
            juce::StringArray c;
            for (int s = 0; s < Chain::kSlots; ++s)
            {
                const auto u = chain.unit (s);
                const auto t = juce::String (s + 1) + "   " + (u == nullptr ? juce::String ("Empty") : u->name() + (u->bypassed.load() ? " (off)" : ""));
                slots[(size_t) s].setButtonText (t);
                slots[(size_t) s].setColour (juce::TextButton::textColourOffId, u == nullptr ? look::dim : look::ink);
                c.add (t);
            }
            if (const auto t = c.joinIntoString ("|"); t != chainNow) { chainNow = t; if (from == From::plugins) changed(); }

            if (started && (busy == Busy::checking || busy == Busy::capturing))
            {
                progress = io.progress();
                if (io.finished()) { deviceFinished(); return; }
                if (const float p = io.takePeak(); p > 0) returnDb = std::max (toDb (p), returnDb - 2.0f);
                stalled = io.position() == lastPosition ? stalled + 1 : 0;
                lastPosition = io.position();
                if (stalled > 45) { io.stop(); started = false; step = Step::source; fail ("The interface stopped answering, so the take was thrown away. Check its cable and Audio settings."); return; }
            }
            if (busy != Busy::no) repaint (foot());
        }
    };

    class Window final : public juce::DocumentWindow
    {
    public:
        Window (InsertHost& h, juce::AudioDeviceManager& d, DevicePass& p) : DocumentWindow ("TheUmbrella", look::ground, closeButton | minimiseButton), view (h, d, p)
        {
            setUsingNativeTitleBar (true);
            setContentNonOwned (&view, true);
            setResizable (false, false);
            centreWithSize (getWidth(), getHeight());
        }
        void closeButtonPressed() override { view.leave(); setVisible (false); }
        View view;
    };
}
