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

#include "accelplayback.h"

#include "accelreader.h" /* CAT_ACCEL_READER - one category for the whole data path */

#include <QTimer>

#include <cmath>

#include <pluginbase/preferences.h>

using namespace scopy;
using namespace scopy::accel;

AccelPlayback::AccelPlayback(QObject *parent)
	: QObject(parent)
{
	m_timer = new QTimer(this);
	connect(m_timer, &QTimer::timeout, this, &AccelPlayback::tick);

	/* Follow the same FPS preference every other instrument's plot follows, and
	 * keep following it if it changes while a capture is running. */
	applyFrameRate();
	connect(Preferences::GetInstance(), &Preferences::preferenceChanged, this, &AccelPlayback::onPreferenceChanged);
}

AccelPlayback::~AccelPlayback() = default;

void AccelPlayback::onPreferenceChanged(QString key, QVariant value)
{
	Q_UNUSED(value)
	if(key == QStringLiteral("general_plot_target_fps")) {
		applyFrameRate();
	}
}

void AccelPlayback::applyFrameRate()
{
	const double fps = Preferences::get("general_plot_target_fps").toDouble();

	/* The preference is a combo of sane values, but it is read off disk and this
	 * would divide by it. */
	const int intervalMs = fps > 0.0 ? qRound(1000.0 / fps) : 16;
	m_timer->setInterval(qBound(1, intervalMs, 1000));
}

void AccelPlayback::setWindowSize(int samples)
{
	m_windowSize = qMax(1, samples);
	m_window.trimToSize(m_windowSize);
}

void AccelPlayback::start()
{
	m_queue.clear();
	m_window.clear();
	m_window.reserve(m_windowSize);
	m_debt = 0.0;
	m_rate = 0.0;
	m_blockSize = 0;

	m_clock.start();
	m_timer->start();
}

void AccelPlayback::stop()
{
	m_timer->stop();

	/* Show the rest of what arrived. For a single shot this is most of the capture
	 * - the reader finishes as soon as it has one buffer's worth, long before that
	 * buffer has been paid out - and for a manual stop it means the plot ends up on
	 * the newest data the device gave us rather than a block behind it. */
	if(!m_queue.isEmpty()) {
		advance(m_queue.size());
	}
}

void AccelPlayback::onSamplesReady(AccelBlock samples)
{
	if(samples.isEmpty()) {
		return;
	}

	/* The reader is the authority on the rate: it knows whether averaging applied
	 * to these samples, and the menu setting does not. */
	if(samples.sampleRate > 0.0) {
		m_rate = samples.sampleRate;
	}

	/* Likewise the authority on how big a block is. Taking it from the data rather
	 * than from the Buffer size setting covers the sources that do not have one:
	 * attribute mode arrives one sample at a time, and a buffered refill can come
	 * back short. The largest seen, so a short block does not tighten the overrun
	 * cap in tick() for the rest of the run. */
	m_blockSize = qMax(m_blockSize, samples.size());

	m_queue.append(samples);
}

/*
 * Pay out however much time has passed since the last tick.
 *
 * Elapsed time rather than the timer's interval, because Qt timers are allowed to
 * be late and a run of late ticks would otherwise play out slower than the data
 * arrives - the queue would grow for the whole session and the display would fall
 * further and further behind.
 */
void AccelPlayback::tick()
{
	const qint64 elapsedMs = m_clock.restart();

	if(m_queue.isEmpty()) {
		/*
		 * Underrun: nothing left to show. Normal at the very start of a run, and
		 * once per block on a device that is slightly slower than the menu says.
		 *
		 * Dropping the debt is the point of handling it separately. Carrying it
		 * would mean the wait counted as samples owed, and the next block would
		 * be dumped in one burst to repay them - exactly the jump this class
		 * exists to remove.
		 */
		m_debt = 0.0;
		return;
	}

	if(m_rate <= 0.0) {
		/* No rate to pace with. Nothing produces this today - every reader sets
		 * one - so rather than guess, show the data. */
		advance(m_queue.size());
		return;
	}

	const double want = m_debt + elapsedMs * m_rate / 1000.0;
	int n = static_cast<int>(std::floor(want));
	m_debt = want - n;

	/*
	 * Overrun: samples are arriving faster than the nominal rate pays them out, so
	 * the queue is growing and the display is drifting further behind. Skip ahead
	 * to the cap rather than let the lag grow without bound.
	 *
	 * The usual cause is the sample rate setting not matching what the device is
	 * really running at - a triggered device runs at its trigger's rate whatever
	 * the menu says. Reading the rate off the device (STUDENT.md stretch task 1)
	 * is what removes it.
	 *
	 * Two bounds, whichever is looser. A backlog longer than the window means
	 * nothing on screen came from the last window-time, so that is the ceiling that
	 * matters. But the window can now be shorter than a block - Plot size and Buffer
	 * size are independent settings - and a cap below one block would then skip on
	 * every single arrival, so two blocks is the floor.
	 */
	const int maxQueued = qMax(m_windowSize, MAX_QUEUED_BLOCKS * qMax(1, m_blockSize));
	if(m_queue.size() - n > maxQueued) {
		const int skip = m_queue.size() - n - maxQueued;
		qWarning(CAT_ACCEL_READER) << "playback is" << m_queue.size() << "samples behind at" << m_rate
					   << "Hz, skipping" << skip << "- is the sample rate setting too low?";
		n += skip;
	}

	if(n >= m_queue.size()) {
		/* Everything queued goes out this tick, and there is nothing left to owe
		 * the next one. */
		n = m_queue.size();
		m_debt = 0.0;
	}

	if(n > 0) {
		advance(n);
	}
}

void AccelPlayback::advance(int count)
{
	m_window.append(m_queue, 0, count);
	m_queue.trimFront(count);
	m_window.trimToSize(m_windowSize);
	m_window.sampleRate = m_rate;

	/* Two signals, same reason the reader used to have two: the plots want the
	 * window, the 3D view wants the newest sample and nothing else. */
	Q_EMIT windowChanged(m_window);
	Q_EMIT newestSample(m_window.last());
}

#include "moc_accelplayback.cpp"
