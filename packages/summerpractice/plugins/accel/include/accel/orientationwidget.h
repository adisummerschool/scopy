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

#ifndef ORIENTATIONWIDGET_H
#define ORIENTATIONWIDGET_H

#include "accelsample.h"
#include "scopy-accel_export.h"

#include <QMatrix4x4>
#include <QPointF>
#include <QQuaternion>
#include <QVector3D>
#include <QWidget>

namespace scopy::accel {

/*
 * Draws the board floating in space, tilted the way the accelerometer says it
 * is tilted.
 *
 * This is plain QPainter - no OpenGL, no Qt3D, no extra dependency. The whole
 * 3D effect is three steps, all of which happen in paintEvent():
 *
 *   1. every corner of the board is a QVector3D in model space;
 *   2. a single 4x4 matrix (projection * view * model) turns it into clip
 *      space, and dividing by w gives normalised device coordinates;
 *   3. those map linearly onto widget pixels, and the faces get filled as
 *      ordinary QPolygonF, drawn back-to-front so nearer faces cover farther
 *      ones. That last trick is the painter's algorithm, and for a convex box
 *      it is exactly right.
 *
 * QMatrix4x4, QVector3D and QQuaternion all live in QtGui, which every Scopy
 * plugin already links against.
 *
 * Drag with the left mouse button to orbit the camera, scroll to zoom, and
 * double click to reset the view.
 */
class SCOPY_ACCEL_EXPORT OrientationWidget : public QWidget
{
	Q_OBJECT
public:
	explicit OrientationWidget(QWidget *parent = nullptr);
	~OrientationWidget() override;

	QSize minimumSizeHint() const override;
	QSize sizeHint() const override;

public Q_SLOTS:
	void setSample(scopy::accel::AccelSample sample);
	void setShowGrid(bool show);
	void setShowShadow(bool show);
	void setShowTrail(bool show);
	void setTrailLength(int samples);
	void resetView();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	/* Projects a world-space point to widget pixels. Returns false when the
	 * point is behind the camera and must not be drawn. */
	bool project(const QVector3D &point, QPointF &out) const;

	void drawFloor(QPainter &p) const;
	void drawShadow(QPainter &p, const QMatrix4x4 &model) const;
	void drawBox(QPainter &p, const QMatrix4x4 &model, const QVector3D &halfExtents, const QColor &base) const;
	void drawAxes(QPainter &p, const QMatrix4x4 &model) const;
	void drawTrail(QPainter &p) const;
	void drawReadout(QPainter &p) const;

	/* Rebuilds m_viewProjection for the current widget size and camera. */
	void updateCamera();

	/* Latest reading and the orientation derived from it. */
	AccelSample m_sample;
	AccelTilt m_tilt;
	QQuaternion m_rotation;

	/* Where the board's +X axis has been recently, in world coordinates. */
	QVector<QVector3D> m_trail;
	int m_trailLength = 48;

	/* Camera, in spherical coordinates around the origin. */
	float m_yaw = -30.0f;
	float m_pitch = 22.0f;
	float m_distance = 5.0f;
	QPoint m_lastMousePos;

	QMatrix4x4 m_view;
	QMatrix4x4 m_viewProjection;

	bool m_showGrid = true;
	bool m_showShadow = true;
	bool m_showTrail = true;

	static constexpr float FLOOR_Y = -1.15f;
};

} // namespace scopy::accel

#endif // ORIENTATIONWIDGET_H
