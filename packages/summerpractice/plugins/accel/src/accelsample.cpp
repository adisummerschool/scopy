#include "accelsample.h"
#include <QtMath>
#include <cmath>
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
            static_cast<double>(raw.code[AXIS_CHANNELS[i].plus]) -
            static_cast<double>(raw.code[AXIS_CHANNELS[i].minus]);
    } else {
        voltage[i] = static_cast<double>(raw.code[AXIS_CHANNELS[i].plus]);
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
 */
AccelTilt scopy::accel::computeTilt(const AccelSample &sample)
{
    AccelTilt tilt;

    double pitch_rad = std::atan2(-sample.x, std::sqrt(sample.y * sample.y + sample.z * sample.z));
    double roll_rad = std::atan2(sample.y, sample.z);

    tilt.pitch = qRadiansToDegrees(pitch_rad);
    tilt.roll = qRadiansToDegrees(roll_rad);

    return tilt;
}