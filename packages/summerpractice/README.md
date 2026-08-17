# summerpractice

A Scopy package with one plugin, `accel`: an instrument for an analog 3-axis
accelerometer read through an **AD5592R**. It shows a live 3D model of the board's
attitude next to scrolling waveforms of the three axes.

It exists as a **summer-practice exercise**. Six functions are left empty and the
rest of the instrument is complete and wired up, so the plugin builds and runs from
the first minute.

## → [STUDENT.md](STUDENT.md)

The exercise itself: what the plugin is made of, a short tour of the instrument, and
the six tasks with the detail for each.

## The three data sources

Each one is a subclass of `AccelReader` in its own file, complete in itself.

| Source | Class | How it reads |
|--------|-------|--------------|
| `Demo (no hardware)` | `DemoReader` | synthesized; needs no device at all |
| `Attribute read` | `AttributeReader` | one sample at a time, from each channel's `raw` attribute |
| `IIO buffer` | `BufferReader` | whole blocks, through a real IIO buffer |

`Demo` is always complete — it is how you check the toolchain and the UI before
writing anything. The other two are where the tasks are.

## Layout

```
STUDENT.md          the exercise
emu-xml/            emulated device, its recorded motion, Scopy's emulator entry
tools/              install_package.sh, generate_accel_data.py
plugins/accel/      the plugin itself; STUDENT.md's last section is the file map
```

## Building

```sh
cmake -S . -B build -DENABLE_PACKAGE_SUMMERPRACTICE=ON
cmake --build build --target scopy-accel -j$(nproc)
packages/summerpractice/tools/install_package.sh
(cd build && ./scopy)
```

The install step is not optional: building only writes into
`build/packages/summerpractice/`, which Scopy does not read. Re-run it after every
rebuild, and restart Scopy — the package list is read once at startup.

Scopy resolves `SCOPY_STYLE_BUILD_PATH` and `SCOPY_TRANSLATION_BUILD_PATH` as
`./style` and `./translations`, relative to the working directory, so an uninstalled
build has to be launched from the build directory or it comes up unstyled.

[STUDENT.md](STUDENT.md) has the container-based setup (`.devcontainer/`) that the
students use instead of building the dependencies themselves.
