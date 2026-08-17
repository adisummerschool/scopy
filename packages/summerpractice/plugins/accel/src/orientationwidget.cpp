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

#include "orientationwidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVector4D>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>

#include <style.h>
#include <style_attributes.h>

using namespace scopy::accel;

namespace {

/* Board dimensions, in the same arbitrary units the camera works in. */
const QVector3D BOARD_HALF_EXTENTS(0.85f, 0.055f, 0.55f);
const QVector3D CHIP_HALF_EXTENTS(0.17f, 0.05f, 0.17f);

/* Where the light comes from. Only the direction matters. */
const QVector3D LIGHT_DIRECTION = QVector3D(0.45f, 1.0f, 0.55f).normalized();

/*
 * Maps a sensor-frame vector (X right, Y forward, Z up) into the renderer's
 * frame (X right, Y up, Z towards the viewer), which is the convention
 * QMatrix4x4::lookAt() expects.
 */
QVector3D sensorToRender(const QVector3D &v) { return QVector3D(v.x(), v.z(), v.y()); }

/* Multiplies a colour by a scalar, which is what a diffuse term needs.
 * QColor::darker() is non-linear and looks muddy for this. */
QColor shade(const QColor &base, float factor)
{
	return QColor::fromRgbF(qBound(0.0, base.redF() * factor, 1.0), qBound(0.0, base.greenF() * factor, 1.0),
				qBound(0.0, base.blueF() * factor, 1.0), base.alphaF());
}

QColor themeColor(const char *key, const QColor &fallback)
{
	QColor c = scopy::Style::getColor(key);
	return c.isValid() ? c : fallback;
}

/*
 * Andrew's monotone chain convex hull. Used to turn the board's eight flattened
 * corners into a single silhouette for the drop shadow, instead of stacking
 * translucent quads on top of each other.
 */
QVector<QPointF> convexHull(QVector<QPointF> pts)
{
	if(pts.size() < 3) {
		return pts;
	}

	std::sort(pts.begin(), pts.end(), [](const QPointF &a, const QPointF &b) {
		return a.x() < b.x() || (qFuzzyCompare(a.x(), b.x()) && a.y() < b.y());
	});

	auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
		return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
	};

	QVector<QPointF> hull(2 * pts.size());
	int k = 0;

	for(int i = 0; i < pts.size(); i++) {
		while(k >= 2 && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0) {
			k--;
		}
		hull[k++] = pts[i];
	}
	for(int i = pts.size() - 2, t = k + 1; i >= 0; i--) {
		while(k >= t && cross(hull[k - 2], hull[k - 1], pts[i]) <= 0) {
			k--;
		}
		hull[k++] = pts[i];
	}

	hull.resize(qMax(0, k - 1));
	return hull;
}

/* One face, ready to be depth-sorted and filled. */
struct ShadedFace
{
	QPolygonF polygon;
	QColor color;
	float depth;
};

} // namespace

OrientationWidget::OrientationWidget(QWidget *parent)
	: QWidget(parent)
{
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	setMouseTracking(false);
	setCursor(Qt::OpenHandCursor);

	/* Flat on the table is a sensible thing to show before any data arrives. */
	m_sample.z = 1.0f;
	m_rotation = QQuaternion();
}

OrientationWidget::~OrientationWidget() {}

QSize OrientationWidget::minimumSizeHint() const { return QSize(280, 220); }

QSize OrientationWidget::sizeHint() const { return QSize(520, 400); }

void OrientationWidget::setSample(scopy::accel::AccelSample sample)
{
	m_sample = sample;

	/* Only feeds the numeric readout - the board's attitude comes straight from
	 * the measurement below. */
	m_tilt = computeTilt(sample);

	/*
	 * An accelerometer at rest measures the direction of "up", expressed in the
	 * board's own frame: lying flat it reads (0, 0, +1 g), because its Z axis is
	 * the one pointing at the sky. So if the board is physically rotated by R,
	 * then R applied to the measured vector must land on world up.
	 *
	 * That is exactly what QQuaternion::rotationTo() computes - the rotation
	 * carrying one direction onto another - and it does so without any
	 * Euler-angle ordering headaches, gimbal lock, or trigonometry. Feeding it
	 * the raw vector rather than a pitch/roll round trip keeps the board honest:
	 * whatever the sensor felt, including a knock or a vibration burst, shows up
	 * on screen as the board actually moving.
	 *
	 * rotationTo() gives the shortest-arc rotation, which leaves rotation about
	 * the vertical unconstrained. That is not a limitation of the maths but of
	 * the sensor: spinning the board about the gravity axis does not change what
	 * an accelerometer reads, so yaw is genuinely unknowable here.
	 */
	QVector3D measured(sample.x, sample.y, sample.z);
	if(measured.lengthSquared() > 1e-6f) {
		QVector3D localUp = sensorToRender(measured.normalized());
		m_rotation = QQuaternion::rotationTo(localUp, QVector3D(0.0f, 1.0f, 0.0f));
	}

	/* Remember where the board's +X axis is now, for the comet tail. */
	if(m_showTrail) {
		m_trail.append(m_rotation.rotatedVector(QVector3D(1.0f, 0.0f, 0.0f)) * 1.05f);
		while(m_trail.size() > m_trailLength) {
			m_trail.removeFirst();
		}
	}

	/* Qt coalesces repeated update() calls into one repaint, so this is safe
	 * to call at the full sample rate. */
	update();
}

void OrientationWidget::setShowGrid(bool show)
{
	m_showGrid = show;
	update();
}

void OrientationWidget::setShowShadow(bool show)
{
	m_showShadow = show;
	update();
}

void OrientationWidget::setShowTrail(bool show)
{
	m_showTrail = show;
	if(!show) {
		m_trail.clear();
	}
	update();
}

void OrientationWidget::setTrailLength(int samples)
{
	m_trailLength = qBound(2, samples, 512);
	while(m_trail.size() > m_trailLength) {
		m_trail.removeFirst();
	}
	update();
}

void OrientationWidget::resetView()
{
	m_yaw = -30.0f;
	m_pitch = 22.0f;
	m_distance = 5.0f;
	update();
}

void OrientationWidget::updateCamera()
{
	const float aspect = static_cast<float>(width()) / static_cast<float>(qMax(1, height()));

	QMatrix4x4 projection;
	projection.perspective(42.0f, aspect, 0.1f, 100.0f);

	const float yaw = qDegreesToRadians(m_yaw);
	const float pitch = qDegreesToRadians(m_pitch);
	const QVector3D eye(m_distance * std::cos(pitch) * std::sin(yaw), m_distance * std::sin(pitch),
			    m_distance * std::cos(pitch) * std::cos(yaw));

	m_view.setToIdentity();
	m_view.lookAt(eye, QVector3D(0.0f, 0.0f, 0.0f), QVector3D(0.0f, 1.0f, 0.0f));

	m_viewProjection = projection * m_view;
}

/*
 * The whole of the 3D pipeline, in six lines.
 *
 * Multiplying by the view-projection matrix lands the point in clip space.
 * Dividing x, y and z by w - which is what toVector3DAffine() does - is the
 * perspective divide, and gives normalised device coordinates in [-1, 1].
 * Those map linearly onto pixels, remembering that widget Y grows downwards
 * while NDC Y grows upwards.
 */
bool OrientationWidget::project(const QVector3D &point, QPointF &out) const
{
	const QVector4D clip = m_viewProjection * QVector4D(point, 1.0f);
	if(clip.w() <= 0.0001f) {
		return false; /* at or behind the eye - cannot be drawn */
	}

	const QVector3D ndc = clip.toVector3DAffine();
	out = QPointF((ndc.x() * 0.5f + 0.5f) * width(), (0.5f - ndc.y() * 0.5f) * height());
	return true;
}

void OrientationWidget::paintEvent(QPaintEvent *event)
{
	Q_UNUSED(event)

	updateCamera();

	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.fillRect(rect(), themeColor(json::theme::background_primary, QColor(0x16, 0x18, 0x1c)));

	QMatrix4x4 model;
	model.rotate(m_rotation);

	if(m_showGrid) {
		drawFloor(p);
	}
	if(m_showShadow) {
		drawShadow(p, model);
	}
	if(m_showTrail) {
		drawTrail(p);
	}

	/* The board, then a chip sitting on top of it so the top face is
	 * distinguishable from the bottom at a glance. */
	drawBox(p, model, BOARD_HALF_EXTENTS, themeColor(json::global::ch0, QColor(0x00, 0x8e, 0xcc)));

	QMatrix4x4 chipModel = model;
	chipModel.translate(-0.2f, BOARD_HALF_EXTENTS.y() + CHIP_HALF_EXTENTS.y(), 0.0f);
	drawBox(p, chipModel, CHIP_HALF_EXTENTS, QColor(0x2b, 0x2f, 0x36));

	drawAxes(p, model);
	drawReadout(p);
}

void OrientationWidget::drawFloor(QPainter &p) const
{
	const QColor gridColor = themeColor(json::theme::content_subtle, QColor(0x6a, 0x70, 0x7a));
	const float extent = 2.6f;
	const float spacing = 0.4f;

	for(int axis = 0; axis < 2; axis++) {
		for(float t = -extent; t <= extent + 0.001f; t += spacing) {
			QVector3D a = axis == 0 ? QVector3D(t, FLOOR_Y, -extent) : QVector3D(-extent, FLOOR_Y, t);
			QVector3D b = axis == 0 ? QVector3D(t, FLOOR_Y, extent) : QVector3D(extent, FLOOR_Y, t);

			QPointF pa, pb;
			if(!project(a, pa) || !project(b, pb)) {
				continue;
			}

			/* Fade the outer lines so the grid does not fight the board. */
			const float fade = 1.0f - qAbs(t) / (extent + spacing);
			QColor c = gridColor;
			c.setAlphaF(qBound(0.05, 0.10 + 0.35 * static_cast<double>(fade), 0.45));

			p.setPen(QPen(c, 1.0));
			p.drawLine(pa, pb);
		}
	}
}

void OrientationWidget::drawShadow(QPainter &p, const QMatrix4x4 &model) const
{
	static const QVector3D CORNER[8] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
					    {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1}};

	/* Flatten every corner straight down onto the floor plane, then take the
	 * convex hull so overlapping faces do not double-darken. */
	QVector<QPointF> flattened;
	flattened.reserve(8);
	for(const QVector3D &corner : CORNER) {
		const QVector3D scaled(corner.x() * BOARD_HALF_EXTENTS.x(), corner.y() * BOARD_HALF_EXTENTS.y(),
				       corner.z() * BOARD_HALF_EXTENTS.z());
		const QVector3D world = model.map(scaled);
		flattened.append(QPointF(world.x(), world.z()));
	}

	QPolygonF polygon;
	for(const QPointF &xz : convexHull(flattened)) {
		QPointF pt;
		if(!project(QVector3D(static_cast<float>(xz.x()), FLOOR_Y, static_cast<float>(xz.y())), pt)) {
			return;
		}
		polygon << pt;
	}
	if(polygon.size() < 3) {
		return;
	}

	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 70));
	p.drawPolygon(polygon);
}

void OrientationWidget::drawBox(QPainter &p, const QMatrix4x4 &model, const QVector3D &halfExtents,
				const QColor &base) const
{
	static const QVector3D CORNER[8] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1},
					    {-1, -1, 1},  {1, -1, 1},  {1, 1, 1},  {-1, 1, 1}};

	/* Corner indices per face, wound counter-clockwise seen from outside. */
	static const int FACE[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 4, 7, 3},
				       {1, 2, 6, 5}, {0, 1, 5, 4}, {3, 7, 6, 2}};
	static const QVector3D NORMAL[6] = {{0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}};

	QVector<ShadedFace> faces;
	faces.reserve(6);

	for(int f = 0; f < 6; f++) {
		ShadedFace face;
		QVector3D centroidInView;
		bool visible = true;

		for(int k = 0; k < 4; k++) {
			const QVector3D &corner = CORNER[FACE[f][k]];
			const QVector3D scaled(corner.x() * halfExtents.x(), corner.y() * halfExtents.y(),
					       corner.z() * halfExtents.z());
			const QVector3D world = model.map(scaled);

			QPointF pt;
			if(!project(world, pt)) {
				visible = false;
				break;
			}
			face.polygon << pt;
			centroidInView += m_view.map(world);
		}
		if(!visible) {
			continue;
		}

		centroidInView /= 4.0f;
		face.depth = centroidInView.z();

		/* Lambert term. mapVector() rotates the normal without applying the
		 * translation, which is exactly what a direction needs. */
		const QVector3D normal = model.mapVector(NORMAL[f]).normalized();
		const float diffuse = qMax(0.0f, QVector3D::dotProduct(normal, LIGHT_DIRECTION));
		face.color = shade(base, 0.34f + 0.66f * diffuse);

		faces.append(face);
	}

	/* The camera looks down -Z in view space, so the most negative z is
	 * farthest away and must be painted first. */
	std::sort(faces.begin(), faces.end(),
		  [](const ShadedFace &a, const ShadedFace &b) { return a.depth < b.depth; });

	for(const ShadedFace &face : faces) {
		p.setPen(QPen(shade(face.color, 0.55f), 1.0));
		p.setBrush(face.color);
		p.drawPolygon(face.polygon);
	}
}

void OrientationWidget::drawAxes(QPainter &p, const QMatrix4x4 &model) const
{
	struct AxisSpec
	{
		QVector3D direction; /* in sensor coordinates */
		const char *label;
		const char *themeKey;
		QColor fallback;
	};

	static const AxisSpec AXES[AXIS_COUNT] = {
		{{1.0f, 0.0f, 0.0f}, "X", json::global::ch1, QColor(0xff, 0x72, 0x62)},
		{{0.0f, 1.0f, 0.0f}, "Y", json::global::ch2, QColor(0x7a, 0xd1, 0x51)},
		{{0.0f, 0.0f, 1.0f}, "Z", json::global::ch3, QColor(0xff, 0xc1, 0x07)},
	};

	QPointF origin;
	if(!project(model.map(QVector3D(0.0f, 0.0f, 0.0f)), origin)) {
		return;
	}

	QFont font = p.font();
	font.setBold(true);
	p.setFont(font);

	for(const AxisSpec &axis : AXES) {
		const QVector3D tip = sensorToRender(axis.direction) * 1.25f;

		QPointF end;
		if(!project(model.map(tip), end)) {
			continue;
		}

		const QColor color = themeColor(axis.themeKey, axis.fallback);
		p.setPen(QPen(color, 2.0));
		p.drawLine(origin, end);

		p.setPen(color);
		p.drawText(QRectF(end.x() - 10, end.y() - 20, 20, 16), Qt::AlignCenter, QString(axis.label));
	}
}

void OrientationWidget::drawTrail(QPainter &p) const
{
	if(m_trail.size() < 2) {
		return;
	}

	const QColor base = themeColor(json::global::ch0, QColor(0x00, 0x8e, 0xcc));

	for(int i = 1; i < m_trail.size(); i++) {
		QPointF a, b;
		if(!project(m_trail.at(i - 1), a) || !project(m_trail.at(i), b)) {
			continue;
		}

		/* Newest segments are brightest and thickest. */
		const double age = static_cast<double>(i) / m_trail.size();
		QColor c = base;
		c.setAlphaF(0.08 + 0.62 * age);

		p.setPen(QPen(c, 1.0 + 2.0 * age, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(a, b);
	}
}

void OrientationWidget::drawReadout(QPainter &p) const
{
	const QColor text = themeColor(json::theme::content_default, QColor(0xe8, 0xe8, 0xe8));
	const QColor subtle = themeColor(json::theme::content_subtle, QColor(0x9a, 0xa0, 0xaa));

	const QStringList labels = {QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z"),
				    QStringLiteral("|a|"), QStringLiteral("pitch"), QStringLiteral("roll")};
	const QStringList values = {QString::asprintf("%+.3f g", m_sample.x),
				    QString::asprintf("%+.3f g", m_sample.y),
				    QString::asprintf("%+.3f g", m_sample.z),
				    QString::asprintf("%.3f g", m_sample.magnitude()),
				    QString::asprintf("%+.1f deg", m_tilt.pitch),
				    QString::asprintf("%+.1f deg", m_tilt.roll)};

	// Slightly smaller than the surrounding UI. A QFont carries its size either
	// as points or as pixels, never both, and the unused one reads back as -1 -
	// Scopy's stylesheets set px, so scaling pointSizeF() blindly would ask for
	// a negative size and Qt would warn and ignore it.
	QFont font = p.font();
	if(font.pointSizeF() > 0) {
		font.setPointSizeF(font.pointSizeF() * 0.95);
	} else if(font.pixelSize() > 0) {
		font.setPixelSize(qMax(1, qRound(font.pixelSize() * 0.95)));
	}
	p.setFont(font);

	const QFontMetricsF fm(font);
	const qreal lineHeight = fm.height() + 2.0;
	const qreal labelWidth = fm.horizontalAdvance(QStringLiteral("pitch")) + 8.0;
	const qreal valueWidth = fm.horizontalAdvance(QStringLiteral("-0.000 deg")) + 4.0;

	qreal y = 10.0;
	for(int i = 0; i < labels.size(); i++) {
		p.setPen(subtle);
		p.drawText(QRectF(12.0, y, labelWidth, lineHeight), Qt::AlignLeft | Qt::AlignVCenter, labels.at(i));

		p.setPen(text);
		p.drawText(QRectF(12.0 + labelWidth, y, valueWidth, lineHeight), Qt::AlignRight | Qt::AlignVCenter,
			   values.at(i));

		y += lineHeight;
	}
}

void OrientationWidget::mousePressEvent(QMouseEvent *event)
{
	m_lastMousePos = event->pos();
	setCursor(Qt::ClosedHandCursor);
}

void OrientationWidget::mouseMoveEvent(QMouseEvent *event)
{
	if(!(event->buttons() & Qt::LeftButton)) {
		return;
	}

	const QPoint delta = event->pos() - m_lastMousePos;
	m_lastMousePos = event->pos();

	m_yaw += delta.x() * 0.4f;
	m_pitch = qBound(-85.0f, m_pitch + delta.y() * 0.4f, 85.0f);
	update();
}

void OrientationWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
	Q_UNUSED(event)
	resetView();
}

void OrientationWidget::wheelEvent(QWheelEvent *event)
{
	const float steps = event->angleDelta().y() / 120.0f;
	m_distance = qBound(2.0f, m_distance - steps * 0.35f, 14.0f);
	update();
	event->accept();
}

#include "moc_orientationwidget.cpp"
