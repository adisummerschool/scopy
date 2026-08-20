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

#include "accelsample.h"

using namespace scopy::accel;

/*
 * TASK 3 - turn one raw ADC reading into acceleration in g.
 *
 * Per axis: AXIS_CHANNELS[axis] says which two channels it uses, cal.lsbVolts
 * turns a code into volts, cal.zeroGVolts and cal.sensitivity turn volts into g.
 *
 * Watch out: raw.code is unsigned. See STUDENT.md, task 3.
 */
AccelSample scopy::accel::rawToSample(const RawReading &raw, const AccelCalibration &cal)
{
	AccelSample sample;
	double axes[3];

	for(int i = 0; i < 3; i++) {
		int ch1 = AXIS_CHANNELS[i].plus;
		int ch2 = AXIS_CHANNELS[i].minus;

		double ch1_volts, ch2_volts, volts;
		ch1_volts = (double)raw.code[ch1] * cal.lsbVolts;
		ch2_volts = (double)raw.code[ch2] * cal.lsbVolts;

		if(AXIS_IS_DIFFERENTIAL) {
			volts = ch1_volts - ch2_volts;
		} else {
			volts = ch1_volts;
		}

		axes[i] = (double)((volts - cal.zeroGVolts) * cal.sensitivity * 2.5);
	}
	sample.x = axes[0];
	sample.y = axes[1];
	sample.z = axes[2];
	return sample;
}

/*
 * TASK 6 - work out how the board is tilted, from the gravity vector it measures.
 *
 * Two atan2 calls, converted to degrees. AccelTilt is in degrees; qRadiansToDegrees()
 * from <QtMath> converts. See STUDENT.md, task 6.
 */
AccelTilt scopy::accel::computeTilt(const AccelSample &sample)
{
	double pitch = atan2(-sample.x, sqrt(sample.y*sample.y + sample.z*sample.z));
	double roll = atan2(sample.y, sample.z);

	AccelTilt tilt;
	tilt.pitch = pitch * 180.0f / M_PI;
	tilt.roll = roll * 180.0f / M_PI;
	return tilt;
}
