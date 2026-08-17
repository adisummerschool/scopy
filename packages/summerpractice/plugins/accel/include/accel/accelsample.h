/*
 * Copyright (c) 2026 Analog Devices Inc.
 *
 * This file is part of Scopy
 * (see https://www.github.com/analogdevicesinc/scopy).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

#ifndef ACCELSAMPLE_H
#define ACCELSAMPLE_H

#include "scopy-accel_export.h"

#include <QMetaType>
#include <QVector>
#include <cmath>

/*
 * The data types the whole plugin passes around, and the two pure-arithmetic
 * functions that convert between them. Nothing here knows about libiio.
 */

namespace scopy::accel {

/* The accelerometer has three axes. */
static constexpr int AXIS_COUNT = 3;

/* The board routes six AD5592R ADC channels to the sensor: a positive and a
 * negative tap for each of the three axes. */
static constexpr int CHANNEL_COUNT = 6;

/*
 * Which ADC channel carries which half of which axis. The driver exposes
 * in_voltage0..in_voltage5 and has no idea that pairs of them belong together -
 * that mapping is the application's business, and it lives here.
 *
 * If a board turns out to be wired as six independent single-ended outputs,
 * set AXIS_IS_DIFFERENTIAL to false and only the "plus" entries are used.
 */
struct AxisChannels
{
	int plus;
	int minus;
};

static constexpr AxisChannels AXIS_CHANNELS[AXIS_COUNT] = {
	{0, 1}, /* X = in_voltage0 - in_voltage1 */
	{2, 3}, /* Y = in_voltage2 - in_voltage3 */
	{4, 5}, /* Z = in_voltage4 - in_voltage5 */
};

static constexpr bool AXIS_IS_DIFFERENTIAL = true;

/* One raw acquisition: the ADC code of every channel, exactly as the device
 * reported it. Nothing scaled, nothing interpreted. */
struct RawReading
{
	quint16 code[CHANNEL_COUNT] = {0, 0, 0, 0, 0, 0};
};

/*
 * Everything needed to turn ADC codes into acceleration in g. These are
 * properties of the board and of the sensor's datasheet, not of a session, so
 * nothing at run time edits them - if a board needs different ones, change the
 * defaults here.
 */
struct AccelCalibration
{
	double lsbVolts = 2.5 / 4096.0; /* volts per ADC code (12-bit, 2.5 V ref) */
	double zeroGVolts = 0.0;	/* differential voltage measured at 0 g */
	double sensitivity = 0.300;	/* volts per g, from the sensor datasheet */
};

/* One converted reading, in g. 1 g == 9.80665 m/s^2. */
struct AccelSample
{
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;

	float magnitude() const { return std::sqrt(x * x + y * y + z * z); }
};

/*
 * Board orientation in degrees, derived from the measured gravity vector.
 *
 * These two numbers are what the 3D view prints in its readout. They are not
 * what tilts the board - OrientationWidget rotates it straight from the measured
 * vector, which needs no angles at all. Angles are for humans.
 */
struct AccelTilt
{
	float pitch = 0.0f; /* rotation about the X axis */
	float roll = 0.0f;  /* rotation about the Y axis */
};

/*
 * A block of consecutive samples. Two things in the plugin are one of these: a
 * batch of freshly acquired samples on its way out of a reader, and the rolling
 * window AccelPlayback hands to the plots. Each axis is a separate contiguous
 * array because that is what QwtPlotCurve wants.
 */
struct AccelBlock
{
	QVector<float> x;
	QVector<float> y;
	QVector<float> z;

	/* Rate the samples in this block left the reader at, which is not always
	 * the rate they were read at - see AccelReader::outputSampleRate(). */
	double sampleRate = 0.0;

	int size() const { return x.size(); }
	bool isEmpty() const { return x.isEmpty(); }

	AccelSample last() const
	{
		AccelSample s;
		if(!x.isEmpty()) {
			s.x = x.last();
			s.y = y.last();
			s.z = z.last();
		}
		return s;
	}

	void clear()
	{
		x.clear();
		y.clear();
		z.clear();
	}

	void reserve(int n)
	{
		x.reserve(n);
		y.reserve(n);
		z.reserve(n);
	}

	void append(const AccelSample &s)
	{
		x.append(s.x);
		y.append(s.y);
		z.append(s.z);
	}

	/* count samples of other, starting at from. Clamped, so asking for more than
	 * other has appends what it has instead of reading past the end. */
	void append(const AccelBlock &other, int from, int count)
	{
		const int n = qBound(0, count, other.size() - from);
		if(n <= 0) {
			return;
		}

		reserve(size() + n);
		for(int i = from; i < from + n; i++) {
			x.append(other.x.at(i));
			y.append(other.y.at(i));
			z.append(other.z.at(i));
		}
	}

	void append(const AccelBlock &other) { append(other, 0, other.size()); }

	/*
	 * Drop the oldest n samples. One erase per axis rather than one per sample,
	 * which is the difference between O(n) and O(n * size) when a whole block is
	 * trimmed at once - and a rolling window trims on every single update.
	 */
	void trimFront(int n)
	{
		const int drop = qBound(0, n, size());
		if(drop <= 0) {
			return;
		}

		x.erase(x.begin(), x.begin() + drop);
		y.erase(y.begin(), y.begin() + drop);
		z.erase(z.begin(), z.begin() + drop);
	}

	/* Keep at most the newest n samples. */
	void trimToSize(int n) { trimFront(size() - n); }
};

/* TASK 3 - ADC codes to acceleration in g. Implemented in accelsample.cpp. */
SCOPY_ACCEL_EXPORT AccelSample rawToSample(const RawReading &raw, const AccelCalibration &cal);

/* TASK 6 - acceleration vector to pitch and roll. Implemented in accelsample.cpp. */
SCOPY_ACCEL_EXPORT AccelTilt computeTilt(const AccelSample &sample);

} // namespace scopy::accel

Q_DECLARE_METATYPE(scopy::accel::AccelSample)
Q_DECLARE_METATYPE(scopy::accel::AccelBlock)
Q_DECLARE_METATYPE(scopy::accel::AccelCalibration)

#endif // ACCELSAMPLE_H
