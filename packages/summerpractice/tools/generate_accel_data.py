#!/usr/bin/env python3
#
# Copyright (c) 2026 Analog Devices Inc.
#
# This file is part of Scopy
# (see https://www.github.com/analogdevicesinc/scopy).
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program. If not, see <https://www.gnu.org/licenses/>.

"""Generates emu-xml/accel_data.bin, the sample stream iio-emu serves for
buffered captures.

iio-emu's generic mode takes a second argument of the form

    iio:device0@/absolute/path/to/data.bin

and replays that file as the device's buffer contents, looping when it runs
out. The file is nothing more than the raw scan: for every sample, one value
per enabled channel in scan-index order, in the on-the-wire format declared by
the channel's <scan-element>. Here that is six unsigned 16-bit little-endian
values (12 significant bits), so 12 bytes per sample.

The motion is a slow two-axis tumble with a vibration burst, arranged so the
last sample lines up with the first - the loop is seamless, and the 3D board in
the plugin keeps moving smoothly forever instead of jerking once a cycle.

Regenerate with:

    python3 packages/summerpractice/tools/generate_accel_data.py

INSTRUCTOR NOTE: the students never need to run this. The .bin is committed.
It lives here so the emulated signal is reproducible and so the axis/sign
conventions have exactly one written-down definition.
"""

import math
import os
import struct

# ---------------------------------------------------------------------------
# Must agree with the plugin. See accelsample.h (AXIS_CHANNELS, AccelCalibration)
# and emu-xml/ad5592r_accel.xml (scan format, static raw values).
# ---------------------------------------------------------------------------

CHANNEL_COUNT = 6

# Channel index of the + and - leg of each axis, in X, Y, Z order.
AXIS_CHANNELS = ((0, 1), (2, 3), (4, 5))

VREF = 2.5  # AD5592R internal reference, volts
ADC_BITS = 12
LSB_VOLTS = VREF / (1 << ADC_BITS)  # 610.35 uV
SENSITIVITY = 0.300  # accelerometer output, volts per g
COMMON_MODE_CODE = 1 << (ADC_BITS - 1)  # both legs idle at mid-scale

SAMPLE_RATE = 200.0  # Hz, matches sampling_frequency in the XML
SAMPLE_COUNT = 8000  # 40 s of motion, 96 KB

# Whole numbers of cycles over the file, so it loops without a discontinuity.
PITCH_CYCLES = 2
ROLL_CYCLES = 3
PITCH_AMPLITUDE_DEG = 40.0
ROLL_AMPLITUDE_DEG = 35.0

# A short burst of vibration on top of the tumble, to give the plots and the
# statistics something to measure. Windowed so it fades in and out inside the
# loop rather than clicking at the seam.
BURST_CYCLES = 5
BURST_FREQ_HZ = 27.0
BURST_AMPLITUDE_G = 0.35

OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir, "emu-xml", "accel_data.bin")


def gravity_vector(pitch_rad, roll_rad):
    """The reading of an ideal 3-axis accelerometer at rest, in g.

    Inverse of computeTilt() in accelsample.cpp:
        pitch = atan2(-x, hypot(y, z)),  roll = atan2(y, z)
    """
    x = -math.sin(pitch_rad)
    y = math.sin(roll_rad) * math.cos(pitch_rad)
    z = math.cos(roll_rad) * math.cos(pitch_rad)
    return x, y, z


def g_to_codes(value_g):
    """Split one axis reading into the + and - leg ADC codes.

    The plugin computes  g = ((code_p - code_n) * LSB_VOLTS) / SENSITIVITY,
    so the code difference it needs is  g * SENSITIVITY / LSB_VOLTS. Splitting
    that symmetrically around mid-scale keeps both legs inside 0..4095 and
    models a real differential front end, where the two outputs swing in
    opposite directions about a common-mode level.
    """
    difference = value_g * SENSITIVITY / LSB_VOLTS
    code_p = COMMON_MODE_CODE + difference / 2.0
    code_n = COMMON_MODE_CODE - difference / 2.0

    clamp = lambda c: max(0, min((1 << ADC_BITS) - 1, int(round(c))))
    return clamp(code_p), clamp(code_n)


def main():
    samples = bytearray()
    peak_g = 0.0

    for n in range(SAMPLE_COUNT):
        phase = 2.0 * math.pi * n / SAMPLE_COUNT

        pitch = math.radians(PITCH_AMPLITUDE_DEG) * math.sin(phase * PITCH_CYCLES)
        roll = math.radians(ROLL_AMPLITUDE_DEG) * math.sin(phase * ROLL_CYCLES)
        x, y, z = gravity_vector(pitch, roll)

        # sin(phase * BURST_CYCLES) ** 8 is a narrow bump that touches zero at
        # both ends of the file, so the seam stays quiet.
        envelope = math.sin(phase * BURST_CYCLES) ** 8
        if envelope > 1e-4:
            t = n / SAMPLE_RATE
            burst = BURST_AMPLITUDE_G * envelope * math.sin(2.0 * math.pi * BURST_FREQ_HZ * t)
            x += burst * 0.5
            y += burst * 0.3
            z += burst

        axes = (x, y, z)
        peak_g = max(peak_g, max(abs(v) for v in axes))

        codes = [0] * CHANNEL_COUNT
        for axis, (plus, minus) in enumerate(AXIS_CHANNELS):
            codes[plus], codes[minus] = g_to_codes(axes[axis])

        # "<6H": six unsigned 16-bit little-endian values, one per channel, in
        # scan-index order. This is the interleaving the students' task 4 has
        # to undo with iio_buffer_first/step/end.
        samples += struct.pack("<6H", *codes)

    path = os.path.normpath(OUTPUT)
    with open(path, "wb") as f:
        f.write(samples)

    print("wrote %s" % path)
    print("  %d samples x %d channels x 2 bytes = %d bytes" % (SAMPLE_COUNT, CHANNEL_COUNT, len(samples)))
    print("  %.1f s at %g Hz, peak |axis| = %.2f g" % (SAMPLE_COUNT / SAMPLE_RATE, SAMPLE_RATE, peak_g))


if __name__ == "__main__":
    main()
