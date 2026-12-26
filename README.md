# Modular DAW by Umberfield Audio

A standalone recording console built like a large-format analog studio: console modules in a frame, wired on a virtual
patchbay, with VST3, IR and NAM in any insert. Design: *Modular DAW by uFx Audio: design* (the doc's old title) (project doc).

This is an independent design. It is not affiliated with or endorsed by any console maker.

## Status: phase 2 (Graphite E strip and inserts)

| Part | State |
|---|---|
| Graph engine (`Source/engine/Graph.h`, `Engine.h`) | Done. Run order, summing, delay compensation, bypass that keeps latency, loop refusal, lock-free plan swap |
| Patchbay (`Source/engine/Patchbay.h`) | Done. Normalled, half-normal and open pairs, mults, loop-safe patching |
| Feedback pair (`Source/engine/Feedback.h`) | Done. Deliberate loops with one block of delay |
| Tests (`tests/GraphTest.cpp`) | 42 checks, including The Workshop's lane routings rebuilt as graphs |
| Bench (`bench/ConsoleBench.cpp`) | 48 channels x 4 sections + 16 buses + mix at 96 kHz / 128 samples |
| Tape machine (`Source/app/TapeDeck.h`) | Clean multitrack (no tape sound yet): arm, record, play, punch-in takes as 32-bit WAV. `tests/TapeTest.cpp` checks record, playback and punch-in |
| Graphite E (`Source/engine/GraphiteE.h`, `Source/app/StripView.h`) | Channel strip: input and phase, HPF 18 dB/oct, LPF 12 dB/oct, compressor and gate / expander, 4-band EQ with Soft and Hard voicings, light console drive. Mix-bus compressor. `tests/StripTest.cpp` measures each section |
| Insert slots (`Source/app/InsertRack.h`, `InsertHost.h`) | Two per channel, each a VST3, NAM capture or IR, with latency compensation. `tests/InsertTest.cpp` checks IR and NAM |
| Aux sends and buses (`SendNode` in `Source/engine/ConsoleModules.h`, `Source/app/Console.h`) | Eight sends per channel (the strip has knobs for the first four, its 1-8 button opens all eight with each bus by name), each pre or post fader, send k feeding aux bus k, up to 8 aux buses with their own Graphite E strip, inserts and fader. A bus can be frozen (rendered faster than real time) to save CPU. **Groups**: in the same panel, each bus has a GROUP key that sends the whole track (after its fader and pan) into that bus, and "Into the main mix" can be turned off so the track is heard only through its groups (only while a group really carries it, so a track is never lost); the 1-8 key reads GRP while a track is assigned. A bus is a group or an effect return by how it is used. `tests/SessionTest.cpp` checks the routing |
| Instrument tracks (`Source/app/Instrument.h`) | Up to 16 tracks, each a VST3 instrument played from MIDI (every keyboard plugged in, or the on-screen Keys), into a Graphite E strip, inserts, sends and a fader. MIDI clips on the reel (record, import, piano roll; `Source/app/MidiTrack.h`, `MidiEditor.h`). `tests/SessionTest.cpp` plays a small test instrument (`tests/TestSynth`) |
| Outboard rack (`Source/app/RackView.h`, `Utilities.h`) | A 19-inch rack of up to 24 units (VST3, NAM, IR, tone generator, phase / align), each with open jacks of its own on the patchbay. `tests/SessionTest.cpp` checks patching and sessions |
| TheUmbrella (`Source/app/UmbrellaSignal.h`, `UmbrellaXray.h`, `UmbrellaIr.h`, `UmbrellaGuitar.h`, `UmbrellaCapture.h`, `UmbrellaEdit.h`, `UmbrellaEditPanel.h`, `UmbrellaLook.h`, `UmbrellaView.h`) | Captures real gear or a plugin chain for a NAM: plays NAM's test signal, checks level, delay, noise and repeatability, removes the delay, saves the recording with a training notebook, and scores the trained .nam. Also saves the signal for another DAW and takes the recordings made there. **Trim overlap** brings down the frequencies where lined-up mics pile up. Up to four mics in one pass (eight layers in all), or a ring of eight spots around an amp (one, two, four or eight of the same mic going round it, saved as a matched left and right pair or in mono, with as much of the real distances put back as you like), lined up by phase and polarity, laid over each other on an X-ray, and mixed into one capture. **Edit** puts an EQ, a compressor and a normalizer on a capture before it is trained, as a new capture that keeps the original beside it. Cabinets and reverbs become IRs, by sweep. Templates for each kind of gear, and your own. A test guitar, worked out string by string, with single coils, humbuckers, soapbars and a twelve-string in their positions, or your own recording, to hear a capture with. Its lettering is under the SIL Open Font License (`Resources/umbrella/FONTS-LICENSE.txt`). `tests/UmbrellaTest.cpp` |
| App shell (`Source/app`) | Sections you size yourself (up to 64 channels in all), master, a patchbay that grows and shrinks with them, 2 mults, audio settings (WASAPI, ASIO if the SDK is in the repo) |

Not yet: the uFx built-in units (The Workshop's effects) for the rack, the 500-series lunchbox, the other five themes, the tape machine models and tape stocks (phase 3), group routing buttons.

**Multi-core:** channels and buses that do not depend on each other run on several cores at once (half the PC's cores,
up to 8). The result is the same sample for sample as on one core. ConsoleBench prints both figures.

## Build

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
build/Release/ConsoleBench 10        (Windows: build\Release\ConsoleBench.exe 10)
```

The app is in `build/ModularDAW_artefacts/Release`. `-DMDAW_BUILD_APP=OFF` builds only the engine tests and bench (no JUCE).

**ASIO:** the Steinberg ASIO SDK headers are in `asiosdk/common`, so Windows builds (local and GitHub) include ASIO, as
The Workshop does. The SDK is licensed under GPLv3 or Steinberg's proprietary licence (`asiosdk/common/LICENSE.txt`):
check which applies before you share a build. Without the folder the app offers only the Windows drivers.

**Bench:** the GitHub build puts `ConsoleBench.exe` next to the app. Run it from a command prompt in that folder:
`ConsoleBench.exe 10` (in PowerShell: `.\ConsoleBench.exe 10`).

## Using the shell

* **Audio settings** picks the interface, inputs, rate and buffer. The header shows the graph latency and CPU.
* **Sections:** the console starts with one section, *Tracks*, of 8 channels. **+ Section** adds another (Drums, Guitars,
  Vocals...) with as many channels as you ask for. In a section's header, **+** adds a channel, **-** removes its last channel,
  **x** removes the section, and double-clicking the name renames it. The patchbay follows: removed channels take their jacks
  and cords with them.
* Channel *n*, counted left to right across all sections, hears device input *n* (normalled). Every channel is normalled to
  the mix, so the desk plays with nothing patched.
* **Patchbay:** the jacks stand in labelled groups in the order the signal flows, left to right: *Interface in > Tape*,
  *Tape > Channel*, *Channel inserts (send / return)*, *Channel out > Mix*, the aux, the instruments, the *Outboard rack*,
  the *Mix insert*, then the mults. The top row is **OUT** (what comes out of something: a source, an insert send, a rack
  unit's output) and the bottom row is **IN** (what goes into something: a destination, an insert return, a rack unit's
  input). An arrow from top to bottom means the pair is normalled and the signal is flowing through it. Point at any
  jack and the line at the bottom of the bay says exactly what is behind it.
  Drag from an OUT jack (or a mult) to an IN jack (or a mult); while you drag, the jacks that can take the cord light up
  green. Patching a normalled pair breaks its normal; the *Mix ins* pair is half-normal, so patching its top jack takes a
  copy of the mix without breaking it. A cord that would feed a signal back into itself is refused.
  **Right-click a jack** for its menu: **Send through a rack unit and back** patches both cords of an insert in one go
  (the point's OUT into the unit's IN, the unit's OUT back into the point's IN). On a rack unit's jacks the menu puts the
  unit in a channel insert, before the tape (to record through it), after a channel's fader, an aux or an instrument, or
  on the mix insert. A unit sits in one place: moving it pulls its old cords. **Pull the cords** puts a point back to
  normal.


### Studio layout

The modules sit in housings of their own, so each stays solid and in its place, all in one finish of gunmetal with
copper inlays and tan leather. There are five: **Console** (the strips, in a desk), **Main output** (bus compressor,
master insert, master fader and meter), **Reel**, **Patchbay** and **Rack**, in two rows: Console, Main output and Reel
on top, Patchbay and Rack below.

- **Move a module** by the tab at its top left corner. Drop it in the middle of another module and they swap places;
  drop it near another's left or right edge and it goes in beside it (in that row). An outline shows where it will go.
  Right-click a tab for the standard layout.
- **The transport** (play, record, the clock, tempo and the module buttons) is a band of its own: drag its tab to put
  it above the modules, between the two rows or below them.
- **Resize** by dragging the bars between modules and between the rows. Let go and the bar snaps to the nearest set
  place (a quarter, a third, a half, two thirds, three quarters), so everything sits square.
- **Console**, **Reel**, **Rack** and **Patchbay** in the transport row bring each one out or put it away. **Detach** on a
  module's frame takes it out into its own window (for a second screen); **Dock** on the window puts it back, and
  **Hide** (or closing its window) puts it away. The console's Detach and Hide keys sit on its leather armrest, at the
  right. With the console out of the row, the other modules take its room.

**Loupe** (next to the zoom buttons) turns on a round magnifying glass that follows the mouse: click for 2x, again for
3x, again for off. It redraws what is under it at the larger size, so small knobs and labels stay sharp, and clicks go
straight through it. It works in the main window and in a module's own window when that is detached.

On Windows the title bars of the app's windows are black.

Which modules are out, docked or detached, where each sits, the bars' places and the windows' places are remembered.

## Recording

Every channel has a tape track between its input and the strip: *In n > Tape n > Channel n*, all normalled on the patchbay.

* **R** on a strip arms its track (red). Armed tracks always let you hear the input.
* **Rec** starts recording every armed track from where the tape is. Press it while playing to punch in.
* **Stop** ends the take. **Play** (or the space bar) plays back: unarmed tracks play tape, tracks with nothing recorded pass their input.
* **|<<** returns to zero, **<<** and **>>** move 5 seconds.
* Takes are never overwritten. A punch-in is a new take that plays over older ones for its length only.
* Files go to *Documents/Modular DAW/Sessions/<date time>/Reel 1* as `<section> <n> take <k>.wav`. **Takes folder** opens it.
* Sections can't be changed while the tape rolls. Reopening a saved session comes later.

## Graphite E strip

From the top: **IN** (input gain) and **Ø** (phase), the filters (HPF and LPF, out at the ends of their travel), **DYNAMICS**
(**DYN** in, **FST** fast attack, **PRE** puts dynamics before the EQ; RATIO, THR and REL for the compressor, with a
gain-reduction meter above them; GATE, RNG and REL for the gate, **EXP** makes it a 2:1 expander), **EQ** (**EQ** in,
**SOFT / HARD** voicing, **BEL** beside HF and LF turns that band into a bell in Hard), **INSERTS**, then R (arm), PAN, M (mute) and the fader.
Hover over any knob for its name; drag to see its value; double-click to reset it. Each desk has its own
knobs, and they grow with the window: the taller it is, the larger they get, up to the width of the strip.

The **bus compressor** sits above the master fader: IN, threshold, ratio (2, 4, 10), attack (0.1 to 30 ms), release
(0.1 to 1.2 s or Auto), makeup, **MIX** (dry to wet, for parallel compression), and a VU-style meter of gain reduction (0 to 20 dB), on a brushed black panel with
turquoise knobs, each with its scale printed around it. Every fader, on the strips and the master, has a white ridged
cap with a black line to read it by, in a deep slot with a dB scale beside it. The bus compressor is drawn fresh at
every size (no pictures), so it stays sharp under the Loupe and at any zoom. The pop-out key at its top right (or a
double-click on its name) opens it enlarged in a window of its own: drag the window's corner to make it as big as you
like, and it keeps its proportions. The window and the main output's compressor are the same compressor, and each
follows what you turn on the other.

**Inserts:** click a slot to load a VST3 plugin (*VST3 plugin...* lists every VST3 on the computer; type any part of its name, maker or type, such as "reverb" or "fab eq", and double-click it, or *Browse for a file...*), a NAM capture (.nam) or an IR (.wav, .aif, .flac). A NAM capture always runs at the rate it was captured at (usually 48 kHz):
in a 44.1 or 96 kHz session it is resampled in and out, and the few dozen samples this adds are compensated. Click
a loaded slot to open the plugin editor or the NAM / IR settings, bypass it or remove it. Plugins you have loaded once
are listed under *Recent VST3 plugins*. The **Ins n** jacks on the patchbay are the insert send to the slots.

**Patchbay** (transport row) hides the patchbay to give the strips more room. **A-** and **A+** in the header (or Ctrl -
and Ctrl +, Ctrl 0 to reset) zoom the whole window from 70% to 200%; the console scrolls when it is taller than the window.


**Master insert.** Under the bus comp, the master section has one plugin slot, after the bus comp and before the
master fader: meant for The Workshop, and it takes any VST3, NAM capture or IR. **Load** (or a click on the plate)
picks it. **Expand** shows its editor full size over the console, **Minimise** puts it back as the small plate, and
**Byp** bypasses it. It is saved with the session. On the patchbay, **Mix ins** comes after it.

**Solo and phase.** Every track, instrument and aux bus strip has console keys above its pan knob: **SOLO** over
**CUT** (mute), with **REC** (record arm) beside them on tape tracks. A key lights up when it is on: yellow for solo,
red for cut and record. Solo works the same on every strip: while anything is soloed, whatever is not soloed falls silent, sends
included. Two exceptions keep a solo sounding as it does in the mix: a soloed track keeps the aux buses it sends to (or
is patched into), so it still has its reverb, and a soloed aux bus keeps the tracks that feed it, so you hear the bus
with its sources (their own direct sound included). Solos are saved with the session. Phase
(polarity) invert is the **Ø** button beside the input gain at the top of each strip.

## Reel (timeline)

Right-click a track's name for its **Height** (Short to Tallest, or every track at once; or drag the bottom edge of the
name) and its **Colour** (ten swatches, or a colour wheel with an HTML code box such as #3D7FD6). The colour shows on
the track's takes or clips, as a stripe by its name, and as a band across the top of its strip on the console. Both are saved with the session.

**Reel** in the transport row shows every tape track on a timeline, in its tape-machine cabinet under the console (see
**Studio layout** below; **Detach** puts it in its own window, for a second screen).
Click or drag the ruler to move the tape. Drag a take to move it, also up or down onto another track; drag its left or
right edge to trim; drag the small square at a top corner to set that fade. Double-click a take (or select it and
press E) to open it in the **waveform editor** (below). Right-click for split at the playhead, bring to top, mute,
remove and show the file, and for tempo detection and quantize (below). Keys: S split, M mute, Delete
remove, Ctrl D duplicate (a copy right after it; press again for more), Space play / stop, I and O set the render range
start and end at the playhead. Edits never change the WAV files.

**The [ and ] handles.** Move the mouse to the start or end of a take, on the reel or in the waveform editor, and a
**[** or **]** lights up there: grab it and drag. It **crops** by default (drag back out and the audio comes back), snapping
to the beat (hold Alt to drag freely), with the new length shown in bars and beats as you drag. Right-click a handle to
pick what the next drag does: **Crop**, **Time stretch** (Electric guitar or Acoustic guitar), **Fade** (the [ draws a
fade in, the ] a fade out) or **Move wave** (the whole take moves). After one drag the handles go back to Crop.

**Time stretch** is for a guitar that doesn't get to ring out, typically the last chord of a song. Drag the take's ]
past its end, for example to the downbeat two bars later, and the chord keeps ringing at the same pitch. It learns the
take's own ring from its last second: the lows, mids and highs, and how fast each was fading. Then it grows the tail
from the take's own last moments in overlapping bell-curve (Gaussian) grains, each lined up wave for wave with the one
before it. **Electric** holds its sustain longer, as an amp does; **Acoustic** fades at its natural rate, with the highs
going first. Drag the ] in instead and it rings out sooner, with a natural fade. The result is a new WAV file beside the
take's own, and Ctrl Z puts the take back as it was.

**Fades on the reel:** right-click a take, then **Fades**: a fade in or out of 10 ms to 3 s, their curves, or remove both.
**Highlight and Delete:** Shift drag across part of a take to highlight it, then press Delete to take out only that part.
The rest stays where it was in time, with tiny fades at the cuts.

**Waveform editor.** A window of its own for one take, with the whole track around it (the other pieces dimmer; click
one to edit it instead). Click to place the cursor, drag to select (Shift click extends, double-click selects the whole
take); the wheel zooms, Shift + wheel scrolls, and close up you see the samples themselves. The buttons: **Split** (at
the cursor, or at both ends of the selection), **Trim** to the selection, **Cut** (Delete) leaves a gap, **Silence**
mutes just the selected part, **Fade in** / **Fade out** from the take's start to the cursor or selection (or from
there to the end), **GAIN** for the take's own gain (-24 to +12 dB), **Normalize** to -0.3 dB, **Set render range**
from the selection, **Play**, **Whole take** and **Zoom selection** (keys S, F, Z and Space too). Every edit is one
Ctrl Z, and the editor follows the reel: select another take there and the editor shows it.

The second row is for listening and the view: **Play**, **Loop** (L: the selection, or the render range, over and
over until you press it again), **Solo** (the console's SOLO for this track, lit while it is on), **Set render range**,
**Whole take**, **Zoom selection**, **-** and **+** (or the - and + keys, and the wheel) all the way down to single
samples, and **Samples**, which jumps straight in on the cursor with every sample drawn as a dot.

Ctrl A selects the whole take and Ctrl N normalizes (the selection only, when there is one, as its own piece).
**Reverse** plays the selection (or the whole take) backwards. **Find clicks** marks pops and clicks in red;
**Repair clicks** redraws each one as a smooth curve joining the sound on either side, and **Smooth** is a more
sensitive pass that also takes out softer ticks and crackle. These three write a new WAV beside the take's own
("take reversed", "take declicked", "take smoothed") and swap it in on the reel, so the original recording is never
changed and Ctrl Z brings it back.

**Ctrl F** (or right-click Fade in / Fade out) opens the fade menu: fades with a choice of curve (Equal power, Linear,
S-curve, Fast, Slow), the curve of a fade already there, Remove both fades, and **crossfades**: put the cursor (or a
selection) on a join between two pieces and pick a curve. The pieces overlap by 20 ms (or the selection's length) as
far as their recordings allow, and the right one fades in over the left. The curves are saved with the session.

**File > Clean up unused recordings** lists the WAVs in the reel folder that no take uses (now, or after any undo or
redo) and, after you say yes, moves them to the Recycle Bin. **File > Export the project to a new folder** copies the
session with only what it uses (takes, frozen renders, NAM and IR files, takes dropped in from other folders into
*Imported*, and the bounces if you want them) into a new folder that opens on its own on any computer.

**Undo.** Ctrl Z undoes, Ctrl Y (or Ctrl Shift Z) redoes, up to 100 steps: moves, trims, splits, fades, mutes,
duplicates and deletes on the reel, dropped files, recordings, and every piano roll edit. One drag or one key is one
step. It works from the console, the reel (docked or detached) and the piano roll.
Every console move is in the same history: faders, pans, knobs and switches on the strips, sends, mute and solo, the
inserts' bypass and their own knobs, the bus compressor, the master fader, patch cords, track names and tempo, and
adding or removing tracks, sections, aux buses, instrument tracks, rack units and plugins. A fader ride or a knob turn
is one step once you let go. Undoing an added or removed track, bus or plugin rebuilds the console with the very same
plugins (no reload); plugin windows close while it does. Settings inside a VST3's own window are not in the history
(use the plugin's own undo). Opening a session starts a fresh history.

**Selecting several.** Hold the left button and drag over empty space on the reel to select every take and clip the
box touches (a click alone still moves the playhead). Ctrl click adds one or takes it out, Ctrl A selects everything
on the track you are on (Ctrl Shift A: every track), Esc clears. The selected ones move together in time (drag any of
them; clips snap to the beat, Alt for free), and M, S, Ctrl D and Delete work on all of them, each as one undo step.

**Track names.** Double-click a track's name at the left of the reel and type a new one (Enter keeps it, Esc leaves
it); right-click the name to rename it or give it back its console name. Names are saved with the session.

**Scribble tape.** Every track and instrument strip has a strip of masking tape under its fader, the way engineers
labelled a desk. Double-click it and write the track's name (Enter keeps it, Esc leaves it); right-click to peel it
off. It is the same name as on the reel, so naming a track in either place names it in both, and it is one Ctrl Z.

**Zoom bar.** The blue bar under the reel shows the whole tape, with the part on screen as the thumb, the playhead as a
white line and the loop / render area in green. Drag the thumb to scroll, drag either end of it to zoom (the other end
stays put), click elsewhere on the bar to jump there, double-click it to see everything recorded. Ctrl + wheel on the
reel also zooms, around the mouse.

### Tempo, time signature and quantize

**Detect tempo and time signature** (right-click a take) listens to up to two minutes of it, finds the hits and how
they repeat, and offers the tempo and whether it is in 3 or 4. A tempo within a quarter of a BPM of a whole number is
taken as that number. **Use it** sets the session tempo and time signature; **Use it and line the take up** also moves
the take so its first downbeat sits on the nearest bar line, so the grid, plugins that follow the tempo and quantize
all agree with it. If the beat feels twice or half as fast, the box names the other tempo to type into the tempo box.
It works best on drums, percussion and other music with clear hits, from at least four seconds of audio.

**Quantize the hits to the grid** (right-click a take) finds each hit, cuts the take 3 ms before it and moves the
pieces onto the nearest 1/4, 1/8 or 1/16 note or triplet at the session tempo, with 2 ms fades so the cuts don't click.
**Gently** moves them 60% of the way, which keeps some of the feel. The WAV file is never changed, and the whole job is
one Ctrl Z. Two hits on the same grid line stay together. For a drum kit on several mics, select all its takes
(Ctrl-click) and choose **Quantize the selected takes together**: the hits are found in all the mics summed, and every
take is cut at the same places and moved by the same amounts, so the mics stay in step and in phase. One Ctrl Z.

### Loop and bounce

The **RENDER** bar at the very top of the reel is the **loop / render range**. Drag along it to set the range (it snaps
to the beat; hold Alt for no snap). The range has a gold start flag and end flag with their times, and stays shaded
across every track with dashed lines at its ends. Drag a flag to move that end, drag the middle to move the whole range,
or press I and O to put the start and end at the playhead (also on its right-click menu, with "Range over everything
recorded" and "Bounce the render range..."). Double-click it to turn the loop on or off, and right-click it to bounce it or clear it. **Loop** in the transport (or L) plays the area over and over: the
jump back is on the exact sample and the tape, frozen tracks and MIDI play straight on (the first seconds after the
loop start are held in memory). The loop is ignored while recording. The area and the loop are saved with the session.
With the loop on, **Play** always starts at the top of the loop. A **click on a take or a MIDI clip** (without dragging it)
puts the render range over it, from its start to its end, ready to bounce or loop (not while a loop is playing).

**Bounce** in the transport row writes the mix (what the master puts out, bus compressor included) in the session's
*Bounces* folder as WAV 24-bit, WAV 16-bit (dithered), AIFF 24-bit, FLAC 24-bit or MP3 320 kbps (Format on the Bounce
menu; the choice is remembered). MP3s are made with the Shine encoder (LGPL 2.0, fetched and built by CMake; a session
at 88.2 or 96 kHz is resampled to 44.1 or 48 kHz for it). It bounces the loop / render area, or the whole song from the start to the end of the last
take or clip, with 3 seconds after the end for reverb and delay tails (untick that on the menu). It runs faster than
real time with a progress bar, and the status line says if the bounce clipped. It asks first for a name and a destination: a Save dialog that opens where your last bounce went (the session's *Bounces* folder the first time), with the next free "<session> mix n" filled in; it asks before replacing a file.
When it is done you can **Import it as a new track**: it lands on a new one-track section, lined up where it was bounced
from (WAV, AIFF and FLAC; an MP3 bounce just opens its folder).

### Importing audio

Drag audio files from Explorer, Finder or your file manager onto the Reel: onto a track (several files go onto that
track and the ones below it), or below the last track for new tracks. The spot it will land on is lit while you drag.
It lands at the head of the song, wherever you let go (hold Alt to drop it exactly where you let go instead).
**File > Import audio...** and **Import audio...** (right-click an empty spot on the Reel, for that track) do the same
from a file dialog, also at the head of the song. An MP3 comes in without the encoder's silent lead-in and padding
(read from the tag LAME and most encoders write), so it starts on its first sample. Every file is converted to the session's sample rate and
recording format as it comes in (stereo stays stereo, mono stays mono), with a progress bar; files that can't be read
are listed. Which formats can be read depends on the system (see *Windows, Mac and Linux side by side*).

## Aux sends and buses

**+** on the *Aux buses* header (to the right of the sections) adds a bus; **-** removes the last one. Each bus is a
Graphite E strip with two insert slots and a fader, and it plays into the mix like a channel. On every channel the
**SENDS** knobs **AUX 1** to **AUX 4** feed Aux buses 1 to 4 (fully left is off). The **1** to **4** switches under them
take that send from before the fader (lit = pre-fader), so a cue or reverb send keeps its level when you pull the fader
down. A channel's mute cuts its sends too. Typical use: put a reverb VST3 or an IR in Aux 1's insert, turn AUX 1 up on
the channels you want in the room. Sends 5 to 8 have no knobs yet, so buses 5 to 8 are fed only from the patchbay.

**SENDS ONLY** (under the send switches, on every track and instrument strip) takes the track out of the mix, and
out of its direct-out jack, while its aux sends keep working, pre and post fader. Use it for a track you only want
heard through a reverb, a parallel compression bus or a cue mix. It is saved with the session and is one Ctrl Z.

On the patchbay, **A*n* in** feeds a bus from any top jack (a channel's direct out, a tape return, a mult) and **Aux *n***
is the bus's output, normalled into the mix; patch it elsewhere to take the bus out of the mix (for example to a
channel's In to print the reverb to tape).

### Keys (sidechains): duck the bass with the drums

Any insert slot's plugin can listen to an aux bus instead of its own track, with no patching. The bus is the **key**:
it sets when the plugin works, and the track is still the sound that passes through. TheDynamo, the Cascade Comp
and VST3 plugins that have a sidechain input (often called "sidechain", "key" or "bus receive") all take it.

1. **Drums:** turn **AUX 1** up on the drum channel (or channels). Light its **1** switch for a pre-fader send, so the
   key keeps its level whatever the drum fader does.
2. **Aux 1:** pull its fader all the way down (or mute it). The key still flows; only its sound leaves the mix.
3. **Bass:** load TheDynamo (or your own sidechain plugin) in an insert slot.
4. **Key:** click **Key: off** in the plugin window's top bar, or open the slot's menu and go to **Key (sidechain)**,
   and pick **Aux 1**. The button now reads *Key: Aux 1* and is lit green. A masking-tape name on the bus shows there too.
5. **Set it:** play the song and lower TheDynamo's **Threshold** until the bass dips on each hit. A higher **Ratio**
   ducks deeper; **Attack** sets how fast it dips and **Release** how fast the bass comes back between hits.
   Starting point: Snapline VCA, Threshold -20 dB, Ratio 4:1, Attack 3 ms, Release 150 ms.

**Key listen** (in the same menu) lets you hear the key on that track instead of the track itself, to check what the
plugin hears. Turn it off to hear the bass again; it isn't saved.

The key is taken from the bus after its strip and inserts and before its fader, and the engine lines it up with the
track, so plugin delay on either path never puts the duck early or late. A track can't be keyed by a bus it feeds itself
(that would go round in a loop), and you'll be told so. The key is saved with the session; removing the bus turns it off.
TheDynamo's compressor and gate styles follow a key (the gate's **Duck** mode is another way to duck); its multiband
and transient styles always hear their own track.

### Freezing a bus, a track or an instrument

A heavy reverb on a bus can be rendered once so it costs no CPU. Click the bus name (*Aux 1*) and choose **Freeze**. The
whole tape plays through the console faster than real time (a progress bar shows it, Cancel stops it) and the bus's
output, after its strip and inserts, is written to *Aux 1 freeze 1.wav* in the reel folder, including 8 seconds of tail
after the last take. From then on the bus plays that file while its strip and inserts are bypassed; its fader, pan and
mute still work, and the name turns blue. Changes to the sends or the bus's plugins are not heard until you **Unfreeze**
(or **Freeze again** to render anew). A frozen bus stays frozen when the session is saved and opened.

Channels and instrument tracks freeze the same way: click the track's number (or an instrument track's name) and
choose **Freeze**. A frozen channel plays the render of its strip and inserts; a frozen instrument track also stops
running its instrument, so a heavy synth or drum sampler costs no CPU. While frozen, the track plays only with the tape
(not live input or the keyboard).

## Instrument tracks

**+** on the *Instruments* header (between the sections and the aux buses) adds an instrument track. Click its name
at the top of the strip and choose **VST3 instrument...** (or one from *Recent instruments*); its window opens. Play it
from any MIDI keyboard (every MIDI input is turned on, and one plugged in later is picked up within a few seconds), or
from **Keys** in the transport row (click the keys, or use the computer keys). Every instrument track takes notes
from the keyboard; untick **Take notes from the keyboard** in a track's menu to stop one (its name turns from green to
white). The rest of the strip works like a channel: EQ, dynamics, inserts, aux sends, pan and fader.

On the patchbay, **Syn n** is the instrument's own output (normalled into its strip) and **Inst n** is the track after
its fader (normalled into the mix). To record an instrument, patch **Inst n** (or **Syn n**) into a tape track's **In**,
arm that track and press Rec. An instrument picked from an instrument track's insert slot loads as that track's instrument (the slot menu also has
**Load VST3 instrument...** at the top). Instruments are refused in channel and bus insert slots and in the rack, with a
message saying where they go.

### Render an instrument to new tracks

**Render to new tracks...** on an instrument track's menu renders the instrument's own output (before its strip),
faster than real time, over the render range or the whole song, into a new section of tape tracks named after the
outputs. Each output can be a **stereo track** or a **mono track** (both sides summed, or the left or right side
only). A multi-out instrument such as a drum sampler lists all of its outputs (kick, snare, hats, toms, overheads...):
route its pieces to its separate outputs in the instrument first, tick the ones you want, and each comes out on a track
of its own, ready to mix and solo like any recording. The instrument goes back to its main output afterwards.

Tape tracks play stereo takes on both sides (a 2-channel WAV, such as a render or a stereo file dropped on the reel).

### Pan law and true stereo panning

**Pan law** (on the console's tab menu, saved with the session) sets how loud a mono source is in the middle against
the sides: **0 dB centre** (the default: centred is unity, the sides +3 dB), **-3 dB** (constant power), **-4.5 dB** or
**-6 dB** (linear). A stereo source (a stereo take, an instrument, a stereo reverb on the inserts) is truly panned: the
whole image moves across, each side placed by the same law, so it keeps its loudness, and in the middle it comes
through exactly as it went in.

### MIDI on the reel

Each instrument track has a MIDI lane in the **Reel**, below the tape tracks. Clips are in beats, so they follow the
tempo.

- **Record:** press **R** on the instrument track's strip, then Rec. What you play becomes a clip on its lane when you
  stop (tape tracks armed at the same time record as usual).
- **New clip:** right-click an empty spot on the lane for a 1 or 4 bar clip, or **Import a MIDI file here...**. You can
  also drop `.mid` files onto a lane (several files fill the lanes below).
- **On the reel:** drag a clip to move it (to another instrument lane too), drag an edge to trim it; both snap to the
  beat, hold Alt for no snap. S splits at the playhead, M mutes, Delete removes, Ctrl D duplicates. Right-click for duplicate and
  **Save as MIDI file...**.
- **Piano roll:** double-click a clip (or select it and press Enter). Click to add a note and drag right to set its
  length, drag a note to move it, drag its right end to resize, double-click (or Delete) to remove it. Alt + wheel on a
  note sets its velocity, Ctrl + wheel zooms, and **Snap** / **Quantize** set and apply the grid. Notes you draw are
  heard on the track's instrument. The lit part is the clip's window on the reel; notes outside it are kept but do not
  play.
- **Selecting notes:** Ctrl + click adds a note to the selection (or takes it out), Shift + drag on an empty spot selects
  a box (Ctrl + drag adds a box), Ctrl A selects all, Esc none. Selected notes move, resize and delete together. The
  tools below work on the selected notes, or on every note when none are selected.
- **Lane under the notes:** pick **Velocity**, **Volume (CC 7)**, **Expression (CC 11)**, **Mod wheel (CC 1)** or
  **Sustain (CC 64)**. Drag across it to draw; Alt + drag draws a straight line from where you pressed (a ramp). With
  notes selected, velocity drawing changes only those. Controller drawing replaces what was there under the stroke, a
  point per snap step; right-click the lane to clear that controller from the clip.
- **Velocity menu:** set to a value, scale (50 to 150%), compress (even out toward the average) or widen, ramp
  (crescendo, decrescendo, fade in), and humanize (small random changes to velocity, and timing if you like).
- **Select menu, finders:** each one selects what it finds, so you can look before pressing Delete.
  - **Doubled notes:** the same pitch hit again within a hair (same start, 1/128, 1/64 or 1/32): double triggers,
    flams from a pad, pasted copies. The loudest of each group stays unselected.
  - **Thin dense notes:** where one pitch repeats faster than 1/32, 1/16, 1/8 or 1/4 (a busy hi-hat roll, a part
    converted from audio), keeps the loudest notes that far apart and selects the rest.
  - **Quiet notes:** everything below a velocity (ghost notes, stray hits).
- **Quantize menu:** to the snap grid (all the way, 75% or 50%), or **Smart quantize**: it first works out what the
  notes were played on (1/4 to 1/32, straight or triplet) and whether the off-beats swing and by how much, then moves
  them 100, 80, 60 or 40% of the way onto that groove. Chords and flams move as one, so their spread stays. **Straighten
  the swing** quantizes to the same grid without the swing, and **only tell me the groove** reports what it found
  (for example "Played on 1/8 with 58% swing, off by 6.2 ms on average"). This is an analysis of the timing, not a
  trained AI model.

Clips, with their controller drawing, are saved in the session (`Source/app/MidiTrack.h`, `Source/app/MidiEditor.h`,
`Source/app/MidiTools.h`).

**Joining clips.** Select two or more MIDI clips (drag over empty space, or Ctrl click) and press **Ctrl J**, or
right-click one and choose **Join the selected clips into one**. They become one clip from the first one's start to
the last one's end, on the track of the earliest, so clips on other instrument tracks are merged into it too. Only
what each clip played comes along (notes cut at its end, controllers included); a muted clip brings nothing unless all
of them are muted. One Ctrl Z.

### Click track

**Click** in the transport row (lit while the click is on) opens the click track. It follows the session tempo and
time signature, and it is only on the monitors: bounces, freezes and renders never have it in them.

- **Click:** off, while recording (and its count-in), or while playing and recording.
- **Sound:** Wood block, Beep, Cowbell, Stick, Hi-hat, or Kick & hat (the accent is the kick). Each has its own
  accent (higher and brighter) and a softer subdivision voice.
- **Level** (-40 to +6 dB), **Accent** (how much louder accented beats are, 0 to +12 dB), **Subdivision** (none,
  8ths, triplets, 16ths) and **Subdivision level** (0 to -24 dB under the beat). Double-click a slider for its default.
- **Count-in:** 1 to 16 bars of click before a take when you press Rec from a stop, time to get from the console to
  the kit; the take starts on the exact sample after the count, and the clock counts the beats down. Stop during the
  count cancels the take. Start from a bar line for a seamless count-in. **Quiet once recording starts** makes it a
  count-in only: the click stops on the first sample of the take, so a drum plugin's own click (which starts when the
  tape rolls) can take over. **Count-off beeps** turns the last two bars of the count-in into accent beeps, two half notes and then
  four quarter notes ("1 ... 2 ... 1 2 3 4"), so you hear the take coming whatever the click's sound.
- **Output:** the main outputs, outputs 3-4 only (a headphone feed that stays out of the speakers), or both.
- **Accents:** one key per beat of the bar; click a key to step it Accent > Beat > Off (an off beat is silent,
  subdivisions too). **Reset** accents beat 1 only. The keys light as the click plays.

The click's settings are saved with the session (`Source/engine/Metronome.h`, `Source/app/ClickPanel.h`).

**Tempo.** The transport row shows the session tempo (**120.0 BPM**) and time signature (**4/4**); double-click either to
type a new one. Every plugin sees the tape through it: tempo, time signature, play / record state and position. A
drum machine such as a CR-78-style rhythm box starts and stops with the tape and plays at the session tempo, and
tempo-synced delays follow it. Both are saved with the session.

## Outboard rack

**Edit** on a VST3 unit, or a click anywhere on its faceplate away from the knobs and buttons, opens the plugin's window full size inside the rack window (a click on an empty space opens Load); **Back to the rack** (or closing
the window) puts the rack back at its own size.

**Float** (next to Rec) moves the transport buttons and clock into a small window that always stays on top; **Dock**
on it (or closing it) puts them back.

The Rack, Reel, Keys and plugin windows stay on top of the console while Modular DAW is the app in front, and stop
floating when another app comes to the front.

**Rack** in the transport row shows the 19-inch rack in its cabinet beside the console (**Detach** for its own window). **+ Unit** adds an empty 1U space; **Load** on
it puts in a VST3 plugin (2U, with **Edit** for its window), a NAM capture, an IR, or a utility: the **Tone generator**
(sine, pink or white noise at a set level, for checking levels and routing) or **Phase / align** (polarity per side
and up to 20 ms of delay, to line up two mics). **Byp** bypasses a unit, **^** and **v** move it, **x** takes it out.

Every unit appears on the patchbay as **Rack n**: the top jack is its output, the bottom jack its input. They are open,
so nothing reaches a unit until you patch it, as with real outboard. To use one as a channel insert, right-click its
jack and pick the channel under **Put it in a channel insert** (or right-click **Ins n** and pick the unit): that patches
**Ins n** (top) into **Rack n** (bottom), and **Rack n** (top) back into **Ins n** (bottom). Units move with their cords when you
reorder the rack, and the rack is saved with the session. A unit's latency is compensated like any other.

## Copy track settings

Click a track's number at the top of its strip for **Copy settings** and the paste choices. **Paste all** brings over the
input and filters, dynamics, EQ and pan, the inserts (VST3 plugins with their settings, NAM, IR), the aux sends and the
routing (cords from the track's *Track n* jack, for example into a bus). Each part can also be pasted alone, and
**Paste all to every track** (in the section, or in the whole console) sets up many tracks at once. The fader, mute,
record arm and takes stay as they are.

The same menu has **Duplicate track, with its recordings** (a new track at the end of the section with everything above
plus the fader, trim, mute and the same takes; the files are shared, not copied), **Duplicate track, settings only**,
**Add a track**, and **Reset this strip to its defaults**: every control of the strip back to how a new track of the
desk has it, pan centred, fader and trim at 0 dB, sends down. Plugins and cords stay, and one Ctrl Z brings it all back.

In an insert's menu, **Open** comes first (Open The Workshop, or the plugin's name). On a bypassed insert it turns it on
as it opens. In a new session The Workshop waits in every slot one switched off, so it costs nothing until you open it.
A plugin that won't load says why if it gave a reason, and what usually causes it. **By signal flow** in the same menu lists the plugins
in the order of a signal chain: DI and mic preamps, noise cleanup and gate, drive pedals, amp preamps and NAM captures,
power tubes, cabs and IRs, EQ, compression, modulation, delay and reverb, tape, master and utilities. Our own come first
in each, and other makers' VST3s under a line, placed by the category they report or their name.

A take that was trimmed so it starts or ends in the middle of its recording, with no fade there, gets 3 ms of fade at
that edge, so it doesn't click (in playback and bounces). Pieces of a split that still meet carry straight on.

## 500 lunchbox

**Not in Modular DAW (the E-Series).** The lunchbox, the 500 button and the "500 modules" insert submenu are only in
Ridgeline 16 (see below); the code is shared (`kWith500` in `Source/app/Edition.h`).

The 500 button on the transport shows a ten-slot 500-series lunchbox. It is a module like the others, so you can drag it by its grip anywhere in the studio layout. Click a slot's name to load a module or remove it, and use IN to bypass it. Each slot has its own jacks on the patchbay ("500 1" to "500 10"), and the modules can also go in any insert slot from the "500 modules" submenu.

- **Ironline Pre**: a discrete preamp with Gain, Iron (how hard the transformer is pushed), a high-pass filter and Phase.
- **Quad EQ**: a four-band EQ (LF, LMF, HMF, HF, each with its frequency) whose bands get narrower the more you boost or cut.
- **Cascade Comp**: a punchy compressor with Thr, Ratio, Atk, Rel and Gain. Old switches it to the feedback design, and Thrust keeps the low end from pumping it.

The names and circuits are our own, not copies of any real product.

## Tape machines

The MACHINE bar at the top of the Reel picks the tape the takes play back through, for the whole reel. Drive pushes it harder.

- **Direct (no tape)**: the takes as they were recorded.
- **Broadway 24**: 2-inch, 15 ips, with a big low end and rounded peaks.
- **Meridian Half**: 1/2-inch mastering at 30 ips, clear and tight.
- **Coastline Quarter**: 1/4-inch at 7.5 ips, softer highs and more wow.
- **Pocket Four**: a cassette four-track, dark and wobbly.
- **Airwave Two**: a radio station's 1/4-inch two-track at 15 ips, open and lively with a gentle lift down low.
- **Glacier 24**: 2-inch, 24 tracks at 15 ips, with deep, solid lows and smooth, rounded highs.
- **Observatory 24**: 2-inch, 24 tracks at 30 ips, clean and wide open with tight lows.
- **Everglade 24**: 2-inch, 24 tracks at 15 ips, with thick, punchy lows, rounded peaks and a little hiss.
- **Harborlight 24**: 2-inch, 24 tracks at 30 ips, the cleanest and steadiest of them all.
- **Night Express 24**: 2-inch, 24 tracks at 15 ips, with lows that reach right down and a clear top.

On the machines from Airwave Two on, the highs reach the tape's limit before the lows do, as on real tape, and their saturation is kept free of aliasing.

Each machine adds saturation, its own low-end bump and top roll-off, wow and flutter, and hiss under the takes only. The 0.5 ms the machine adds is compensated, so tracks stay in time. The machine is saved with the session, and Ctrl+Z undoes a change.

## Splash screen and icon

The app opens on a 1930s-style splash with the Edison bulb and the Umberfield Audio name (each desk shows its own name on it); click it or press a key to close it sooner. The app icon comes from icon.png at the top of the project.

## Installing on Windows

Each GitHub build makes **ModularDAW-Windows** (under Actions, in the run's artifacts). It installs Modular DAW in Program Files with Start menu shortcuts, an optional desktop shortcut and an uninstaller under Apps. It also makes .mdaw sessions open in Modular DAW with a double-click. The C++ runtime is built into the programs, so nothing else needs installing.

Before installing, Setup runs the **System Check**, which is also on the Start menu as "Modular DAW System Check". In about 20 seconds it measures:

- how many console channels this computer runs at 48 and 96 kHz;
- the short pauses that cause clicks (DPC latency), and the buffer size to start with;
- how fast the disk records, and which ASIO drivers are installed.

It then checks the Windows settings that matter for audio: power plan, USB selective suspend, minimum processor state, processor scheduling and running on battery. It also gives tips on virus scanning and OneDrive. Every suggestion has an **Open** button for the right Windows page. Settings it can change itself have an **Apply** button, which asks first and keeps the old value, so **Undo** (or **Undo all**) puts it back, even later. **Make a restore point** saves a Windows restore point before you change anything. The report is saved as System Report.html in Documents\Modular DAW.

## Installing on a Mac or on Linux

- **Mac**: the *Build Mac* run makes **ModularDAW-Mac**, a `.pkg` for Intel and Apple Silicon (macOS 11 or later). It puts Modular DAW in Applications / Umberfield Audio, with a Desktop shortcut if you want one. It is not signed with an Apple developer account, so macOS blocks it the first time: open System Settings > Privacy & Security and click Open Anyway. The first time you record, macOS asks to use the microphone, which means any audio input.
- **Linux**: the *Build* run makes **ModularDAW-Linux**. Unpack it and run `./install.sh` (`--uninstall` removes it, your sessions stay). It installs for your own user, no root needed: the app in `~/.local/share/Umberfield Audio/Modular DAW` with an entry in the applications menu, and a Desktop shortcut if you want one. Built on Ubuntu 24.04 (needs glibc 2.39 or later).
- The **uFx Uninstaller** comes with every uFx product on all three: it removes any or all of them.

Sessions open on all three. A session folder holds its takes, IRs and NAM captures; VST3 plugins must be installed on the other computer, and are found there wherever they are.

### Windows, Mac and Linux side by side

| | Windows | Mac | Linux |
|---|---|---|---|
| Audio drivers (Settings) | ASIO (your interface's driver), WASAPI, DirectSound | Core Audio (every interface) | ALSA |
| VST3 plugins are looked for in | `C:\Program Files\Common Files\VST3` (and its uFx Audio folder) | `/Library/Audio/Plug-Ins/VST3` and `~/Library/Audio/Plug-Ins/VST3` | `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3` |
| Sessions (default) | Documents\Modular DAW | Documents/Modular DAW | ~/Documents/Modular DAW |
| Settings, layout, plugin list | %APPDATA%\uFx Audio\Modular DAW | ~/Library/uFx Audio/Modular DAW | ~/.config/uFx Audio/Modular DAW |
| Shortcuts written Ctrl here | Ctrl | Cmd (Ctrl S is Cmd S, and so on) | Ctrl |
| Audio files you can import | WAV, AIFF, FLAC, Ogg, MP3, and WMA, M4A / AAC and video sound (by Windows' own decoder) | WAV, AIFF, FLAC, Ogg, MP3, and M4A / AAC, CAF (by macOS's own decoder) | WAV, AIFF, FLAC, Ogg, MP3 |
| System Check (before installing) | yes | no | no |
| Black title bars | yes | the system's own | the system's own |

Everything else, the consoles, the Reel, the patchbay, The Workshop and every built-in unit, works the same on all three.
On a Mac, Windows key + M in *Backdrop and Show desktop* is Cmd + H or the yellow minimise button.

**Which build has what (as of December 23).** Windows and Linux are on the newest build (6a5e805). The Mac build is
one step behind (0ef1c31, December 22). It has everything up to and including importing audio, the Reel's [ ] handles,
the ring-out stretch and the bigger knobs, but not yet: The Workshop built in, naming the bounce and choosing its
folder, the bounce without a pop at the top, the welcome screen, the mini transport in the editors, the selection menu
in the waveform editor, the mono check, dropped files snapping into place, and moved plugins being found again
(Rescan plugins). They come to the Mac with its next build.

## Swapping modules

Click a module's tab (the small label at its top left with the arrow) to choose which module sits in that place: Console, Main output, Reel, Patchbay or Rack. The two swap places, and a module that was put away or in its own window comes back into the row.

To move a module while it is docked, grab its tab or anywhere along its top rail (the rail lights up a little under the mouse) and drag it: drop it on the middle of another module and they swap places, near another module's left or right edge and it goes in beside it, into that row. The bars between modules drag to share the room and snap to a quarter, a third or a half when you let go. No module can be squeezed narrower than it can work at.

The Main output stands at the right of the top row. Detach pops it out into its own window at the right edge of the screen, kept inside the screen so its title bar can always be grabbed (every window the app opens is kept that way), and Dock or closing the window puts it back.

## Punch in and punch out

Set the punch points on the reel's **PUNCH** bar, under the render bar. Drag along it to make the range, drag a red
flag to move one point, or drag inside to move both. Alt drags freely off the beat. Shift I and Shift O set a point at
the playhead, and double-clicking the bar turns punch on or off. The **Punch** key on the transport turns it on, and
right-clicking it (or the punch bar) opens the punch menu.

With punch on, **Rec** from a stop backs up by the pre-roll (2 bars unless you change it) and rolls. The armed tracks
play what is already on tape up to the punch-in point, so you hear the old part going in. Between the points you hear
and record the input, and after the punch-out point the old part plays again. The tape stops by itself after the
post-roll (1 bar), or keeps rolling if you set that. Rec while the tape is already rolling punches in when it reaches
the punch-in point, or at once if it is already inside the range. The click's count-in still works.

**Nothing is committed until you approve it.** The punch goes onto the track as a new take over the old part (outlined
in red), and the old takes are never touched. Three keys appear on the transport:
- **Keep punch** makes it part of the track. Ctrl Z can still take it back.
- **Discard** takes it away, so the track is exactly as it was.
- **Compare** plays the old part in its place. Press it again to hear the punch.

Recording again while a punch is waiting is a retake: the waiting punch is replaced.

**Smart crossfades at the punch edges.** The whole pass is recorded, so each edge has room to crossfade. Within 15 ms
of each punch point, the deck finds the spot where the new recording and the old part are most alike, and joins them
there. How alike they are also picks the fade:
- Alike (the same part played again, in phase) gets a short linear crossfade, 10 ms by default.
- Unlike gets a longer equal-power one (2.5 times as long), so the level doesn't dip.
- Into or out of silence gets only a 2 ms click guard.

If you stop inside the range, the punch ends there with a short fade. The crossfade length (5, 10, 20 or 40 ms), the
pre-roll and the post-roll are in the punch menu, and they are saved with the session along with the points. Punch
applies to the tape tracks. MIDI tracks record as usual.

## Bypass and Auto gain on plugin windows

Every plugin window has a **Bypass** key and an **Auto gain** key in its top bar. This covers VST3 plugins, NAM, IR,
the utilities and TheDynamo, whether the window is floating, shown in the rack or open in the master section.

- **Bypass** lets the signal pass straight through, so you can hear the track with and without the plugin while you
  tweak it. It is the same switch as the rack's Byp key and the slot menu's Bypass, so they all follow each other.
- **Auto gain** brings the plugin's output back to the loudness of its input, so a plugin that adds or takes away level
  doesn't upset your gain staging, and Bypass compares at the same loudness. Both sides are measured as a slow RMS
  (about 1.5 seconds). The correction moves smoothly, stays within +/- 18 dB, and holds still through silence. The key
  shows the correction it is applying. It is saved with the session.

## Song clock

The clock on the transport shows where you are in the song as **BAR . BEAT . TICK** (960 ticks a beat, in the song's
time signature) in large lit digits, with the time, the song's length and a strip of the whole song under them. It
turns red while recording and counts the beats of a count-in. Click it for the **big clock**, a window of its own that
stays on top: the same readout across the room, the tempo and time signature, and the song strip with bar numbers;
click the strip to put the tape there. Bars or time can be the large reading: click the small reading (on the right of the
transport clock, bottom left of the big clock) to swap them, and the choice is remembered on this computer.

When you duplicate a MIDI section (Ctrl D, or Duplicate after it, on one clip or a selected group), the clock marks
where the new copy ends: "Copy 3 ends, bar 25.1" on the transport clock for a few seconds, an amber line on the strip,
and a list on the big clock of every copy's end with its bar and time (click one to go there; Clear empties the list).
Press Ctrl D again and again to watch the song grow, copy by copy.

## Linked desks (prototype)

**Desks** on the top bar opens more consoles on this transport, each feeding this desk's mix bus, so you can track
drums on one desk, vocals on another and mix them all here. There are two ways to do it, to compare:

* **A: New desk window in this app.** A whole console (its own model, channels, reel and session) in a window of its
  own. It runs on the same audio callback as this desk, so it is locked to the sample and adds no delay. It shares this
  app, so a plugin that crashes on any desk takes the app down.
* **B: New linked app desk.** A second copy of the Modular DAW, linked through shared memory. This desk keeps the
  audio interface and passes the input and the transport to it. It adds one audio buffer of delay (its playback is
  lined up, its recordings are corrected for it) and keeps one CPU core busy while audio runs, but if it crashes or
  hangs it just goes quiet and everything else carries on.

A linked app desk runs in the desk's own program when it is installed (Ridgeline 16, Albion A, Graphite E, Northgate
12 or Marlow 73, in its folder beside this app's), so the standalone Ridgeline 16 links in as a desk; otherwise it is
another copy of this app set to that desk. Both sides must be the same version: an older one says so and stays out.

**Linked projects**: saving this desk's session (Save, Save as or auto save) also saves every open desk's session
and writes the list of desks beside it (`Desks.xml`). A desk with no session of its own yet gets one in a folder inside
the project ("Desk 2 Albion A"). Opening the project opens every desk again, each on its own console with its session.
Close a desk and save, and the project opens without it.

Both follow this desk's Play, Stop, Rec, loop and punch, and their own transport keys work this desk's tape. Rec
starts every armed track on every desk together. The keyboard plays every desk. Only this desk's click is heard.

**Desks and safety switches** (in the Desks menu) has a row for each desk with its return level, a meter, **Cut**
(stop running it at once), **Show** and **Close** (saves its session, then closes it), and its state: Live, Cut, cut for
running late (A: it took most of the buffer 8 times in a row), Not responding (B: its blocks stopped coming back; it
comes back by itself), or Closed or crashed. Desks can be minimised freely: they keep playing.

Each desk saves its own session. A linked project that reopens every desk together is not in this prototype yet.

## Input monitoring

An input from the interface is silent until you choose to hear it, so open microphones stay out of the mix:

* **REC** on a strip arms the track, and you hear its input through the console (strip, inserts, fader, buses and
  master), with whatever delay the plugins add.
* **DIR** on a strip is direct monitoring: you hear the input straight from the interface, before the DAW, at unity
  on both monitor outs. Nothing in the console touches it (no plugin delay, inserts, EQ, dynamics, fader, bus or
  master), and the console passes none of it, so you never hear it twice. REC still prints the raw input to the
  Reel. What's left is the interface's own converter and buffer time, so a buffer of 32 or 64 samples keeps it short.
  It works without REC too, for just listening.
* **HW Mon** on the transport is for monitoring on the interface itself (on the SSL 2+ MKII, its MONITOR MIX knob,
  under 1 ms). The DAW then passes no input at all, REC or DIR, so you don't hear yourself twice, and armed tracks
  still record. The setting is remembered on this computer.

Anything patched into a channel's In jack other than a device input, such as an instrument or a rack unit, plays as
before.

## UltimateFX

UltimateFX is Umberfield Audio's 13-in-one effects unit: digital reverbs and a gold-foil plate, delays with sweep and hold, a
two-voice harmonizer, a four-depth spatial chorus and a sonic enhancer. Load it in any insert slot, the rack or the
master insert from the Load menu ("UltimateFX"). Its window is the full rack face, with the machine list, the program
keys, a green display that shows the last control you moved, and the knobs that machine has. In the rack it shows the
machine, the program and the mix, with Edit to open the window. Every control is saved with the session. It is the
same engine as the UltimateFX VST3 plugin and The Workshop's UltimateFX.

## RaQ

RaQ is Umberfield Audio's outboard EQ rack: four slots, each holding one of twelve EQs. Load it in any insert slot, the rack
or the master insert from the Load menu ("RaQ"). Its window is the full rack, with the input and output trims and a
response display. In the rack it shows the four slot choices plus In and Out, with Edit to open the window. Every
control is saved with the session. It is the same engine as the RaQ VST3 plugin and The Workshop's RaQ.

## TheDynamo

TheDynamo is Umberfield Audio's 23-in-one dynamics unit: tube vari-mu, optical, FET, diode-bridge and VCA compressors,
broadcast limiters, a three-band optical, a twin gate and a transient shaper. Load it in any insert slot, the rack or
the master insert from the Load menu ("TheDynamo"). Its window is the full faceplate, with the style list, mode keys,
the knobs for that style and a gain-reduction VU. In the rack it shows In, Thr, Out and Mix, plus Edit to open the
window. Every control is saved with the session. The same engine is the TheDynamo VST3 plugin and The Workshop's
TheDynamo, so a setting sounds the same in each.

## Layouts

**Layout** (in the top bar, also on a right-click of any module's tab) has:

- **Default layout**: Console and Reel share the top row half and half with the Main output at the right; the Patchbay takes two thirds of the bottom row and the Rack the rest; the transport on top. Every module comes back into the window.
- **Save this layout as mine** keeps the way things are now, and **My layout** brings it back any time. **Forget my layout** drops it.

The layout you leave the app in is the one it opens with. Layouts saved by earlier builds start once from the default layout, because they could leave a module a sliver wide or the Main output across a whole row.

## Console models

Click the Console's tab and pick a desk under **Console**: **Graphite E** (the default), **Albion A**, **Northgate 12**
**Marlow 73** or **Ridgeline 16**. Every track, instrument and bus strip changes to that desk, and the choice is saved with the session
and is one undo step. Each has its own look, with honest wear (scratches, hand marks, grime at the edges), and its own
manners:

- **Albion A**: beige-brown panel. Gentle 12 dB/oct high-pass, broad musical EQ (wide shelves, low-Q mids, ±15 dB), a
  touch of air on top and a light, even saturation. No dynamics section.
- **Northgate 12**: grey steel with chicken-head knobs and a rotary fader. Stepped presence EQ with bass and treble
  shelves (±10 dB), a soft-knee compressor with a release that follows the music, no gate, and a slightly darker top.
- **Marlow 73**: blue-grey with big class-A knobs. Stepped low shelf (35, 60, 110, 220 Hz), stepped mid (360 Hz to
  7.2 kHz) whose width tightens as you push it, fixed 12 kHz high shelf, stepped high-pass (50 to 300 Hz), and the
  rich drive with weight in the low end. No dynamics section. The mid and low bands are **double knobs**: the gain
  knob sits in a ring with the frequencies printed round it. Click a number to jump to it, roll the wheel over the ring
  for one step, or drag round it. Under the input knob, **LINE** skips the mic transformer (cleaner, lighter) and
  **DRIVE** sends 6 dB more into the preamp and takes it off after, for more colour at the same loudness.
- **Ridgeline 16**: slate grey with coloured caps (orange gain, blue HF, grey-green mid, black LF) and a VU meter at
  the top of every channel (0 VU = -18 dBFS, about 300 ms ballistics). A punchy discrete-style preamp with a
  **WEIGHT** switch (the input transformer pushed harder: about +1.5 dB firmer low end and more drive), a stepped
  12 dB/oct high-pass (50, 80, 120, 200 Hz) and a stepped 3-band EQ: LF 30 to 400 Hz, MID 200 Hz to 5 kHz, HF 2.5 to
  20 kHz, gains in steps to ±12 dB, with a Q that tightens the further you boost or cut. **HF PK** and **LF PK** switch
  the outer bands between peak and shelf. No channel dynamics: in the Ridgeline 16 app its two insert slots are its
  **500 SLOTS**, for the 500-series modules or any plugin. The Ridgeline 16 app opens on this desk.

**Ridgeline bus comp.** The Ridgeline 16 app has its own stereo bus compressor on the main output (`Source/engine/RidgeBusComp.h`),
an original design in the style of the classic US discrete bus compressors: threshold (-20 to +10), stepped ratio
(1.5 to 10:1), attack (0.03 to 30 ms) and release (0.05 to 2 s), output (0 to +20 dB), **LINK** (independent to
100%, one gain for both sides) and **MIX** (dry to wet, for parallel compression). **KNEE** steps hard, medium, soft. **THRUST** tilts what the detector hears: Normal is
full range; Medium and Loud hear less low end, so the kick and bass stop pumping the mix. **TYPE** is New
(feed-forward: tight and exact) or Old (feedback: it listens to its own output, smoother and rounder). A VU shows the
gain reduction; the pop-out key opens it enlarged. It is saved with the session. In Modular DAW it comes up on the
Ridgeline 16 desk.

**Each desk's own bus compressor** (December 25). The main output shows the compressor that belongs with the desk in
use (`Source/app/PeriodCompViews.h`), each an original design in the '30s and '40s look of the house (hammertone
enamel, a cream meter in a brass bezel, Bakelite knobs):
- **Graphite E**: the stereo bus compressor above.
- **Northgate 12**: a **Zener limiter** (`Source/engine/ZenerBusComp.h`), in the manner of the late-'60s British
  studio limiters: no threshold, you DRIVE the mix into it (0 to +20 dB) and set the OUTPUT; RECOVERY 0.1 to 2 s;
  MODE Compress (a gentle 3:1) or Limit (a fast 20:1).
- **Marlow 73** and **Hartwell 80**: a diode-bridge **limiter-compressor** (`Source/engine/DiodeBusComp.h`), in the
  manner of the British console limiter-compressors of the late '60s and '70s. THRESHOLD, RATIO (1.5 to 6:1),
  RECOVERY (100 ms to 1.5 s, and two auto settings), LIMIT (a fast limiter after it, +4 to +16, off at the top), GAIN,
  and **TYPE**: '69 (slower, a soft knee, warmer) or '78 (quicker, firmer, cleaner). Marlow 73 opens on '69, Hartwell 80
  on '78.
- **Albion A**: a **F.E.T. limiter** (`Source/engine/FetBusComp.h`): THRESHOLD, RATIO (2, 4, 8, 20), ATTACK (0.05 to
  8 ms), RELEASE (50 ms to 1.5 s), GAIN, MIX and **COUPLE** (one gain for both sides, or each on its own).
- **Ridgeline 16**: its own bus compressor above.
A desk's own one runs only on that desk. A session with the stereo bus compressor in keeps showing and hearing it on
any desk, so a song mixed with it sounds the same; switch it out and the desk's own one comes up. Sessions from
before these load with them out.

**Northgate 12's lustre box.** Every Northgate 12 channel has a presence box under its tone, in the manner of the
outboard presence boxes British studios patched into single sources in the '60s: POINT (Out, 2.7, 3.5, 8 or
10 kHz) and LIFT (-10 to +10 dB). It is out by default, so saved songs sound as they did.

**Opening screen.** Every desk opens on just the console, the Reel and the main output. The patchbay, the rack and
the lunchbox stay put away until called (their keys on the transport bar), and keep their places when they are.

## Session settings

**Settings** in the top bar (or **File > Session settings**) opens one page for how the session runs and records:

- **Audio:** the interface in use, its **sample rate** and **buffer size** (with the latency in ms). **Audio device...**
  opens the full device page (driver, interface, inputs and outputs).
- **Recording:** **Record as** 16-bit, 24-bit or 32-bit float WAV (the default, with the most headroom). New takes are
  written in it; takes already recorded keep theirs. Bounces choose their own format in the Bounce menu.
- **MIDI inputs:** every MIDI input with its own on / off, **Look for devices again**, and whether a device plugged in
  later turns on by itself. Every input that is on plays the instrument tracks that are listening and records onto
  armed MIDI tracks. These choices are kept for the app, not per session.

The sample rate and the recording format are saved with the session. Opening a session made at another rate asks the
interface for that rate, and says so if the interface can't switch.

## Mixdown tape and the 24-track template

**MIX TAPE** above the safety lamp (`Source/app/MixdownTape.h`) prints the whole mix to tape after the master fader,
the second tape stage of the old studios: the tracks on a 24-track, the mix on a two-track. Its menu offers the
two-tracks first (Meridian Half, Airwave Two, Coastline Quarter), any other machine, and how hard it is printed (-6 to
+6 dB). Off, the mix goes straight out, to the bit. Bounces go through it, and it is saved with the session.
**File > New project: 24-track tape, mixed down to a half-inch two-track** starts 24 tracks on the Broadway 24 with the
mix printed to the Meridian Half.

## Console automation

**Auto** in the transport bar (`Source/app/Automation.h`, the moves in `Source/app/AutomationData.h`). Turn it on and play
the song: every control you move is recorded as it moves, and it plays back by itself on the next pass, with the
faders, knobs and keys moving on screen. **Touch**: while you hold a control it records, and when you let go it glides
back to the moves already there. **Latch**: it stays where you left it and keeps recording until the tape stops. Keys
(CUT, SOLO, the switches) and the mouse wheel hold until you stop in both. Choose what it records: faders, CUT and
SOLO, pans, sends, EQ and filters, dynamics, and input, phase and drive, or one of the presets (only faders; faders,
CUT and SOLO; only EQ and filters; everything). Rest the mouse on Auto (or right-click it) for the setup; the first
time it opens by itself with what it does, until you tick that it shouldn't. Recorded moves play whenever the tape
rolls, Auto on or off, unless "Play back the recorded moves" is off. A whole pass is one Ctrl Z, and "Clear all
automation" can be undone too. The moves are saved inside each track (channels, instruments, buses and the master
fader), so they follow the track. They are as fine as the screen's timer (30 a second) and the strips smooth every
change. `tests/SessionTest.cpp` records a ride and a CUT and plays them back.

## Main menu

**Menu** at the top left reaches everything in branches: File, Edit (undo, redo), Transport, Tracks, Mix and bounce
(bounce, stems, the song's MIDI, the safety limiter, desks), Windows and layout (each module, Layout, Loupe, Backdrop),
Setup (session settings, latency) and Help (the helpful notes, the opening screen, the performance report). Each line
does what the button of the same name does.

## File menu

**File** (left of Open) has **New project** (offers to save first), **Open**, **Open recent** (the last ten sessions,
and *Clear the list*), **Save**, **Save as**, **Show the session folder**, **Bounce** and **Exit**. New project keeps
the console model, the audio settings and the layout, and starts an empty session with a fresh history.

It also has **Bounce stems**: every track that plays (unmuted, with takes) and every instrument track, each soloed and
bounced on its own through the whole chain in the bounce settings, one file each in a folder you name. The solos are
as they were afterwards, and a stem that comes out silent is left out. **Bounce stems of the render range** does the
same over the range. **Export the song's MIDI** writes one .mid file with a track for each instrument track (every clip
that isn't muted, where it sits on the reel) at the song's tempo and meter.

When the bounce is an MP3, the prompt asks for its **details**: artist, title (the song's name to start with), genre,
year and style, written as an ID3 tag that music players show (the style as the comment).

## Safety limiter

The very last thing on the main out, after the master fader, in every desk: a brick wall that nothing goes past. It
looks 64 samples ahead (about 1.3 ms at 48 kHz, counted in the latency so bounces still start on the sample), and below
its ceiling (-0.3 dBFS; right-click its lamp for -0.1 or -1.0) the mix comes out exactly as it went in. The **SAFETY**
lamp under the master fader shows how many dB it is taking off; click it to switch it off. When it has been taking off
more than 3 dB for about a second, the status line says how much to bring the master down and names the loudest track.
Sessions remember it; older ones open with it on.

## Notes

**Notes** in the top row turns the helpful notes on or off: point at any control and a short note pops up saying what
it does. They are on until you turn them off, and the app remembers.

## Backdrop and Show desktop

While Modular DAW runs, a dark Modular DAW wall covers every screen behind its windows, so the desktop and other apps
stay out of sight. Clicking it brings the console back to the front. **Show desktop** (top right) hides the app, its
windows and the backdrop at once; click Modular DAW on the taskbar to bring everything back. **Backdrop** next to it
turns the wall off or on (remembered).

If you minimise the last open window of Modular DAW while the wall is up (the console, a detached Reel or Rack, a piano
roll or a plugin window, by its title bar button or Windows key + M), the wall shows
**Modular DAW is minimised** with **Bring Modular DAW back** and **Show the desktop**. A click anywhere on the wall or
Enter brings back every window that was minimised, and Esc goes to the desktop, so the wall never leaves you stuck
behind it.

## Latency correction

**Latency** next to Audio settings shows how far new takes are moved earlier so they land where you heard the music:
the interface's round trip plus the console's own plugin delay.

- **Measure the round trip (loopback).** Connect an output to an input with a cable (or hold a mic to a speaker),
  pick them, and Modular DAW plays five short bursts and finds them coming back by matching their shape. The result
  is kept for that interface at that rate and buffer size, and replaces the figure the driver reports (often wrong).
- **Check the plugins' latency.** A copy of every VST3 in the inserts, the rack and the master gets the same bursts
  offline (the plugin that is playing is not touched). A plugin whose sound comes out later or earlier than it says
  is listed, and **Correct** makes the console compensate the measured figure (kept with the session). Reverbs,
  delays and generators that change the sound too much to match are reported as "can't tell". **Trust every
  plugin's own figure again** undoes the corrections.
- **Line up takes by waveform.** Select two or more takes on the reel (drag over empty space, or Ctrl click),
  right-click one, and choose **Line up the selected takes by waveform**. Each is moved, to the sample, to match the
  top one (up to a quarter second either way); one that matches best upside down gets its track's phase (Ø) switched.
  Good for overdubs of the same part and for several mics on one source. Ctrl Z puts them back.

## Sessions

**Save** (Ctrl S) writes *Session.mdaw* into the session folder (*Documents/Modular DAW/Sessions/<date time>*), next to
*Reel 1* with the takes. It holds the sections, every strip control, the inserts (VST3 plugins with their settings; NAM
and IR files are copied into the session's *Assets* folder), the bus compressor and master, the aux sends and buses,
the patchbay cords, and every take with its edits. **Open** (Ctrl O) rebuilds the console from a session and records new takes into its reel.
A missing plugin or file is listed when the session opens; the rest still loads.

**Save as** (Ctrl Shift S) asks for a name and saves the session into a new folder of that name, with copies of its
takes, frozen renders, bounces and assets, so the new folder stands on its own; you carry on in the new session and the
old one stays as it was last saved. The first **Save** of a new session asks for a name the same way (until then, auto
save keeps it in a dated folder, which is left in place afterwards).

**Auto save** (next to Save) saves the session on its own every 1, 2, 5, 10, 15 or 30 minutes, or never (*Off*); the
choice is remembered (5 minutes to start with). It never saves in the middle of a take: if the time comes while you
record, it saves as soon as you stop. A brand-new session with nothing recorded yet is left alone until there is
something to keep. The status line shows the time of the last auto save.

## Editions: Modular DAW, Ridgeline 16 and Albion 88

One source tree builds more than one standalone app (`Source/app/Edition.h`, `mdaw_add_app` in CMakeLists.txt). Each
has its own name, icon, splash screen, settings folder and default sessions folder, so they install side by side and
open each other's sessions.

- **Modular DAW** (the E-Series): the Graphite consoles. No 500 lunchbox.
- **Ridgeline 16** (in progress): a 16-channel US-style desk. Done: the Ridgeline strip (preamp with Weight, stepped
  3-band proportional-Q EQ, stepped high-pass, a VU per channel) and two 500-series slots in every channel. The 8
  aux sends are there (every desk has eight now). The 8 buses also work as group buses (the GROUP keys in each strip's 1-8 panel) and as stereo effect returns. Its own art is in `Resources/ridgeline`.
- **Albion 88** (planned): an 88-style desk with the colour of its input and output transformers on every channel.
- **Northgate 12** (planned): a late-60s British studio desk in the TG style, as an app of its own.
- Later: the editions syncing and working together as one larger system.

### Welcome screen
The app opens on a welcome card: New project, Open a project..., the recent projects (with when each was last saved), Session settings... and Audio interface settings.... Esc, Close or a click outside puts it away; "Show this at startup" turns it off. File > Welcome screen brings it back.

### Mini transport in the editors
The waveform editor and the piano roll each have a small transport: |< plays from the top (the start of the take or clip, or of the loop when Loop is on), Play, Stop, Loop and the song clock.

### Selecting in the waveform editor at any zoom
Drag to select; hold the mouse past the edge of the view and it keeps scrolling, so a selection can reach beyond what is shown. Right-click inside a selection for everything that works on it: play, loop, zoom to it, render range, cut, silence, trim, split, fades, normalize, reverse, find and repair clicks. A Fade, Time stretch or Move wave picked for the [ ] handles goes back to Crop once the mouse leaves the take (on the Reel and in the editor).

### The Workshop, built in
The Workshop (uFx's effect rack, with every effect in it) is part of the app, not a hosted plugin. It waits in slot one of every channel, instrument and bus, and in the Master insert: until you open it, it is a placeholder that passes the sound straight through and costs nothing. New effects added to The Workshop come with the next build. Dynamo, RaQ and UltimateFX share The Workshop's code. The outboard Rack is retired: it shows only for sessions that already use it, and those keep working.

A dropped file lands at the head of the song (Alt: exactly where it was let go); the highlight shows the spot.

Plugins that moved (an installer put them in a uFx Audio folder, say) are found again by themselves: when you load one, and in the background every ten minutes while the tape is stopped (never at startup). Every slot menu has Rescan plugins, which does it at once and then opens the picker. A plugin that is gone says so and how to fix it. An old session or list entry with The Workshop as a VST3 now opens the built-in one, settings and all.

### Mono check
MONO under the Main Output fader sums what you hear to mono, (L + R) / 2, lit yellow while on. The bar beside it shows how alike the two sides are: +1 the same, 0 unrelated, below 0 parts that cancel in mono. It is for listening only: bounces stay stereo.

## December 26

- **Bookends** (Modular DAW, a trial; the BOOKENDS key above MIX TAPE, or the Transport menu): the full pedal's two
  stages from TremGem and MagVibe, unchanged, around the whole mix. The MOSFET booster with its fixed 5k resistor sits
  at the input of every track (channels and instruments, not buses), brought back to the track's own level so it adds
  only its colour; the Fetzer Valve JFET stage sits after the master fader, which works as its volume. Off (the default)
  the mix is exactly as before, so songs saved earlier sound the same; the switch is saved with the song. Both stages
  leave about one sample of delay, the same on every track. A silent track skips the booster, and a busy one costs
  about half a percent of one core. Version 0.4.1.
- **Bookends Push** (the PUSH key beside BOOKENDS; December 26): one master amount, 0, +6, +12 or +18 dB, that drives
  every track's booster and the Fetzer harder at once, takes the same amount off again after each, and holds each
  stage as loud out as in with a slow loudness match, so only the colour grows. On a full mix the added colour sits
  about 41 dB under the music at +6, 29 dB at +12 and 15 dB at +18 (at 0 it is what Bookends did before). Pushing
  turns Bookends on. Saved with the song; songs saved before open at 0.
- **Bookends together on the main output** (Transport menu; the key then reads BOOKENDS (OUT)): the booster leaves the
  tracks and sits right in front of the Fetzer after the master fader, so the whole pair colours the finished mix as
  one stage, Push included. The split wiring stays the default, and songs saved before keep it.
- **Output stages** (the U47 and RADIO keys under BOOKENDS, each with its own knob; December 26): after the Fetzer and
  before the mixdown tape, in this order: U47 (the microphone's VF14 tube into its BV8 transformer, engine/U47Amp.h;
  knob 0 normal to +12 hot, starting at +6.3), then Radio (a Telefunken radio's push-pull output stage,
  engine/RadioAmp.h; drive 0 to +18 hot, starting at +0.6, and an amount knob, 0 to 100% in 1% steps, starting at 33%, for how much
  of the radio sits under the U47; 100% is the plain chain). The drive knobs move in tenths of a dB. They open
  where they were dialled in by ear. Either or both can be on; both hold the loudness even and fade in and
  out. Off by default and saved with the song; bounces go through them. Also fixed: a click the moment Bookends
  switched on.
  Version 0.4.2.

- **Move tracks in the reel:** click a track's name and the whole track lights up; drag it up or down to move it.
  Its channel strip, takes, plugins, sends and cords go with it, and Ctrl Z puts it back.
- **Return on Stop** (the |<< key is lit while it is on; Transport menu): Stop puts the playhead back at zero, or when
  punching in, back where the cursor was when the tape started rolling (ahead of the punch-in marker). Undoing a take
  (Ctrl Z after a bad one) does the same, ready for another go.
- **Click button:** with the click on, one press turns it off (no window); off, a press turns it on and opens its
  settings. Right-click opens the settings either way. It reads "Click off" when off.
- **Punch with the render bar:** drag the yellow bar over the bad spot, park the cursor before it and turn Punch on:
  the punch points take the bar (when there are none yet, or the bar has moved since), and the bar no longer loops
  playback. You hear the old take, it records only inside the bar and punches out by itself, and the old take stays
  whole underneath for the crossfade.
- **Highlight across a punch:** drag in the lower third of a take (the cursor turns into a text bar), or Shift-drag
  anywhere. It marks only a zone, so it can run across a punch edge without moving either take; a tap there still
  sets the render range, and the upper part still moves takes.
- **Crossfade editor** (Ctrl F over a highlight, or right-click > Fades > Crossfade across the highlight / at the
  nearest join): the earlier recording above, the one laid over it below, the fade drawn across the join. Drag IN and
  OUT, pick one of five curves, Apply or Apply and listen (from 2 s before). Ctrl Z takes it back.
- **Join everything on a track into one take** (right-click a take): mixed as you hear it, fades, crossfades and
  clip gain included, into one new recording beside the others. The separate takes stay in the folder; Ctrl Z brings
  them back.
- **Clean up** (File menu) now also offers the recordings only undo still holds (the separate takes from before a
  join, a punch thrown away), after saying plainly that undo cannot bring those back once they go. Everything goes to
  the Recycle Bin, and nothing a saved version of the session names is ever taken.
- **Export the session as one file** (File menu): a .mdawpack holding the session and only what it uses (recordings,
  MIDI, mixer, tape and plugin settings, NAM and IR files). Open it (File > Open, or a double-click) on any computer
  with the DAW installed: it unpacks into Sessions and opens. Sessions still save in their own folder as always.
- **Plugins not on this computer:** a session that uses one opens with a window listing them and the tracks they are
  on. Find it online (ours point to where our installers are), Swap in ours (TheDynamo for dynamics, RaQ for EQ,
  UltimateFX for reverb, delay and modulation, set from the missing plugin's knobs as they read when it was saved), or
  Open without them (a missing effect passes the sound through, a track whose instrument is missing is muted). The
  missing plugin's settings stay in the session either way, and once it is installed, opening the session offers to
  put the original back in place of our stand-in.
- A session double-clicked in Explorer opens over the opening card instead of behind it.
- Version 0.4.0 for Modular DAW and the desks, with TheUmbrella's latest.

- Right-click anywhere on a channel strip (a knob, a key, the fader or the panel) for the track's menu. The knobs and
  keys leave the right button alone, so a right-click never moves or presses them. The scribble strip keeps its own menu.
- **Duplicate track** (with its recordings, or settings only) puts the copy right next to the track, with its strip,
  pan, fader, plugins, sends and cords. **Delete this track** removes any track, not just the last one; Ctrl Z brings
  it back with its plugins and takes.
- No click at the start of a bounce (or of playback) through a tape machine: the machine's delay line and filters
  start from silence each time the tape rolls, instead of playing out the end of the last playback.
- The opening screen's picture draws on Windows: the splash paints with the software renderer there (with Direct2D
  only its text showed, on the dark panel).
- The name and version in the top bar and the window title, for example "Modular DAW 0.3.0 by Umberfield Audio".
- Version 0.3.0 for Modular DAW and the desks, with The Workshop 0.3.0 (Space Mod, Cabby, The Direct Line) and
  TheUmbrella 0.5.0.
- Instrument tracks get the same: duplicate (the same instrument and sound, with or without its MIDI) and delete.

## December 25 (later)

- **Convert session** (File menu): a copy of the whole project at 44.1, 48, 88.2 or 96 kHz, in a new folder you choose. Every recording is resampled, every take, trim, fade, loop and punch point moves with it, and the copy opens. The original stays as it was. Frozen tracks play live in the copy (freeze them again there).
- **The logo first**: the splash shows before anything else, and the console waits behind it until the splash goes, so there is no black screen while it opens. The same in every desk.
- **Move a strip**: drag a channel's number plate to put the strip anywhere along its section. A click on the number still opens the track menu. The order is saved with the session; the channel numbers, the Reel and the patchbay stay as they are.
- **Plugin menu**: no big heading over "Open ..."; that line is a little larger instead.
- **MIDI from a plugin**: a .mid dragged from a keyboard plugin (or the desktop) onto the Reel away from an instrument lane goes onto the first instrument track at that beat, or onto a new instrument track if there is none.
- **Quicker with two desks**: the undo list reads the whole state less often when that read is heavy, so buttons like CUT answer at once.
- **One home folder**: each desk keeps its sessions, reports and bounces in Documents\Modular DAW\<desk>. Sessions saved before stay where they are and open as ever.
- **Desktop shortcut**: every installer ticks "Put a shortcut on the desktop" afresh.
- The Workshop pinned at 0e6e288 (SpaceWheel 0.2.0, Impy's input knob).
- **Ridgeline 16 is Ridgeline 16 alone**, like the other four desks' own programs: every session opens on it, and its console menu and linked desks are its own. Its 500 lunchbox and slots stay, as part of the desk. All six DAWs are otherwise one program: only the console, tape machine, buses and bus compressor differ.
- **Version 0.2.0** for Modular DAW and the five desks (the build with Umbrella 0.4.0). From now on the number goes up with every build that is delivered, so an older installer never goes back over a newer one.
