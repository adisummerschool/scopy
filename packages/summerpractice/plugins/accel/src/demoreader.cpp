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

#include "demoreader.h"

#include <QRandomGenerator>
#include <QtMath>

#include <cmath>

using namespace scopy::accel;

DemoReader::DemoReader(QObject *parent)
	: AccelReader(parent)
{
}

QString DemoReader::label() const { return QStringLiteral("Demo (no hardware)"); }

bool DemoReader::acquire()
{
	pushSample(synthesize());
	return true;
}

/*
 * A believable accelerometer signal with no hardware attached.
 *
 * It sweeps the board through a slow tilt, adds a little noise so the plots do
 * not look synthetic, and every few seconds injects a short vibration burst so
 * there is something interesting to measure. The result is a unit-length gravity
 * vector, which is exactly what a real sensor reports when it is not being shaken.
 */
AccelSample DemoReader::synthesize()
{
	/* One full tilt cycle every four seconds, whatever the sample rate is. */
	m_phase += 2.0 * M_PI / (sampleRate() * 4.0);
	if(m_phase > 2.0 * M_PI) {
		m_phase -= 2.0 * M_PI;
	}

	/* Two different periods, so the board does not just rock along one line. */
	const double pitch = qDegreesToRadians(35.0) * std::sin(m_phase);
	const double roll = qDegreesToRadians(35.0) * std::sin(m_phase * 0.7);

	AccelSample s;
	s.x = static_cast<float>(-std::sin(pitch));
	s.y = static_cast<float>(std::sin(roll) * std::cos(pitch));
	s.z = static_cast<float>(std::cos(roll) * std::cos(pitch));

	/* A vibration burst during the last quarter of every cycle. */
	if(m_phase > 1.5 * M_PI) {
		const double burst = 0.08 * std::sin(m_phase * 220.0);
		s.z += static_cast<float>(burst);
		s.x += static_cast<float>(burst * 0.4);
	}

	auto noise = [] { return static_cast<float>((QRandomGenerator::global()->generateDouble() - 0.5) * 0.01); };
	s.x += noise();
	s.y += noise();
	s.z += noise();

	return s;
}

#include "moc_demoreader.cpp"
