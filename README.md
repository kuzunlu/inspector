# Inspector

Inspector loads another plugin (VST3) and measures it from the outside, the way an engineer measures a real
guitar pedal: it sends known test signals in and compares what comes out. Then it shows what the plugin does, part
by part: "an EQ, then a clipping curve, then another EQ, plus some compression".

It is made for learning what an effect really does, for example an overdrive in a closed plugin.

> **Please do not publish measured models of paid plugins.** Measure them for your own learning. Inspector saves
> its reports in your Documents folder, not next to your projects, on purpose.

Inspector runs on 64-bit Windows. It comes as an app you start on its own (a "standalone") and as a VST3 plugin
for your DAW. Both work the same way.

---

## Contents

1. [Install](#1-install)
2. [Your first measurement in 5 steps](#2-your-first-measurement-in-5-steps)
3. [The window](#3-the-window)
4. [Live mode: watch while you play](#4-live-mode-watch-while-you-play)
5. [Measure mode: the full test](#5-measure-mode-the-full-test)
6. [The results tabs, one by one](#6-the-results-tabs-one-by-one)
7. [How to find out what a plugin does](#7-how-to-find-out-what-a-plugin-does)
8. [Words used in Inspector](#8-words-used-in-inspector)
9. [Problems and tips](#9-problems-and-tips)
10. [Build it yourself](#10-build-it-yourself)

---

## 1. Install

Download the newest release from the [Releases page](https://github.com/kuzunlu/inspector/releases).

- **Easiest:** run `Inspector-Setup-<version>.exe`. It installs the app (Start menu: **Inspector**) and the VST3
  plugin. In your DAW, Inspector is listed under **Kursat**.
- **By hand:** unzip `Inspector-VST3-<version>.zip` and copy the `Inspector.vst3` folder to
  `C:\Program Files\Common Files\VST3\`, then let your DAW scan for new plugins. `Inspector-App-<version>.zip` has
  the app on its own.

**The app and your audio interface.** In the app, click **Options** at the top left of its window, then
**Audio/MIDI Settings...** to choose your audio interface and its input. You only need this for Live mode with your
guitar. Measure mode needs no audio interface at all.

**In a DAW,** put Inspector on a track like any effect. Your guitar goes into the track, through Inspector, and out.

---

## 2. Your first measurement in 5 steps

1. Click **+ Add** in the first row and pick the plugin you want to study. Its own window opens inside Inspector.
2. Set the plugin's knobs the way you want to study them (for example, gain at 7).
3. Click **Measure** in the top bar, then the big **Measure** button on the left. Live sound stops while it
   measures. It takes from about half a minute to a few minutes, depending on how heavy the plugin is.
4. Look at the tabs. A good start: **Response** (its tone), **Gain** (when it starts to compress), **Curve** (how
   it clips) and **Model** (Inspector's summary of the plugin).
5. Click **Save report** to keep the graphs and numbers. **Show report** opens the folder.

Not sure what a button does? **Rest the mouse on it:** every button, box and tab shows a short tip.

---

## 3. The window

![Two chains, the second plugin of chain 1 bypassed (red M), chain 2 playing (green)](docs/images/chains.png)

### The top bar

| Control | What it does |
|---|---|
| **Bypass** | Listen without the plugins: live sound goes around them. Measure still measures them. |
| **Live** | Opens Live mode below the plugin: graphs while you play. Click again to close it. |
| **Measure** | Opens Measure mode below the plugin: the full offline test. Click again to close it. |
| The text | Which plugin's window is shown, and which chain you hear. Errors show here too. |
| **Size** | The size of the page inside the window: Small, Medium or Large. See [Size and scrolling](#size-and-scrolling). |
| **Snapshot** | Saves a picture (PNG) of the open panel in `Documents\Inspector reports\Snapshots`. |

### The two chains

Under the top bar are two rows, **chain 1** and **chain 2**. Each chain holds up to 6 plugins. The sound goes
through them from left to right, like pedals on a board.

| Control | What it does |
|---|---|
| **▶ 1**, **▶ 2** | Choose the chain you hear. The playing chain's button is green. |
| A plugin's name | Shows that plugin's own window (its knobs). The shown one is orange. |
| **M** | Bypass that plugin: the sound goes around it. Red means bypassed. |
| **X** | Remove that plugin. |
| **+ Add** | Add a plugin at the end of the chain. The menu lists the plugins in the normal VST3 folders; **Browse...** finds one anywhere. |
| **Measure: 1\|2** | Shows once chain 2 has plugins. Measure both chains: chain 2 is drawn as "B", dimmer and dashed. |
| **Measure: 1 - 2** | Measure the difference: the same signal through both chains, chain 1 minus chain 2. If the two chains sound the same, the result is silence (a "null test"). |

Most of the time you only need chain 1. Chain 2 is for comparing: two plugins, or one plugin with two settings.

Inspector remembers both chains, every plugin's settings and bypass, in your DAW project. In the app, use
**Options > Save current state...** to keep them.

### Size and scrolling

- **Drag the window's edge** (or the corner at the bottom right) to make the window any size from 600 x 300 up.
  Inspector never makes the window bigger by itself, so it always fits your screen. It opens at the size you left
  it, made smaller if your screen is smaller.
- **The Size box sets the page inside the window:**
  - **Small** (1200 x 750): in most windows, the page simply fills the window.
  - **Medium** (1600 x 1000) and **Large** (2400 x 1500): bigger than the window, for bigger graphs. Scroll to see
    all of it.
- **Scroll** with the scroll bars, or with the mouse wheel (hold Shift to scroll sideways). When the mouse is over
  the plugin's own window, the wheel goes to the plugin (its knobs), so use the scroll bars there. Over a graph's
  axis numbers, the wheel moves the graph instead (see below).
- The top bar never scrolls away.
- The open Live or Measure panel gets all the room under the plugin, so a bigger window or page means bigger graphs.

### Zoom into a graph

On any graph:

- **Drag a box** from top left to bottom right to zoom into it.
- **Drag backwards** (from bottom right to top left) to see the whole graph again.
- Over an axis's numbers, the **mouse wheel** moves along that axis, and **Ctrl + mouse wheel** zooms that axis.
  Inside the graph, the wheel scrolls the page.

---

## 4. Live mode: watch while you play

Click **Live** in the top bar. Play your guitar, or choose a test signal. The graphs move about 30 times a second.

![Live mode with a 220 Hz sine through a clipping test plugin](docs/images/live.png)

### The controls

| Control | What it does |
|---|---|
| **Source** (left) | What goes into the plugins. **Input (guitar)** is your real input. The others are test signals that replace it: **Sine**, **Two tones**, **Level ramp** (from -60 dBFS up to the level and back, 3 s each way), **Bursts** (0.2 s loud, then 0.8 s 30 dB softer: shows compression), **DI file (loop)** (your own recording), **SMPTE IMD**, **Square**, **Saw**, **Triangle**. |
| **Freq** | The test tone's frequency. Two tones have two. |
| **Level** | The test signal's loudness, as its peak in dBFS. 0 dBFS is the loudest a digital signal can be; -12 dBFS is a normal guitar level. |
| **Load file...** | With **DI file**: choose a recording (WAV, AIFF or FLAC) of a dry guitar. It plays in a loop. |
| **Delay** | Moves the output against the input in the curve and the scope. Only needed when a plugin reports a wrong delay (latency). Then the curve shows a loop that is not really there; move Delay until it becomes a line. |
| **View** (right) | The middle graph: **Spectrum**, **Scope** or **Harmonics**. |

### The graphs

- **Input to output** (left): each input sample against its output sample.
  - A straight line: the plugin is clean at this level.
  - A line that bends flat at the ends: clipping. A soft bend is soft clipping, a sharp corner is hard clipping.
  - A loop (the line goes up one way and down another): the plugin has memory, or its filters shift the timing.
- **Spectrum** (middle): how loud each frequency is. Grey is the input, orange is the output. New peaks in the output
  that are not in the input are distortion.
- **Scope**: the waveforms over time, input grey and output orange, each scaled to its own peak. Good for seeing
  the shape of the clipping. Square, saw and triangle are mostly for this view.
- **Harmonics** (needs the **Sine** source): a bar for each harmonic (H2, H3, ...), with THD. "Mirrored" are
  harmonics so high that they fold back down into the audio range (aliasing).
- **Levels** (right): input peak, output peak, gain and latency.

![The scope](docs/images/live-scope.png)

---

## 5. Measure mode: the full test

Click **Measure** in the top bar. Measure plays a set of test signals through the plugins, faster than real time, and
measures what comes out. Live sound is silent while it runs. With the same settings it always gives exactly the
same numbers.

### The controls (left column)

| Control | What it does |
|---|---|
| **Sample rate** | The rate the plugins run at while measuring. 48000 Hz is a good default. |
| **Block size** | How many samples the plugins get at a time. It rarely changes the sound; it changes the CPU tab. |
| **More settings...** | **Speed** (fast offline, or real time: some plugins sound different when they run offline), the **step test's** levels and times (Memory tab), and the range of the **level sweeps** (-60 to +6 dBFS by default). |
| **Measure** / **Cancel** | Start measuring, or stop. |
| **Repeat quickly** | Measures only the frequency response, again and again, so you can turn the plugin's knobs and watch the Response tab follow. |
| **Hold as B** / **Clear B** | Keep these results as "B". Then change a knob (or the plugin) and measure again: every graph shows the new results (A) over B, dimmer and dashed. |
| **Show A - B** | With B kept: draw the difference A minus B instead of both. |
| **Save report** | Saves everything in a new folder in `Documents\Inspector reports`. |
| **Show report** | Opens the folder of the last report. |

![A over B: the new results in bright colours, the held ones dimmer and dashed](docs/images/a-b.png)

### What a report holds

A report folder has:

- `report.txt`: every number, the same text as the Numbers tab.
- A PNG picture of every graph.
- CSV files of the data, to open in a spreadsheet.
- The model as a preset for custom-amp, with its IR file, to A/B the model against the real plugin.

---

## 6. The results tabs, one by one

Rest the mouse on a tab for a one-line summary. Many tabs have a choice box at the top for more graphs.

**Words you will see a lot:** "dBFS" is a level (0 is full scale). "dB" is a change of level: +6 dB is twice as
loud in voltage. "Small signal" or "-40 dBFS" means quiet, so the plugin is clean. See [section 8](#8-words-used-in-inspector).

| Tab | What it shows | How to read it |
|---|---|---|
| **Response** | How loud each frequency comes out, with a quiet sweep: the plugin's EQ, its tone. The choice box adds the response to white noise and the "coherence". | A bump at 800 Hz means the plugin boosts the mids there. Coherence near 1 means a filter explains the output; lower means distortion or noise. |
| **Phase** | Phase, group delay (how late each frequency comes out, in ms) and the impulse response. | Flat group delay: every frequency comes out at the same time. |
| **Stereo** | Left and right outputs, and mid (L + R) and side (L - R). | "mono out" means both sides are the same. |
| **CPU** | How much time the plugin needs on this PC, for each block size. | 100% would mean it can only just keep up in real time. |
| **Levels** | The response at each input level: -60, -40, -20, -10 and 0 dBFS. | If the curves change shape as the level goes up, the EQ depends on how hard you play: often a sign of EQ before the clipping. |
| **EQ split** | A guess at the EQ before the clipping and the EQ after it. | It only works when the plugin really clips. |
| **Gain** | The gain at 100 Hz, 1 kHz and 3 kHz for each input level. | Flat: clean. Where it drops by 1 dB is the "1 dB compression point": the plugin starts to squash there. |
| **THD** | Distortion (THD, in %) for each input level. | Where it rises past 1% is about where you start to hear it. |
| **Harmonics** | Each harmonic (H2 to H9) at one frequency and one level (choose them at the top). | Strong even harmonics (H2, H4): asymmetric clipping, often called "warm". Mostly odd (H3, H5): symmetric clipping. |
| **By frequency** | H2 to H7 and THD by input frequency, from sweeps at several levels. | Shows whether low notes or high notes distort more. |
| **Spectra** | Spectra of special tests: two tones (intermodulation), a 5 kHz tone (aliasing), silence (the noise floor), the aliasing sweep and SMPTE IMD. | Peaks that are not harmonics of the input are intermodulation or aliasing: usually unpleasant. |
| **Curve** | Input against output for a 50 Hz sine at 0 dBFS. | Like Live's curve: a straight line is clean, a bend is clipping, a loop is memory. |
| **Memory** | Steps (a level jump up and back down: attack and release times), a soft note after a loud one, and the gate. | A compressor shows a slow drop after the step up. A gate shows where quiet notes get cut. |
| **Model** | A simple model fitted to the measurements: EQ, then a clipping curve, then EQ. Its numbers: clip level, knee (soft to hard) and asymmetry. Also how far the model is from the real plugin. | A small error (around 1 dB or less) means the plugin really is close to "EQ, clip, EQ". A big error means it does more, for example compression or memory. |
| **Numbers** | Every number as text. | The same text goes into `report.txt`. |

![The Response tab](docs/images/measure-response.png)

![The Levels tab: the response at each input level](docs/images/measure-levels.png)

![The Curve tab: a hard clipping test plugin](docs/images/measure-curve.png)

![The Model tab: the fitted clipping curve](docs/images/measure-model.png)

(The empty space above the panel in these pictures is where the plugin's own window shows in the real app.)

---

## 7. How to find out what a plugin does

A simple path for an overdrive or amp plugin:

1. **Its tone.** Response tab: where does it boost or cut?
2. **When it clips.** Gain tab: at what input level does the gain drop 1 dB? THD tab: when does THD pass 1%?
3. **How it clips.** Curve tab: soft or hard corner? Harmonics tab: even or odd harmonics, symmetric or not?
4. **EQ before or after the clipping?** Levels tab: does the shape change with level? EQ split tab: Inspector's
   guess.
5. **Memory.** Memory tab: does the gain change over time after a loud note (compression, "sag", bias shift)? Is
   there a gate?
6. **The summary.** Model tab: if the error is small, the plugin is close to "EQ, clip, EQ" with these numbers.
7. **Compare.** Click **Hold as B**, change one knob, measure again. Each graph shows exactly what that knob does.

---

## 8. Words used in Inspector

| Word | Meaning |
|---|---|
| **dBFS** | A level in decibels, where 0 dBFS is the loudest a digital signal can be. -20 dBFS is quieter. |
| **dB** | A change in level. +6 dB is twice the voltage, -6 dB is half. |
| **Small signal** | A quiet test (here -40 dBFS), so the plugin stays clean and only its EQ shows. |
| **Frequency response** | How loud each frequency comes out compared to how loud it went in. |
| **Fundamental** | The note you play (or the test tone's own frequency). |
| **Harmonics (H2, H3, ...)** | New tones at 2, 3, ... times the fundamental, made by distortion. |
| **THD** | Total harmonic distortion: all the harmonics together, compared to the fundamental, in %. |
| **THD+N** | THD plus the noise. |
| **Clipping** | The output can not go above a limit, so the wave's top is cut off. Soft clipping rounds it, hard clipping cuts it flat. |
| **Knee** | How soft or hard the clipping corner is. |
| **Asymmetry** | The top and the bottom of the wave clip at different levels. This makes even harmonics. |
| **Compression** | The plugin turns loud parts down. The gain drops as the level goes up. |
| **Attack / release** | How fast a compressor turns down after a loud note, and how fast it comes back. |
| **Memory** | The output depends on what came before, not only on the input right now (compression, sag, bias shift, gate). |
| **Gate** | Cuts the sound when it is quieter than a threshold, to stop noise. |
| **Latency** | How many samples later the sound comes out. |
| **Aliasing** | Harmonics too high for the sample rate "fold back" into the audio range as tones that do not belong to the note. Plugins with oversampling have less. |
| **Intermodulation (IMD)** | Two notes together make new tones at their sums and differences. |
| **Phase / group delay** | When each frequency comes out. Group delay is the delay of each frequency, in ms. |
| **Impulse response** | What comes out when one short click goes in. It contains the whole EQ. |
| **Coherence** | 1 means a plain filter explains the output fully. Less means distortion or noise. |
| **Null test (1 - 2)** | Play the same signal through two chains and subtract them. Silence means they are the same. |
| **Bypass** | The sound goes around a plugin, as if it were not there. |
| **Model** | A simple stand-in for the plugin (EQ, clipping curve, EQ) that Inspector fits to the measurements. |

---

## 9. Problems and tips

- **No sound in Live mode (app):** check **Options > Audio/MIDI Settings...** and pick your interface's input.
- **Sound stops when I click Measure:** that is normal. Live sound comes back when measuring is done.
- **My plugin is not in the + Add menu:** use **Browse...** and find its `.vst3` file or folder.
- **The curve shows a loop on a clean plugin:** the plugin reports a wrong latency. Move the **Delay** slider until
  the loop becomes a line.
- **The plugin's own window is not in snapshots or report pictures:** it is a separate Windows window that can not
  be drawn into a picture.
- **The mouse wheel turns a knob instead of scrolling:** the mouse is over the plugin's window. Use the scroll bars.
- **Results look different in real time:** some plugins change their sound when they run offline. Choose a
  real-time speed under **More settings...**.
- **Quick checks while turning knobs:** tick **Repeat quickly**.

---

## 10. Build it yourself

You need Visual Studio Build Tools (C++) and CMake. Then:

```
git clone https://github.com/kuzunlu/inspector.git
cd inspector
git submodule update --init
build.bat
check.bat
```

`build.bat` builds Inspector (VST3 and app), Inspector Test FX (a small test plugin) and the checks.
`check.bat` builds everything and runs every check against Inspector Test FX.
