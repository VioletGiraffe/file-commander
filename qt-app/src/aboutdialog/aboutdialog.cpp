#include "aboutdialog.h"

#include "version.h"


// Submodule includes
#include "appdialogs/caboutdialog.h"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/magic_enum/magic_enum.hpp>

#include <QAbstractItemView>
#include <QFontMetrics>
#include <QLabel>
#include <QListWidget>
#include <QObject>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <string_view>

namespace {

QString pluginTypeName(CFileCommanderPlugin::PluginType type)
{
	const std::string_view name = magic_enum::enum_name(type);
	return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

}

void showAboutDialog(QWidget* parent, const std::vector<CPluginEngine::PluginInfo>& activePlugins)
{
	const CAboutDialog::Acknowledgement acknowledgements[] = {
		{ QObject::tr("Terminal UI framework"),        "Turbo Vision by magiblot",    "https://github.com/magiblot/tvision",                   "MIT, Borland's release terms" },
		{ QObject::tr("Syntax highlighter"),           "syntax-highlighting by KDE",  "https://invent.kde.org/frameworks/syntax-highlighting", "MIT" },
		{ QObject::tr("Hash map"),                     "unordered_dense by martinus", "https://github.com/martinus/unordered_dense",           "MIT" },
		{ QObject::tr("Hash map"),                     "Boost.Unordered by boostorg", "https://github.com/boostorg/unordered",                 "BSL 1.0" },
		{ QObject::tr("Move-only function wrapper"),   "function2 by Naios",          "https://github.com/Naios/function2",                    "BSL 1.0" },
		{ QObject::tr("Unit testing framework"),       "Catch2 v2 by catchorg",       "https://github.com/catchorg/Catch2/tree/v2.x",          "BSL 1.0" },
		{ QObject::tr("Compile-time enum reflection"), "magic_enum by Neargye",       "https://github.com/Neargye/magic_enum",                 "MIT" },
	};

	CAboutDialog dialog(VERSION_STRING, parent, "2013");
	dialog.addAcknowledgements(acknowledgements);

	QListWidget* plugins = new QListWidget(&dialog);
	plugins->setSelectionMode(QAbstractItemView::NoSelection);

	// The Windows 11 style inflates CT_ItemViewItem height; padding cannot shrink it, only an explicit height can.
	// Requires NoSelection: a QSS-styled item view stops taking selection colors from the palette.
	const int rowHeight = plugins->fontMetrics().lineSpacing() + 2;
	plugins->setStyleSheet(QString{ "QListWidget::item { height: %1px; }" }.arg(rowHeight));

	constexpr int MIN_PLUGIN_ROWS = 5;
	plugins->setMinimumHeight(MIN_PLUGIN_ROWS * rowHeight + 2 * plugins->frameWidth());

	for (const CPluginEngine::PluginInfo& plugin: activePlugins)
	{
		QString item = plugin.name + " (" + pluginTypeName(plugin.type) + ")";
		if (!plugin.description.isEmpty())
			item += " - " + plugin.description;

		plugins->addItem(item);
	}

	QVBoxLayout& layout = dialog.customContentLayout();
	layout.addSpacing(30);
	layout.addWidget(new QLabel(QObject::tr("Active plugins:"), &dialog));
	layout.addWidget(plugins, 1);

	// Explicit size: the plugin list's own size hint would otherwise drive the dialog's dimensions.
	dialog.resize(387, 422);
	dialog.exec();
}
