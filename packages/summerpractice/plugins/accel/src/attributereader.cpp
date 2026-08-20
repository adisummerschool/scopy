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

#include "attributereader.h"

#include <iio.h>

using namespace scopy::accel;

AttributeReader::AttributeReader(struct iio_device *dev, QObject *parent)
	: AccelReader(parent)
	, m_dev(dev)
{
	m_ready = findChannels();
	if(!m_ready) {
		qInfo(CAT_ACCEL_READER) << "attribute reader: the six channels were not found";
	}
}

QString AttributeReader::label() const { return QStringLiteral("Attribute read"); }

QString AttributeReader::unavailableReason() const
{
	if(!m_dev) {
		return QStringLiteral("No IIO device.");
	}
	if(!m_ready) {
		return QStringLiteral("The six accelerometer channels were not found. "
				      "Implement AttributeReader::findChannels() (task 1).");
	}
	return QString();
}

/* Given: one turn of the loop. Both halves of it are yours to write. */
bool AttributeReader::acquire()
{
	RawReading raw;
	if(!readCodes(raw)) {
		return false;
	}

	pushSample(rawToSample(raw, calibration()));
	return true;
}

/*
 * TASK 1 - find the six ADC channels on m_dev and store them in m_chan[0..5].
 *
 *   struct iio_channel *iio_device_find_channel(const struct iio_device *dev,
 *                                               const char *name, bool output);
 *
 * Return true only if all six were found. See STUDENT.md, task 1.
 */
bool AttributeReader::findChannels()
{
	if(!m_dev)
		return false;
		
	m_chan[0] = iio_device_find_channel(m_dev, "voltage0", false);
	m_chan[1] = iio_device_find_channel(m_dev, "voltage1", false);
	m_chan[2] = iio_device_find_channel(m_dev, "voltage2", false);
	m_chan[3] = iio_device_find_channel(m_dev, "voltage3", false);
	m_chan[4] = iio_device_find_channel(m_dev, "voltage4", false);
	m_chan[5] = iio_device_find_channel(m_dev, "voltage5", false);
	
	for(int i = 0; i < 6; i++){
		if(!m_chan[i]){
			return false;
		}
	}
	return true;
}

/*
 * TASK 2 - read the current ADC code of all six channels into out.code[0..5].
 *
 *   int iio_channel_attr_read_longlong(const struct iio_channel *chn,
 *                                      const char *attr, long long *val);
 *
 * Returns 0 on success, a negative errno on failure. See STUDENT.md, task 2.
 */
bool AttributeReader::readCodes(RawReading &out)
{
	Q_UNUSED(out)

	for(int i = 0; i < 6; i++){
		long long data = 0;
		int ret = iio_channel_attr_read_longlong(m_chan[i], "raw", &data);
		if(ret < 0)
			return false;
		out.code[i] = (quint16)data;
	}
	return true;
}

#include "moc_attributereader.cpp"
