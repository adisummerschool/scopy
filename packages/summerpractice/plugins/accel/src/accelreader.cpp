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

#include "accelreader.h"

#include <QElapsedTimer>
#include <QTimer>

Q_LOGGING_CATEGORY(CAT_ACCEL_READER, "AccelReader")

using namespace scopy::accel;

AccelReader::AccelReader(QObject *parent)
	: QObject(parent)
{
}

AccelReader::~AccelReader() { m_running = false; }

QString AccelReader::unavailableReason() const { return QString(); }

void AccelReader::requestStop() { m_running = false; }

void AccelReader::setRunStyle(int style) { m_runStyle = static_cast<RunStyle>(style); }

void AccelReader::setBufferSize(int samples) { m_bufferSize = qMax(1, samples); }

void AccelReader::setSampleRate(double hz) { m_sampleRate = qMax(0.1, hz); }

void AccelReader::setAveraging(int count)
{
	m_averaging = qMax(1, count);

	/* A window that was half full under the old factor must not be finished
	 * under the new one - the result would be an average of the wrong N. */
	resetAveraging();
}

void AccelReader::resetAveraging()
{
	for(int i = 0; i < AXIS_COUNT; i++) {
		m_accum[i] = 0.0;
	}
	m_accumCount = 0;
}

double AccelReader::outputSampleRate() const
{
	return m_averaging > 1 ? m_sampleRate / m_averaging : m_sampleRate;
}

int AccelReader::intervalMs() const { return qMax(1, qRound(1000.0 / m_sampleRate)); }

void AccelReader::start()
{
	if(m_running) {
		return;
	}

	/* Ask the reader whether it can run here at all, before anything is set up.
	 * AccelTool greys out the sources that answer no, so this is the belt to that
	 * braces - it also covers a source that became unusable after the menu was
	 * built. */
	const QString reason = unavailableReason();
	if(!reason.isEmpty()) {
		Q_EMIT error(reason);
		Q_EMIT finished();
		return;
	}

	m_pending.clear();
	m_pending.sampleRate = outputSampleRate();
	m_producedCount = 0;
	m_consecutiveFailures = 0;
	resetAveraging();
	m_running = true;

	if(!prepare()) {
		/* prepare() has emitted its own error, which says more than anything
		 * this class could say from here. */
		finish();
		return;
	}

	/* Queued rather than called: the first read then happens from the worker's
	 * event loop like every other one, so a stop request that arrives in between
	 * is still processed. */
	QMetaObject::invokeMethod(this, "step", Qt::QueuedConnection);
}

/*
 * One turn of the loop. Every source goes through here, whether it produces one
 * sample or a whole block, and whether it paces itself or has to be paced.
 */
void AccelReader::step()
{
	if(!m_running) {
		/* Either requestStop() was called while this step was pending, or the
		 * run ended on its own. Either way this is where a run finishes. */
		finish();
		return;
	}

	QElapsedTimer clock;
	clock.start();

	/* Whatever the last turn produced has already been emitted. Clearing here
	 * rather than after the emission keeps the invariant simple: everything in
	 * m_pending when acquire() returns came from *this* acquire(). */
	m_pending.clear();
	const bool ok = acquire();

	if(!ok) {
		/* A stop request makes the in-flight read fail on purpose - BufferReader's
		 * requestStop() cancels the refill - so a failure with m_running already
		 * clear is the normal way a buffered capture ends, not a fault. */
		if(!m_running) {
			finish();
			return;
		}

		if(++m_consecutiveFailures >= MAX_CONSECUTIVE_FAILURES) {
			Q_EMIT error(QStringLiteral("Reading the accelerometer failed %1 times in a row. "
						    "Is the function implemented yet?")
					     .arg(m_consecutiveFailures));
			finish();
			return;
		}
		qWarning(CAT_ACCEL_READER) << label() << "read failed (" << m_consecutiveFailures << "in a row)";
	} else {
		m_consecutiveFailures = 0;
	}

	if(!m_pending.isEmpty()) {
		/* New samples only. Where they end up on screen, and how fast, is
		 * AccelPlayback's business - this class does not know which views exist
		 * or which one is currently visible. */
		Q_EMIT samplesReady(m_pending);
		m_producedCount += m_pending.size();

		/* Single shot finishes as soon as one whole buffer has been collected.
		 * Counting emitted samples rather than the size of anything held here:
		 * a buffered read delivers all of them at once, an attribute read one
		 * per turn, and both have to end at the same total. */
		if(m_runStyle == RS_SINGLE && m_producedCount >= m_bufferSize) {
			finish();
			return;
		}
	}

	/*
	 * Pace the next turn. On a device that paces itself - iio_buffer_refill()
	 * does not return until the block is complete - the work already took a whole
	 * interval and the delay comes out zero, so this is just a re-queue.
	 *
	 * iio-emu does not pace anything: it serves a block straight out of a file
	 * and returns immediately. That matters more than it sounds, because its
	 * generic RX device *consumes* the file as it reads it, so an unpaced loop
	 * drains a 40-second recording in a few milliseconds and then streams zeros
	 * for ever. Hence a floor rather than an immediate re-queue.
	 */
	const int remainingMs = intervalMs() - static_cast<int>(clock.elapsed());
	QTimer::singleShot(qBound(0, remainingMs, 60000), this, &AccelReader::step);
}

void AccelReader::finish()
{
	m_running = false;
	cleanup();
	Q_EMIT finished();
}

void AccelReader::pushSample(const AccelSample &sample)
{
	m_accum[0] += sample.x;
	m_accum[1] += sample.y;
	m_accum[2] += sample.z;
	m_accumCount++;

	if(m_accumCount < m_averaging) {
		return;
	}

	AccelSample averaged;
	averaged.x = static_cast<float>(m_accum[0] / m_accumCount);
	averaged.y = static_cast<float>(m_accum[1] / m_accumCount);
	averaged.z = static_cast<float>(m_accum[2] / m_accumCount);
	resetAveraging();

	m_pending.append(averaged);
	m_pending.sampleRate = outputSampleRate();
}

void AccelReader::pushBlock(const AccelBlock &block)
{
	m_pending.append(block);

	/* Not outputSampleRate(): averaging does not apply to a block, which the
	 * device captured back to back at its own rate. */
	m_pending.sampleRate = m_sampleRate;
}

#include "moc_accelreader.cpp"
