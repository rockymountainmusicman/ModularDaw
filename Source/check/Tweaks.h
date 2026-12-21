#pragma once

// System Check, the Windows settings part. Each tweak can say how the setting is now, open the Windows page where you
// change it yourself, or (only after you agree) change it for you. Before a change, the old value is written down,
// so Undo puts it back exactly, even after a restart. Nothing is changed without a click and a yes.
#include <juce_core/juce_core.h>
#include "Probe.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <shlobj.h>
 #pragma comment (lib, "shell32.lib")
#endif

namespace check
{
    // ---- running Windows tools ----
    struct Ran { int code = -1; juce::String out; };

    inline Ran run (const juce::StringArray& args, int timeoutMs = 20000)
    {
        Ran r;
        juce::ChildProcess p;
        if (! p.start (args, juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr)) return r;
        r.out = p.readAllProcessOutput();
        if (p.waitForProcessToFinish (timeoutMs)) r.code = (int) p.getExitCode();
        return r;
    }

    inline bool isAdmin()
    {
       #if JUCE_WINDOWS
        return IsUserAnAdmin() != FALSE;
       #else
        return false;
       #endif
    }

    // runs a tool as administrator: Windows asks the user first (the UAC prompt); returns its exit code, or -1
    inline int runElevated (const juce::String& exe, const juce::String& params)
    {
       #if JUCE_WINDOWS
        if (isAdmin())
        {
            juce::StringArray a; a.add (exe); a.addTokens (params, " ", "\"");
            for (auto& s : a) s = s.unquoted();
            return run (a).code;
        }
        SHELLEXECUTEINFOW info {};
        info.cbSize = sizeof (info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS;
        info.lpVerb = L"runas";
        info.lpFile = exe.toWideCharPointer();
        info.lpParameters = params.toWideCharPointer();
        info.nShow = SW_HIDE;
        if (! ShellExecuteExW (&info) || info.hProcess == nullptr) return -1;   // declined
        WaitForSingleObject (info.hProcess, 60000);
        DWORD code = 1;
        GetExitCodeProcess (info.hProcess, &code);
        CloseHandle (info.hProcess);
        return (int) code;
       #else
        (void) exe; (void) params;
        return -1;
       #endif
    }

    inline void openPage (const juce::String& target)
    {
       #if JUCE_WINDOWS
        if (target.startsWith ("control ") || target.startsWith ("exe "))
        {
            const auto rest = target.fromFirstOccurrenceOf (" ", false, false);
            const auto exe = target.startsWith ("control ") ? juce::String ("control.exe") : rest.upToFirstOccurrenceOf (" ", false, false);
            const auto args = target.startsWith ("control ") ? rest : rest.fromFirstOccurrenceOf (" ", false, false);
            ShellExecuteW (nullptr, L"open", exe.toWideCharPointer(), args.toWideCharPointer(), nullptr, SW_SHOWNORMAL);
            return;
        }
       #endif
        juce::URL (target).launchInDefaultBrowser();
    }

    // ---- power settings (powercfg) ----
    namespace guid
    {
        inline const juce::String high = "8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c", ultimate = "e9a42b02-d5df-448d-aa00-03f14749eb61",
                                  balanced = "381b4222-f694-41f0-9685-ff5bb260df2e", saver = "a1841308-3541-4fab-bc81-f71556f20b4a",
                                  usbSub = "2a737441-1930-4402-8d77-b2bebba308a3", usbSuspend = "48e6b7a6-50f5-4782-a5d4-53bb8f07e226",
                                  cpuSub = "54533251-82be-4824-96c1-47b60b740d00", cpuMin = "893dee8e-2bef-41e0-89c6-b55d0929964c";
    }

    inline juce::String findGuid (const juce::String& s)
    {
        // the first 8-4-4-4-12 hex pattern in the text
        for (int i = 0; i + 36 <= s.length(); ++i)
        {
            const auto c = s.substring (i, i + 36);
            bool ok = true;
            for (int k = 0; k < 36 && ok; ++k)
                ok = (k == 8 || k == 13 || k == 18 || k == 23) ? c[k] == '-' : juce::String ("0123456789abcdefABCDEF").containsChar (c[k]);
            if (ok) return c.toLowerCase();
        }
        return {};
    }

    struct Plan { juce::String guid, name; };
    inline Plan activePlan()
    {
        const auto r = run ({ "powercfg", "/getactivescheme" });
        return { findGuid (r.out), r.out.fromFirstOccurrenceOf ("(", false, false).upToLastOccurrenceOf (")", false, false).trim() };
    }

    // a power setting's value on the active plan: { plugged in, on battery }, or -1 when it cannot be read
    inline std::pair<int, int> powerValue (const juce::String& sub, const juce::String& setting)
    {
        const auto r = run ({ "powercfg", "/query", "SCHEME_CURRENT", sub, setting });
        std::pair<int, int> v { -1, -1 };
        for (auto line : juce::StringArray::fromLines (r.out))
        {
            line = line.trim();
            if (! line.containsChar (':') || ! line.containsIgnoreCase ("0x")) continue;
            const auto hex = line.fromLastOccurrenceOf ("0x", false, true).trim();
            const int n = hex.getHexValue32();
            // the last two hex lines are the plugged-in and on-battery values (whatever the Windows language)
            v.first = v.second; v.second = n;
        }
        if (v.first == -1) std::swap (v.first, v.second);
        return v;
    }

    inline bool setPowerValue (const juce::String& plan, const juce::String& sub, const juce::String& setting, int ac, int dc)
    {
        bool ok = true;
        if (ac >= 0) ok &= run ({ "powercfg", "/setacvalueindex", plan, sub, setting, juce::String (ac) }).code == 0;
        if (dc >= 0) ok &= run ({ "powercfg", "/setdcvalueindex", plan, sub, setting, juce::String (dc) }).code == 0;
        run ({ "powercfg", "/setactive", activePlan().guid });   // so the new values take hold now
        return ok;
    }

    // ---- registry ----
    inline const juce::String kPriorityKey = "HKEY_LOCAL_MACHINE\\SYSTEM\\CurrentControlSet\\Control\\PriorityControl\\Win32PrioritySeparation";

    inline juce::StringArray asioDrivers()
    {
        juce::StringArray names;
        const auto r = run ({ "reg", "query", "HKLM\\SOFTWARE\\ASIO" });
        for (auto line : juce::StringArray::fromLines (r.out))
        {
            line = line.trim();
            if (line.startsWithIgnoreCase ("HKEY_LOCAL_MACHINE\\SOFTWARE\\ASIO\\")) names.add (line.fromLastOccurrenceOf ("\\", false, false));
        }
        return names;
    }

    inline void battery (bool& has, bool& onBattery)
    {
       #if JUCE_WINDOWS
        SYSTEM_POWER_STATUS s {};
        if (GetSystemPowerStatus (&s))
        {
            has = s.BatteryFlag != 128 && s.BatteryFlag != 255;
            onBattery = has && s.ACLineStatus == 0;
            return;
        }
       #endif
        has = onBattery = false;
    }

    // ---- the tweaks ----
    enum Level { good = 0, tip = 1, warn = 2, info = 3 };

    struct Tweak
    {
        juce::String id, title;
        Level level = good;
        juce::String now, best;          // the setting as it is, and what we suggest
        juce::String why, how;           // why it matters, and how to change it by hand
        juce::String page;               // what Open shows
        bool canApply = false;           // Apply can change it (after a yes)
        bool undoable = false;           // there is a saved old value to put back
        juce::String change;             // the yes question's description of the change
    };

    // the old values, kept between runs so Undo works later too
    inline juce::File undoFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("uFx Audio/Modular DAW/system-check-undo.xml");
    }
    inline std::unique_ptr<juce::XmlElement> loadUndo()
    {
        auto x = juce::XmlDocument::parse (undoFile());
        if (x == nullptr || ! x->hasTagName ("Undo")) x = std::make_unique<juce::XmlElement> ("Undo");
        return x;
    }
    inline void saveUndo (const juce::XmlElement& x) { undoFile().getParentDirectory().createDirectory(); x.writeTo (undoFile()); }

    class Tweaks
    {
    public:
        std::vector<Tweak> list;

        void refresh (const Results& r)
        {
            list.clear();
            undo = loadUndo();
           #if JUCE_WINDOWS
            powerPlan(); usbSuspend(); cpuMinimum(); priority (r);
           #endif
            batteryTip (r); timing (r); oneDrive (r); defender(); disk (r);
            for (auto& t : list) t.undoable = undo->getChildByName (t.id) != nullptr;
        }

        // changes a setting; the caller has asked the user first. Returns what happened, for the user.
        juce::String apply (const juce::String& id)
        {
           #if JUCE_WINDOWS
            auto x = loadUndo();
            auto keep = [&] (std::function<void (juce::XmlElement&)> fill)
            {
                if (x->getChildByName (id) == nullptr) { auto* e = x->createNewChildElement (id); fill (*e); saveUndo (*x); }
            };
            if (id == "powerplan")
            {
                const auto before = activePlan();
                const auto plans = run ({ "powercfg", "/list" }).out.toLowerCase();
                juce::String target = plans.contains (guid::ultimate) ? guid::ultimate : plans.contains (guid::high) ? guid::high : juce::String();
                if (target.isEmpty())   // some computers hide High performance: make a copy of it
                    target = findGuid (run ({ "powercfg", "-duplicatescheme", guid::high }).out);
                if (target.isEmpty()) return "Windows didn't let us add the High performance plan on this computer. Use Open to pick a plan yourself.";
                keep ([&] (juce::XmlElement& e) { e.setAttribute ("plan", before.guid); });
                if (run ({ "powercfg", "/setactive", target }).code != 0) return "Windows refused to switch the power plan.";
                return "Switched to " + activePlan().name + ".";
            }
            if (id == "usb" || id == "cpumin")
            {
                const bool usb = id == "usb";
                const auto sub = usb ? guid::usbSub : guid::cpuSub, set = usb ? guid::usbSuspend : guid::cpuMin;
                const auto plan = activePlan().guid;
                const auto v = powerValue (sub, set);
                keep ([&] (juce::XmlElement& e) { e.setAttribute ("plan", plan); e.setAttribute ("ac", v.first); e.setAttribute ("dc", v.second); });
                const bool ok = usb ? setPowerValue (plan, sub, set, 0, 0) : setPowerValue (plan, sub, set, 100, -1);
                return ok ? juce::String (usb ? "USB selective suspend is off." : "The processor now stays at full speed when plugged in.")
                          : juce::String ("Windows refused the change.");
            }
            if (id == "priority")
            {
                const int old = juce::WindowsRegistry::getValue (kPriorityKey, "2").getIntValue();
                keep ([&] (juce::XmlElement& e) { e.setAttribute ("value", old); });
                const int code = runElevated ("reg.exe", "add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\PriorityControl\" /v Win32PrioritySeparation /t REG_DWORD /d 24 /f");
                if (code != 0) { removeUndo (id); return "Not changed (it needs administrator permission, which was declined or failed)."; }
                return "Windows now favours background services, which includes the audio driver.";
            }
           #endif
            (void) id;
            return "This change is only available on Windows.";
        }

        juce::String undoOne (const juce::String& id)
        {
           #if JUCE_WINDOWS
            auto x = loadUndo();
            auto* e = x->getChildByName (id);
            if (e == nullptr) return "Nothing to undo.";
            bool ok = true;
            if (id == "powerplan") ok = run ({ "powercfg", "/setactive", e->getStringAttribute ("plan") }).code == 0;
            else if (id == "usb" || id == "cpumin")
                ok = setPowerValue (e->getStringAttribute ("plan"), id == "usb" ? guid::usbSub : guid::cpuSub, id == "usb" ? guid::usbSuspend : guid::cpuMin,
                                    e->getIntAttribute ("ac", -1), id == "usb" ? e->getIntAttribute ("dc", -1) : -1);
            else if (id == "priority")
                ok = runElevated ("reg.exe", "add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\PriorityControl\" /v Win32PrioritySeparation /t REG_DWORD /d "
                                  + juce::String (e->getIntAttribute ("value", 2)) + " /f") == 0;
            if (! ok) return "Windows refused to put it back. Use Open to change it by hand.";
            removeUndo (id);
            return "Put back as it was.";
           #else
            (void) id;
            return "Nothing to undo.";
           #endif
        }

        static juce::String restorePoint()
        {
           #if JUCE_WINDOWS
            const int code = runElevated ("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -Command \"Checkpoint-Computer -Description 'Before Modular DAW tweaks' -RestorePointType MODIFY_SETTINGS\"");
            if (code == 0) return "Restore point made. You can go back to it from Windows' System Restore.";
            return "Windows didn't make a restore point. System Protection may be off for your C: drive (Open \"Create a restore point\" "
                   "in Windows to turn it on), or one was already made today.";
           #else
            return "Restore points are a Windows feature.";
           #endif
        }

    private:
        std::unique_ptr<juce::XmlElement> undo;

        static void removeUndo (const juce::String& id)
        {
            auto x = loadUndo();
            if (auto* e = x->getChildByName (id)) x->removeChildElement (e, true);
            saveUndo (*x);
        }

        void add (Tweak t) { list.push_back (std::move (t)); }

       #if JUCE_WINDOWS
        void powerPlan()
        {
            const auto p = activePlan();
            Tweak t; t.id = "powerplan"; t.title = "Power plan";
            t.now = p.name.isEmpty() ? juce::String ("unknown") : p.name; t.best = "High performance";
            const bool fast = p.guid == guid::high || p.guid == guid::ultimate;
            t.level = fast ? good : warn;
            t.why = "Balanced and power saving plans slow the processor down between bursts of work. Audio needs the "
                    "processor ready every few milliseconds, so the slow-downs turn into clicks and dropouts.";
            t.how = "Control Panel > Power Options, then pick High performance (under \"Show additional plans\").";
            t.page = "control /name Microsoft.PowerOptions";
            t.canApply = ! fast;
            t.change = "switch the power plan from " + t.now + " to High performance";
            add (t);
        }
        void usbSuspend()
        {
            const auto v = powerValue (guid::usbSub, guid::usbSuspend);
            if (v.first < 0) return;   // not on this computer
            Tweak t; t.id = "usb"; t.title = "USB selective suspend";
            const bool on = v.first != 0 || v.second > 0;
            t.now = on ? "On" : "Off"; t.best = "Off";
            t.level = on ? warn : good;
            t.why = "Windows may put USB ports to sleep to save power. A USB audio interface on a sleeping port drops out "
                    "or makes the driver reset in the middle of a take.";
            t.how = "Power Options > Change plan settings > Change advanced power settings > USB settings > USB selective suspend > Disabled.";
            t.page = "control powercfg.cpl,,3";
            t.canApply = on;
            t.change = "turn off USB selective suspend for the current power plan";
            add (t);
        }
        void cpuMinimum()
        {
            const auto v = powerValue (guid::cpuSub, guid::cpuMin);
            if (v.first < 0) return;
            Tweak t; t.id = "cpumin"; t.title = "Minimum processor state (plugged in)";
            t.now = juce::String (v.first) + "%"; t.best = "100%";
            t.level = v.first >= 100 ? good : tip;
            t.why = "Below 100% the processor idles at a lower speed and takes a moment to speed up, which can cost a few "
                    "audio blocks when a busy passage starts.";
            t.how = "Power Options > Change plan settings > Change advanced power settings > Processor power management > Minimum processor state > Plugged in: 100%.";
            t.page = "control powercfg.cpl,,3";
            t.canApply = v.first < 100;
            t.change = "set the minimum processor state to 100% when plugged in (on battery stays as it is)";
            add (t);
        }
        void priority (const Results& r)
        {
            const int v = juce::WindowsRegistry::getValue (kPriorityKey, "2").getIntValue();
            Tweak t; t.id = "priority"; t.title = "Processor scheduling";
            const bool background = v == 24;
            t.now = background ? "Background services" : "Programs"; t.best = "Background services";
            t.level = background || r.asioDrivers.isEmpty() ? good : tip;
            t.why = "Many ASIO drivers do their work as a background service. Favouring background services gives them steadier "
                    "time slices, which helps at small buffer sizes. It's optional: try it if you hear clicks at low latency.";
            t.how = "System > About > Advanced system settings > Performance Settings > Advanced > Adjust for best performance of: Background services.";
            t.page = "exe SystemPropertiesPerformance.exe";
            t.canApply = ! background;
            t.change = "set processor scheduling to Background services (Windows will ask for administrator permission)";
            add (t);
        }
       #endif

        void batteryTip (const Results& r)
        {
            if (! r.hasBattery) return;
            Tweak t; t.id = "battery"; t.title = "Power source";
            t.now = r.onBattery ? "On battery" : "Plugged in"; t.best = "Plugged in";
            t.level = r.onBattery ? warn : good;
            t.why = "Laptops hold the processor back on battery, whatever the power plan says. Record and mix plugged in. "
                    "If this test ran on battery, run it again plugged in.";
            t.how = "Plug in the charger.";
            t.page = "ms-settings:powersleep";
            add (t);
        }
        void timing (const Results& r)
        {
            Tweak t; t.id = "timing"; t.title = "Pauses (DPC latency)";
            t.now = "longest " + juce::String (r.maxStallMs, 1) + " ms, " + juce::String (r.stallsOver2Ms) + " over 2 ms";
            t.best = "under 1 ms";
            t.level = r.maxStallMs > 3.0 ? warn : r.maxStallMs > 1.2 ? tip : good;
            t.why = "Something on this computer stops programs for a moment now and then. An audio block late by more than its "
                    "buffer clicks. Usual causes: Wi-Fi and Bluetooth drivers, graphics drivers, and power saving in the BIOS. "
                    "Start with a buffer of " + juce::String (suggestedBuffer (r)) + " samples, and try turning Wi-Fi off while you record.";
            t.how = "The free LatencyMon tool shows which driver causes the pauses. Updating or turning off that device usually fixes it.";
            t.page = "https://www.resplendence.com/latencymon";
            add (t);
        }
        void oneDrive (const Results& r)
        {
            if (! r.documents.containsIgnoreCase ("OneDrive")) return;
            Tweak t; t.id = "onedrive"; t.title = "Session folder in OneDrive";
            t.now = r.documents; t.best = "a folder that isn't synced";
            t.level = tip;
            t.why = "Documents is synced to OneDrive here. Syncing big recordings while you work takes disk and network time. "
                    "Save sessions to a local folder such as C:\\Music\\Sessions, or pause syncing while you record.";
            t.how = "Pick another folder in Save As, or pause OneDrive from its icon in the taskbar.";
            add (t);
        }
        void defender()
        {
            Tweak t; t.id = "defender"; t.title = "Virus scanning of session files";
            t.now = "checked by your antivirus"; t.best = "your choice";
            t.level = info;
            t.why = "Antivirus programs scan every file as it's written, recordings included. On a slow disk that can cause dropouts. "
                    "If it does, you can exclude your sessions folder from scanning. Only do this for folders you trust; this "
                    "check never changes your antivirus settings.";
            t.how = "Windows Security > Virus & threat protection > Manage settings > Exclusions.";
            t.page = "windowsdefender://threatsettings";
            add (t);
        }
        void disk (const Results& r)
        {
            Tweak t; t.id = "disk"; t.title = "Recording disk";
            t.now = juce::String ((int) r.writeMBs) + " MB/s, " + juce::String (r.driveFreeMb / 1024) + " GB free";
            t.best = "an SSD with 50 GB free";
            t.level = r.writeMBs < 40 || r.driveFreeMb < 20 * 1024 ? warn : r.driveFreeMb < 50 * 1024 ? tip : good;
            t.why = "At 96 kHz each recorded track writes about 0.3 MB a second. This disk can record about "
                    + juce::String (r.recordTracks) + " tracks at once. Keep free space for takes and bounces.";
            t.how = "Free up space, or save sessions on a faster or larger drive.";
            t.page = "ms-settings:storagesense";
            add (t);
        }
    };
}
