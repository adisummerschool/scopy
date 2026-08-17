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

#include "acceltool.h"

#include "accelplayback.h"
#include "accelplotview.h"
#include "attributereader.h"
#include "bufferreader.h"
#include "demoreader.h"
#include "orientationwidget.h"

#include <QHBoxLayout>
#include <QLoggingCategory>
#include <QScrollArea>
#include <QSpacerItem>
#include <QVBoxLayout>

#include <gui/widgets/menusectionwidget.h>
#include <iio-widgets/iiowidgetbuilder.h>
#include <pluginbase/statusbarmanager.h>
#include <style.h>
#include <style_attributes.h>

#include <iio.h>

Q_LOGGING_CATEGORY(CAT_ACCEL_TOOL, "AccelTool")

using namespace scopy;
using namespace scopy::accel;

namespace {

/*
 * A MenuSpinbox showing plain numbers - no SI prefixes, no unit scaling. Which
 * is what nearly every setting in this menu wants: "256 samples", not
 * "0.256 ksamples".
 *
 * The setValueSilent() at the end looks redundant and is the entire reason this
 * helper exists. MenuSpinbox's constructor paints the line edit one line *before*
 * it initialises its own m_scalingEnabled flag, so that first paint reads an
 * uninitialised bool - which in practice comes out true, and the value gets drawn
 * scaled: 256 samples as "0.256", 0.300 V/g as "300", 0.61 mV as "610". A later
 * setScalingEnabled(false) does not repaint, it only hides the prefix combo, so
 * the scaled text sat there disagreeing with the real value until the first edit
 * snapped it back - the "sensitivity jumps from 300 to 0.3 when I touch it" bug.
 * Pushing the value through once more, after scaling is off, paints it correctly
 * and emits nothing.
 *
 * The bug is in gui/, not here; this works around it locally rather than
 * changing a widget every other instrument uses.
 */
gui::MenuSpinbox *makeSpinbox(const QString &name, double value, const QString &unit, double min, double max,
			      gui::MenuSpinbox::IncrementMode increment, QWidget *parent)
{
	gui::MenuSpinbox *sb = new gui::MenuSpinbox(name, value, unit, min, max, true, false, false, parent);
	sb->setIncrementMode(increment);
	sb->setScalingEnabled(false);
	sb->setValueSilent(value);
	return sb;
}

} // namespace

AccelTool::AccelTool(Connection *conn, struct iio_device *dev, ToolMenuEntry *tme, QWidget *parent)
	: QWidget(parent)
	, m_tme(tme)
	, m_conn(conn)
	, m_dev(dev)
{
	resolveSampleRateAttr(dev);

	setupWorker(dev);
	setupUi();

	/* Push the initial configuration once, so the worker is never started with
	 * defaults that disagree with what the menu shows. */
	if(m_sampleRate) {
		Q_EMIT requestSampleRateChange(m_sampleRate->value());
	} else if(m_rateDev) {
		/*
		 * The rate comes from the device, and the IIOWidget showing it reads
		 * lazily - with iiowidgets_use_lazy_loading on it has not read anything
		 * until the settings menu is opened for the first time, which may well be
		 * after the first Run. So take one direct read here to seed the worker,
		 * and let onDeviceSampleRateRead() follow it from then on.
		 */
		double hz = 0.0;
		const QByteArray attr = m_rateAttr.toLatin1();
		if(iio_device_attr_read_double(m_rateDev, attr.constData(), &hz) == 0 && hz > 0.0) {
			Q_EMIT requestSampleRateChange(hz);
			qInfo(CAT_ACCEL_TOOL) << "sample rate from" << iio_device_get_name(m_rateDev) << m_rateAttr
					      << "=" << hz << "Hz";
		}
	}
	Q_EMIT requestBufferSizeChange(static_cast<int>(m_bufferSize->value()));
	m_playback->setWindowSize(static_cast<int>(m_plotSize->value()));
	Q_EMIT requestAveragingChange(static_cast<int>(m_averaging->value()));

	/* Selects m_active and leans the splitter, from whatever the combo settled on. */
	onSourceChanged(m_sourceCombo->combo()->currentIndex());
}

AccelTool::~AccelTool()
{
	/*
	 * Order matters. requestStop() runs on this thread and unblocks a refill
	 * that may be in progress, then quit()/wait() lets the worker's event loop
	 * drain. The readers themselves are deleted by the deleteLater() connected to
	 * the thread's finished() signal in setupWorker().
	 */
	for(AccelReader *reader : m_readers) {
		reader->requestStop();
	}
	if(m_thread) {
		m_thread->quit();
		m_thread->wait(2000);
	}
}

/*
 * Where does the sample rate live?
 *
 * Not necessarily on the device you are reading. The emulated device in
 * emu-xml/ carries sampling_frequency (and sampling_frequency_available) itself,
 * which is the simple case. The lab board does not: its ADC is paced by a
 * separate trigger device - tmr0 on the Cora Z7 - and the rate is that trigger's
 * attribute. Setting the ADC's own rate there would do nothing, which is exactly
 * the trap applyBufferTimeout() warns about: a timeout computed from a rate the
 * device never agreed to.
 *
 * So look in order, and stop at the first hit:
 *
 *   1. the device itself
 *   2. the trigger it is currently attached to
 *   3. any trigger in the context (the device may have none attached yet)
 *   4. nothing - leave m_rateDev null and let the menu use a plain spinbox, which
 *      is all the demo source needs anyway
 *
 * Two names are accepted at each step: sampling_frequency, which is the IIO ABI
 * name, and frequency, which some trigger drivers use instead (iio-trig-hrtimer,
 * for one).
 */
void AccelTool::resolveSampleRateAttr(struct iio_device *dev)
{
	static const char *const CANDIDATES[] = {"sampling_frequency", "frequency"};

	auto findOn = [](struct iio_device *d) -> QString {
		if(!d) {
			return QString();
		}
		for(const char *name : CANDIDATES) {
			if(iio_device_find_attr(d, name)) {
				return QString::fromLatin1(name);
			}
		}
		return QString();
	};

	if(!dev) {
		return;
	}

	m_rateAttr = findOn(dev);
	if(!m_rateAttr.isEmpty()) {
		m_rateDev = dev;
		return;
	}

	/* iio_device_get_trigger() hands back a const pointer and the widgets want a
	 * mutable one, the same cast applyBufferTimeout() makes for the context. */
	const struct iio_device *trigger = nullptr;
	if(iio_device_get_trigger(dev, &trigger) == 0 && trigger) {
		struct iio_device *t = const_cast<struct iio_device *>(trigger);
		m_rateAttr = findOn(t);
		if(!m_rateAttr.isEmpty()) {
			m_rateDev = t;
			return;
		}
	}

	struct iio_context *ctx = const_cast<struct iio_context *>(iio_device_get_context(dev));
	if(!ctx) {
		return;
	}
	const unsigned int count = iio_context_get_devices_count(ctx);
	for(unsigned int i = 0; i < count; i++) {
		struct iio_device *candidate = iio_context_get_device(ctx, i);
		if(!candidate || !iio_device_is_trigger(candidate)) {
			continue;
		}
		m_rateAttr = findOn(candidate);
		if(!m_rateAttr.isEmpty()) {
			m_rateDev = candidate;
			return;
		}
	}
}

void AccelTool::setupWorker(struct iio_device *dev)
{
	/*
	 * Custom types that travel between threads have to be registered with Qt's
	 * meta-object system, once, before the first emit.
	 *
	 * Q_DECLARE_METATYPE (see accelsample.h) is not enough on its own: it only
	 * teaches the compiler that the type *has* a meta-type id. A cross-thread
	 * signal is delivered by copying the arguments into an event, and to do
	 * that Qt has to look the type up by name at run time - which only works
	 * if something called qRegisterMetaType(). Skip this and the connects below
	 * are made successfully, then every emit prints
	 *
	 *     QObject::connect: Cannot queue arguments of type 'scopy::accel::AccelSample'
	 *
	 * and the slot is never called. Nothing crashes; the UI just sits there
	 * empty, which is a memorably annoying way to lose an afternoon.
	 */
	static const bool registered = []() {
		qRegisterMetaType<AccelSample>();
		qRegisterMetaType<AccelBlock>();
		return true;
	}();
	Q_UNUSED(registered)

	m_thread = new QThread(this);
	m_thread->setObjectName("AccelReaders");

	/*
	 * All three readers exist all the time, on the same worker thread. Only one is
	 * ever started, but keeping the other two alive is what lets the combo ask each
	 * of them for its own label and its own reason for being unavailable, and it
	 * means switching source costs nothing.
	 */
	m_readers = {new DemoReader(), new AttributeReader(dev), new BufferReader(dev)};

	for(AccelReader *reader : m_readers) {
		reader->moveToThread(m_thread);

		/* A reader dies with the thread, not with this widget - deleting a QObject
		 * that lives on another thread from here is a race. */
		connect(m_thread, &QThread::finished, reader, &QObject::deleteLater);

		/* Commands out. Queued automatically, because sender and receiver live on
		 * different threads. */
		connect(this, &AccelTool::requestRunStyleChange, reader, &AccelReader::setRunStyle);
		connect(this, &AccelTool::requestBufferSizeChange, reader, &AccelReader::setBufferSize);
		connect(this, &AccelTool::requestSampleRateChange, reader, &AccelReader::setSampleRate);
		connect(this, &AccelTool::requestAveragingChange, reader, &AccelReader::setAveraging);

		/* Results in. Only the running reader emits, so all three can be wired to
		 * the same handlers. */
		connect(reader, &AccelReader::finished, this, &AccelTool::onAcquisitionFinished);
		connect(reader, &AccelReader::error, this, &AccelTool::onAcquisitionError);
	}

	connect(m_thread, &QThread::finished, this, [this]() {
		m_readers.clear();
		m_active = nullptr;
	});

	m_thread->start();
}

void AccelTool::setupUi()
{
	QVBoxLayout *mainLayout = new QVBoxLayout(this);
	mainLayout->setContentsMargins(0, 0, 0, 0);

	m_tool = new ToolTemplate(this);
	m_tool->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	m_tool->topContainer()->setVisible(true);
	m_tool->topContainerMenuControl()->setVisible(true);
	m_tool->rightContainer()->setVisible(true);
	/*
	 * Every instrument picks this for itself - most use 280 or 300, regmap derives
	 * it from its menu's sizeHint. It sizes two things at once: the settings panel,
	 * and the menu-control strip in the top bar that sits directly above it, so the
	 * two line up. TOGGLE_WIDTH below is why this one is wider than the house
	 * default.
	 */
	m_tool->setRightContainerWidth(350);
	mainLayout->addWidget(m_tool);

	/* ---- the two views, side by side in a splitter ---- */

	m_splitter = new QSplitter(Qt::Horizontal, this);
	m_splitter->setChildrenCollapsible(false);

	m_orientation = new OrientationWidget(m_splitter);
	m_plots = new AccelPlotView(m_splitter);
	m_splitter->addWidget(m_orientation);
	m_splitter->addWidget(m_plots);
	m_splitter->setStretchFactor(0, 3);
	m_splitter->setStretchFactor(1, 4);

	m_tool->addWidgetToCentralContainerHelper(m_splitter);

	/*
	 * Nothing goes from a reader straight to a view. Every reader emits only the
	 * samples it just acquired, all of them into the playback, and the playback is
	 * what feeds the two views - the plots get the rolling window, the 3D view gets
	 * its newest sample. That indirection is what makes a buffered capture look
	 * continuous; see accelplayback.h for why it has to be on this side of the
	 * thread boundary.
	 *
	 * The first connection crosses the thread boundary, so Qt queues it - which is
	 * what the qRegisterMetaType() calls in setupWorker() are there for. The two
	 * after it are within this thread and are direct calls.
	 */
	m_playback = new AccelPlayback(this);
	for(AccelReader *reader : m_readers) {
		connect(reader, &AccelReader::samplesReady, m_playback, &AccelPlayback::onSamplesReady);
	}
	connect(m_playback, &AccelPlayback::windowChanged, m_plots, &AccelPlotView::setBlock);
	connect(m_playback, &AccelPlayback::newestSample, m_orientation, &OrientationWidget::setSample);

	/* ---- view toggles in the top menu-control strip ---- */

	/*
	 * Both toggles need a hardcoded width, or their labels come out chopped to
	 * "Orient..." and "Wavefo...".
	 *
	 * The reason is not that the strip is too narrow. MenuControlButton is
	 * QSizePolicy::Maximum, so it may be shrunk down to its minimumSizeHint of
	 * 130px, and the strip's layout - built in gui/ui/tooltemplate.ui - ends with a
	 * spacer whose sizeHint is 205px wide. That spacer is part of the layout's
	 * preferred width, so the strip is *always* short of space no matter how wide
	 * it is, and the two buttons are always shrunk to that 130px floor. Widening
	 * the container alone does nothing, which is easy to prove: 300, 340 and 384
	 * all give exactly 130.
	 *
	 * At 130px the internal layout spends 16 + 38 (checkbox) + 10 + 16 on chrome
	 * and leaves the label 50px - its stylesheet min-width from menuMedium.qss -
	 * against the 75px the bold 14px text actually needs. Setting a minimum on the
	 * button is what raises that floor; note it has to be the button and not the
	 * label, because a wider label pushes the button's own minimumSizeHint past
	 * what the strip can grant and it gets clipped by the parent instead.
	 *
	 * 165 gives the label its full 75px with room to spare, and two of them plus
	 * the layout's 8px spacing come to 338 - inside the 350 set above.
	 */
	static constexpr int TOGGLE_WIDTH = 165;

	m_orientationBtn = new MenuControlButton(this);
	m_orientationBtn->setName("Orientation");
	m_orientationBtn->setCheckBoxStyle(MenuControlButton::CS_SQUARE);
	m_orientationBtn->button()->setVisible(false);
	m_orientationBtn->checkBox()->setChecked(true);
	m_orientationBtn->setCheckable(false);
	m_orientationBtn->setMinimumWidth(TOGGLE_WIDTH);

	m_plotsBtn = new MenuControlButton(this);
	m_plotsBtn->setName("Waveforms");
	m_plotsBtn->setCheckBoxStyle(MenuControlButton::CS_SQUARE);
	m_plotsBtn->button()->setVisible(false);
	m_plotsBtn->checkBox()->setChecked(true);
	m_plotsBtn->setCheckable(false);
	m_plotsBtn->setMinimumWidth(TOGGLE_WIDTH);

	/* Keep at least one view on screen - hiding both would just look broken. */
	connect(m_orientationBtn->checkBox(), &QCheckBox::toggled, this, [this](bool on) {
		if(!on && !m_plotsBtn->checkBox()->isChecked()) {
			m_orientationBtn->checkBox()->setChecked(true);
			return;
		}
		m_orientation->setVisible(on);
	});
	connect(m_plotsBtn->checkBox(), &QCheckBox::toggled, this, [this](bool on) {
		if(!on && !m_orientationBtn->checkBox()->isChecked()) {
			m_plotsBtn->checkBox()->setChecked(true);
			return;
		}
		m_plots->setVisible(on);
	});

	m_tool->addWidgetToTopContainerMenuControlHelper(m_orientationBtn, TTA_LEFT);
	m_tool->addWidgetToTopContainerMenuControlHelper(m_plotsBtn, TTA_LEFT);

	/* ---- top container buttons ---- */

	m_infoBtn = new InfoBtn(this);
	m_tool->addWidgetToTopContainerHelper(m_infoBtn, TTA_LEFT);

	m_settingsBtn = new GearBtn(this);
	m_singleBtn = new SingleShotBtn(this);
	m_runBtn = new RunBtn(this);

	m_tool->addWidgetToTopContainerHelper(m_settingsBtn, TTA_RIGHT);
	m_tool->addWidgetToTopContainerHelper(m_singleBtn, TTA_RIGHT);
	m_tool->addWidgetToTopContainerHelper(m_runBtn, TTA_RIGHT);

	connect(m_runBtn, &QAbstractButton::toggled, this, &AccelTool::onRunToggled);
	connect(m_singleBtn, &QAbstractButton::toggled, this, &AccelTool::onSingleToggled);
	connect(m_settingsBtn, &QPushButton::toggled, this, [this](bool b) { m_tool->openRightContainerHelper(b); });

	/* One acquisition at a time - whichever button is active disables the
	 * other, the way every other Scopy instrument behaves. */
	connect(m_runBtn, &QAbstractButton::toggled, m_singleBtn, &QAbstractButton::setDisabled);
	connect(m_singleBtn, &QAbstractButton::toggled, m_runBtn, &QAbstractButton::setDisabled);

	/*
	 * Scopy's tool menu has its own run button for every instrument, and it has
	 * to stay in step with the one in the top bar. ToolMenuEntry offers two
	 * signals for this; runClicked is the one to use.
	 *
	 * Both are forwarded from the same menu button - runToggled from its
	 * toggled(), runClicked from its clicked() - so they fire together when a
	 * user presses it. clicked() is the one that means "a human did this": Qt
	 * never emits it for a programmatic setChecked(), so the round trip through
	 * m_tme->setRunning() in onRunToggled() cannot come back here.
	 *
	 * As it happens runToggled would not loop either, because ToolMenuItem
	 * refreshes its button under a QSignalBlocker - but that is an implementation
	 * detail of another class, and this connect should not depend on it.
	 */
	if(m_tme) {
		connect(m_tme, &ToolMenuEntry::runClicked, m_runBtn, &QAbstractButton::setChecked);
	}

	/* ---- settings menu in the right container ---- */

	/*
	 * Four sections, one of which - Device attributes - is as tall as the driver
	 * has attributes, so the menu routinely wants more height than the container
	 * has. Put in the container directly it does not overflow, it *compresses*:
	 * every spinbox and combo shrinks towards its minimum until the rows are
	 * unreadable. A scroll area is what lets the content keep its natural height
	 * and move the excess into a scrollbar instead.
	 *
	 * A plain QScrollArea rather than MenuVScrollArea, which looks like the
	 * obvious fit and is not: it passes its content layout to setLayout() on the
	 * scroll area itself, and since that layout already belongs to the widget it
	 * had just handed to setWidget(), Qt steals it back. The children then end up
	 * parented to the scroll area rather than to the scrolled widget, which is to
	 * say outside the viewport - so nothing scrolls. Nothing else in the tree uses
	 * that class, which is presumably why the bug has survived.
	 *
	 * setWidgetResizable(true) is the other half: without it the scrolled widget
	 * keeps whatever size it had at setWidget() time and never follows the
	 * container's width.
	 */
	QScrollArea *scroll = new QScrollArea(m_tool->rightContainer());
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

	QWidget *settings = new QWidget(scroll);
	QVBoxLayout *settingsLayout = new QVBoxLayout(settings);
	settingsLayout->setContentsMargins(0, 0, 0, 0);
	settingsLayout->setSpacing(10);
	settingsLayout->addWidget(buildAcquisitionSection(settings));
	if(QWidget *deviceSection = buildDeviceSection(settings)) {
		settingsLayout->addWidget(deviceSection);
	}
	settingsLayout->addWidget(buildViewSection(settings));

	/* Keeps the sections stacked at the top when they happen to fit, instead of
	 * letting them spread out over the whole height. */
	settingsLayout->addItem(new QSpacerItem(1, 1, QSizePolicy::Preferred, QSizePolicy::Expanding));

	scroll->setWidget(settings);

	m_tool->rightStack()->add("settings", scroll);
	m_tool->openRightContainerHelper(false);
	m_settingsBtn->setChecked(false);
}

QWidget *AccelTool::buildAcquisitionSection(QWidget *parent)
{
	MenuSectionCollapseWidget *section = new MenuSectionCollapseWidget(
		"Acquisition", MenuCollapseSection::MHCW_ARROW, MenuCollapseSection::MHW_BASEWIDGET, parent);

	/*
	 * One entry per reader, and each reader speaks for itself: label() supplies the
	 * text, unavailableReason() decides whether the entry is selectable and what
	 * the tooltip says. So a source that cannot work on this device is greyed out
	 * rather than picked and then failing at run time, and the explanation lives
	 * next to the class it is about.
	 */
	m_sourceCombo = new MenuCombo("Data source", section);
	QComboBox *combo = m_sourceCombo->combo();

	for(int i = 0; i < m_readers.size(); i++) {
		AccelReader *reader = m_readers.at(i);
		combo->addItem(reader->label(), i);

		const QString reason = reader->unavailableReason();
		if(reason.isEmpty()) {
			continue;
		}

		/* Qt::UserRole - 1 is the item's enabled flag, which is how a single
		 * combo entry is disabled without removing it. */
		combo->model()->setData(combo->model()->index(i, 0), false, Qt::UserRole - 1);
		combo->setItemData(i, reason, Qt::ToolTipRole);
	}

	/* Whatever the first usable source is - Demo always is, so this only matters if
	 * that ever stops being true. */
	for(int i = 0; i < m_readers.size(); i++) {
		if(m_readers.at(i)->unavailableReason().isEmpty()) {
			combo->setCurrentIndex(i);
			break;
		}
	}

	section->contentLayout()->addWidget(m_sourceCombo);

	connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &AccelTool::onSourceChanged);

	/*
	 * Sample rate is the one acquisition setting that has a real attribute behind
	 * it, so it is an IIOWidget rather than a spinbox: writing it configures the
	 * device that actually paces the capture instead of only this plugin's timer.
	 * buildSingle() finds sampling_frequency_available on its own and gives a
	 * combo when it exists, an editable field when it does not.
	 *
	 * Passing the connection matters. It makes the builder pick the command-queue
	 * data strategy, so the attribute read happens on the connection's own thread;
	 * without it the strategy calls libiio straight from the GUI thread, which
	 * would freeze the interface for a whole block whenever it collided with a
	 * blocking iio_buffer_refill().
	 */
	if(m_rateDev) {
		m_sampleRateWidget = IIOWidgetBuilder(section)
					     .connection(m_conn)
					     .device(m_rateDev)
					     .attribute(m_rateAttr)
					     .title("Sample rate")
					     .infoMessage("Rate the device is paced at. On a triggered device this "
							  "attribute belongs to the trigger, not to the ADC.")
					     .buildSingle();
		section->contentLayout()->addWidget(m_sampleRateWidget);

		/*
		 * DataStrategyInterface is not a QObject, so there is no
		 * pointer-to-member to connect to and this has to go through the string
		 * based macros - same as the debugger plugin's watch list does.
		 *
		 * sendData() fires after the initial read *and* after every write (a
		 * write triggers a re-read), so this one connection covers both the
		 * "what is the device set to" and the "the user just changed it" cases.
		 */
		connect(dynamic_cast<QObject *>(m_sampleRateWidget->getDataStrategy()),
			SIGNAL(sendData(QString, QString)), this, SLOT(onDeviceSampleRateRead(QString, QString)));
	} else {
		/* No such attribute anywhere - the demo source, or a device that simply
		 * does not expose its rate. The timer is then the only thing there is to
		 * configure, which is what this spinbox does. */
		m_sampleRate = new gui::MenuSpinbox("Sample rate", 100.0, "Hz", 1.0, 5000.0, true, false, false, section);
		m_sampleRate->setIncrementMode(gui::MenuSpinbox::IS_125);
		section->contentLayout()->addWidget(m_sampleRate);
		connect(m_sampleRate, &gui::MenuSpinbox::valueChanged, this,
			[this](double hz) { Q_EMIT requestSampleRateChange(hz); });
	}

	/*
	 * Buffer size is how many samples one refill asks the device for, and nothing
	 * else - the same split the ADC plugin makes between Buffer size and Plot size.
	 *
	 * It is the instrument's latency knob, and it is worth understanding why.
	 * iio_buffer_refill() is all or nothing: it does not return until the whole
	 * block is complete, and libiio offers no way to peek at a half-filled buffer.
	 * So nothing appears for bufferSize/sampleRate seconds, and AccelPlayback then
	 * spreads that block over about as long again - roughly 2*bufferSize/sampleRate
	 * from the device to the right edge of the plot. At the emulated device's 200 Hz
	 * that is 640 ms for 64 samples and 2.6 s for 256, which is the difference
	 * between an instrument that follows the board and one that trails it.
	 *
	 * Small buffers are only usable because the plot window is a separate setting
	 * below; when one spinbox meant both, shrinking the buffer also threw the
	 * history away.
	 */
	m_bufferSize = makeSpinbox("Buffer size", 64, "samples", 16, 16384, gui::MenuSpinbox::IS_POW2, section);
	m_bufferSize->setInfoMessage("Samples per refill. Also the instrument's latency: nothing is drawn until a "
				     "whole block has been captured, so smaller is more responsive. A single shot "
				     "captures exactly this many samples.");
	section->contentLayout()->addWidget(m_bufferSize);
	connect(m_bufferSize, &gui::MenuSpinbox::valueChanged, this,
		[this](double samples) { Q_EMIT requestBufferSizeChange(static_cast<int>(samples)); });

	/*
	 * Plot size is how much history the plots keep, and it is purely a display
	 * setting - no reader is told about it. AccelPlayback fills a window this long
	 * out of however many blocks it takes, so it is independent of the buffer size
	 * in both directions: 64-sample blocks into a 256-sample window is four blocks
	 * of history, and a window shorter than a block simply shows the newest part of
	 * it.
	 */
	m_plotSize = makeSpinbox("Plot size", 256, "samples", 16, 16384, gui::MenuSpinbox::IS_POW2, section);
	m_plotSize->setInfoMessage("How much history the time plots keep. Display only - it does not change what is "
				   "asked of the device, so it costs no latency.");
	section->contentLayout()->addWidget(m_plotSize);
	connect(m_plotSize, &gui::MenuSpinbox::valueChanged, this,
		[this](double samples) { m_playback->setWindowSize(static_cast<int>(samples)); });

	/*
	 * Averaging - the "intake" count. It exists for Attribute read, whose spikes
	 * it is the remedy for, and Demo honours it too so that it can be tried
	 * without a board on the desk (the demo signal carries noise and a vibration
	 * burst of its own, both of which visibly smooth out).
	 *
	 * It stays editable in every mode, including buffered capture, where it
	 * currently has no effect - a control that greys itself out depending on
	 * another control is worse than one that is simply always there.
	 */
	m_averaging = makeSpinbox("Averaging", 1, "samples", 1, 256, gui::MenuSpinbox::IS_POW2, section);
	m_averaging->setInfoMessage("Averages this many readings into one output sample, so the output rate is the "
				   "sample rate divided by it. Cuts the spikes attribute mode suffers from; buffered "
				   "capture avoids them altogether, so it has no effect there.");
	section->contentLayout()->addWidget(m_averaging);
	connect(m_averaging, &gui::MenuSpinbox::valueChanged, this,
		[this](double count) { Q_EMIT requestAveragingChange(static_cast<int>(count)); });

	return section;
}

/*
 * Everything else the device exposes, built straight from the context.
 *
 * There is nothing this instrument needs in here - it is a window onto the device
 * for when a reading looks wrong and you want to see what the driver thinks it is
 * configured as. The Triggers combo is the useful one: it is where you can see
 * that the ADC is paced by tmr0, which is why the sample rate above may be
 * pointing at a different device entirely.
 */
QWidget *AccelTool::buildDeviceSection(QWidget *parent)
{
	if(!m_dev) {
		return nullptr;
	}

	MenuSectionCollapseWidget *section = new MenuSectionCollapseWidget(
		"Device attributes", MenuCollapseSection::MHCW_ARROW, MenuCollapseSection::MHW_BASEWIDGET, parent);

	QList<IIOWidget *> widgets = IIOWidgetBuilder(section).connection(m_conn).device(m_dev).buildAll();

	/* The rate is already in the Acquisition section above; showing it twice
	 * invites setting it in one place and reading the stale value in the other. */
	if(m_rateDev == m_dev) {
		for(int i = widgets.size() - 1; i >= 0; i--) {
			if(widgets.at(i)->getRecipe().data == m_rateAttr) {
				delete widgets.takeAt(i);
			}
		}
	}

	struct iio_context *ctx = const_cast<struct iio_context *>(iio_device_get_context(m_dev));
	if(ctx) {
		widgets.append(IIOWidgetBuilder(section)
				       .connection(m_conn)
				       .context(ctx)
				       .device(m_dev)
				       .attribute("Triggers")
				       .uiStrategy(IIOWidgetBuilder::UIS::ComboUi)
				       .dataStrategy(IIOWidgetBuilder::DS::TriggerData)
				       .buildSingle());
	}

	if(widgets.isEmpty()) {
		delete section;
		return nullptr;
	}

	for(IIOWidget *w : widgets) {
		section->contentLayout()->addWidget(w);
	}
	section->setCollapsed(true);

	return section;
}

QWidget *AccelTool::buildViewSection(QWidget *parent)
{
	MenuSectionCollapseWidget *section = new MenuSectionCollapseWidget(
		"View", MenuCollapseSection::MHCW_ARROW, MenuCollapseSection::MHW_BASEWIDGET, parent);

	MenuOnOffSwitch *grid = new MenuOnOffSwitch("Floor grid", section, false);
	grid->onOffswitch()->setChecked(true);
	section->contentLayout()->addWidget(grid);
	connect(grid->onOffswitch(), &QAbstractButton::toggled, m_orientation, &OrientationWidget::setShowGrid);

	MenuOnOffSwitch *shadow = new MenuOnOffSwitch("Drop shadow", section, false);
	shadow->onOffswitch()->setChecked(true);
	section->contentLayout()->addWidget(shadow);
	connect(shadow->onOffswitch(), &QAbstractButton::toggled, m_orientation, &OrientationWidget::setShowShadow);

	MenuOnOffSwitch *trail = new MenuOnOffSwitch("Motion trail", section, false);
	trail->onOffswitch()->setChecked(true);
	section->contentLayout()->addWidget(trail);
	connect(trail->onOffswitch(), &QAbstractButton::toggled, m_orientation, &OrientationWidget::setShowTrail);

	m_trailLength = makeSpinbox("Trail length", 48, "samples", 2, 512, gui::MenuSpinbox::IS_FIXED, section);
	section->contentLayout()->addWidget(m_trailLength);
	connect(m_trailLength, &gui::MenuSpinbox::valueChanged, this,
		[this](double n) { m_orientation->setTrailLength(static_cast<int>(n)); });

	/*
	 * Two independent limits rather than one symmetric range, because the data is
	 * not symmetric: whichever axis points down sits at 1 g with the board at rest,
	 * so Z spends its whole life in the top half of a +/-2 g plot and leaves it
	 * altogether under a shake. A symmetric range wide enough to keep it in view
	 * spends the bottom half on values nothing ever reaches.
	 *
	 * The bounds are +/-20 g, which is past anything this board can report: 12 bits
	 * differential across a 2.5 V reference at 0.300 V/g works out to about
	 * +/-8.3 g even with the conversion wrong.
	 *
	 * Side by side in a row of their own, which is how the rest of Scopy presents a
	 * pair of axis limits - see MenuPlotAxisRangeControl, the widget the ADC plugin
	 * builds its Y-MIN-MAX row out of. That widget is not reused here because it
	 * hardcodes its unit to "counts" and leaves MenuSpinbox scaling on, and this
	 * menu wants "g" and plain numbers (see makeSpinbox above).
	 */
	QWidget *yRange = new QWidget(section);
	QHBoxLayout *yRangeLayout = new QHBoxLayout(yRange);
	yRangeLayout->setContentsMargins(0, 0, 0, 0);
	yRangeLayout->setSpacing(10);

	m_yMin = makeSpinbox("Y min", -2.0, "g", -20.0, 20.0, gui::MenuSpinbox::IS_FIXED, yRange);
	m_yMax = makeSpinbox("Y max", 2.0, "g", -20.0, 20.0, gui::MenuSpinbox::IS_FIXED, yRange);
	yRangeLayout->addWidget(m_yMin);
	yRangeLayout->addWidget(m_yMax);
	section->contentLayout()->addWidget(yRange);

	/*
	 * Each box bounds the other, so a crossed-over range cannot be entered at all
	 * rather than being entered and then refused. setMinValue()/setMaxValue() only
	 * move the limit - they do not clamp the value that is already in the box and
	 * they emit nothing - so this cannot recurse; the clamp happens on the user's
	 * next edit.
	 */
	auto applyYRange = [this]() {
		m_yMax->setMinValue(m_yMin->value() + AccelPlotView::MIN_Y_SPAN);
		m_yMin->setMaxValue(m_yMax->value() - AccelPlotView::MIN_Y_SPAN);
		m_plots->setYRange(m_yMin->value(), m_yMax->value());
	};
	connect(m_yMin, &gui::MenuSpinbox::valueChanged, this, [applyYRange](double) { applyYRange(); });
	connect(m_yMax, &gui::MenuSpinbox::valueChanged, this, [applyYRange](double) { applyYRange(); });

	/* Seeds the bounds, and the axis, from what the two boxes were built with. */
	applyYRange();

	QPushButton *resetView = new QPushButton("Reset 3D view", section);
	Style::setStyle(resetView, style::properties::button::basicButton);
	section->contentLayout()->addWidget(resetView);
	connect(resetView, &QPushButton::clicked, m_orientation, &OrientationWidget::resetView);

	return section;
}

void AccelTool::onDeviceSampleRateRead(QString data, QString dataOptions)
{
	Q_UNUSED(dataOptions)

	bool ok = false;
	const double hz = data.trimmed().toDouble(&ok);
	if(!ok || hz <= 0.0) {
		qWarning(CAT_ACCEL_TOOL) << "could not read a sample rate out of" << data;
		return;
	}

	Q_EMIT requestSampleRateChange(hz);
}

void AccelTool::onSourceChanged(int index)
{
	if(index < 0 || index >= m_readers.size()) {
		return;
	}

	m_active = m_readers.at(index);

	/* Buffered capture is the one that produces a real time axis, so lean the
	 * splitter towards the plots when it is selected, and towards the 3D view
	 * otherwise. Purely cosmetic - both views keep working either way. */
	if(qobject_cast<BufferReader *>(m_active)) {
		m_splitter->setSizes({1, 3});
	} else {
		m_splitter->setSizes({3, 2});
	}
}

/*
 * Starting the active reader. Queued rather than a direct call, because start()
 * has to run on the worker thread - and by name rather than by pointer-to-member,
 * because start() is a slot on the base class and the string form is what
 * QMetaObject::invokeMethod() resolves through the meta-object at run time.
 */
void AccelTool::startActive(AccelReader::RunStyle style)
{
	if(!m_active) {
		return;
	}

	Q_EMIT requestRunStyleChange(style);

	/* Before the reader, so the playback is already draining when the first samples
	 * land in it rather than after they have piled up. */
	m_playback->start();
	QMetaObject::invokeMethod(m_active, "start", Qt::QueuedConnection);
}

void AccelTool::onRunToggled(bool checked)
{
	if(checked) {
		m_singleShot = false;
		startActive(AccelReader::RS_CONTINUOUS);
	} else if(m_active) {
		/* Direct call, not a signal: a blocking refill would never reach a
		 * queued slot, and the point of stopping is that it happens now. */
		m_active->requestStop();
	}

	if(m_tme) {
		m_tme->setRunning(checked);
	}
}

void AccelTool::onSingleToggled(bool checked)
{
	if(!m_active) {
		return;
	}

	if(checked) {
		m_singleShot = true;
		startActive(AccelReader::RS_SINGLE);
	} else {
		m_active->requestStop();
	}

	if(m_tme) {
		m_tme->setRunning(checked);
	}
}

void AccelTool::onAcquisitionFinished()
{
	m_singleShot = false;

	/* Flushes whatever had been received but not yet shown. It matters most for a
	 * single shot, which finishes the moment one buffer has been read - long before
	 * that buffer has been paid out - so without this the capture you asked for
	 * would appear as the first few samples of itself. */
	m_playback->stop();
	setRunning(false);
}

void AccelTool::onAcquisitionError(QString message)
{
	qWarning(CAT_ACCEL_TOOL) << message;
	StatusBarManager::pushMessage(message, 5000);
	m_playback->stop();
	setRunning(false);
}

/*
 * Puts the buttons back where the worker's state says they should be. Signals
 * are blocked on the way, because un-checking Run must not be mistaken for the
 * user asking to stop an acquisition that has already ended.
 */
void AccelTool::setRunning(bool running)
{
	if(m_runBtn->isChecked() != running) {
		QSignalBlocker blocker(m_runBtn);
		m_runBtn->setChecked(running);
		m_singleBtn->setDisabled(running);
	}
	if(m_singleBtn->isChecked() != running) {
		QSignalBlocker blocker(m_singleBtn);
		m_singleBtn->setChecked(running);
		m_runBtn->setDisabled(running);
	}
	if(m_tme) {
		m_tme->setRunning(running);
	}
}

#include "moc_acceltool.cpp"
