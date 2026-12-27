#pragma once

#include "foldersummary.h"
#include "readmetext.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <atomic>
#include <memory>
#include <optional>

class CPluginProxy;

class QPushButton;
class QTextBrowser;

// The text of a folder's README, its beginning until the user asks for all of it.
// The file is read on the application's thread pool, and only while the view is active. Images are not loaded.
class CReadmeView final : public QWidget
{
public:
	explicit CReadmeView(CPluginProxy& proxy, QWidget* parent = nullptr);
	~CReadmeView() override;

	// Keeps the text if the file is the same as before and could be read
	void setFile(std::optional<ReadmeFile> file);
	void setActive(bool active);
	// Returns at once: a file being read stays open until it is read
	void stop();

protected:
	void resizeEvent(QResizeEvent* event) override;

private:
	void startReading();
	void cancelReading();
	void showReadme();
	void showMessage(const QString& text);
	void updateLayout();

private:
	CPluginProxy& _proxy;
	std::optional<ReadmeFile> _file;
	std::optional<ReadmeText> _readme; // Of _file, once it is read
	bool _showAll = false;
	bool _partOfTextLaidOut = false;
	bool _active = false;
	// Shared with the task that reads _file, and set when its text is no longer wanted. Null when no task runs.
	std::shared_ptr<std::atomic_bool> _cancelled;
	QTimer _startTimer;
	QWidget* _textArea = nullptr; // Clips _browser, which is as tall as its text: the page scrolls, not the browser
	QTextBrowser* _browser = nullptr;
	QPushButton* _showAllButton = nullptr;
};
