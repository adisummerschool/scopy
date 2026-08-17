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

#ifndef ACCELPLAYBACK_H
#define ACCELPLAYBACK_H

#include "accelsample.h"
#include "scopy-accel_export.h"

#include <QElapsedTimer>
#include <QObject>
#include <QVariant>

class QTimer;

namespace scopy::accel {

/*
 * What makes buffered capture look like motion instead of a slideshow.
 *
 * The problem it exists to solve: iio_buffer_refill() is all or nothing. Ask for
 * 256 samples at 100 Hz and the reader sits inside libiio for 2.56 s and then
 * hands over all 256 at once. Drawing them the moment they arrive gives one
 * repaint every 2.56 s - the plot jumps, and the 3D view, which only ever wants
 * the newest sample, is frozen between jumps. libiio offers no way to peek at a
 * half-filled buffer, so the data cannot arrive any smoother than this.
 *
 * What it can do is *leave* smoother. A block covers 2.56 s of real time, and the
 * next one takes about that long to arrive, so there is a whole block-time in
 * which to pay the current one out a few samples at a time. That is all this class
 * is: a queue of samples that have been received but not yet shown, a rolling
 * window of the ones that have, and a timer that moves samples from the first to
 * the second at the rate they were recorded at.
 *
 *   reader thread            GUI thread
 *   ------------             ----------
 *   acquire()  -- samplesReady(N) --> m_queue
 *                                       | tick(), ~60 Hz
 *                                       v
 *                                    m_window -- windowChanged --> plots
 *                                              -- newestSample --> 3D view
 *
 * Two consequences worth understanding, because they are the price of this:
 *
 *   - What you see is one block-time behind the device. The right edge of the plot
 *     was always stale in buffer mode; before it sawtoothed between fresh and one
 *     block old, and now it is steadily one block old.
 *   - Playout runs at the *nominal* rate - what the sample rate setting says -
 *     not at the measured arrival interval. Deliberately: iio-emu returns a block
 *     the instant it is asked, so pacing off measured time would replay 2.56 s of
 *     data in milliseconds and put us right back where we started. The cost is
 *     that when the setting disagrees with the device's real rate the queue drifts,
 *     which is what the underrun and overrun handling in tick() is for.
 *
 * It lives on the GUI thread on purpose. During those 2.56 s the reader thread is
 * blocked inside libiio and cannot emit anything, so nothing on that side could
 * drive a timer even if it wanted to.
 */
class SCOPY_ACCEL_EXPORT AccelPlayback : public QObject
{
	Q_OBJECT
public:
	explicit AccelPlayback(QObject *parent = nullptr);
	~AccelPlayback() override;

	/* How many samples the window holds - how much history the plots show. */
	void setWindowSize(int samples);
	int windowSize() const { return m_windowSize; }

	/* Discard everything and start paying out from empty. */
	void start();

	/*
	 * Stop paying out, and show whatever was still queued at once. Without this a
	 * single shot would only ever display the fraction of the block that happened
	 * to have been paid out when the reader finished.
	 */
	void stop();

public Q_SLOTS:
	/* New samples from a reader. Queued, not displayed. */
	void onSamplesReady(scopy::accel::AccelBlock samples);

Q_SIGNALS:
	/* The rolling window, for the time plots. */
	void windowChanged(scopy::accel::AccelBlock window);

	/* Its newest sample, for the 3D orientation view. */
	void newestSample(scopy::accel::AccelSample sample);

private Q_SLOTS:
	void tick();
	void onPreferenceChanged(QString key, QVariant value);

private:
	/* Timer interval from the general_plot_target_fps preference, so this
	 * instrument repaints at whatever rate the user picked for all of them. */
	void applyFrameRate();

	/* Move n samples from the queue into the window and publish it. */
	void advance(int count);

	QTimer *m_timer = nullptr;

	/* Time since the last tick. Not the timer's nominal interval: Qt timers are
	 * not precise, and a late tick has to pay out proportionally more or playout
	 * runs slow and the queue grows without bound. */
	QElapsedTimer m_clock;

	/* Received, not yet shown. */
	AccelBlock m_queue;

	/* Shown - what the plots draw. */
	AccelBlock m_window;

	int m_windowSize = 256;

	/* Largest block seen this run, from the data rather than from the Buffer size
	 * setting. Only tick()'s overrun cap uses it. */
	int m_blockSize = 0;

	/* Playout rate, taken from the blocks as they arrive rather than from the
	 * menu, so averaging is already accounted for. */
	double m_rate = 0.0;

	/* Fractional sample left over from the last tick. At 100 Hz and 60 fps a tick
	 * is worth 1.67 samples; dropping the .67 every time would play out at 60 Hz
	 * instead of 100 and the queue would never stop growing. */
	double m_debt = 0.0;

	/* Queue depth, in blocks, past which tick() stops pacing and fast-forwards -
	 * or one window, whichever is looser. Reached when samples arrive faster than
	 * the nominal rate says they should, usually the sample rate setting not
	 * matching the device's real one. See tick(). */
	static constexpr int MAX_QUEUED_BLOCKS = 2;
};

} // namespace scopy::accel

#endif // ACCELPLAYBACK_H
