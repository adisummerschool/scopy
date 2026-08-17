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

#ifndef ACCELREADER_H
#define ACCELREADER_H

#include "accelsample.h"
#include "scopy-accel_export.h"

#include <QLoggingCategory>
#include <QObject>
#include <QString>

#include <atomic>

/* One logging category shared by all three readers - global, the way Scopy
 * declares its own in core/include/core/logging_categories.h. Run Scopy with
 * QT_LOGGING_RULES="AccelReader.debug=true" to see it. */
Q_DECLARE_LOGGING_CATEGORY(CAT_ACCEL_READER)

namespace scopy::accel {

/*
 * Base class for the three ways this instrument can get data.
 *
 *   DemoReader       synthesized, no hardware. Always works, already written.
 *   AttributeReader  one sample at a time, by reading each channel's "raw"
 *                    attribute. Works on any AD5592R.
 *   BufferReader     whole blocks at a time, through a real IIO buffer.
 *
 * A reader is moved onto a worker thread by AccelTool, so every read happens off
 * the GUI thread and a slow device can never freeze the interface. Results travel
 * back as signals, which Qt delivers safely across the thread boundary.
 *
 * This class owns the parts that are the same for all three: the paced loop, the
 * averaging window, and how many failed reads in a row are tolerated. A subclass
 * adds one thing - where the numbers come from - by overriding acquire().
 *
 * What it deliberately does *not* own is the window the plots draw. A reader
 * emits only the samples it has just acquired - one at a time from the sources
 * that read that way, a whole block at a time from the buffered one - and
 * AccelPlayback, on the GUI thread, is what turns that into a scrolling window.
 * That split is what lets a 256-sample block arriving every 2.56 s be drawn as
 * continuous motion instead of one jump; see accelplayback.h.
 */
class SCOPY_ACCEL_EXPORT AccelReader : public QObject
{
	Q_OBJECT
public:
	enum RunStyle
	{
		RS_CONTINUOUS = 0,
		RS_SINGLE
	};

	explicit AccelReader(QObject *parent = nullptr);
	~AccelReader() override;

	/* Text this source gets in the Data source combo. */
	virtual QString label() const = 0;

	/*
	 * Empty when this source can run on this device; otherwise the reason it
	 * cannot. AccelTool greys the combo entry out and shows this as its tooltip,
	 * and start() refuses with it, so each reader gets to explain itself.
	 */
	virtual QString unavailableReason() const;

	/*
	 * Asks the loop to stop, from the GUI thread, while an acquisition may be in
	 * flight. So it may only touch atomics and calls libiio documents as safe
	 * from another thread - BufferReader extends it to cancel a blocking refill.
	 */
	virtual void requestStop();

public Q_SLOTS:
	/*
	 * Configuration. AccelTool sends these to every reader rather than only to
	 * the selected one, so switching source never picks up stale settings.
	 * Applied while stopped.
	 */
	void setRunStyle(int style);
	void setBufferSize(int samples);
	void setSampleRate(double hz);

	/*
	 * How many readings go into one output sample. Applies to the sources that
	 * read one sample at a time; a buffered refill is a single atomic scan by
	 * the device, so BufferReader ignores it.
	 *
	 * 1 is the plain behaviour. Above that the readings are averaged and
	 * *decimated*: the poll spacing stays at 1/sampleRate, N of them are
	 * accumulated, and one averaged sample comes out. The output rate is
	 * therefore sampleRate/N, which is what the plots label their time axis with.
	 *
	 * This is the honest answer to attribute mode's spikes - a bad reading's
	 * contribution is divided by N instead of being thrown away, so the output
	 * rate stays constant and knowable. Buffered capture remains the real fix.
	 */
	void setAveraging(int count);

	void start();

Q_SIGNALS:
	/*
	 * Samples acquired since the last emission, and nothing else - never a
	 * window, never a repeat. One sample per emission from the sources that read
	 * one at a time, a whole block from the buffered one. AccelPlayback queues
	 * them up and pays them out at their own sample rate.
	 *
	 * block.sampleRate is the rate *these* samples represent, which is not always
	 * the rate they were polled at - see outputSampleRate().
	 */
	void samplesReady(scopy::accel::AccelBlock samples);

	/* A single-shot run completed, or a run stopped for any other reason. */
	void finished();

	/* Something went wrong; the message is shown in Scopy's status bar. */
	void error(QString message);

protected:
	/*
	 * Called once per start(), before the first acquire(). Return false to abort
	 * the run, having emitted error() first so the message says something useful.
	 */
	virtual bool prepare() { return true; }

	/*
	 * One turn of the loop: get data and hand it up with pushSample() or
	 * pushBlock(). Return false only when the read itself failed - a wrong
	 * *value* is not a failure, and averaging is what deals with those. A few
	 * failures in a row are tolerated; an unbroken run of them ends the
	 * acquisition with a message.
	 */
	virtual bool acquire() = 0;

	/* Called when the loop ends, however it ends. */
	virtual void cleanup() {}

	/* How much time one acquire() is expected to cover, which is what paces the
	 * loop. Defaults to one sample period. */
	virtual int intervalMs() const;

	/* One reading, into the averaging accumulator. Produces an output sample once
	 * every m_averaging calls. */
	void pushSample(const AccelSample &sample);

	/* A whole block of samples the device captured back to back. */
	void pushBlock(const AccelBlock &block);

	int bufferSize() const { return m_bufferSize; }
	double sampleRate() const { return m_sampleRate; }
	const AccelCalibration &calibration() const { return m_cal; }
	bool running() const { return m_running; }

private Q_SLOTS:
	/* One iteration of the acquisition loop. */
	void step();

private:
	void finish();
	void resetAveraging();

	/* Rate samples leave at: the poll rate divided by the averaging factor when
	 * that factor applies, the poll rate otherwise. */
	double outputSampleRate() const;

	/* Written by the GUI thread in requestStop(), read by the worker. */
	std::atomic<bool> m_running{false};

	RunStyle m_runStyle = RS_CONTINUOUS;
	int m_bufferSize = 256;
	double m_sampleRate = 100.0;
	int m_averaging = 1;

	/* The three constants rawToSample() converts with. Properties of the board
	 * and of the datasheet, not of a session, so nothing in the UI edits them. */
	AccelCalibration m_cal;

	/* Averaging window, kept in g - rawToSample() is affine, so averaging the
	 * converted values and averaging the ADC codes give the same answer. */
	double m_accum[AXIS_COUNT] = {0};
	int m_accumCount = 0;

	/* Consecutive failed reads. A few are tolerated - a momentary network hiccup
	 * should not end a run - but an unbroken run of them means the device or the
	 * implementation is broken. At 100 Hz the threshold is reached in well under
	 * a second, so an empty task function reports itself immediately. */
	int m_consecutiveFailures = 0;
	static constexpr int MAX_CONSECUTIVE_FAILURES = 8;

	/* What pushSample()/pushBlock() filled in during the current step(), waiting to
	 * be emitted. Emptied at the start of every turn, so it never holds a sample
	 * twice. Empty after a turn is normal, not a failure: with averaging N, N-1 out
	 * of every N reads succeed without producing an output sample. */
	AccelBlock m_pending;

	/* Output samples produced since start(). What a single-shot run counts to
	 * decide it is done - m_pending only ever holds the newest turn's worth. */
	int m_producedCount = 0;
};

} // namespace scopy::accel

#endif // ACCELREADER_H
