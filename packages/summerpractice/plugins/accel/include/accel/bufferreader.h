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

#ifndef BUFFERREADER_H
#define BUFFERREADER_H

#include "accelreader.h"

#include <QMutex>

struct iio_device;
struct iio_channel;
struct iio_buffer;

namespace scopy::accel {

/*
 * Whole blocks at a time, through a real IIO buffer.
 *
 * A buffer gives a contiguous run of samples captured back to back by the device
 * itself, which is the only way to get a time axis that means what it says. It
 * needs a device that exposes scan elements; the stock AD5592R driver is
 * INDIO_DIRECT_MODE only, so use the emulated context in emu-xml/ until the
 * custom driver is ready.
 *
 * Tasks 4 and 5 live in bufferreader.cpp.
 */
class SCOPY_ACCEL_EXPORT BufferReader : public AccelReader
{
	Q_OBJECT
public:
	explicit BufferReader(struct iio_device *dev, QObject *parent = nullptr);
	~BufferReader() override;

	QString label() const override;
	QString unavailableReason() const override;

	/* Extends the base: also cancels a refill that is already blocking. */
	void requestStop() override;

protected:
	bool prepare() override;
	bool acquire() override;
	void cleanup() override;

	/* One refill covers a whole block, not one sample. */
	int intervalMs() const override;

private:
	/* TASK 4 - enable the channels and create the buffer. */
	bool openBuffer();

	/* TASK 5 - refill the buffer and turn it into a block of samples. */
	bool readBlock(AccelBlock &out);

	void closeBuffer();
	bool probeBufferCapable() const;
	void applyBufferTimeout();

	struct iio_device *m_dev = nullptr;
	struct iio_channel *m_chan[CHANNEL_COUNT] = {nullptr};

	/* Guards m_buffer, which the GUI thread touches via iio_buffer_cancel(). */
	mutable QMutex m_bufferMutex;
	struct iio_buffer *m_buffer = nullptr;

	/* How many samples the open buffer was created for. */
	int m_openedBufferSize = 0;

	/* Whether this device has scan elements at all, probed once at construction. */
	bool m_capable = false;
};

} // namespace scopy::accel

#endif // BUFFERREADER_H
