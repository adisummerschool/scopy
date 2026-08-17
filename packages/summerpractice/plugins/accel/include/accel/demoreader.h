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

#ifndef DEMOREADER_H
#define DEMOREADER_H

#include "accelreader.h"

namespace scopy::accel {

/*
 * Synthesized data, no hardware. Always available and always complete, so the
 * whole instrument can be explored - and the build can be proved to work -
 * before a single line of IIO code exists.
 *
 * There is nothing to implement here. Read it if you want to see what the rest
 * of the plugin expects a reader to do; it is the shortest possible example.
 */
class SCOPY_ACCEL_EXPORT DemoReader : public AccelReader
{
	Q_OBJECT
public:
	explicit DemoReader(QObject *parent = nullptr);

	QString label() const override;

protected:
	bool acquire() override;

private:
	AccelSample synthesize();

	/* Where in the tilt cycle the demo currently is. */
	double m_phase = 0.0;
};

} // namespace scopy::accel

#endif // DEMOREADER_H
