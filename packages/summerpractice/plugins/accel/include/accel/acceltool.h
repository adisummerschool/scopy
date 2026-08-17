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

#ifndef ACCELTOOL_H
#define ACCELTOOL_H

#include "accelreader.h"
#include "accelsample.h"
#include "scopy-accel_export.h"

#include <QList>
#include <QSplitter>
#include <QThread>
#include <QWidget>

#include <gui/tooltemplate.h>
#include <gui/widgets/menucombo.h>
#include <gui/widgets/menucontrolbutton.h>
#include <gui/widgets/menuonoffswitch.h>
#include <gui/widgets/menuspinbox.h>
#include <gui/widgets/toolbuttons.h>
#include <iio-widgets/iiowidget.h>
#include <iioutil/connection.h>
#include <pluginbase/toolmenuentry.h>

struct iio_device;

namespace scopy::accel {

class AccelPlayback;
class AccelPlotView;
class OrientationWidget;

/*
 * The instrument itself.
 *
 * Responsibilities, in order of importance:
 *
 *   1. own the three readers and the thread they run on, and make sure both are
 *      shut down cleanly - a plugin that leaves a thread spinning takes Scopy
 *      down with it on disconnect;
 *   2. lay out the two views (3D orientation and time plots) and the settings
 *      menu using Scopy's ToolTemplate, so this instrument looks and behaves
 *      like every other one;
 *   3. keep the Run and Single buttons, the tool menu entry, and the active
 *      reader's state in agreement.
 *
 * Everything here is already written. The parts left to implement live in
 * attributereader.cpp, bufferreader.cpp and accelsample.cpp.
 */
class SCOPY_ACCEL_EXPORT AccelTool : public QWidget
{
	Q_OBJECT
public:
	/*
	 * dev may be null - the tool still works, restricted to the demo source,
	 * which is handy when developing without hardware. conn may be null for the
	 * same reason; when it is present the settings that map onto real device
	 * attributes are built as IIOWidgets and their reads and writes go through
	 * the connection's command queue instead of the GUI thread.
	 */
	explicit AccelTool(Connection *conn, struct iio_device *dev, ToolMenuEntry *tme, QWidget *parent = nullptr);
	~AccelTool() override;

Q_SIGNALS:
	/*
	 * Configuration, forwarded across the thread boundary to *every* reader rather
	 * than only the selected one, so switching source never picks up stale settings.
	 */
	void requestRunStyleChange(int style);
	void requestBufferSizeChange(int samples);
	void requestSampleRateChange(double hz);
	void requestAveragingChange(int count);

private Q_SLOTS:
	void onRunToggled(bool checked);
	void onSingleToggled(bool checked);
	void onAcquisitionFinished();
	void onAcquisitionError(QString message);
	void onSourceChanged(int index);

	/*
	 * The device told us what its sample rate is. Connected with the old-style
	 * SIGNAL/SLOT macros - DataStrategyInterface is not a QObject, so there is no
	 * pointer-to-member to connect to - which is why this has to be a real slot.
	 */
	void onDeviceSampleRateRead(QString data, QString dataOptions);

private:
	void setupWorker(struct iio_device *dev);
	void setupUi();

	/* Starts m_active on the worker thread in the given run style. */
	void startActive(AccelReader::RunStyle style);

	/* Works out which device carries the sample rate and under what name; see the
	 * implementation for the order it looks in. Leaves m_rateDev null when there
	 * is no such attribute anywhere, and the menu falls back to a plain spinbox. */
	void resolveSampleRateAttr(struct iio_device *dev);

	QWidget *buildAcquisitionSection(QWidget *parent);
	QWidget *buildDeviceSection(QWidget *parent);
	QWidget *buildViewSection(QWidget *parent);
	void setRunning(bool running);

	ToolMenuEntry *m_tme = nullptr;
	Connection *m_conn = nullptr;
	struct iio_device *m_dev = nullptr;

	/* Where the sample rate actually lives. On the emulated device that is the
	 * accelerometer device itself; on the lab board it is the trigger. */
	struct iio_device *m_rateDev = nullptr;
	QString m_rateAttr;

	/* Worker thread. Every reader is deleted through its finished() signal, never
	 * directly from here. */
	QThread *m_thread = nullptr;

	/* One reader per data source, in the order they appear in the combo. */
	QList<AccelReader *> m_readers;

	/* The one the Run button starts. Points into m_readers, never owns anything. */
	AccelReader *m_active = nullptr;

	/*
	 * Sits between the readers and the views, on this thread. Every reader's
	 * samplesReady() goes into it and both views are fed from it, so a buffered
	 * capture is drawn as it would have been recorded rather than one jump per
	 * block. See accelplayback.h.
	 */
	AccelPlayback *m_playback = nullptr;

	ToolTemplate *m_tool = nullptr;
	RunBtn *m_runBtn = nullptr;
	SingleShotBtn *m_singleBtn = nullptr;
	GearBtn *m_settingsBtn = nullptr;
	InfoBtn *m_infoBtn = nullptr;

	QSplitter *m_splitter = nullptr;
	OrientationWidget *m_orientation = nullptr;
	AccelPlotView *m_plots = nullptr;
	MenuControlButton *m_orientationBtn = nullptr;
	MenuControlButton *m_plotsBtn = nullptr;

	MenuCombo *m_sourceCombo = nullptr;

	/* Exactly one of these two is non-null: the IIOWidget when the rate was found
	 * on a device, the spinbox when it was not. */
	IIOWidget *m_sampleRateWidget = nullptr;
	gui::MenuSpinbox *m_sampleRate = nullptr;

	/* Samples per refill - the acquisition latency knob, sent to the readers. */
	gui::MenuSpinbox *m_bufferSize = nullptr;

	/* Samples the plots keep. Display only: it goes to AccelPlayback's window and
	 * no reader ever hears about it. */
	gui::MenuSpinbox *m_plotSize = nullptr;

	gui::MenuSpinbox *m_averaging = nullptr;

	/* Vertical limits of the time plots, in g. Each bounds the other so they can
	 * never cross; see buildViewSection(). */
	gui::MenuSpinbox *m_yMin = nullptr;
	gui::MenuSpinbox *m_yMax = nullptr;
	gui::MenuSpinbox *m_trailLength = nullptr;

	/* True while a single-shot capture is in flight, so the finished handler
	 * knows not to leave the Run button latched. */
	bool m_singleShot = false;
};

} // namespace scopy::accel

#endif // ACCELTOOL_H
