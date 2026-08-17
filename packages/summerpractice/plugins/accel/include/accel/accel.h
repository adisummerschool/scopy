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

#ifndef ACCELPLUGIN_H
#define ACCELPLUGIN_H

#define SCOPY_PLUGIN_NAME AccelPlugin

#include "scopy-accel_export.h"

#include <QObject>

#include <pluginbase/plugin.h>
#include <pluginbase/pluginbase.h>

struct iio_context;
struct iio_device;

namespace scopy::accel {

/*
 * The plugin entry point. Scopy loads every plugin library it finds, asks each
 * one whether it is compatible() with the device you are connecting to, and for
 * the ones that say yes it calls loadToolList() and then onConnect().
 *
 * Nothing in here needs changing for the practice exercises. It is worth
 * reading once, though, because it is the smallest complete example of the
 * plugin contract:
 *
 *   compatible()   inspect the context, answer yes or no. Called before
 *                  connecting, so it must open and close its own connection.
 *   loadToolList() declare the instruments this plugin contributes to the tool
 *                  menu. Called once, before connecting.
 *   onConnect()    the connection is live: build the instruments.
 *   onDisconnect() tear everything down, and release the connection.
 */
class SCOPY_ACCEL_EXPORT AccelPlugin : public QObject, public PluginBase
{
	Q_OBJECT
	SCOPY_PLUGIN;

public:
	bool compatible(QString param, QString category) override;
	bool loadPage() override;
	bool loadIcon() override;
	void loadToolList() override;
	void unload() override;
	void initMetadata() override;
	QString description() override;

public Q_SLOTS:
	bool onConnect() override;
	bool onDisconnect() override;

private:
	/* Returns the first device in the context that looks like our board, or
	 * null. Shared by compatible() and onConnect(). */
	static struct iio_device *findAccelDevice(struct iio_context *ctx);
};

} // namespace scopy::accel

#endif // ACCELPLUGIN_H
