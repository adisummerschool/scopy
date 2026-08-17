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

#include "accelplotview.h"

#include <QGridLayout>
#include <QVBoxLayout>
#include <QtMath>

#include <gui/plotaxis.h>
#include <gui/plotchannel.h>
#include <gui/plotwidget.h>
#include <style.h>
#include <style_attributes.h>

using namespace scopy;
using namespace scopy::accel;

namespace {

struct AxisStyle
{
	const char *name;
	const char *themeKey;
	const char *fallback;
};

const AxisStyle AXIS_STYLE[AXIS_COUNT] = {
	{"X", json::global::ch1, "#ff7262"},
	{"Y", json::global::ch2, "#7ad151"},
	{"Z", json::global::ch3, "#ffc107"},
};

QColor axisColor(int axis)
{
	QColor c = Style::getColor(AXIS_STYLE[axis].themeKey);
	return c.isValid() ? c : QColor(AXIS_STYLE[axis].fallback);
}

} // namespace

AccelPlotView::AccelPlotView(QWidget *parent)
	: QWidget(parent)
{
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

	QVBoxLayout *lay = new QVBoxLayout(this);
	lay->setContentsMargins(0, 0, 0, 0);
	lay->setSpacing(6);

	buildPlot();
	buildStats();
}

AccelPlotView::~AccelPlotView() {}

PlotWidget *AccelPlotView::plot() const { return m_plot; }

void AccelPlotView::buildPlot()
{
	m_plot = new PlotWidget(this);
	m_plot->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

	m_plot->xAxis()->setInterval(0.0, 1.0);
	m_plot->xAxis()->setUnits("s");
	m_plot->xAxis()->setVisible(true);

	/*
	 * All three curves share one Y axis, because they are the same quantity in
	 * the same unit - putting them on a common scale is what makes it obvious
	 * that the magnitude stays near 1 g while the individual axes swap around.
	 */
	QColor axisPenColor = Style::getColor(json::theme::content_default);
	if(!axisPenColor.isValid()) {
		axisPenColor = QColor("#e8e8e8");
	}

	QPen axisPen(axisPenColor);
	m_yAxis = new PlotAxis(QwtAxis::YLeft, m_plot, axisPen, this);
	m_yAxis->setInterval(-2.0, 2.0);
	m_yAxis->setUnits("g");
	m_yAxis->setVisible(true);

	for(int i = 0; i < AXIS_COUNT; i++) {
		QPen pen(axisColor(i), 1);
		m_channel[i] = new PlotChannel(AXIS_STYLE[i].name, pen, m_plot->xAxis(), m_yAxis, this);
		m_plot->addPlotChannel(m_channel[i]);
		m_channel[i]->setEnabled(true);
	}

	m_plot->replot();
	layout()->addWidget(m_plot);
}

void AccelPlotView::buildStats()
{
	QWidget *strip = new QWidget(this);
	QGridLayout *grid = new QGridLayout(strip);
	grid->setContentsMargins(8, 4, 8, 4);
	grid->setHorizontalSpacing(18);
	grid->setVerticalSpacing(2);

	const QStringList headers = {QStringLiteral("min"), QStringLiteral("max"), QStringLiteral("pk-pk"),
				     QStringLiteral("rms")};

	QColor subtle = Style::getColor(json::theme::content_subtle);
	if(!subtle.isValid()) {
		subtle = QColor("#9aa0aa");
	}

	for(int c = 0; c < headers.size(); c++) {
		QLabel *header = new QLabel(headers.at(c), strip);
		header->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		header->setStyleSheet(QString("color: %1;").arg(subtle.name()));
		grid->addWidget(header, 0, c + 1);
	}

	for(int i = 0; i < AXIS_COUNT; i++) {
		QLabel *name = new QLabel(AXIS_STYLE[i].name, strip);
		name->setStyleSheet(QString("color: %1; font-weight: bold;").arg(axisColor(i).name()));
		grid->addWidget(name, i + 1, 0);

		for(int c = 0; c < 4; c++) {
			m_statValue[i][c] = new QLabel(QStringLiteral("--"), strip);
			m_statValue[i][c]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
			grid->addWidget(m_statValue[i][c], i + 1, c + 1);
		}
	}

	m_summaryLabel = new QLabel(QStringLiteral("no data"), strip);
	m_summaryLabel->setStyleSheet(QString("color: %1;").arg(subtle.name()));
	grid->addWidget(m_summaryLabel, 0, headers.size() + 1, AXIS_COUNT + 1, 1, Qt::AlignRight | Qt::AlignVCenter);
	grid->setColumnStretch(headers.size() + 1, 1);

	layout()->addWidget(strip);
}

/*
 * The time array is the same for all three curves, and for as long as neither the
 * length nor the rate changes it is the same from one repaint to the next too.
 * Which is nearly always: setBlock() is called at the plot's frame rate now, not
 * once per buffer, and a rolling window that has filled up keeps its length. So
 * check before regenerating - a full 16384-sample window at 60 fps is a million
 * float writes a second to produce a byte-identical array.
 */
void AccelPlotView::rebuildTimeAxis(int count, double sampleRate)
{
	if(m_time.size() == count && qFuzzyCompare(m_timeRate, sampleRate)) {
		return;
	}
	m_timeRate = sampleRate;

	const double dt = sampleRate > 0.0 ? 1.0 / sampleRate : 1.0;

	if(m_time.size() != count) {
		m_time.resize(count);
	}
	for(int i = 0; i < count; i++) {
		m_time[i] = static_cast<float>(i * dt);
	}

	const double span = count > 1 ? (count - 1) * dt : 1.0;
	m_plot->xAxis()->setInterval(0.0, span);
	m_plot->xAxis()->setUnits(sampleRate > 0.0 ? "s" : "samples");
}

void AccelPlotView::setBlock(scopy::accel::AccelBlock block)
{
	const int count = block.size();
	if(count == 0) {
		clear();
		return;
	}

	rebuildTimeAxis(count, block.sampleRate);

	/*
	 * copy = true, deliberately. The block arrived by value through a queued
	 * signal and dies at the end of this slot, so handing Qwt a raw pointer
	 * into it would dangle. m_time survives as a member, but there is no point
	 * being clever with only one of the two arrays.
	 */
	const QVector<float> *data[AXIS_COUNT] = {&block.x, &block.y, &block.z};
	for(int i = 0; i < AXIS_COUNT; i++) {
		m_channel[i]->setSamples(m_time.constData(), data[i]->constData(), static_cast<size_t>(count), true);
	}

	updateStats(block);
	m_plot->replot();
}

void AccelPlotView::updateStats(const AccelBlock &block)
{
	const QVector<float> *data[AXIS_COUNT] = {&block.x, &block.y, &block.z};

	for(int i = 0; i < AXIS_COUNT; i++) {
		const QVector<float> &v = *data[i];
		if(v.isEmpty()) {
			continue;
		}

		float minValue = v.first();
		float maxValue = v.first();
		double sumOfSquares = 0.0;

		for(float value : v) {
			minValue = qMin(minValue, value);
			maxValue = qMax(maxValue, value);
			sumOfSquares += static_cast<double>(value) * value;
		}

		const double rms = std::sqrt(sumOfSquares / v.size());

		m_statValue[i][0]->setText(QString::asprintf("%+.3f", minValue));
		m_statValue[i][1]->setText(QString::asprintf("%+.3f", maxValue));
		m_statValue[i][2]->setText(QString::asprintf("%.3f", maxValue - minValue));
		m_statValue[i][3]->setText(QString::asprintf("%.3f", rms));
	}

	const double duration = block.sampleRate > 0.0 ? block.size() / block.sampleRate : 0.0;
	m_summaryLabel->setText(QString::asprintf("%d samples  /  %.3f s  /  |a| = %.3f g", block.size(), duration,
						  static_cast<double>(block.last().magnitude())));
}

void AccelPlotView::setAxisEnabled(int axis, bool enabled)
{
	if(axis < 0 || axis >= AXIS_COUNT) {
		return;
	}
	m_channel[axis]->setEnabled(enabled);
	m_plot->replot();
}

void AccelPlotView::setYRange(double gMin, double gMax)
{
	/* An inverted or zero-height interval is not something Qwt draws anything
	 * sensible on, and it is briefly reachable while the two controls are being
	 * edited one at a time. Keeping the last good range is the harmless answer. */
	if(gMax - gMin < MIN_Y_SPAN) {
		return;
	}

	m_yAxis->setInterval(gMin, gMax);
	m_plot->replot();
}

void AccelPlotView::clear()
{
	/* A valid pointer with a zero count, rather than nullptr - Qwt memcpys the
	 * arrays and a null source is undefined behaviour even for zero bytes. */
	static const float EMPTY = 0.0f;

	for(int i = 0; i < AXIS_COUNT; i++) {
		m_channel[i]->setSamples(&EMPTY, &EMPTY, 0, true);
		for(int c = 0; c < 4; c++) {
			m_statValue[i][c]->setText(QStringLiteral("--"));
		}
	}
	m_summaryLabel->setText(QStringLiteral("no data"));
	m_plot->replot();
}

#include "moc_accelplotview.cpp"
