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

#ifndef ATTRIBUTEREADER_H
#define ATTRIBUTEREADER_H

#include "accelreader.h"

struct iio_device;
struct iio_channel;

namespace scopy::accel {

/*
 * One sample at a time, by reading each channel's "raw" attribute - the same
 * value `cat in_voltage0_raw` prints.
 *
 * This works on any AD5592R, including the stock driver, because it needs no
 * buffer support at all. The price is six separate round-trips per sample, with
 * no guarantee that they describe the same instant - which is why the plots look
 * noisier here than in buffered mode, where one block is one atomic scan.
 *
 * Tasks 1 and 2 live in attributereader.cpp.
 */
class SCOPY_ACCEL_EXPORT AttributeReader : public AccelReader
{
	Q_OBJECT
public:
	explicit AttributeReader(struct iio_device *dev, QObject *parent = nullptr);

	QString label() const override;
	QString unavailableReason() const override;

protected:
	bool acquire() override;

private:
	/* TASK 1 - look up the six ADC channels. */
	bool findChannels();

	/* TASK 2 - read the current ADC code of all six channels. */
	bool readCodes(RawReading &out);

	struct iio_device *m_dev = nullptr;
	struct iio_channel *m_chan[CHANNEL_COUNT] = {nullptr};

	/* What findChannels() answered, asked once at construction. */
	bool m_ready = false;
};

} // namespace scopy::accel

#endif // ATTRIBUTEREADER_H
