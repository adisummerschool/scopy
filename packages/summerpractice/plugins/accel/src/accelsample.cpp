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

AccelSample scopy::accel::rawToSample(const RawReading &raw, const AccelCalibration &cal)
{
        AccelSample sample;
        double voltage[3] = {0.0, 0.0, 0.0};
        for (int i = 0; i < 3; ++i) {
                if (AXIS_IS_DIFFERENTIAL) {
                        voltage[i] =
                                raw.code[AXIS_CHANNELS[i].plus] -
                                raw.code[AXIS_CHANNELS[i].minus];
                } else {
                        voltage[i] = raw.code[AXIS_CHANNELS[i].plus];
                }
                voltage[i] *= cal.lsbVolts;
                voltage[i] -= cal.zeroGVolts;
                voltage[i] *= (cal.sensitivity * 2.5);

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
 */
AccelTilt scopy::accel::computeTilt(const AccelSample &sample)
{
        AccelTilt tilt;

        double pitch = atan2(
                -sample.x,
                sqrt(sample.y * sample.y + sample.z * sample.z)
        );

        double roll = atan2(
                sample.y,
                sample.z
        );

        tilt.pitch = qRadiansToDegrees(pitch);
        tilt.roll = qRadiansToDegrees(roll);

        return tilt;
}
