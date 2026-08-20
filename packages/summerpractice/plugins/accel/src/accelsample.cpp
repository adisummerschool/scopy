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
#include <QtMath>

using namespace scopy::accel;

/*
 * TASK 3 - turn one raw ADC reading into acceleration in g.
 *
 * Per axis: AXIS_CHANNELS[axis] says which two channels it uses, cal.lsbVolts
 * turns a code into volts, cal.zeroGVolts and cal.sensitivity turn volts into g.
 *
 * Watch out: raw.code is unsigned. See STUDENT.md, task 3.
 *
AccelSample scopy::accel::rawToSample(const RawReading &raw, const AccelCalibration &cal)
{
	Q_UNUSED(raw)
	Q_UNUSED(cal)

	AccelSample sample;
	return sample;
} */
AccelSample scopy::accel::rawToSample(const RawReading &raw, const AccelCalibration &cal)
{
    AccelSample sample;
    double voltage[3] = {0.0, 0.0, 0.0};

    for (int i = 0; i < 3; ++i) {
        if (AXIS_IS_DIFFERENTIAL) {
            voltage[i] =
                static_cast<double>(static_cast<qint16>(raw.code[AXIS_CHANNELS[i].plus])) -
                static_cast<double>(static_cast<qint16>(raw.code[AXIS_CHANNELS[i].minus]));
        } else {
            voltage[i] = static_cast<double>(static_cast<qint16>(raw.code[AXIS_CHANNELS[i].plus]));
        }
        voltage[i] *= cal.lsbVolts;
        voltage[i] -= cal.zeroGVolts;
        voltage[i] *= cal.sensitivity * 2.5;
    }

    sample.x = voltage[0];
    sample.y = voltage[1];
    sample.z = voltage[2];
    return sample;
}

/*
 * TASK 6 - work out how the board is tilted, from the gravity vector it measures.
 *
 * Two atan2 calls, converted to degrees. AccelTilt is in degrees; qRadiansToDegrees()
 * from <QtMath> converts. See STUDENT.md, task 6.
 *
AccelTilt scopy::accel::computeTilt(const AccelSample &sample)
{
	Q_UNUSED(sample)

	AccelTilt tilt;
	return tilt;
}
*/

AccelTilt scopy::accel::computeTilt(const AccelSample &sample)
{
    AccelTilt tilt;

    /* roll: rotation about the Y axis, from how gravity splits between Z and X */
    tilt.roll = static_cast<float>(qRadiansToDegrees(std::atan2(sample.x, sample.z)));

    /* pitch: rotation about the X axis, from how gravity splits between Z and Y */
    tilt.pitch = static_cast<float>(qRadiansToDegrees(std::atan2(sample.y, sample.z)));

    return tilt;
}