#pragma once
#include "UmbrellaCapture.h"
#include "UmbrellaLook.h"

// What a .nam says about itself: its name, who made it, and what gear it is. Players and libraries show these. Changing them
// rewrites only those few words in the file: every other byte, and so the sound, stays as it is.
namespace umbrella
{
    struct NamDetails
    {
        // `key` as NAM's file has it. Empty means that the file doesn't say.
        struct Field { const char* key; const char* label; };
        static constexpr std::array<Field, 6> fields { Field { "name", "Name" }, Field { "modeled_by", "Made by" }, Field { "gear_make", "Make" }, Field { "gear_model", "Model" },
                                                       Field { "gear_type", "Kind of gear" }, Field { "tone_type", "Tone" } };
        std::array<juce::String, 6> values;
        juce::String& name() { return values[0]; }
        juce::String& maker() { return values[1]; }

        // NAM's own words for the last two, and ours
        using Words = std::vector<std::pair<const char*, const char*>>;
        static const Words& gear() { static const Words w { { "amp", "Amp" }, { "amp_cab", "Amp and cab" }, { "pedal", "Pedal" }, { "pedal_amp", "Pedal and amp" }, { "amp_pedal_cab", "Pedal, amp and cab" }, { "preamp", "Preamp" }, { "studio", "Studio gear" } }; return w; }
        static const Words& tones() { static const Words w { { "clean", "Clean" }, { "crunch", "Crunch" }, { "overdrive", "Overdrive" }, { "hi_gain", "High gain" }, { "fuzz", "Fuzz" } }; return w; }

        juce::var toVar() const { auto* o = new juce::DynamicObject(); for (size_t i = 0; i < fields.size(); ++i) o->setProperty (fields[i].key, values[i]); return juce::var (o); }
        static NamDetails from (const juce::var& v) { NamDetails d; for (size_t i = 0; i < fields.size(); ++i) d.values[i] = v[fields[i].key].toString(); return d; }
        void fillFrom (const NamDetails& other) { for (size_t i = 0; i < values.size(); ++i) if (values[i].isEmpty()) values[i] = other.values[i]; }

        // the details in a .nam, and a line on the score that is stored with them; false if it isn't a .nam
        static bool read (const juce::File& f, NamDetails& d, juce::String& scoreWords)
        {
            const auto text = contents (f);
            Span all, meta;
            if (! isNam (text, all)) return false;
            d = {}; scoreWords.clear();
            if (! all.find ("metadata", meta) || text[meta.from] != '{') return true;
            const auto v = juce::JSON::parse (juce::String::fromUTF8 (text.data() + meta.from, (int) (meta.to - meta.from)));
            d = from (v);
            if (const auto e = v["training"]["validation_esr"]; e.isDouble() || e.isInt())
            {
                Span kind;
                const bool both = all.find ("architecture", kind) && text.substr (kind.from, kind.to - kind.from) == "\"SlimmableContainer\"";
                const auto percent = juce::String (100.0 * (double) e, 1) + "%";
                scoreWords = both ? "The score stored in it, " + percent + ", is the light and the full version's errors added together. Each one is better than that."
                                  : "The score stored in it is " + percent + " error.";
            }
            return true;
        }

        // `to` becomes `f` with these details; the two may be the same file. The problem, if there is one.
        juce::String write (const juce::File& f, const juce::File& to) const
        {
            auto text = contents (f);
            Span all, meta;
            if (! isNam (text, all)) return "That isn't a .nam file, or it is damaged.";
            if (! all.find ("metadata", meta)) { text.insert (all.from + 1, "\"metadata\": {}, "); isNam (text, all); all.find ("metadata", meta); }
            else if (text[meta.from] != '{') { text.replace (meta.from, meta.to - meta.from, "{}"); isNam (text, all); all.find ("metadata", meta); }
            for (size_t i = 0; i < fields.size(); ++i)
            {
                const auto word = values[i].trim();
                const auto value = word.isEmpty() ? std::string ("null") : juce::JSON::toString (juce::var (word), true).toStdString();
                Span inside { text, meta.from }, old;
                if (inside.find (fields[i].key, old)) text.replace (old.from, old.to - old.from, value);
                else text.insert (inside.from + 1, "\"" + std::string (fields[i].key) + "\": " + value + (inside.members.empty() ? "" : ", "));
            }
            return to.replaceWithData (text.data(), text.size()) ? juce::String() : "Couldn't save to " + to.getFullPathName();
        }

    private:
        static std::string contents (const juce::File& f)
        {
            juce::MemoryBlock b;
            f.loadFileAsData (b);
            return b.toString().isEmpty() ? std::string() : std::string ((const char*) b.getData(), b.getSize());
        }

        // an object in JSON text: where it is, and where each of its own members' values are
        struct Span
        {
            struct Member { std::string key; size_t from, to; };
            size_t from = 0, to = 0;
            bool good = false;
            std::vector<Member> members;

            Span() = default;
            Span (const std::string& s, size_t start) : from (start)
            {
                size_t p = start;
                if (p >= s.size() || s[p] != '{') return;
                ++p;
                for (;;)
                {
                    space (s, p);
                    if (p < s.size() && s[p] == '}') { to = p + 1; good = true; return; }
                    const size_t k = p;
                    if (! value (s, p) || s[k] != '"') return;
                    const auto key = s.substr (k + 1, p - k - 2);
                    space (s, p);
                    if (p >= s.size() || s[p++] != ':') return;
                    space (s, p);
                    const size_t v = p;
                    if (! value (s, p)) return;
                    members.push_back ({ key, v, p });
                    space (s, p);
                    if (p < s.size() && s[p] == ',') ++p;
                    else if (p >= s.size() || s[p] != '}') return;
                }
            }
            bool find (const char* key, Span& found) const
            {
                for (auto& m : members) if (m.key == key) { found.from = m.from; found.to = m.to; return true; }
                return false;
            }

        private:
            static void space (const std::string& s, size_t& p) { while (p < s.size() && std::isspace ((unsigned char) s[p])) ++p; }
            static bool value (const std::string& s, size_t& p)   // steps over one value of any kind
            {
                if (p >= s.size()) return false;
                int deep = 0;
                do
                {
                    if (p >= s.size()) return false;
                    const char c = s[p];
                    if (c == '"')
                    {
                        for (++p; p < s.size() && s[p] != '"'; ++p) if (s[p] == '\\') ++p;
                        if (p >= s.size()) return false;
                        ++p;
                    }
                    else if (c == '{' || c == '[') { ++deep; ++p; }
                    else if (c == '}' || c == ']') { if (--deep < 0) return false; ++p; }
                    else if (deep > 0) ++p;
                    else { const size_t was = p; while (p < s.size() && s[p] != ',' && s[p] != '}' && s[p] != ']' && ! std::isspace ((unsigned char) s[p])) ++p; return p > was; }
                }
                while (deep > 0);
                return true;
            }
        };
        static bool isNam (const std::string& s, Span& all)
        {
            all = Span { s, s.find ('{') == std::string::npos ? s.size() : s.find ('{') };
            Span x;
            return all.good && all.find ("architecture", x) && all.find ("config", x);
        }
    };

    // the details kept with a capture, for its training: its own, with whoever made the last one filled in
    inline NamDetails detailsOf (const Package& p)
    {
        auto d = NamDetails::from (juce::JSON::parse (p.notes())["details"]);
        if (d.name().isEmpty()) d.name() = p.name();
        if (d.maker().isEmpty())
            for (auto& other : Package::all())
                if (const auto m = juce::JSON::parse (other.notes())["details"]["modeled_by"].toString(); m.isNotEmpty()) { d.maker() = m; break; }
        return d;
    }
    inline bool keepDetails (const Package& p, const NamDetails& d)
    {
        auto info = juce::JSON::parse (p.notes());
        if (! info.isObject()) info = juce::var (new juce::DynamicObject());
        info.getDynamicObject()->setProperty ("details", d.toVar());
        return p.notes().replaceWithText (juce::JSON::toString (info));
    }

    namespace look
    {
        // the sheet they are filled in on. It lies over the whole panel until it is saved or put away.
        class DetailsSheet final : public juce::Component
        {
        public:
            std::function<void (const NamDetails&)> saved;

            DetailsSheet()
            {
                for (size_t i = 0; i < words.size(); ++i)
                {
                    auto& e = words[i];
                    e.setColour (juce::TextEditor::textColourId, ink); e.setFont (text (15.0f)); e.setIndents (8, 6); e.setTitle (NamDetails::fields[i].label);
                    e.setInputRestrictions (120);
                    e.onReturnKey = [this] { save.triggerClick(); };
                    e.onEscapeKey = [this] { setVisible (false); };
                    addAndMakeVisible (e);
                }
                words[2].setTextToShowWhenEmpty ("Who built the gear", soft.withAlpha (0.6f)); words[3].setTextToShowWhenEmpty ("Which one it is", soft.withAlpha (0.6f));
                fill (gear, NamDetails::gear(), 4); fill (tone, NamDetails::tones(), 5);
                save.getProperties().set ("main", true); save.setColour (juce::TextButton::buttonColourId, yellow);
                save.onClick = [this] { const auto d = details(); setVisible (false); if (saved) saved (d); };
                away.onClick = [this] { setVisible (false); };
                for (auto* c : std::initializer_list<juce::Component*> { &gear, &tone, &save, &away }) addAndMakeVisible (*c);
            }

            void open (const NamDetails& d, const juce::String& saveWord, const juce::String& noteText)
            {
                was = d; note = noteText; save.setButtonText (saveWord);
                for (size_t i = 0; i < words.size(); ++i) words[i].setText (d.values[i], juce::dontSendNotification);
                pick (gear, NamDetails::gear(), d.values[4]); pick (tone, NamDetails::tones(), d.values[5]);
                setVisible (true); toFront (false);
                if (isShowing()) words[0].grabKeyboardFocus();
                repaint();
            }
            NamDetails details() const
            {
                NamDetails d;
                for (size_t i = 0; i < words.size(); ++i) d.values[i] = words[i].getText().trim();
                d.values[4] = picked (gear, NamDetails::gear(), was.values[4]); d.values[5] = picked (tone, NamDetails::tones(), was.values[5]);
                return d;
            }

            void resized() override
            {
                card = getLocalBounds().withSizeKeepingCentre (520, 452);
                auto r = card.reduced (28, 24);
                head = r.removeFromTop (30); r.removeFromTop (10);
                auto row = [&] (juce::Component& c, size_t i) { auto b = r.removeFromTop (34); rows[i] = b.removeFromLeft (104); c.setBounds (b); r.removeFromTop (8); };
                for (size_t i = 0; i < words.size(); ++i) row (words[i], i);
                row (gear, 4); row (tone, 5);
                auto f = r.removeFromBottom (42);
                save.setBounds (f.removeFromRight (190)); f.removeFromRight (10); away.setBounds (f.removeFromRight (110).withSizeKeepingCentre (110, 36));
                noteArea = r.withTrimmedTop (4).withTrimmedBottom (8);
            }
            void paint (juce::Graphics& g) override
            {
                g.fillAll (ink.withAlpha (0.45f));
                g.setColour (ink); g.fillRect (card.translated (5, 5));
                g.setColour (sheet); g.fillRect (card);
                g.setColour (ink); g.drawRect (card, 2); g.drawRect (card.reduced (6), 1);
                g.setFont (title (25.0f)); g.drawText ("What the .nam says", head, juce::Justification::centredLeft);
                g.setColour (soft); g.setFont (text (14.0f));
                for (size_t i = 0; i < rows.size(); ++i) g.drawText (NamDetails::fields[i].label, rows[i], juce::Justification::centredLeft);
                g.setFont (text (13.5f)); g.drawFittedText (note, noteArea, juce::Justification::topLeft, 3, 1.0f);
            }

        private:
            static void fill (juce::ComboBox& c, const NamDetails::Words& w, size_t i)
            {
                c.setTitle (NamDetails::fields[i].label);
                c.addItem ("Not said", 1);
                for (size_t k = 0; k < w.size(); ++k) c.addItem (w[k].second, 2 + (int) k);
            }
            // a word of someone else's program that NAM doesn't have is shown, and kept unless another is picked
            static constexpr int kTheirs = 100;
            static void pick (juce::ComboBox& c, const NamDetails::Words& w, const juce::String& value)
            {
                int id = value.isEmpty() ? 1 : kTheirs;
                for (size_t k = 0; k < w.size(); ++k) if (value == w[k].first) id = 2 + (int) k;
                if (id == kTheirs) { if (c.indexOfItemId (kTheirs) < 0) c.addItem (value, kTheirs); else c.changeItemText (kTheirs, value); }
                c.setSelectedId (id, juce::dontSendNotification);
            }
            static juce::String picked (const juce::ComboBox& c, const NamDetails::Words& w, const juce::String& theirs)
            {
                const int id = c.getSelectedId();
                return id == kTheirs ? theirs : id < 2 ? juce::String() : juce::String (w[(size_t) id - 2].first);
            }

            NamDetails was;
            std::array<juce::TextEditor, 4> words;
            juce::ComboBox gear, tone;
            juce::TextButton save { "Save" }, away { "Cancel" };
            juce::String note;
            std::array<juce::Rectangle<int>, 6> rows;
            juce::Rectangle<int> card, head, noteArea;
        };
    }
}
