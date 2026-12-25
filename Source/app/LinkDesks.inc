// Linked desks (Link.h), inside MainComponent: the host side (this app keeps the interface and runs the others) and
// the desk side (a desk window in this app, A, or a linked copy of the app, B). Included in the class body.
public:
    void setDeskModel (int m) { console.setModel (m); structureChanged(); }
    bool deskMode() const { return linkHost != nullptr || linkSlot >= 0; }

    // desk: one block from the host, on the host's audio thread (A) or this app's link thread (B)
    void linkRender (const float* const* in, int numIn, float* l, float* r, int n, const desklink::Clock& c)
    {
        auto& t = console.deck.transport;
        hostState = c.state; hostLatency = c.latency; hostCounting = c.counting;
        t.loopOn = c.loopOn; t.loopStart = c.loopStart; t.loopEnd = c.loopEnd;
        t.punchOn = c.punchOn; t.punchIn = c.punchIn; t.punchOut = c.punchOut;
        const int st = t.state.load();
        if (c.state == Transport::stopped && st == Transport::recording)
        {   // the host stopped: this desk's timer closes the take where the host stopped
            std::memset (l, 0, sizeof (float) * (size_t) n);
            std::memset (r, 0, sizeof (float) * (size_t) n);
            return;
        }
        // start and stop on the host's block (a take made ready by linkPrepareRecord starts on the exact sample)
        if (c.state != Transport::stopped && st == Transport::stopped)
            t.state = c.state == Transport::recording && linkPrepared.load() ? Transport::recording : Transport::playing;
        else if (c.state == Transport::stopped && st == Transport::playing)
            t.state = Transport::stopped;
        t.position = c.position;
        float* outs[2] = { l, r };
        juce::AudioIODeviceCallbackContext ctx;
        audioDeviceIOCallbackWithContext (in, numIn, outs, 2, n, ctx);
    }

    // desk: the host's audio settings (message thread, with this desk not being run)
    void linkPrepare (double sr, int block)
    {
        console.deck.transport.sampleRate = sr;
        console.click.prepare (sr);
        console.engine.prepare (sr, std::max (64, block));
        console.commit();
    }

    // desk: Rec on the host. From a stop the armed tracks are made ready and start with the host on the same sample;
    // while rolling they punch in from here.
    bool linkPrepareRecord()
    {
        auto& d = console.deck;
        if (d.isRecording() || ! anyArmed()) return d.isRecording();
        if (d.isRolling()) return d.record (true);
        const bool ok = d.record (false);
        linkPrepared = ok;
        return ok;
    }

    bool anyArmed() const
    {
        for (auto& s : console.sections) for (auto& ch : s.channels) if (ch.tape->armed.load()) return true;
        for (auto& i : console.instruments) if (i.src->midi.armed.load()) return true;
        return false;
    }

    // host, message thread: a transport key pressed on a desk
    void linkCommand (int cmd, int fromDesk = -1)
    {
        static const char* names[] = { "none", "play", "stop", "record", "to zero" };
        perf::monitor().event (fromDesk + 1, juce::String ("transport: ") + names[juce::jlimit (0, 4, cmd)] + " (shared with every desk)");
        switch (cmd)
        {
            case desklink::play:   console.deck.play(); break;
            case desklink::stop:   stopTape(); break;
            case desklink::record: startRecording(); break;
            case desklink::toZero: console.deck.returnToZero(); break;
            default: break;
        }
        updateStatus();
    }

    // saves the session where auto save would, without asking (a desk being closed, or told to close by its host)
    void saveQuietly()
    {
        if (sessionFile == juce::File() && console.deck.lastSample() == 0) return;
        if (console.deck.isRecording()) console.deck.stop();
        if (sessionFile == juce::File()) sessionFile = session::folderFor (console).getChildFile (session::kFileName);
        juce::String err;
        session::save (console, inserts, sessionFile, err);
    }

    // the program a linked app desk runs in: the desk's own program when it is installed beside this one (Ridgeline
    // 16, Albion A, ...: same version, so they link), otherwise another copy of this app set to that desk
    static juce::File deskProgram (int model)
    {
        const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
       #if JUCE_WINDOWS
        static const char* own[] = { "Graphite E", "Albion A", "Northgate 12", "Marlow 73", "Ridgeline 16", nullptr, nullptr, nullptr };
        if (model >= 0 && model < 8 && own[model] != nullptr)
        {
            const juce::String name (own[model]);
            const auto exe = self.getParentDirectory().getParentDirectory().getChildFile (name).getChildFile (name + ".exe");   // ...\Umberfield Audio\<desk>\<desk>.exe
            if (exe.existsAsFile() && exe != self && sameVersion (exe)) return exe;
        }
       #else
        juce::ignoreUnused (model);
       #endif
        return self;
    }
    // a desk program of the same version as this app (the link needs the same layout on both sides)
    static bool sameVersion (const juce::File& exe)
    {
       #if JUCE_WINDOWS
        return exe.getVersion().isEmpty() || exe.getVersion() == juce::String (MDAW_VERSION)
               || exe.getVersion().startsWith (juce::String (MDAW_VERSION) + ".");
       #else
        juce::ignoreUnused (exe);
        return true;
       #endif
    }

    // a linked app desk opening the session its host's project keeps for it, on this desk's own console
    void openDeskSession (const juce::File& f) { if (f.existsAsFile()) openSessionOn (f, console.model); }

    // a linked project: this desk's session saved now, made even when nothing is recorded yet (into `fresh` when
    // it has no file of its own), so the host can reopen it with the project. Returns where it is.
    juce::File saveForLink (const juce::File& fresh)
    {
        if (console.deck.isRecording()) return sessionFile;
        if (sessionFile == juce::File())
        {
            if (console.deck.lastSample() > 0 || fresh == juce::File()) sessionFile = session::folderFor (console).getChildFile (session::kFileName);
            else { fresh.getParentDirectory().createDirectory(); sessionFile = fresh; }
        }
        juce::String err;
        if (! session::save (console, inserts, sessionFile, err)) return {};
        lastSave = juce::Time::getMillisecondCounter();
        return sessionFile;
    }

    // host: the desks open with this project, written beside its session (Desks.xml); gone when no desk is open,
    // so the project reopens with just its own console
    static juce::File deskListFile (const juce::File& sessionFile) { return sessionFile.getSiblingFile ("Desks.xml"); }
    void saveDeskList (const juce::File& hostSession, bool wait = true)   // wait: for a linked app desk to finish saving
    {
        if (deskMode() || hostSession == juce::File()) return;
        juce::XmlElement root ("LinkedDesks");
        auto* sh = linkShared.load();
        for (int k = 0; k < desklink::kMaxDesks; ++k)
        {
            auto& dp = deskList[(size_t) k];
            if (dp == nullptr) continue;
            auto& d = *dp;
            const auto fresh = hostSession.getParentDirectory().getChildFile ("Desk " + juce::String (k + 2) + " " + modelName (d.model)).getChildFile (session::kFileName);
            juce::File at;
            if (d.inApp && d.main != nullptr) at = d.main->saveForLink (fresh);
            else if (sh != nullptr && d.slot >= 0)
            {
                auto& s = sh->slots[d.slot];
                const auto path = fresh.getFullPathName().toStdString();
                std::snprintf (s.saveTo, sizeof (s.saveTo), "%s", path.c_str());
                const auto want = s.saveSeq.load() + 1;
                s.saveSeq = want;
                const auto until = juce::Time::getMillisecondCounter() + 2500;   // it saves on its own timer
                while (wait && s.savedSeq.load() != want && juce::Time::getMillisecondCounter() < until) juce::Thread::sleep (10);   // auto save does not hold the app up: it keeps where the desk last saved
                s.savedAt[sizeof (s.savedAt) - 1] = 0;
                at = juce::File (juce::String::fromUTF8 (s.savedAt));
            }
            auto* x = root.createNewChildElement ("Desk");
            x->setAttribute ("model", d.model);
            x->setAttribute ("inApp", d.inApp);
            if (at != juce::File()) x->setAttribute ("session", portable::stored (at, hostSession.getParentDirectory()));
        }
        const auto f = deskListFile (hostSession);
        if (root.getNumChildElements() == 0) { f.deleteFile(); return; }
        root.writeTo (f);
    }

    // host: after a project opens, its desks open again, each with its own session
    void reopenDesks (const juce::File& hostSession)
    {
        if (deskMode()) return;
        const auto f = deskListFile (hostSession);
        if (! f.existsAsFile()) return;
        auto root = juce::XmlDocument::parse (f);
        if (root == nullptr || ! root->hasTagName ("LinkedDesks")) return;
        for (int k = 0; k < desklink::kMaxDesks; ++k) if (deskList[(size_t) k] != nullptr) closeDesk (k);   // the last project's desks
        int n = 0;
        for (auto* x : root->getChildWithTagNameIterator ("Desk"))
        {
            const int model = juce::jlimit (0, mdaw::GraphiteStrip::kModels - 1, x->getIntAttribute ("model"));
            const auto at = x->hasAttribute ("session") ? portable::find (hostSession.getParentDirectory(), x->getStringAttribute ("session")) : juce::File();
            if (x->getBoolAttribute ("inApp", true)) openDeskWindow (model, at); else openDeskApp (model, at);
            ++n;
        }
        if (n > 0) flash ("Opened the project with its " + juce::String (n) + (n == 1 ? " other desk" : " other desks"));
    }

    static const char* modelName (int m)
    {
        static const char* names[] = { "E-Series", "Albion A", "Northgate 12", "Marlow 73", "Ridgeline 16", "Hartwell 80", "Cumberland 57", "Evenlode 95" };
        return names[std::clamp (m, 0, 7)];
    }

private:
    MainComponent* linkHost = nullptr;   // A: the app this desk window plays through
    int linkSlot = -1;                   // B: this copy of the app is linked desk n

    // desk side
    std::atomic<int> hostState { 0 }, hostLatency { 0 };
    std::atomic<bool> hostCounting { false }, linkPrepared { false };
    std::unique_ptr<juce::MemoryMappedFile> deskMap;   // B
    std::thread deskThread;                            // B
    std::atomic<bool> deskQuit { false }, linkReady { false }, rendering { false }, preparing { false };
    double preparedRate = 0;
    uint64_t lastHostBeat = 0; juce::uint32 hostBeatAt = 0; bool hostGone = false;

    desklink::Shared::Slot* mySlot() { auto* sh = desklink::shared (deskMap.get()); return sh != nullptr && linkSlot < desklink::kAppSlots ? &sh->slots[linkSlot] : nullptr; }

    // a transport key on this app: a desk sends it to its host
    void tapeCommand (int cmd)
    {
        if (linkHost != nullptr) { linkHost->linkCommand (cmd, perfSlot - 1); return; }
        if (linkSlot >= 0) { if (auto* s = mySlot()) s->command = cmd; return; }
        linkCommand (cmd);
    }

    // B: join the host's shared memory and start rendering for it
    void joinAppDesk()
    {
        deskMap = desklink::mapShared (false);
        auto* sh = desklink::shared (deskMap.get());
        if (sh == nullptr || linkSlot >= desklink::kAppSlots)
        {
            const bool otherVersion = deskMap != nullptr && deskMap->getData() != nullptr
                                      && static_cast<const desklink::Shared*> (deskMap->getData())->magic == desklink::Shared::kMagic;
            juce::MessageManager::callAsync ([otherVersion] { juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Linked desk",
                otherVersion ? juce::String ("This program is a different version from the host desk, so it cannot link in. Install the same version of both.")
                             : juce::String ("No host desk is running. Open the Modular DAW first and choose Desks > New linked app desk.")); });
            linkSlot = std::max (linkSlot, 0);
            deskMap.reset();
            return;
        }
        auto& s = sh->slots[linkSlot];
        s.state = 2;
        deskThread = std::thread ([this] { deskLoop(); });
    }

    // B, the link thread: waits for each block from the host, renders it, hands it back. It spins (yielding) while
    // blocks keep coming, so it is ready inside a short buffer, and sleeps once the host goes quiet.
    void deskLoop()
    {
        auto* s = mySlot();
        if (s == nullptr) return;
        uint64_t seen = s->doneSeq.load();
        auto lastJob = juce::Time::getMillisecondCounterHiRes();
        std::array<const float*, desklink::kInputs> ins {};
        while (! deskQuit.load())
        {
            s->deskBeat.fetch_add (1);
            const uint64_t job = s->jobSeq.load (std::memory_order_acquire);
            if (job == seen)
            {
                if (juce::Time::getMillisecondCounterHiRes() - lastJob < 20.0) std::this_thread::yield();
                else juce::Thread::sleep (1);
                continue;
            }
            lastJob = juce::Time::getMillisecondCounterHiRes();
            const desklink::Clock c = s->clock;
            const int n = std::clamp (s->frames.load(), 0, desklink::kMaxFrames);
            const int numIn = std::clamp (s->numIn.load(), 0, desklink::kInputs);
            float* l = s->out[job & 1][0];
            float* r = s->out[job & 1][1];
            if (! linkReady.load() || std::abs (c.sampleRate - preparedRate) > 0.5)
            {
                if (! preparing.exchange (true))
                {
                    const double sr = c.sampleRate;
                    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<MainComponent> (this), sr]
                    {
                        if (safe == nullptr) return;
                        safe->linkReady = false;
                        while (safe->rendering.load()) juce::Thread::sleep (1);
                        safe->linkPrepare (sr, 1024);
                        safe->preparedRate = sr;
                        safe->linkReady = true;
                        safe->preparing = false;
                    });
                }
                std::memset (l, 0, sizeof (float) * (size_t) n);
                std::memset (r, 0, sizeof (float) * (size_t) n);
            }
            else
            {
                for (auto rd = s->midiRead.load(); rd != s->midiWrite.load(std::memory_order_acquire); ++rd)
                {
                    const auto* m = s->midi[rd % desklink::kMidi];
                    console.midiIn (juce::MidiMessage (m, std::max (1, (int) m[3])));
                    s->midiRead = rd + 1;
                }
                for (int k = 0; k < numIn; ++k) ins[(size_t) k] = s->in[job & 1][k];
                rendering = true;
                if (linkReady.load()) linkRender (ins.data(), numIn, l, r, n, c);
                rendering = false;
            }
            s->doneSeq.store (job, std::memory_order_release);
            seen = job;
        }
    }

    // desk side, from the timer: follow the host's stops, ask it for what it should do, watch that it is still there
    void linkDeskTick()
    {
        auto& d = console.deck;
        if (hostState.load() == Transport::stopped && ! hostCounting.load())
        {
            if (d.isRecording()) { d.stop(); linkPrepared = false; }
            else if (linkPrepared.load()) { d.abandonRecording(); linkPrepared = false; }
        }
        d.recordLatency = hostLatency.load() + console.engine.latency();
        if (linkSlot < 0) return;
        auto* sh = desklink::shared (deskMap.get());
        auto* s = mySlot();
        if (sh == nullptr || s == nullptr) return;
        s->armed = anyArmed();
        s->latency = console.engine.latency();
        s->front = juce::Process::isForegroundProcess();
        setInUseMark (s->inUse.load());
        sharedCpu = sh->hostCpu.load();
        if (s->prepareSeq.load() > s->preparedSeq.load()) { const auto want = s->prepareSeq.load(); linkPrepareRecord(); s->preparedSeq = want; }
        if (s->saveSeq.load() != s->savedSeq.load())   // the host is saving the linked project
        {
            const auto want = s->saveSeq.load();
            s->saveTo[sizeof (s->saveTo) - 1] = 0;
            const auto at = saveForLink (juce::File (juce::String::fromUTF8 (s->saveTo)));
            const auto path = at.getFullPathName().toStdString();
            std::snprintf (s->savedAt, sizeof (s->savedAt), "%s", path.c_str());
            s->savedSeq = want;
        }
        if (s->quit.load())
        {
            saveQuietly();
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
            return;
        }
        const auto now = juce::Time::getMillisecondCounter();
        const auto beat = sh->hostBeat.load();
        if (beat != lastHostBeat) { lastHostBeat = beat; hostBeatAt = now; hostGone = false; }
        else if (! hostGone && hostBeatAt != 0 && now - hostBeatAt > 3000)
        {
            hostGone = true;
            hostState = Transport::stopped;   // a take in progress is closed by the next tick
            flash ("The host desk stopped answering: this desk is stopped. Save your session here.");
        }
    }

    // ---- host side ----
    struct DeskWindow final : juce::DocumentWindow
    {
        DeskWindow (const juce::String& name, juce::Component* content, std::function<void()> onClose, bool small = false)
            : DocumentWindow (name, juce::Colour (0xff1b1d20), small ? closeButton | minimiseButton : allButtons), closed (std::move (onClose))
        {
            setUsingNativeTitleBar (true);
            setContentOwned (content, false);
            setResizable (true, true);
            centreWithSize (1400, 900);
            setVisible (true);
            darkTitleBar (*this);
        }
        void closeButtonPressed() override { if (closed) juce::MessageManager::callAsync (closed); }
        std::function<void()> closed;
    };

    struct Desk
    {
        juce::String name;
        int model = 0;
        bool inApp = true;                         // A, or B (a linked app)
        std::unique_ptr<DeskWindow> window;        // A
        MainComponent* main = nullptr;             // A: owned by window
        int slot = -1;                             // B
        std::shared_ptr<desklink::Return> ret;
        int node = -1;
        uint64_t lastBeat = 0; juce::uint32 beatAt = 0;
    };
    std::array<std::unique_ptr<Desk>, desklink::kMaxDesks> deskList;
    // what the audio thread sees of them
    std::array<std::atomic<MainComponent*>, desklink::kMaxDesks> deskMain {};
    std::array<std::atomic<desklink::Return*>, desklink::kMaxDesks> deskRet {};
    std::array<std::atomic<int>, desklink::kMaxDesks> deskSlot {};
    std::atomic<bool> desksOn { false };
    std::atomic<uint64_t> callbacks { 0 };
    std::atomic<int> hostRoundTrip { 0 };
    std::unique_ptr<juce::MemoryMappedFile> linkMap;     // B: the shared memory, made with the first linked app
    std::atomic<desklink::Shared*> linkShared { nullptr };
    juce::SpinLock midiLock;                             // the MIDI thread forwards to desks
    std::unique_ptr<juce::DocumentWindow> desksPanel;

    void initDeskSlots() { for (auto& s : deskSlot) s = -1; }

    int freeDesk() const { for (int k = 0; k < desklink::kMaxDesks; ++k) if (deskList[(size_t) k] == nullptr) return k; return -1; }

    // plugins follow this app's tape (a desk's console points them at its own when it is made)
    void repointPlayHead()
    {
        auto& ph = HostPlayHead::get();
        ph.state = &console.deck.transport.state; ph.position = &console.deck.transport.position; ph.sampleRate = &console.deck.transport.sampleRate;
    }

    void addReturn (Desk& d)
    {
        d.ret = std::make_shared<desklink::Return>();
        d.node = console.engine.add (d.ret, "Desk return");
        console.engine.graph().connect ({ { d.node, 0 }, { console.mixSum, 0 } });
        console.commit();
    }

    // A: a desk window in this app
    void openDeskWindow (int model, juce::File session = {})
    {
        if (! cpuRoomFor ([this, model, session] { openDeskWindow (model, session); })) return;
        const int k = freeDesk();
        if (k < 0) { info ("Desks", "All " + juce::String (desklink::kMaxDesks) + " desks are in use."); return; }
        auto d = std::make_unique<Desk>();
        d->model = model;
        d->name = "Desk " + juce::String (k + 2) + ": " + modelName (model);
        auto* main = new MainComponent (this, -1);
        main->perfSlot = k + 1;
        main->setDeskModel (model);
        perf::monitor().named (k + 1, d->name + ", window in this app");
        perf::monitor().event (k + 1, "desk opened: " + d->name + " (window in this app)");
        repointPlayHead();
        if (auto* dev = deviceManager.getCurrentAudioDevice()) main->linkPrepare (dev->getCurrentSampleRate(), dev->getCurrentBufferSizeSamples());
        else main->linkPrepare (console.deck.transport.sampleRate.load(), 512);
        d->main = main;
        d->window = std::make_unique<DeskWindow> (edition::title() + " - " + d->name + " (in this app)", main, [this, k] { closeDesk (k); });
        addReturn (*d);
        deskRet[(size_t) k] = d->ret.get();
        { const juce::SpinLock::ScopedLockType sl (midiLock); deskMain[(size_t) k] = main; }
        deskList[(size_t) k] = std::move (d);
        desksOn = true;
        if (session.existsAsFile()) main->openSessionOn (session, model);   // a linked project reopening
        showDesksPanel();
    }

    // B: a linked copy of the app
    void openDeskApp (int model, juce::File session = {})
    {
        if (! cpuRoomFor ([this, model, session] { openDeskApp (model, session); })) return;
        const int k = freeDesk();
        if (k < 0) { info ("Desks", "All " + juce::String (desklink::kMaxDesks) + " desks are in use."); return; }
        if (linkShared.load() == nullptr)
        {
            linkMap = desklink::mapShared (true);
            linkShared = desklink::shared (linkMap.get());
            if (linkShared.load() == nullptr) { linkMap.reset(); info ("Desks", "Could not make the link file in the temp folder."); return; }
        }
        auto* sh = linkShared.load();
        int slot = -1;
        for (int s = 0; s < desklink::kAppSlots; ++s)
        {
            bool used = sh->slots[s].state.load() != 0;
            for (auto& d : deskList) if (d != nullptr && d->slot == s) used = true;
            if (! used) { slot = s; break; }
        }
        if (slot < 0) { info ("Desks", "All " + juce::String (desklink::kAppSlots) + " linked app desks are in use."); return; }
        auto& s = sh->slots[slot];
        s.jobSeq = 0; s.doneSeq = 0; s.frames = 0; s.command = 0; s.prepareSeq = 0; s.preparedSeq = 0; s.quit = false;
        s.midiWrite = 0; s.midiRead = 0; s.deskBeat = 0; s.armed = false; s.latency = 0;
        s.saveSeq = 0; s.savedSeq = 0; s.saveTo[0] = 0; s.savedAt[0] = 0;
        s.state = 1;
        const auto exe = deskProgram (model);
        juce::String args = "--link-desk " + juce::String (slot) + " --model " + juce::String (model);
        if (session.existsAsFile()) args << " --desk-session " << session.getFullPathName().quoted();
        if (! exe.startAsProcess (args))
        {
            s.state = 0;
            info ("Desks", "Could not start another copy of the app.");
            return;
        }
        auto d = std::make_unique<Desk>();
        d->model = model; d->inApp = false; d->slot = slot;
        d->name = "Desk " + juce::String (k + 2) + ": " + modelName (model);
        d->beatAt = juce::Time::getMillisecondCounter();
        perf::monitor().named (k + 1, d->name + ", linked app");
        perf::monitor().event (k + 1, "desk opened: " + d->name + " (linked app)");
        addReturn (*d);
        deskRet[(size_t) k] = d->ret.get();
        deskSlot[(size_t) k] = slot;
        deskList[(size_t) k] = std::move (d);
        desksOn = true;
        showDesksPanel();
    }

    // waits until the audio thread is past any block that could still use a desk taken off its lists
    void waitForCallbacks()
    {
        if (deviceManager.getCurrentAudioDevice() == nullptr || ! deviceManager.getCurrentAudioDevice()->isPlaying()) return;
        const auto from = callbacks.load();
        const auto until = juce::Time::getMillisecondCounter() + 500;
        while (callbacks.load() < from + 2 && juce::Time::getMillisecondCounter() < until) juce::Thread::sleep (1);
    }

    void closeDesk (int k)
    {
        if (k < 0 || k >= desklink::kMaxDesks || deskList[(size_t) k] == nullptr) return;
        auto& d = *deskList[(size_t) k];
        perf::monitor().event (k + 1, "desk closed: " + d.name);
        if (inUseDesk.load() == k) inUseDesk = -1;
        if (d.main != nullptr && inUsePtr() == d.main) inUsePtr() = this;
        if (d.main != nullptr) d.main->saveQuietly();
        { const juce::SpinLock::ScopedLockType sl (midiLock); deskMain[(size_t) k] = nullptr; }
        deskSlot[(size_t) k] = -1;
        deskRet[(size_t) k] = nullptr;
        waitForCallbacks();
        if (d.slot >= 0)
            if (auto* sh = linkShared.load()) if (sh->slots[d.slot].state.load() != 0) sh->slots[d.slot].quit = true;   // it saves and closes
        console.engine.graph().remove (d.node);
        console.commit();
        d.window.reset();   // A: the desk's console and plugins go with its window
        deskList[(size_t) k].reset();
        repointPlayHead();
        bool any = false;
        for (auto& e : deskList) any = any || e != nullptr;
        desksOn = any;
        if (! any) { inUsePtr() = this; inUseDesk = -1; setInUseMark (true); floatWindows (true); }
    }

    // host, audio thread, before this app's own console: every desk renders this block into its return
    void runDesks (const float* const* in, int numIn, int n)
    {
        callbacks.fetch_add (1);
        if (! desksOn.load()) return;
        auto& t = console.deck.transport;
        desklink::Clock c;
        c.state = t.state.load(); c.position = t.position.load();
        c.loopOn = t.loopOn.load(); c.loopStart = t.loopStart.load(); c.loopEnd = t.loopEnd.load();
        c.punchOn = t.punchOn.load(); c.punchIn = t.punchIn.load(); c.punchOut = t.punchOut.load();
        c.latency = hostRoundTrip.load(); c.sampleRate = t.sampleRate.load(); c.counting = console.click.counting();
        auto* sh = linkShared.load();
        if (sh != nullptr) sh->hostBeat.fetch_add (1);
        for (int k = 0; k < desklink::kMaxDesks; ++k)
        {
            auto* ret = deskRet[(size_t) k].load();
            if (ret == nullptr) continue;
            const int st = ret->status.load();
            if (n > desklink::kMaxFrames || ret->cut.load() || st == desklink::overloaded || st == desklink::gone) { ret->begin (0); continue; }
            if (auto* desk = deskMain[(size_t) k].load())
            {
                const auto t0 = juce::Time::getHighResolutionTicks();
                desk->linkRender (in, numIn, ret->left(), ret->right(), n, c);
                ret->begin (n);
                const double took = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
                perf::monitor().desk (k + 1).audio.add (took * 1000.0, 800.0 * n / std::max (1.0, c.sampleRate));
                if (took > 0.8 * n / c.sampleRate) { if (++ret->late >= 8) ret->status = desklink::overloaded; }
                else ret->late = 0;
            }
            else if (const int s = deskSlot[(size_t) k].load(); s >= 0 && sh != nullptr)
            {
                auto cb = c;
                if (c.state != Transport::stopped) cb.position += n;   // the desk renders one block ahead
                cb.latency += n;                                        // and hears its input one block late
                const auto t0 = juce::Time::getHighResolutionTicks();
                const bool got = desklink::exchange (sh->slots[s], *ret, in, numIn, n, cb);
                perf::monitor().desk (k + 1).audio.add (juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0) * 1000.0,
                                                        800.0 * n / std::max (1.0, c.sampleRate));
                if (got)
                {
                    ret->late = 0;
                    if (st == desklink::notResponding) ret->status = desklink::live;
                }
                else if (++ret->late > std::max (4, (int) (0.5 * c.sampleRate / std::max (1, n)))) ret->status = desklink::notResponding;
            }
        }
    }

    // host, from the timer: transport keys from linked apps, their plugin delay, whether they are still there
    void linkHostTick()
    {
        bool relatch = false;
        auto* sh = linkShared.load();
        const auto now = juce::Time::getMillisecondCounter();
        hostRoundTrip = roundTrip();
        if (sh != nullptr) sh->hostCpu = (float) deviceManager.getCpuUsage();
        updateInUse();
        for (int dk = 0; dk < desklink::kMaxDesks; ++dk)
        {
            auto& dp = deskList[(size_t) dk];
            if (dp == nullptr) continue;
            auto& d = *dp;
            int lat = 0;
            if (d.main != nullptr) lat = d.main->console.engine.latency();
            else if (sh != nullptr && d.slot >= 0)
            {
                auto& s = sh->slots[d.slot];
                if (const int cmd = s.command.exchange (0); cmd != 0) linkCommand (cmd, dk);
                lat = s.latency.load();
                const auto beat = s.deskBeat.load();
                if (beat != d.lastBeat) { d.lastBeat = beat; d.beatAt = now; }
                const bool quiet = now - d.beatAt > (s.state.load() == 1 ? 30000u : 3000u);
                if ((s.state.load() == 0 || quiet) && d.ret->status.load() != desklink::gone) d.ret->status = desklink::gone;
                else if (! quiet && s.state.load() == 2 && d.ret->status.load() == desklink::gone) d.ret->status = desklink::live;
            }
            if (d.ret->latency.load() != lat) { d.ret->latency = lat; relatch = true; }
        }
        if (relatch) console.commit();
    }

    // host: Rec gets every desk's armed tracks ready first; true if any desk has some
    bool prepareDesks()
    {
        bool any = false;
        auto* sh = linkShared.load();
        for (auto& dp : deskList)
        {
            if (dp == nullptr || dp->ret->cut.load()) continue;
            if (dp->main != nullptr) { if (dp->main->anyArmed()) any = dp->main->linkPrepareRecord() || any; }
            else if (sh != nullptr && dp->slot >= 0)
            {
                auto& s = sh->slots[dp->slot];
                if (s.state.load() != 2 || ! s.armed.load() || dp->ret->status.load() != desklink::live) continue;
                const auto want = s.prepareSeq.fetch_add (1) + 1;
                const auto until = juce::Time::getMillisecondCounter() + 300;
                while (s.preparedSeq.load() < want && juce::Time::getMillisecondCounter() < until) juce::Thread::sleep (2);
                any = true;
            }
        }
        return any;
    }

    // ---- the desk in use: the one in front gets the keyboard, MIDI and floating windows; only the transport is shared ----
    static MainComponent*& inUsePtr() { static MainComponent* p = nullptr; return p; }   // message thread, this process
    std::atomic<int> inUseDesk { -1 };   // host: -1 this desk, else the desk list index the keyboard goes to
    float sharedCpu = 0.0f;              // B desk: the host's interface load
    int perfSlot = 0;                    // the performance report's row: 0 the main desk, n+1 desk list index n

    // true when w is one of this desk's own windows (its console, or a module, editor or keyboard window of it)
    bool ownsWindow (juce::Component* w)
    {
        if (w == nullptr) return false;
        if (w == getTopLevelComponent()) return true;
        for (juce::Component* c : { (juce::Component*) rackModule.window.get(), (juce::Component*) reelModule.window.get(), (juce::Component*) mainModule.window.get(),
                                    (juce::Component*) consoleModule.window.get(), (juce::Component*) busCompWindow.get(), (juce::Component*) keysWindow.get(),
                                    (juce::Component*) waveWindow.get(), (juce::Component*) transportWindow.get() })
            if (c == w) return true;
        for (auto& [id, e] : editors) if (e.get() == w) return true;
        return false;
    }

    // message thread: the desk whose window has the focus becomes the desk in use; a click on a dialog or plugin window
    // keeps the last one
    static void claimInUse (MainComponent& any)
    {
        juce::Component* active = nullptr;
        for (int i = juce::TopLevelWindow::getNumTopLevelWindows(); --i >= 0;)
            if (auto* w = juce::TopLevelWindow::getTopLevelWindow (i); w != nullptr && w->isActiveWindow()) { active = w; break; }
        if (active == nullptr) return;
        MainComponent* host = any.linkHost != nullptr ? any.linkHost : &any;
        MainComponent* found = host->ownsWindow (active) ? host : nullptr;
        for (auto& d : host->deskList) if (found == nullptr && d != nullptr && d->main != nullptr && d->main->ownsWindow (active)) found = d->main;
        if (found != nullptr && found != inUsePtr())
        {
            inUsePtr() = found;
            perf::monitor().event (found->perfSlot, "now in use (its window came to the front)");
        }
    }

    // host, timer: which desk the keyboard goes to, and the lit marks
    void updateInUse()
    {
        claimInUse (*this);
        int use = inUseDesk.load();
        if (juce::Process::isForegroundProcess())
        {
            use = -1;
            for (int k = 0; k < desklink::kMaxDesks; ++k)
                if (deskList[(size_t) k] != nullptr && deskList[(size_t) k]->main != nullptr && deskList[(size_t) k]->main == inUsePtr()) use = k;
        }
        else if (auto* sh = linkShared.load())
            for (int k = 0; k < desklink::kMaxDesks; ++k)
                if (const int sl = deskSlot[(size_t) k].load(); sl >= 0 && sh->slots[sl].front.load()) use = k;
        if (use != inUseDesk.load())
        {
            inUseDesk = use;
            perf::monitor().event (use + 1, "keyboard and MIDI now go to this desk");
        }
        auto* sh = linkShared.load();
        setInUseMark (use < 0);
        for (int k = 0; k < desklink::kMaxDesks; ++k)
        {
            auto& d = deskList[(size_t) k];
            if (d == nullptr) continue;
            if (d->main != nullptr) d->main->setInUseMark (use == k);
            else if (sh != nullptr && d->slot >= 0) sh->slots[d->slot].inUse = use == k;
        }
    }

    void setInUseMark (bool on)
    {
        const bool show = deskMode() || desksOn.load();
        if (inUseMark.isVisible() != show) { inUseMark.setVisible (show); resized(); }
        if (inUseMark.lit != on) { inUseMark.lit = on; inUseMark.repaint(); }
    }

    // the interface load, as this desk sees it (a desk has no interface of its own)
    double interfaceCpu()
    {
        if (linkHost != nullptr) return linkHost->deviceManager.getCpuUsage();
        if (linkSlot >= 0) return sharedCpu;
        return deviceManager.getCpuUsage();
    }

    // before a desk opens: a warning when the interface is already near its limit. False: asked, and `open` runs on yes.
    bool cpuOk = false;
    bool cpuRoomFor (std::function<void()> open)
    {
        if (std::exchange (cpuOk, false)) return true;
        const double cpu = deviceManager.getCpuUsage();
        if (cpu < 0.7) return true;
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Open another desk?",
            "The audio is using " + juce::String (juce::roundToInt (cpu * 100.0)) + "% of its time already. Another desk adds its own share, "
            "and past 100% the sound breaks up and the screen can lag. A larger buffer in Settings gives it more room.\n\n"
            "Or bounce a reference mix of this song (Bounce), then open the other desk by itself "
            "(close this one first), import the bounce there and work on that desk alone.",
            "Open it anyway", "Not now", nullptr,
            juce::ModalCallbackFunction::create ([this, open] (int r) { if (r == 1) { cpuOk = true; open(); } }));
        return false;
    }

    // host, MIDI thread: the keyboard plays the desk in use only (this desk, when it is the one in use)
    void forwardMidi (const juce::MidiMessage& m)
    {
        const int use = desksOn.load() ? inUseDesk.load() : -1;
        if (use < 0) { console.midiIn (m); return; }
        if (m.getRawDataSize() > 3) return;
        const juce::SpinLock::ScopedLockType sl (midiLock);
        if (auto* desk = deskMain[(size_t) use].load()) { desk->console.midiIn (m); return; }
        if (auto* sh = linkShared.load())
            for (int k = use; k == use; ++k)
                if (const int s = deskSlot[(size_t) k].load(); s >= 0)
                {
                    auto& slot = sh->slots[s];
                    const auto w = slot.midiWrite.load();
                    if (w - slot.midiRead.load() >= (uint32_t) desklink::kMidi) continue;   // full: dropped
                    auto* dst = slot.midi[w % desklink::kMidi];
                    std::memcpy (dst, m.getRawData(), (size_t) m.getRawDataSize());
                    dst[3] = (uint8_t) m.getRawDataSize();
                    slot.midiWrite.store (w + 1, std::memory_order_release);
                }
    }

    void desksMenu()
    {
        juce::PopupMenu inApp, apps;
        for (int m = 0; m < mdaw::GraphiteStrip::kModels; ++m)
        {
            if (edition::singleDesk && m != edition::deskModel) continue;   // a desk's own program links more of itself
            inApp.addItem (modelName (m), [this, m] { openDeskWindow (m); });
            apps.addItem (modelName (m), [this, m] { openDeskApp (m); });
        }
        juce::PopupMenu menu;
        menu.addSectionHeader ("Linked desks: every desk plays on this transport into this desk's mix");
        menu.addSubMenu ("New desk window in this app (A)", inApp);
        menu.addSubMenu ("New linked app desk (B)", apps);
        menu.addSeparator();
        menu.addItem ("Desks and safety switches...", [this] { showDesksPanel(); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&desksB));
    }

    // the safety switches: a row per desk with its return level, Cut, Show and Close, and why it is quiet
    struct DesksPanel final : juce::Component, private juce::Timer
    {
        explicit DesksPanel (MainComponent& m) : main (m) { startTimerHz (5); rebuild(); }

        struct Row
        {
            juce::Label name, kind, status;
            juce::Slider level { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
            juce::TextButton cut { "Cut" }, show { "Show" }, close { "Close" };
            float meter = 0.0f;
            juce::Rectangle<int> meterArea;
        };
        std::array<std::unique_ptr<Row>, desklink::kMaxDesks> rows;
        juce::Label head, empty;

        void rebuild()
        {
            for (int k = 0; k < desklink::kMaxDesks; ++k)
            {
                auto* d = main.deskList[(size_t) k].get();
                if (d == nullptr) { rows[(size_t) k].reset(); continue; }
                if (rows[(size_t) k] != nullptr) continue;
                auto r = std::make_unique<Row>();
                r->name.setText (d->name, juce::dontSendNotification);
                r->kind.setText (d->inApp ? "A: in this app" : "B: linked app", juce::dontSendNotification);
                r->level.setRange (-60.0, 6.0, 0.1);
                r->level.setValue (d->ret->levelDb.load(), juce::dontSendNotification);
                r->level.setTextValueSuffix (" dB");
                r->level.onValueChange = [ret = d->ret, s = &r->level] { ret->levelDb = (float) s->getValue(); };
                r->cut.setClickingTogglesState (true);
                r->cut.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffd8402f));
                r->cut.setTooltip ("Safety switch: stop running this desk now (it goes quiet and uses no CPU). Off: back in, and a desk cut for running late gets another go.");
                r->cut.onClick = [ret = d->ret, b = &r->cut]
                {
                    ret->cut = b->getToggleState();
                    if (! b->getToggleState()) { ret->late = 0; if (ret->status.load() == desklink::overloaded || ret->status.load() == desklink::notResponding) ret->status = desklink::live; }
                };
                r->show.setTooltip (d->inApp ? "Bring this desk's window to the front" : "A linked app has its own window and taskbar button");
                r->show.setEnabled (d->inApp);
                r->show.onClick = [this, k]
                {
                    if (auto* dd = main.deskList[(size_t) k].get(); dd != nullptr && dd->window != nullptr)
                    { dd->window->setMinimised (false); dd->window->setVisible (true); dd->window->toFront (true); }
                };
                r->close.setTooltip ("Save this desk's session and close it; the others carry on");
                r->close.onClick = [this, k] { juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<DesksPanel> (this), k]
                    { if (safe != nullptr) { safe->main.closeDesk (k); safe->rebuild(); } }); };
                for (auto* c : std::initializer_list<juce::Component*> { &r->name, &r->kind, &r->status, &r->level, &r->cut, &r->show, &r->close }) addAndMakeVisible (*c);
                rows[(size_t) k] = std::move (r);
            }
            resized();
            repaint();
        }

        void timerCallback() override
        {
            bool changed = false;
            for (int k = 0; k < desklink::kMaxDesks; ++k)
                if ((main.deskList[(size_t) k] == nullptr) != (rows[(size_t) k] == nullptr)) changed = true;
            if (changed) rebuild();
            for (int k = 0; k < desklink::kMaxDesks; ++k)
                if (auto* d = main.deskList[(size_t) k].get(); d != nullptr && rows[(size_t) k] != nullptr)
                {
                    auto& r = *rows[(size_t) k];
                    const int st = d->ret->cut.load() ? (int) desklink::cutByUser : d->ret->status.load();
                    r.status.setText (desklink::statusText (st), juce::dontSendNotification);
                    r.status.setColour (juce::Label::textColourId, st == desklink::live ? juce::Colour (0xff8fd6a0) : juce::Colour (0xffff8a6e));
                    r.meter = d->ret->meter.load();
                    repaint (r.meterArea);
                }
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (juce::Colour (0xff202327));
            for (auto& r : rows)
                if (r != nullptr)
                {
                    g.setColour (juce::Colour (0xff111316)); g.fillRect (r->meterArea);
                    const float db = juce::Decibels::gainToDecibels (r->meter, -60.0f);
                    g.setColour (db > -3.0f ? juce::Colour (0xffe0473a) : juce::Colour (0xff4fbf6a));
                    g.fillRect (r->meterArea.withWidth ((int) (r->meterArea.getWidth() * (db + 60.0f) / 60.0f)));
                }
        }

        void resized() override
        {
            auto a = getLocalBounds().reduced (10);
            head.setText ("Every desk plays on this transport into this desk's mix bus. Cut, Close or minimise any of them; the others carry on.", juce::dontSendNotification);
            head.setColour (juce::Label::textColourId, juce::Colour (0xffc9ced4));
            addAndMakeVisible (head);
            head.setBounds (a.removeFromTop (24));
            a.removeFromTop (6);
            bool any = false;
            for (auto& r : rows)
            {
                if (r == nullptr) continue;
                any = true;
                auto line = a.removeFromTop (30);
                a.removeFromTop (4);
                r->name.setBounds (line.removeFromLeft (190));
                r->kind.setBounds (line.removeFromLeft (110));
                r->meterArea = line.removeFromLeft (80).reduced (2, 10);
                line.removeFromLeft (6);
                r->level.setBounds (line.removeFromLeft (200));
                line.removeFromLeft (6);
                r->cut.setBounds (line.removeFromLeft (50)); line.removeFromLeft (4);
                r->show.setBounds (line.removeFromLeft (56)); line.removeFromLeft (4);
                r->close.setBounds (line.removeFromLeft (56)); line.removeFromLeft (8);
                r->status.setBounds (line);
            }
            empty.setText (any ? juce::String() : juce::String ("No desks yet: use Desks > New desk window (A) or New linked app desk (B)."), juce::dontSendNotification);
            empty.setColour (juce::Label::textColourId, juce::Colour (0xff8a9098));
            addAndMakeVisible (empty);
            empty.setBounds (any ? juce::Rectangle<int>() : a.removeFromTop (30));
        }

        MainComponent& main;
    };

    void showDesksPanel()
    {
        // A fresh window every time it opens, and closing it deletes it: the first opening always closed, but a
        // window hidden and shown again could stop answering its close button on Windows.
        if (desksPanel != nullptr && desksPanel->isVisible()) { desksPanel->toFront (true); return; }
        desksPanel.reset();
        desksPanel = std::make_unique<DeskWindow> ("Desks and safety switches", new DesksPanel (*this), [this] { desksPanel.reset(); }, true);
        desksPanel->centreWithSize (980, 300);
        desksPanel->toFront (true);
    }

    void closeAllDesks()
    {
        for (int k = 0; k < desklink::kMaxDesks; ++k) closeDesk (k);
        desksPanel.reset();
        if (linkShared.load() != nullptr) { linkShared = nullptr; waitForCallbacks(); linkMap.reset(); }
    }
