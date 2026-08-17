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

#ifndef ACCELPLOTVIEW_H
#define ACCELPLOTVIEW_H

#include "accelsample.h"
#include "scopy-accel_export.h"

#include <QLabel>
#include <QWidget>

namespace scopy {
class PlotWidget;
class PlotAxis;
class PlotChannel;
} // namespace scopy

namespace scopy::accel {

/*
 * The buffer view: three curves - X, Y and Z in g - over a time axis, with a
 * small statistics strip underneath.
 *
 * Built out of Scopy's own PlotWidget, which wraps Qwt and already provides
 * cursors, zooming and the channel handles you see in the other instruments.
 * Feeding it is only ever setSamples(): a time array, a value array, and a
 * count.
 */
class SCOPY_ACCEL_EXPORT AccelPlotView : public QWidget
{
	Q_OBJECT
public:
	/* Narrowest vertical span setYRange() will accept, in g. Public because the
	 * controls that drive it keep themselves this far apart. */
	static constexpr double MIN_Y_SPAN = 0.01;

	explicit AccelPlotView(QWidget *parent = nullptr);
	~AccelPlotView() override;

	scopy::PlotWidget *plot() const;

public Q_SLOTS:
	/* Replaces the plotted data with the contents of a block. */
	void setBlock(scopy::accel::AccelBlock block);

	/* axis is 0 for X, 1 for Y, 2 for Z. */
	void setAxisEnabled(int axis, bool enabled);

	/*
	 * Vertical range, in g. Not symmetric about zero, because the data is not:
	 * whichever axis is pointing down sits at 1 g while the board is at rest, and
	 * a shake takes it well past that.
	 *
	 * A degenerate or inverted interval is ignored rather than applied - see the
	 * implementation for when that happens.
	 */
	void setYRange(double gMin, double gMax);

	void clear();

private:
	void buildPlot();
	void buildStats();
	void updateStats(const AccelBlock &block);

	/* Rebuilds m_time so it has `count` entries spaced 1/sampleRate apart. */
	void rebuildTimeAxis(int count, double sampleRate);

	scopy::PlotWidget *m_plot = nullptr;
	scopy::PlotAxis *m_yAxis = nullptr;
	scopy::PlotChannel *m_channel[AXIS_COUNT] = {nullptr, nullptr, nullptr};

	/* Shared X data for all three curves. Kept as a member because
	 * setSamples() with copy = false hands Qwt a pointer, not a copy. */
	QVector<float> m_time;

	/* Rate m_time was generated for, so rebuildTimeAxis() can tell "same length,
	 * different spacing" from "nothing changed". -1 means "not generated yet". */
	double m_timeRate = -1.0;

	/* One row per axis: min, max, peak-to-peak, RMS. */
	QLabel *m_statValue[AXIS_COUNT][4] = {};
	QLabel *m_summaryLabel = nullptr;
};

} // namespace scopy::accel

#endif // ACCELPLOTVIEW_H
