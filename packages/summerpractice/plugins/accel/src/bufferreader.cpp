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

#include "bufferreader.h"

#include <QMutexLocker>

#include <iio.h>

using namespace scopy::accel;

BufferReader::BufferReader(struct iio_device *dev, QObject *parent)
	: AccelReader(parent)
	, m_dev(dev)
{
	m_capable = probeBufferCapable();
	qInfo(CAT_ACCEL_READER) << "buffer reader: device is buffer capable:" << m_capable;
}

BufferReader::~BufferReader() { closeBuffer(); }

QString BufferReader::label() const { return QStringLiteral("IIO buffer"); }

QString BufferReader::unavailableReason() const
{
	if(!m_dev) {
		return QStringLiteral("No IIO device.");
	}
	if(!m_capable) {
		return QStringLiteral("This device has no scan elements - buffered capture is not available. "
				      "Use Attribute read or Demo instead.");
	}
	return QString();
}

/*
 * Given. Called from the GUI thread, so it may only touch an atomic and
 * iio_buffer_cancel(), which libiio explicitly documents as safe to call from
 * another thread - it makes a blocking refill return immediately instead of
 * leaving the worker stuck until the device produces a whole block.
 */
void BufferReader::requestStop()
{
	AccelReader::requestStop();

	QMutexLocker lock(&m_bufferMutex);
	if(m_buffer) {
		iio_buffer_cancel(m_buffer);
	}
}

/* Given: once per run, before the first refill. */
bool BufferReader::prepare()
{
	/* Here rather than in setBufferSize()/setSampleRate() so that it sees the
	 * final value of both, whichever order the menu applied them in. */
	applyBufferTimeout();

	if(!openBuffer()) {
		Q_EMIT error(QStringLiteral("Could not open the IIO buffer. "
					    "Is BufferReader::openBuffer() implemented yet? (task 4)"));
		return false;
	}
	return true;
}

/* Given: one turn of the loop, which for this reader is one whole block. */
bool BufferReader::acquire()
{
	AccelBlock block;
	if(!readBlock(block) || block.isEmpty()) {
		return false;
	}

	pushBlock(block);
	return true;
}

/* Given. */
void BufferReader::cleanup() { closeBuffer(); }

/*
 * Given. A refill covers a whole block, so the loop is paced by the block
 * duration rather than by one sample period.
 */
int BufferReader::intervalMs() const { return qMax(1, qRound(1000.0 * bufferSize() / sampleRate())); }

void BufferReader::closeBuffer()
{
	QMutexLocker lock(&m_bufferMutex);
	if(m_buffer) {
		iio_buffer_destroy(m_buffer);
		m_buffer = nullptr;
		m_openedBufferSize = 0;
	}
}

/*
 * Does this device look like it can do buffered captures?
 *
 * A channel is usable in a buffer only if the kernel gave it a scan element,
 * which libiio reports through iio_channel_is_scan_element(). The stock AD5592R
 * driver registers with INDIO_DIRECT_MODE and never assigns scan_index, so every
 * channel answers false here and the tool knows to grey this source out instead
 * of failing at iio_device_create_buffer() time.
 */
bool BufferReader::probeBufferCapable() const
{
	if(!m_dev) {
		return false;
	}

	unsigned int count = iio_device_get_channels_count(m_dev);
	for(unsigned int i = 0; i < count; i++) {
		struct iio_channel *ch = iio_device_get_channel(m_dev, i);
		if(ch && !iio_channel_is_output(ch) && iio_channel_is_scan_element(ch)) {
			return true;
		}
	}
	return false;
}

/*
 * Give a blocking iio_buffer_refill() enough time to return.
 *
 * A buffered capture takes bufferSize/sampleRate seconds to fill by definition,
 * and the context timeout has to be longer than that or the refill is torn down
 * before the device has finished. libiio's network default is 5 s, which is
 * already too short for the 256 samples at 100 Hz this instrument starts with -
 * on real hardware that is 2.56 s of capture.
 *
 * The margin has to be a factor, not a constant: iiod polls with *half* the
 * timeout the client asked for, so the client value has to clear 2x the block
 * duration before the server side stops giving up early. Measured on a Cora Z7
 * (100 Hz trigger, 12 bytes per sample):
 *
 *   256 samples, 5 s default -> server 2.5 s < 2.56 s block: alternating -110
 *   1024 samples, 20 s       -> server 10 s  < 10.24 s block: alternating -110
 *   1024 samples, 33 s       -> server 16.5 s: refills in 10.33 s, every time
 *
 * The alternation is the tell, and it is worth recognising: the timed-out block
 * keeps filling on the device, so the *next* refill finds it already complete and
 * returns at once. Half the blocks arriving looks like flaky hardware rather than
 * a timeout that is simply too tight.
 *
 * 3x plus 2 s therefore clears the 2x floor with room to spare. Note this sets the
 * timeout on the whole shared context, so it also applies to whatever else is
 * talking to this device - that is the same trade-off the ADC plugin makes in
 * GRTimeSinkComponent::start(), and there is no getter to restore a previous value
 * with.
 */
void BufferReader::applyBufferTimeout()
{
	if(!m_dev) {
		return;
	}

	/* iio_device_get_context() hands back a const pointer, and setting a timeout
	 * is one of the few context operations that mutates it. Casting is what the
	 * API leaves you: there is no non-const accessor from a device. */
	struct iio_context *ctx = const_cast<struct iio_context *>(iio_device_get_context(m_dev));
	if(!ctx) {
		return;
	}

	/*
	 * Careful: sampleRate() is what the *menu* says, and nothing has told the
	 * device about it. A triggered device runs at whatever its trigger is set to -
	 * the Cora Z7 board is paced by tmr0 at 100 Hz - so asking for a faster rate
	 * here shortens the timeout we compute without shortening the block it has to
	 * cover. The 10 s floor is what keeps the default 256-sample case safe either
	 * way; a rate far above the device's own still undershoots, and reading the
	 * real rate off the device (STUDENT.md stretch task 1) is what actually
	 * removes that hazard.
	 */
	const double blockMs = 1000.0 * bufferSize() / sampleRate();
	const unsigned int timeoutMs = static_cast<unsigned int>(qBound(10000.0, 3.0 * blockMs + 2000.0, 600000.0));

	const int ret = iio_context_set_timeout(ctx, timeoutMs);
	if(ret < 0) {
		qWarning(CAT_ACCEL_READER) << "could not set context timeout to" << timeoutMs << "ms, ret" << ret;
	} else {
		qInfo(CAT_ACCEL_READER) << "context timeout" << timeoutMs << "ms for a" << qRound(blockMs) << "ms block";
	}
}

/*
 * TASK 4 - enable the six channels on m_dev and create m_buffer.
 *
 *   struct iio_channel *iio_device_find_channel(const struct iio_device *dev,
 *                                               const char *name, bool output);
 *   void iio_channel_enable(struct iio_channel *chn);
 *   struct iio_buffer *iio_device_create_buffer(const struct iio_device *dev,
 *                                               size_t samples_count, bool cyclic);
 *
 * Take m_bufferMutex while you assign m_buffer, and set m_openedBufferSize.
 * See STUDENT.md, task 4.
 */
bool BufferReader::openBuffer()
{
        if(!m_dev) {return false;}

        const char *names[6] = {
                "voltage0",
                "voltage1",
                "voltage2",
                "voltage3",
                "voltage4",
                "voltage5"
        };

        for(int i = 0; i < 6; ++i) {
                m_chan[i] = iio_device_find_channel(
                        m_dev,
                        names[i],
                        false
                );

                if(!m_chan[i]) {return false;}

                iio_channel_enable(m_chan[i]);
        }

        QMutexLocker lock(&m_bufferMutex);

        m_buffer = iio_device_create_buffer(
                m_dev,
                bufferSize(),
                false
        );

        if(!m_buffer) {return false;}

        m_openedBufferSize = bufferSize();

        return true;
}

/*
 * TASK 5 - refill the buffer and convert it into a block of samples.
 *
 *   ssize_t iio_buffer_refill(struct iio_buffer *buf);
 *   void *iio_buffer_first(const struct iio_buffer *buf, const struct iio_channel *chn);
 *   ptrdiff_t iio_buffer_step(const struct iio_buffer *buf);
 *   void *iio_buffer_end(const struct iio_buffer *buf);
 *   void iio_channel_convert(const struct iio_channel *chn, void *dst, const void *src);
 *
 * The buffer is interleaved, so it cannot be cast to an array. See STUDENT.md,
 * task 5.
 */
bool BufferReader::readBlock(AccelBlock &out)
{
        if(!m_buffer) {return false;}

        ssize_t ret = iio_buffer_refill(m_buffer);

        if(ret < 0) {
                char error[256];
                iio_strerror(ret, error, sizeof(error));
                qWarning() << "Buffer refill failed:" << error;
                return false;
        }

        QVector<quint16> codes[6];

        ptrdiff_t step = iio_buffer_step(m_buffer);
        char *end = static_cast<char *>(iio_buffer_end(m_buffer));

        for(int i = 0; i < 6; ++i) {
                char *ptr = static_cast<char *>(
                        iio_buffer_first(m_buffer, m_chan[i])
                );

                while(ptr < end) {
                        quint16 value = 0;

                        iio_channel_convert(
                                m_chan[i],
                                &value,
                                ptr
                        );

                        codes[i].append(value);

                        ptr += step;
                }
        }

        int sampleCount = codes[0].size();

        for(int i = 1; i < 6; ++i) {
                if(codes[i].size() < sampleCount) {
                        sampleCount = codes[i].size();
                }
        }

        for(int sample = 0; sample < sampleCount; ++sample) {
                RawReading raw;

                for(int channel = 0; channel < 6; ++channel) {
                        raw.code[channel] = codes[channel][sample];
                }

                out.append(rawToSample(raw, calibration()));
        }

        return true;
}

#include "moc_bufferreader.cpp"
