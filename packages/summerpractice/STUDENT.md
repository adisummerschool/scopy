# Summer practice: an accelerometer instrument for Scopy

You are going to finish a Scopy plugin that reads your 3-axis accelerometer over
IIO and shows what the board is doing — a live 3D model of its attitude next to
scrolling waveforms of the three axes.

Everything except **six functions** is written. The plugin builds and runs today:
pick the *Demo* data source and the whole instrument works on synthetic data. Your
job is to replace the demo with real IIO reads.

## The shape of it

The plugin can get its numbers three ways, and each way is one class you can read
top to bottom:

```
                                                        ┌──────────────────┐
    AccelReader                            newestSample │ 3D orientation   │
    ├── DemoReader                        ────────────► └──────────────────┘
    ├── AttributeReader   samplesReady   ╱
    └── BufferReader     ──────────────► AccelPlayback
        (worker thread)                  ╲              ┌──────────────────┐
                                          windowChanged │ time plots       │
                                         ────────────►  └──────────────────┘
                                          (GUI thread)
```

`AccelReader` is the shared base and is already written: it owns the paced loop,
the averaging, and how a run stops. A reader adds exactly one thing — where the
numbers come from.

`AccelPlayback` stands between the readers and the views. A buffered read is all
or nothing: ask for 256 samples at 100 Hz and libiio hands over all 256 at once,
2.56 seconds later, so drawing them as they arrive is one repaint every 2.56 s. A
reader therefore emits only the samples it *just* acquired, and the playback queues
them and pays them out at the rate they were recorded at — which is what turns one
block into two and a half seconds of motion.

| Class | File | State |
|-------|------|-------|
| `DemoReader` | `src/demoreader.cpp` | complete, no hardware needed |
| `AttributeReader` | `src/attributereader.cpp` | **tasks 1 and 2** |
| `BufferReader` | `src/bufferreader.cpp` | **tasks 4 and 5** |
| — | `src/accelsample.cpp` | **tasks 3 and 6**, the pure maths |

---

## 1. Build and run

Nothing gets installed on your laptop except Docker and VS Code. Everything Scopy
needs in order to compile — Qt 5.15.2, libiio, gnuradio, qwt, KDDockWidgets, and
`iio-emu` itself — is already built inside a container image, the same one Scopy's
Ubuntu CI uses. You open this repository *in* that container and work there; the
source stays on your own disk. The container is described by
`.devcontainer/Dockerfile` and `.devcontainer/devcontainer.json`.

### What your laptop needs

| | |
|---|---|
| **Linux** | Docker Engine, VS Code, and the **Dev Containers** extension. |
| **Windows** | WSL2 with Ubuntu, Docker inside that Ubuntu, and VS Code with the **WSL** *and* **Dev Containers** extensions. Clone into the WSL filesystem (`~/scopy`, not `/mnt/c`) and open the folder through *WSL: Ubuntu* **before** reopening it in the container: the window Scopy draws goes to WSLg's X server, whose socket exists inside the distro and not in Windows. |
| **macOS** | Not usable for this — there is no X11 socket to hand to the container. Use a Linux machine. |

Budget about 1 GB of download for the image, 5 GB of disk once unpacked, and 1 GB
more for the build.

Open the folder in VS Code and accept **Reopen in Container**. When it comes back up
you have `cmake`, `g++`, `gdb`, `clangd` and `iio-emu` on `PATH`, Qt at
`/opt/Qt/5.15.2/gcc_64`, and this repository at `/workspaces/scopy` — still your own
working copy, so edits and git work from either side.

Check the display first, before spending twenty minutes on a build. Qt Designer is
in the image and needs nothing from Scopy:

```sh
designer          # a window should open on your desktop; close it again
```

### Build, install, run

```sh
# Configure once. Scopy ships ~20 packages of plugins; this exercise needs one.
cmake -S . -B build -DDISABLE_ALL_PACKAGES=ON -DENABLE_PACKAGE_SUMMERPRACTICE=ON

# Build Scopy and the plugin.
cmake --build build -j$(nproc)

# Run it once and quit: this is what creates ~/.config/ADI/Scopy-v2, which the
# next command needs. Start it from build/ and nowhere else - Scopy looks for its
# stylesheets and translations in ./style and ./translations, relative to the
# directory you launch it from.
(cd build && ./scopy)

# Copy the built package into the directory Scopy actually reads packages from.
packages/summerpractice/tools/install_package.sh
```

From then on, the whole edit-run cycle is three lines:

```sh
cmake --build build --target scopy-accel -j$(nproc)   # rebuild the plugin
packages/summerpractice/tools/install_package.sh      # reinstall it
(cd build && ./scopy)                                 # restart Scopy
```

There is no reloading a plugin into a running Scopy — the package list is read once,
at startup — so quitting and restarting is part of the loop.

### Point it at the emulated board

You do not need hardware for any of the six tasks. On Scopy's home page choose
**Add device**, and in the emulator section:

- **Device** → `ad5592r-accel`, which fills in **XML**, **Rx/Tx**, **Port** (30431)
  and **URI** (`ip:127.0.0.1`) from the package's `emu_setup.json`.
- **Enable** starts `iio-emu`. Then **Verify**, then **ADD DEVICE**, then connect.

The device announces itself as `ad5592r` with six input channels, `voltage0` …
`voltage5` — the six that task 1 goes looking for.

A real board changes none of the above except where the context comes from: the
container shares your laptop's network, so a board reachable over the network is
reachable from in here. One on USB has to be handed in explicitly — ask.

### When something is wrong

- **Unstyled window, hundreds of `Failed to set style`** — you started Scopy from
  somewhere other than `build/`.
- **No window at all, `could not connect to display`** — `DISPLAY` was empty on the
  host when the container started. Fix it there and rebuild the container; on
  Windows, check that you went through WSL first.
- **`Authorization required, but no authorization protocol specified`** — your X
  server refused the container. `devcontainer.json` runs `xhost` on the host to
  prevent this; install `x11-xserver-utils` there if it is missing.
- **Every axis reads exactly `0.000 g`, or the motion stops partway through** —
  `iio-emu` *consumes* `accel_data.bin` as it serves it and does not start over.
  Re-run `install_package.sh`; restoring the recording is what it does.
- **`iio-emu` will not start, or Scopy reports `READ LINE: -32`** — a leftover
  `iio-emu` is still holding port 30431. `pkill iio-emu`, then **Enable** again.
- **Connected, but no Accel instrument** — you skipped `install_package.sh`, or ran
  it without restarting Scopy.
- **`Can't find iio-emu in the system!`** — you are running Scopy on the host rather
  than in the container.

---

## 2. Look around first

In the settings menu (the gear button):

- **Data source** — `Demo (no hardware)` needs no device at all. Start here, press
  **Run**, and watch the board tumble. That is the instrument working; everything
  you write from here on replaces the demo signal with a real one.
- **Sample rate** — how fast. Where the device exposes `sampling_frequency` this is
  bound to the real attribute, so changing it configures the hardware and not just
  this plugin's timer.
- **Buffer size** — how much the reader asks the device for per block, and so how
  responsive the instrument is: a refill returns nothing until the whole block is
  captured, so nothing is drawn for `Buffer size / Sample rate` seconds. Also
  exactly how much a single shot captures.
- **Plot size** — how much history the plots keep. Display only; it costs nothing.
- **Averaging** — how many readings go into one output sample. It divides a spike's
  contribution by N, and costs you rate: the output rate is the sample rate divided
  by N. No effect on `IIO buffer`, where a block is already one atomic scan.
- **Device attributes** — everything the device itself exposes, read straight from
  the context. Nothing here is needed to make the instrument work.
- **View** — floor grid, shadow, motion trail, and the plots' **Y min** / **Y max**
  in g. Worth reaching for early: the default ±2 g fits a board at rest, where
  whichever axis points down reads 1 g, but a shake takes that axis past 2 g and it
  simply disappears off the top of the plot. Widen the range before concluding your
  conversion is wrong.

Drag in the 3D view to orbit, scroll to zoom, double-click to reset.

Notice that **`Attribute read` is greyed out**, with a tooltip saying so. That is
not a bug: each reader is asked whether it can run, and `AttributeReader` answers by
looking at whether the six channels were found — which is task 1, so right now the
answer is no.

`IIO buffer` is *not* greyed out, because nothing can tell in advance that your
`openBuffer()` is still empty. Select it, press **Run**, and you get an error in the
status bar naming task 4. That is the expected behaviour of an unwritten task, not a
crash.

---

## 3. The six tasks

| # | Function | File |
|---|----------|------|
| 1 | `AttributeReader::findChannels()` | `src/attributereader.cpp` |
| 2 | `AttributeReader::readCodes()` | `src/attributereader.cpp` |
| 3 | `rawToSample()` | `src/accelsample.cpp` |
| 4 | `BufferReader::openBuffer()` | `src/bufferreader.cpp` |
| 5 | `BufferReader::readBlock()` | `src/bufferreader.cpp` |
| 6 | `computeTilt()` | `src/accelsample.cpp` |

Do them in order — each one makes something visibly work. Everything a task needs
is reachable from inside the file it lives in; if you find yourself wanting to
change another file to make one work, you have misunderstood the task, so ask.

---

### Task 1 — `AttributeReader::findChannels()`

Find the six ADC channels on the device and store them in `m_chan[0..5]`.

The device pointer is `m_dev`, and it may be null when Scopy connected to something
that is not our board — check that first and return `false`. The channels are the
ones libiio calls `voltage0` … `voltage5`, and they are inputs, not outputs.

Return `true` only if all six were found: the tool uses that to decide whether this
data source is selectable at all.

One trap worth naming, because the compiler will not: the `QByteArray` holding the
channel name has to still be alive while libiio reads the bytes, so give it a name
rather than passing a temporary.

**You will see:** `Attribute read` stops being greyed out in the *Data source*
combo. Running it will not produce anything useful yet — that is task 2.

---

### Task 2 — `AttributeReader::readCodes()`

Read one sample: the current ADC code of all six channels, out of each channel's
`raw` attribute — the same value you would get from `cat in_voltage0_raw`.

For each of the six channels in `m_chan`, read `"raw"` and store it into
`out.code[i]`. Read it as an integer rather than a double; it is an integer code,
and going through text-formatted floating point buys you nothing. Cast to `quint16`
when you store it.

If any read fails, return `false` immediately — half a sample is worse than no
sample. Return `true` when all six succeeded.

Do **not** try to validate the codes or re-read suspicious ones. This function reads
and reports; deciding what to do about a bad reading is not its job.

**You will see:** the instrument reads the device, but every axis stays at
`0.000 g` — nothing is converting codes to g yet. That is task 3.

---

### Task 3 — `rawToSample()`

Turn one raw ADC reading into acceleration in g.

What you get:

| | |
|---|---|
| `raw.code[0..5]` | the six 12-bit ADC codes |
| `cal.lsbVolts` | how many volts one ADC code is worth |
| `cal.zeroGVolts` | the differential voltage the sensor outputs at 0 g |
| `cal.sensitivity` | how many volts the sensor output moves per g |

What to do, for each of the three axes:

1. Look up which two channels belong to this axis in `AXIS_CHANNELS[axis]`.
   `AXIS_CHANNELS[0]` is X, `[1]` is Y, `[2]` is Z.
2. Convert both codes to volts by multiplying by `cal.lsbVolts`.
3. Combine them into one axis voltage. When `AXIS_IS_DIFFERENTIAL` is true the axis
   voltage is `(plus - minus)`; otherwise it is just the plus tap.
4. Subtract `cal.zeroGVolts`, then divide by `cal.sensitivity` to get g.

Watch out: `raw.code` is `quint16` (unsigned). If you subtract two of them directly
the arithmetic is unsigned and negative results wrap around to huge positive
numbers. **Convert to `double` before subtracting.**

Use the three calibration numbers you are handed rather than writing `2.5 / 4096`
into your own code. Hardcoding works and reads as correct, but it ties your
conversion to one board's reference voltage, and the next board's is different. The
defaults live with `AccelCalibration` in `accelsample.h`.

**You will see:** switch to `Attribute read` and press **Run**, and the three
waveforms move. **An accelerometer at rest always measures exactly 1 g**, and that
is the single most useful check you have: if the magnitude in the statistics strip
is 0.5 or 30, your conversion or your calibration numbers are wrong, and no amount
of staring at the 3D view will tell you which.

> The 3D board tilts as soon as task 3 is right, because `OrientationWidget`
> rotates it straight from the measured vector rather than from your pitch and roll
> — but the `pitch` and `roll` numbers in the corner stay at `+0.0 deg` until task
> 6. Watch the **waveforms** to check task 3.

---

### Task 4 — `BufferReader::openBuffer()`

Enable the six channels and create the IIO buffer they will be captured into.

This runs once per **Run**, before the first refill, so you need no "already open?"
guard — `BufferReader::cleanup()` closes it again when the run ends.

Two steps. First look the channels up — the same lookup as task 1, into this
class's own `m_chan[]` — and **enable** each one. A channel that is not enabled does
not appear in the buffer, and enabling has to happen *before* the buffer is created;
if you forget, buffer creation fails outright rather than handing you an empty
buffer, because a scan with no channels in it is not a thing the kernel will
allocate.

Then create the buffer, `bufferSize()` samples, non-cyclic. Take `m_bufferMutex`
while you assign `m_buffer`, because `requestStop()` reads it from the GUI thread.
Set `m_openedBufferSize` too — task 5 uses it. Return `false` if creation failed.

**You will see:** `IIO buffer` stops reporting *"Could not open the IIO buffer"*. It
will then report a *refill* failure instead, because that is task 5.

---

### Task 5 — `BufferReader::readBlock()`

Fill the buffer and turn it into a block of samples. This is the interesting one:
attribute reads give you one sample whenever you ask, while a buffer gives you a
contiguous run captured back-to-back by the device itself, which is the only way to
get a trustworthy time axis.

**1. Fill it.** The refill call blocks until the block is complete, and a negative
return means failure. Note that a stop request shows up here as `-EBADF` or
`-ECANCELED`, because `requestStop()` cancelled the buffer; returning `false` on any
negative value is fine, since the loop is stopping anyway. Print the reason with
`iio_strerror()` while you are here — you will want it.

**2. Walk the samples.** The buffer is **interleaved** — all six channels for sample
0, then all six for sample 1, and so on — so you cannot cast it to an array. Walk
one channel at a time, from its first position to the end of the buffer in steps of
one scan, and convert each on-the-wire value into host format with
`iio_channel_convert()`.

**Do not dereference the pointer directly.** It will even appear to work here, and
it is the difference between code that works on one device and code that works on
any device: the conversion is what handles endianness, shifting and sign extension.

**3. Assemble.** You now have six arrays of ADC codes. Build a `RawReading` per
sample index, hand each to `rawToSample()` — the function from task 3 — and
`out.append()` the result. Collecting the six channels into a
`QVector<quint16> codes[CHANNEL_COUNT]` first keeps the demux and the conversion
separate and is much easier to debug; take the **shortest** channel's length as the
sample count so a short block can never read past the end of another array.

**You will see:** the board actually moves, and the time axis on the plots means
something for the first time, because the samples were captured back-to-back by the
device rather than one at a time by your code — 256 samples at 100 Hz is a 2.560 s
span.

---

### Task 6 — `computeTilt()`

Work out how the board is tilted, from the gravity vector it measures.

When the board sits still the only acceleration it feels is gravity, so the
`(x, y, z)` vector points "down" in the board's own frame. Recovering the tilt from
that vector is two `atan2` calls:

```
pitch = atan2(-x, sqrt(y*y + z*z))     rotation about the X axis
roll  = atan2(y, z)                    rotation about the Y axis
```

Both come out in radians and `AccelTilt` is in degrees, so multiply by `180 / M_PI`
or use `qRadiansToDegrees()` from `<QtMath>`.

Note the minus sign on `x` and the `sqrt` on the pitch line: pitch is measured
against the *whole* remaining vector, not just `z`, which is what keeps it well
behaved when the board is stood on its edge.

**You will see:** the `pitch` and `roll` readouts come alive — flat on the table
gives pitch ≈ 0 and roll ≈ 0.

You have a second, better check available. The 3D board is already moving, because
`OrientationWidget` rotates it straight from the measured vector without going
through angles at all (`QQuaternion::rotationTo` — worth a look). So the board on
screen is independent of anything you write here: when your two numbers disagree
with the attitude you can see, **the numbers are the ones that are wrong**. Swap the
`atan2` arguments on purpose once and watch them part company.

---

## 4. Stretch tasks

If you finish early, pick whichever of these sounds interesting. They are roughly
in order of effort, and none of them are needed for the plugin to be complete.

1. **Read the real sample rate off the device.**
   `BufferReader::applyBufferTimeout()` computes its timeout from what the *menu*
   says the sample rate is, and nothing has told the device about that number. A
   triggered board runs at whatever its trigger is set to, so asking for a faster
   rate shortens the timeout without shortening the block it has to cover. Read
   `sampling_frequency` from the device (or its trigger) instead, and note which of
   the two you had to ask. The **Sample rate** control is worth reading first, as an
   example of the shape this takes in Scopy: an `IIOWidget` built by
   `IIOWidgetBuilder` in `AccelTool::buildAcquisitionSection()`, doing its I/O on
   the connection's command queue rather than on the GUI thread.

2. **A median instead of a mean.** The **Averaging** control takes the mean of N
   readings, which divides a spike by N. A median of the same N would *reject* it
   outright — the right tool for outliers, as opposed to noise. Change the
   accumulator in `AccelReader::pushSample()` to keep the N readings and take the
   middle one per channel, and compare the two on the same board. Then work out what
   neither of them can fix.

3. **A magnitude curve.** Add a fourth plot channel showing `sqrt(x² + y² + z²)`. It
   should sit flat at 1 g while the board is merely tilting and spike when it is
   shaken — a much clearer "is my conversion right" indicator than three separate
   curves. See `AccelPlotView::buildPlot()` for how a channel is added.

4. **A fourth reader.** The three readers all derive from `AccelReader` and override
   `acquire()`. Add one of your own — replay from a file you recorded, say, or a
   second synthetic source with a different motion — and see how little it takes:
   one header, one source file, and one line in `AccelTool::setupWorker()`. If it
   takes more than that, something in the base class is in the wrong place, and
   saying which is a better answer than the code.

5. **Zero-g calibration from a measurement.** Add a "Calibrate" button that averages
   a couple of seconds of samples with the board lying flat, and works out the real
   zero-g level and the real sensitivity from it (flat means Z reads +1 g and X and Y
   read 0 g — that is three equations). This is what you would actually do with real
   hardware, where the datasheet numbers are only a starting point.

6. **A high-pass "shake" detector.** Subtract a slow moving average from each axis to
   remove gravity, leaving only dynamic acceleration. Show the result as a level bar,
   or flash something when it crosses a threshold. The interesting part is picking the
   averaging window: too short and it eats real motion, too long and gravity leaks
   through when you tilt the board.

---

## 5. Where things are

```
plugins/accel/
├── include/accel/
│   ├── accelsample.h         data types, AXIS_CHANNELS, tasks 3 and 6
│   ├── accelreader.h         the shared base: loop, averaging, stopping
│   ├── demoreader.h
│   ├── attributereader.h
│   ├── bufferreader.h
│   ├── accelplayback.h       pays acquired samples out at their own rate
│   ├── acceltool.h           the instrument
│   ├── accelplotview.h       the time plots
│   └── orientationwidget.h   the 3D view
└── src/
    ├── accelsample.cpp       ← tasks 3 and 6
    ├── accelreader.cpp       the paced loop, shared by all three readers
    ├── demoreader.cpp        synthetic source, complete
    ├── attributereader.cpp   ← tasks 1 and 2
    ├── bufferreader.cpp      ← tasks 4 and 5
    ├── accelplayback.cpp     the queue, the rolling window, the frame timer
    ├── acceltool.cpp         UI, threading, run/single logic
    ├── accelplotview.cpp     Qwt plots and statistics
    ├── orientationwidget.cpp the 3D renderer, hand-rolled QPainter
    └── accel.cpp             plugin entry point
```

Four files are worth reading even though you do not have to touch them.

`accelreader.cpp` is the loop your code is called from — one `QTimer::singleShot`
chain, the averaging accumulator, and how a stop request gets from the GUI thread
into a worker that may be blocked inside libiio. It is short, and it tells you
exactly what `acquire()` is expected to do.

`accelplayback.cpp` is the other half of that: the queue of samples received but not
yet shown, the rolling window the plots draw, and the frame timer that moves samples
from one to the other.

`acceltool.cpp` is how a Scopy instrument is put together — `ToolTemplate`, the
settings menu, and the worker thread.

`orientationwidget.cpp` draws the 3D board with nothing but `QPainter`, `QMatrix4x4`
and a depth sort. No OpenGL, no Qt3D, no extra dependencies — about 600 lines for a
perspective camera, Lambert shading, a projected shadow and a motion trail. If you
have never seen a software renderer, this is a small one.
