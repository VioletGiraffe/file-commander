#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QImage>
#include <QWidget>
RESTORE_COMPILER_WARNINGS

#include <memory>

// The operating system's previewer for a file, shown in this widget.
// Passes its Qt focus on to the previewer; a click into the previewer gives it Qt's focus.
// Implemented per platform in csystempreviewer_<platform>, except the platform-neutral thumbnail().
class CSystemPreviewer final : public QWidget
{
public:
	explicit CSystemPreviewer(QWidget* parent);
	~CSystemPreviewer() override;

	// Whether the system has a previewer for the file that this widget can show
	[[nodiscard]] static bool canPreview(const QString& path);
	// Whether the system has a thumbnail provider for the file's type. It can still produce nothing for a given file.
	[[nodiscard]] static bool hasThumbnailProvider(const QString& path);
	// The system's thumbnail of the file, never upscaled: around requestedSize, or the source's own size when that is smaller.
	// Null when there is none. Any thread; blocks, for hundreds of ms when the provider decodes a video.
	[[nodiscard]] static QImage thumbnail(const QString& path, int requestedSize);

	// Empty on success, and when unload() cancels the load meanwhile; otherwise the message for the user.
	// Requires that nothing is loaded. Fails while another load() runs.
	// The previewer can be deleted during the call: the caller must check before touching it or its owner.
	[[nodiscard]] QString load(const QString& path);
	// Releases the file and clears the preview
	void unload();
	[[nodiscard]] bool isLoaded() const;

protected:
	void focusInEvent(QFocusEvent* event) override;
	void focusOutEvent(QFocusEvent* event) override;

private:
	struct Impl;
	std::unique_ptr<Impl> _impl;
};
