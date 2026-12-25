// Modular DAW System Check: measures this computer, shows how well it will run Modular DAW, and suggests Windows
// settings for steady, low-latency audio. Each suggestion can open its Windows settings page, or be changed for you
// once you say yes; every change can be undone here, and a restore point can be made first. It also saves a report.
// The installer runs it before installing (with --installer); it's on the Start menu too.
#include <juce_gui_basics/juce_gui_basics.h>
#include "Tweaks.h"

namespace
{
    const juce::Colour bg { 0xff15171a }, panel { 0xff1f2328 }, gunHi { 0xff4a5058 }, copper { 0xffb87333 }, tanC { 0xffb38c63 },
                       text { 0xffe8ebef }, dim { 0xff9aa0a7 }, green { 0xff6fbf73 }, amber { 0xffe0a040 }, red { 0xffe06050 }, blue { 0xff5aa0e0 };

    juce::Colour levelColour (check::Level l) { return l == check::good ? green : l == check::tip ? amber : l == check::warn ? red : blue; }
    juce::String levelWord (check::Level l) { return l == check::good ? "Good" : l == check::tip ? "Suggestion" : l == check::warn ? "Fix this" : "Note"; }

    juce::String esc (const juce::String& s)
    {
        return s.replace ("&", "&amp;").replace ("<", "&lt;").replace (">", "&gt;").replace ("\"", "&quot;");
    }
}

// one suggestion: what it is, how it stands, and its buttons
class TweakRow final : public juce::Component
{
public:
    std::function<void (const juce::String& id, const juce::String& what)> onApply;
    std::function<void (const juce::String& id)> onUndo;

    explicit TweakRow (const check::Tweak& tw) : t (tw)
    {
        for (auto* b : { &openB, &applyB, &undoB }) { b->setColour (juce::TextButton::buttonColourId, gunHi); addChildComponent (*b); }
        applyB.setColour (juce::TextButton::buttonColourId, copper.darker (0.2f));
        openB.setVisible (t.page.isNotEmpty());
        applyB.setVisible (t.canApply);
        undoB.setVisible (t.undoable);
        openB.setTooltip ("Open the Windows page for this setting, to change it yourself");
        applyB.setTooltip ("Change it for you (you'll be asked first, and you can undo it)");
        undoB.setTooltip ("Put this setting back the way it was before");
        openB.onClick = [this] { check::openPage (t.page); };
        applyB.onClick = [this] { if (onApply) onApply (t.id, t.change); };
        undoB.onClick = [this] { if (onUndo) onUndo (t.id); };
    }

    int heightFor (int width) const
    {
        juce::AttributedString a; a.append (t.why + "\n" + t.how, juce::FontOptions (13.0f), dim);
        juce::TextLayout l; l.createLayout (a, (float) (width - 40));
        return 66 + (int) std::ceil (l.getHeight());
    }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0, 3);
        g.setColour (panel); g.fillRoundedRectangle (b, 6);
        g.setColour (levelColour (t.level)); g.fillRoundedRectangle (b.removeFromLeft (5), 2);
        auto r = getLocalBounds().reduced (18, 10);
        auto top = r.removeFromTop (22);
        g.setColour (text); g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        g.drawText (t.title, top.removeFromLeft (300), juce::Justification::centredLeft);
        g.setColour (levelColour (t.level)); g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText (levelWord (t.level), top.removeFromLeft (90), juce::Justification::centredLeft);
        auto line = r.removeFromTop (20);
        g.setColour (tanC); g.setFont (juce::FontOptions (13.0f));
        g.drawText ("Now: " + t.now + (t.level == check::good || t.best.isEmpty() ? juce::String() : "     Suggested: " + t.best),
                    line, juce::Justification::centredLeft);
        juce::AttributedString a; a.append (t.why + "\n" + t.how, juce::FontOptions (13.0f), dim);
        juce::TextLayout l; l.createLayout (a, (float) r.getWidth() - 20);
        l.draw (g, r.toFloat().withTrimmedTop (4));
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 10).removeFromTop (24);
        for (auto* b : { &undoB, &applyB, &openB })
            if (b->isVisible()) { b->setBounds (r.removeFromRight (80)); r.removeFromRight (6); }
    }

private:
    check::Tweak t;
    juce::TextButton openB { "Open" }, applyB { "Apply" }, undoB { "Undo" };
};

class CheckView final : public juce::Component, private juce::Timer
{
public:
    std::function<void()> onContinue;

    explicit CheckView (bool installerMode) : installer (installerMode)
    {
        setSize (900, 760);
        for (auto* b : { &againB, &restoreB, &reportB, &undoAllB, &continueB })
        {
            b->setColour (juce::TextButton::buttonColourId, gunHi);
            addAndMakeVisible (*b);
        }
        continueB.setColour (juce::TextButton::buttonColourId, copper.darker (0.2f));
        continueB.setButtonText (installer ? "Continue installing" : "Close");
        continueB.onClick = [this] { if (onContinue) onContinue(); };
        againB.onClick = [this] { start(); };
        restoreB.setTooltip ("Make a Windows restore point, so every change can be rolled back together");
        restoreB.onClick = [this]
        {
            confirm ("Make a restore point?", "Windows will ask for administrator permission, then save a restore point. It takes up to a minute.",
                     [this] { setStatus (check::Tweaks::restorePoint()); });
        };
        reportB.setTooltip ("Save this report as a page you can keep or send");
        reportB.onClick = [this] { saveReport (true); };
        undoAllB.setTooltip ("Put back every setting this check has changed");
        undoAllB.onClick = [this]
        {
            confirm ("Undo every change?", "This puts back every Windows setting this check changed, as it was before.", [this]
            {
                juce::StringArray said;
                for (auto& t : tweaks.list) if (t.undoable) said.add (t.title + ": " + tweaks.undoOne (t.id));
                setStatus (said.isEmpty() ? juce::String ("Nothing to undo.") : said.joinIntoString ("  "));
                rebuild();
            });
        };
        status.setColour (juce::Label::textColourId, tanC);
        addAndMakeVisible (status);
        viewport.setViewedComponent (&list, false);
        viewport.setScrollBarsShown (true, false);
        addAndMakeVisible (viewport);
        start();
    }

    ~CheckView() override { if (worker.joinable()) worker.join(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (bg);
        auto r = getLocalBounds().reduced (20, 14);
        auto head = r.removeFromTop (34);
        g.setColour (copper); g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText ("Modular DAW System Check", head, juce::Justification::centredLeft);
        g.setColour (dim); g.setFont (juce::FontOptions (12.0f));
        g.drawText ("Umberfield Audio", head, juce::Justification::centredRight);
        r.removeFromTop (6);
        auto box = r.removeFromTop (128).toFloat();
        g.setColour (panel); g.fillRoundedRectangle (box, 8);
        g.setColour (copper.withAlpha (0.6f)); g.drawRoundedRectangle (box, 8, 1.2f);
        auto in = box.reduced (16, 10).toNearestInt();
        if (! done)
        {
            g.setColour (text); g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
            g.drawText (stage, in.removeFromTop (28), juce::Justification::centredLeft);
            auto bar = in.removeFromTop (14).toFloat();
            g.setColour (bg); g.fillRoundedRectangle (bar, 4);
            g.setColour (copper); g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) progress), 4);
            g.setColour (dim); g.setFont (juce::FontOptions (13.0f));
            g.drawText ("This takes about 20 seconds. Please don't use the computer meanwhile, so the numbers are true.",
                        in.removeFromTop (30), juce::Justification::centredLeft);
            return;
        }
        g.setColour (verdictColour); g.setFont (juce::FontOptions (20.0f, juce::Font::bold));
        g.drawText (verdict, in.removeFromTop (28), juce::Justification::centredLeft);
        g.setColour (text); g.setFont (juce::FontOptions (13.5f));
        for (auto& line : summary)
            g.drawText (line, in.removeFromTop (19), juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (20, 14);
        r.removeFromTop (34 + 6 + 128 + 8);
        auto bottom = r.removeFromBottom (34);
        continueB.setBounds (bottom.removeFromRight (180));
        bottom.removeFromRight (8);
        for (auto* b : { &againB, &restoreB, &undoAllB, &reportB }) { b->setBounds (bottom.removeFromLeft (b == &restoreB ? 160 : 120)); bottom.removeFromLeft (8); }
        r.removeFromBottom (4);
        status.setBounds (r.removeFromBottom (24));
        viewport.setBounds (r);
        layoutList();
    }

private:
    const bool installer;
    check::Results results;
    check::Tweaks tweaks;
    std::thread worker;
    std::atomic<bool> finished { false };
    juce::CriticalSection lock;
    juce::String stage = "Getting ready", liveStage;
    double progress = 0, liveProgress = 0;
    bool done = false;
    juce::String verdict; juce::Colour verdictColour; juce::StringArray summary;

    juce::Component list;
    juce::Viewport viewport;
    std::vector<std::unique_ptr<TweakRow>> rows;
    juce::Label status;
    juce::TextButton againB { "Run again" }, restoreB { "Make a restore point" }, reportB { "Save report" }, undoAllB { "Undo all" }, continueB;

    void start()
    {
        if (worker.joinable()) { if (! finished) return; worker.join(); }
        done = false; finished = false; rows.clear(); list.removeAllChildren(); progress = 0; stage = "Getting ready";
        againB.setEnabled (false);
        repaint();
        worker = std::thread ([this]
        {
            auto r = check::measure ([this] (const juce::String& s, double p) { const juce::ScopedLock sl (lock); liveStage = s; liveProgress = p; }, false);
            check::battery (r.hasBattery, r.onBattery);
            r.asioDrivers = check::asioDrivers();
            { const juce::ScopedLock sl (lock); results = r; }
            finished = true;
        });
        startTimerHz (10);
    }

    void timerCallback() override
    {
        { const juce::ScopedLock sl (lock); stage = liveStage.isEmpty() ? stage : liveStage; progress = liveProgress; }
        if (! finished) { repaint(); return; }
        stopTimer();
        againB.setEnabled (true);
        done = true;
        rebuild();
        saveReport (false);
    }

    void rebuild()
    {
        tweaks.refresh (results);
        const auto& r = results;
        int warns = 0, tips = 0;
        for (auto& t : tweaks.list) { if (t.level == check::warn) ++warns; if (t.level == check::tip) ++tips; }
        const bool below = ! r.is64 || r.ramMb < 4000 || r.channels48k < 16;
        verdict = below ? "Below what Modular DAW needs for comfortable work"
                : warns > 0 ? "Ready, once you fix " + juce::String (warns) + (warns == 1 ? " setting" : " settings")
                : tips > 0 ? "Ready. A few suggestions could make it steadier" : "Ready. This computer is well set up for audio";
        verdictColour = below ? red : warns > 0 ? amber : green;
        summary.clear();
        summary.add (r.cpu + ", " + juce::String (r.physical) + " cores (" + juce::String (r.logical) + " threads), "
                     + juce::String (r.ramMb / 1024.0, 1) + " GB memory, " + r.os);
        summary.add ("The built-in console: about " + juce::String (r.channels48k) + " channels at 48 kHz, "
                     + juce::String (r.channels96k) + " at 96 kHz (before plugins; 48 channels use " + juce::String (juce::roundToInt (r.loadPct)) + "% of the time)");
        summary.add ("Start with a buffer of " + juce::String (check::suggestedBuffer (r)) + " samples. Audio drivers: "
                     + (r.asioDrivers.isEmpty() ? juce::String ("no ASIO driver found (Windows Audio works too)") : "ASIO: " + r.asioDrivers.joinIntoString (", ")));
        summary.add ("Check never changes a setting unless you press Apply and say yes; Undo puts it back.");

        rows.clear(); list.removeAllChildren();
        // problems first
        std::vector<const check::Tweak*> order;
        for (int lvl : { check::warn, check::tip, check::info, check::good })
            for (auto& t : tweaks.list) if ((int) t.level == lvl) order.push_back (&t);
        for (auto* t : order)
        {
            rows.push_back (std::make_unique<TweakRow> (*t));
            rows.back()->onApply = [this] (const juce::String& id, const juce::String& what) { askApply (id, what); };
            rows.back()->onUndo = [this] (const juce::String& id) { setStatus (tweaks.undoOne (id)); rebuild(); };
            list.addAndMakeVisible (*rows.back());
        }
        layoutList();
        repaint();
    }

    void layoutList()
    {
        const int w = viewport.getWidth() - viewport.getScrollBarThickness() - 2;
        int y = 0;
        for (auto& r : rows) { const int h = r->heightFor (w); r->setBounds (0, y, w, h); y += h + 2; }
        list.setSize (std::max (1, w), y);
    }

    void askApply (const juce::String& id, const juce::String& what)
    {
        confirm ("Change this setting?", "This will " + what + ".\n\nThe old setting is saved, so Undo can put it back at any time.",
                 [this, id] { setStatus (tweaks.apply (id)); rebuild(); });
    }

    void confirm (const juce::String& title, const juce::String& msg, std::function<void()> yes)
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, title, msg, "Yes, go ahead", "No", this,
            juce::ModalCallbackFunction::create ([yes] (int r) { if (r == 1 && yes) yes(); }));
    }

    void setStatus (const juce::String& s) { status.setText (s, juce::dontSendNotification); }

    // the report, as a page: Documents/Modular DAW/System Report.html
    void saveReport (bool open)
    {
        const auto f = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Modular DAW/System Report.html");
        f.getParentDirectory().createDirectory();
        juce::String h;
        h << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Modular DAW System Report</title><style>"
          << "body{background:#15171a;color:#e8ebef;font-family:Segoe UI,Arial,sans-serif;max-width:860px;margin:30px auto;padding:0 20px}"
          << "h1{color:#b87333;font-size:26px}h2{color:#b38c63;font-size:18px;margin-top:28px}"
          << ".card{background:#1f2328;border-left:5px solid var(--c);border-radius:6px;padding:12px 16px;margin:10px 0}"
          << ".lvl{color:var(--c);font-weight:bold;margin-left:10px}.now{color:#b38c63}.dim{color:#9aa0a7}td{padding:3px 14px 3px 0}"
          << "</style></head><body><h1>Modular DAW System Report</h1>"
          << "<p class=\"dim\">" << esc (juce::Time::getCurrentTime().toString (true, true, false)) << "</p>"
          << "<h2 style=\"color:#" << verdictColour.toDisplayString (false) << "\">" << esc (verdict) << "</h2><table>";
        const auto& r = results;
        auto row = [&h] (const juce::String& k, const juce::String& v) { h << "<tr><td class=\"dim\">" << esc (k) << "</td><td>" << esc (v) << "</td></tr>"; };
        row ("Processor", r.cpu + ", " + juce::String (r.physical) + " cores, " + juce::String (r.logical) + " threads, " + juce::String (r.mhz) + " MHz");
        row ("Memory", juce::String (r.ramMb / 1024.0, 1) + " GB");
        row ("Windows", r.os + (r.is64 ? ", 64-bit" : ", 32-bit"));
        row ("Console load", "48 channels at 48 kHz use " + juce::String (r.loadPct, 1) + "% (slowest block " + juce::String (juce::roundToInt (r.worstPct)) + "%)");
        row ("Channels that fit", juce::String (r.channels48k) + " at 48 kHz, " + juce::String (r.channels96k) + " at 96 kHz, before plugins");
        row ("Longest pause", juce::String (r.maxStallMs, 2) + " ms (" + juce::String (r.stallsOverHalfMs) + " over 0.5 ms, " + juce::String (r.stallsOver2Ms) + " over 2 ms)");
        row ("Disk", juce::String ((int) r.writeMBs) + " MB/s, about " + juce::String (r.recordTracks) + " tracks at 96 kHz, " + juce::String (r.driveFreeMb / 1024) + " GB free");
        row ("ASIO drivers", r.asioDrivers.isEmpty() ? juce::String ("none found") : r.asioDrivers.joinIntoString (", "));
        row ("Suggested buffer", juce::String (check::suggestedBuffer (r)) + " samples");
        h << "</table><h2>Settings</h2>";
        for (auto& t : tweaks.list)
        {
            h << "<div class=\"card\" style=\"--c:#" << levelColour (t.level).toDisplayString (false) << "\"><b>" << esc (t.title) << "</b><span class=\"lvl\">"
              << esc (levelWord (t.level)) << "</span><div class=\"now\">Now: " << esc (t.now);
            if (t.level != check::good && t.best.isNotEmpty()) h << " &nbsp; Suggested: " << esc (t.best);
            h << "</div><p class=\"dim\">" << esc (t.why) << "<br>" << esc (t.how) << "</p></div>";
        }
        h << "<p class=\"dim\">Made by Modular DAW System Check. It changes nothing unless you press Apply and agree.</p></body></html>";
        if (f.replaceWithText (h))
        {
            if (open) { juce::URL (f).launchInDefaultBrowser(); setStatus ("Report saved: " + f.getFullPathName()); }
        }
        else if (open) setStatus ("Couldn't save the report to " + f.getFullPathName());
    }
};

class SystemCheckApp final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return "Modular DAW System Check"; }
    const juce::String getApplicationVersion() override { return MDAW_VERSION; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String& commandLine) override
    {
        window = std::make_unique<Window> (commandLine.contains ("--installer"));
    }
    void shutdown() override { window.reset(); }
    void systemRequestedQuit() override { quit(); }

private:
    struct Window final : juce::DocumentWindow
    {
        explicit Window (bool installer) : DocumentWindow ("Modular DAW System Check", bg, closeButton | minimiseButton)
        {
            setUsingNativeTitleBar (true);
            auto* v = new CheckView (installer);
            v->onContinue = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
            setContentOwned (v, true);
            setResizable (true, false);
            setResizeLimits (760, 560, 2000, 2000);
            centreWithSize (getWidth(), getHeight());
            setVisible (true);
        }
        void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    };
    std::unique_ptr<Window> window;
};

START_JUCE_APPLICATION (SystemCheckApp)
