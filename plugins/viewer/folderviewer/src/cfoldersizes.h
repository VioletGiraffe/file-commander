#pragma once

#include "foldersizes.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QTimer>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <memory>
#include <stdint.h>
#include <vector>

class QPushButton;

// The largest files and subfolders of a folder, with bars in proportion to their sizes. The bars grow while the subfolders are scanned.
// Scans only while active: a subfolder's size needs a recursive scan.
class CFolderSizes final : public QWidget
{
	Q_OBJECT
public:
	// scanPool: for the size scans only, since a scan holds the pool's workers until it ends
	explicit CFolderSizes(CThreadPool& scanPool, QWidget* parent = nullptr);

	// scanUnasked: false to scan only once the user clicks a button
	void setSource(FolderSizesSource source, bool scanUnasked);
	void setActive(bool active);
	// Returns once no folder is open for the scan. After it, only the button starts a scan of this source.
	void stopAndWait();

	[[nodiscard]] QSize sizeHint() const override;
	[[nodiscard]] QSize minimumSizeHint() const override;

signals:
	// The text to head this widget with: the total size, as far as it is known
	void titleChanged(const QString& title);

protected:
	bool event(QEvent* event) override;
	void paintEvent(QPaintEvent* event) override;

private:
	enum class State { NotScanned, Scanning, Complete };

	void scanWhenDue();
	void startScan();
	void cancelScan();
	void showScanProgress();
	void setState(State state);
	void discardSizes();
	void updateItems();

	[[nodiscard]] QString title() const;
	[[nodiscard]] int rowHeight() const;
	[[nodiscard]] QRect rowRect(size_t index) const;
	[[nodiscard]] uint64_t itemsNotListed() const;

private:
	CThreadPool& _scanPool;
	FolderSizesSource _source;
	std::vector<uint64_t> _subfolderSizes; // In the order of _source.subfolders
	std::vector<SizedItem> _items; // On display, largest first
	State _state = State::Complete;
	bool _scanUnasked = false;
	bool _active = false;
	std::unique_ptr<CFolderSizeScan> _scan; // While Scanning
	QTimer _startTimer;
	QTimer _progressTimer;
	QPushButton* _scanButton = nullptr;
};
