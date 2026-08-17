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

#include "accel.h"

#include "accelsample.h"
#include "acceltool.h"

#include <QLoggingCategory>

#include <iio.h>
#include <iioutil/connectionprovider.h>
#include <style.h>

Q_LOGGING_CATEGORY(CAT_ACCEL, "AccelPlugin")

using namespace scopy;
using namespace scopy::accel;

namespace {

/*
 * How much does this device look like the accelerometer front-end?
 *
 * Deliberately nothing here matches on a device name. The emulated device in
 * emu-xml/ calls itself "ad5592r", the lab board's FPGA ADC registers as
 * "iio_adc_placa", and the next revision of either could call itself anything -
 * so we match on the capabilities the plugin actually uses instead.
 *
 * More than one device in a context can clear that bar, which is why this
 * returns a score rather than a bool. A Zynq carrier exposes its XADC as
 * voltage0..voltage7, every one of them with a "raw" attribute, so "has six
 * indexed voltage inputs" on its own would cheerfully pick the FPGA's
 * supply-rail monitor over the sensor. The tie-breakers are what separate them:
 *
 *   scan elements  our front-end is buffer capable; the XADC is not
 *   exact count    we want six voltage inputs, not eight plus a temperature
 *   no labels      the XADC names its rails ("vccint"); our channels are
 *                  anonymous
 *
 * Returns 0 for "not a candidate at all", so the caller can just keep the
 * highest scoring device it has seen.
 */
int scoreAccelDevice(struct iio_device *dev)
{
	if(!dev) {
		return 0;
	}

	/*
	 * The gate: every one of the CHANNEL_COUNT channels has to exist as an
	 * input and expose "raw". Without those, neither the attribute source nor
	 * the buffer source can read anything, so the device is not a candidate at
	 * any score.
	 */
	struct iio_channel *chan[CHANNEL_COUNT] = {};
	for(int i = 0; i < CHANNEL_COUNT; i++) {
		const QByteArray name = QStringLiteral("voltage%1").arg(i).toLatin1();
		chan[i] = iio_device_find_channel(dev, name.constData(), false);
		if(!chan[i] || !iio_channel_find_attr(chan[i], "raw")) {
			return 0;
		}
	}

	/* A stock AD5592R - six channels, no scan elements - lands here. */
	int score = 1;

	bool allScanElements = true;
	bool anyLabelled = false;
	for(int i = 0; i < CHANNEL_COUNT; i++) {
		if(!iio_channel_is_scan_element(chan[i])) {
			allScanElements = false;
		}
		if(iio_channel_find_attr(chan[i], "label")) {
			anyLabelled = true;
		}
	}

	/* Buffered capture is the mode the instrument is really built around - it is
	 * the only one with a trustworthy time axis - so being able to do it
	 * outranks the two weaker hints put together. */
	if(allScanElements) {
		score += 4;
	}

	unsigned int voltageInputs = 0;
	const unsigned int count = iio_device_get_channels_count(dev);
	for(unsigned int i = 0; i < count; i++) {
		struct iio_channel *ch = iio_device_get_channel(dev, i);
		if(ch && !iio_channel_is_output(ch) && iio_channel_get_type(ch) == IIO_VOLTAGE) {
			voltageInputs++;
		}
	}
	if(voltageInputs == CHANNEL_COUNT) {
		score += 2;
	}

	if(!anyLabelled) {
		score += 1;
	}

	return score;
}

} // namespace

struct iio_device *AccelPlugin::findAccelDevice(struct iio_context *ctx)
{
	if(!ctx) {
		return nullptr;
	}

	struct iio_device *best = nullptr;
	int bestScore = 0;

	const unsigned int count = iio_context_get_devices_count(ctx);
	for(unsigned int i = 0; i < count; i++) {
		struct iio_device *dev = iio_context_get_device(ctx, i);
		const int score = scoreAccelDevice(dev);

		if(score > bestScore) {
			bestScore = score;
			best = dev;
		}
	}

	if(best) {
		const char *name = iio_device_get_name(best);
		qInfo(CAT_ACCEL) << "picked accelerometer device" << (name ? name : "(unnamed)") << "with score"
				 << bestScore;
	}

	return best;
}

bool AccelPlugin::compatible(QString param, QString category)
{
	Q_UNUSED(category)

	/*
	 * compatible() is called before the user has connected, so the plugin has
	 * to open a connection of its own. ConnectionProvider reference-counts, so
	 * every open() must be matched by a close() - forgetting one leaves the
	 * context alive and the device busy for everything else.
	 */
	ConnectionProvider *cp = ConnectionProvider::GetInstance();
	Connection *conn = cp->open(param);
	if(!conn) {
		return false;
	}

	const bool ret = (findAccelDevice(conn->context()) != nullptr);

	cp->close(param);
	return ret;
}

bool AccelPlugin::loadPage() { return false; }

bool AccelPlugin::loadIcon()
{
	SCOPY_PLUGIN_ICON(":/gui/icons/adalm.svg");
	return true;
}

void AccelPlugin::loadToolList()
{
	m_toolList.append(SCOPY_NEW_TOOLMENUENTRY("accelviewer", "Accel Viewer",
						  ":/gui/icons/" + Style::getAttribute(json::theme::icon_theme_folder) +
							  "/icons/tool_imuanalyzer.svg"));
}

void AccelPlugin::unload() {}

QString AccelPlugin::description() { return "Analog 3-axis accelerometer viewer"; }

bool AccelPlugin::onConnect()
{
	ConnectionProvider *cp = ConnectionProvider::GetInstance();
	Connection *conn = cp->open(m_param);
	if(!conn) {
		qWarning(CAT_ACCEL) << "Failed to open connection to" << m_param;
		return false;
	}

	struct iio_device *dev = findAccelDevice(conn->context());
	if(!dev) {
		/* Should not happen, since compatible() already said yes, but the
		 * context could have changed underneath us. The tool copes with a null
		 * device by offering only the demo source. */
		qWarning(CAT_ACCEL) << "No device in the context has the six voltage inputs we need";
	}

	AccelTool *tool = new AccelTool(conn, dev, m_toolList[0]);
	m_toolList[0]->setTool(tool);
	m_toolList[0]->setEnabled(true);
	m_toolList[0]->setRunBtnVisible(true);

	return true;
}

bool AccelPlugin::onDisconnect()
{
	for(auto &tool : m_toolList) {
		tool->setEnabled(false);
		tool->setRunning(false);
		tool->setRunBtnVisible(false);

		QWidget *w = tool->tool();
		if(w) {
			tool->setTool(nullptr);
			/* AccelTool's destructor stops the worker and joins its thread,
			 * so this delete is what guarantees no IIO call outlives the
			 * connection we are about to close. */
			delete w;
		}
	}

	ConnectionProvider::GetInstance()->close(m_param);
	return true;
}

void AccelPlugin::initMetadata()
{
	loadMetadata(
		R"plugin(
	{
	   "priority":2,
	   "category":[
	      "iio"
	   ],
	   "exclude":[""]
	}
)plugin");
}
