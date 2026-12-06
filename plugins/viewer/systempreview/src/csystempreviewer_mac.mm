#include "csystempreviewer.h"


// Submodule includes
#include "assert/advanced_assert.h"


DISABLE_COMPILER_WARNINGS
#include <QAbstractNativeEventFilter>
#include <QApplication>
#include <QVBoxLayout>
#include <QWindow>
RESTORE_COMPILER_WARNINGS

#import <AppKit/AppKit.h>
#import <Quartz/Quartz.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// Hosts Quick Look's preview view, which loads the file in the background.
// Keys the preview does not use go up the chain of responders to Qt's view of the window: the app's shortcuts still fire.
struct CSystemPreviewer::Impl final : private QAbstractNativeEventFilter
{
	explicit Impl(CSystemPreviewer& previewer);
	~Impl() override;

	void load(const QString& path);
	void unload();

	bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

	// Keys reach Qt only through its own view
	void moveFocusOutOfPreview() const;
	void moveFocusIntoPreview() const;
	[[nodiscard]] bool isInPreview(NSResponder* responder) const;

	CSystemPreviewer& _previewer;
	QLPreviewView* const _view; // Owned; Qt's window for the view holds a reference of its own
	QWidget* _container = nullptr;
	bool _loaded = false;
};

// The types of Quick Look's own previewers, as `qlmanage -m` and the preview extensions' Info.plists list them on macOS 27: no API lists them.
// Left out: text and web formats, which the text viewer serves; package types, since the viewer takes only files; Apple's niche formats.
static NSArray<UTType*>* previewableTypes()
{
	static NSArray<UTType*>* const types = [] {
		NSString* const identifiers[] = {
			@"public.image", @"public.audiovisual-content", @"com.adobe.pdf", @"public.rtf", @"public.font", @"com.adobe.illustrator.ai-image",
			@"public.3d-content", @"com.apple.reality",
			// Office
			@"com.microsoft.word.doc", @"com.microsoft.word.dot", @"com.microsoft.word.stationery",
			@"com.microsoft.excel.xls", @"com.microsoft.excel.xlt",
			@"com.microsoft.powerpoint.ppt", @"com.microsoft.powerpoint.pot", @"com.microsoft.powerpoint.pps",
			@"org.openxmlformats.wordprocessingml.document", @"org.openxmlformats.wordprocessingml.document.macroenabled",
			@"org.openxmlformats.wordprocessingml.template", @"org.openxmlformats.wordprocessingml.template.macroenabled",
			@"org.openxmlformats.spreadsheetml.sheet", @"org.openxmlformats.spreadsheetml.sheet.macroenabled",
			@"org.openxmlformats.spreadsheetml.template", @"org.openxmlformats.spreadsheetml.template.macroenabled",
			@"org.openxmlformats.presentationml.presentation", @"org.openxmlformats.presentationml.presentation.macroenabled",
			@"org.openxmlformats.presentationml.slideshow", @"org.openxmlformats.presentationml.slideshow.macroenabled",
			@"org.openxmlformats.presentationml.template", @"org.openxmlformats.presentationml.template.macroenabled",
			// iWork
			@"com.apple.iwork.pages.sffpages", @"com.apple.iwork.pages.sfftemplate", @"com.apple.iwork.pages.pages", @"com.apple.iwork.pages.template",
			@"com.apple.iwork.pages.pages-tef", @"com.apple.iwork.numbers.sffnumbers", @"com.apple.iwork.numbers.sfftemplate",
			@"com.apple.iwork.numbers.numbers", @"com.apple.iwork.numbers.template", @"com.apple.iwork.numbers.numbers-tef",
			@"com.apple.iwork.keynote.sffkey", @"com.apple.iwork.keynote.sffkth", @"com.apple.iwork.keynote.key", @"com.apple.iwork.keynote.kth",
			@"com.apple.iwork.keynote.key-tef", @"com.apple.keynote.key",
			// Certificates and keychains
			@"public.x509-certificate", @"public.x509-printable-encoded-archive", @"com.rsa.pkcs-12", @"com.apple.keychain",
			// Clippings and Internet locations
			@"com.apple.finder.textclipping", @"com.apple.finder.pictclipping", @"com.apple.pict", @"com.apple.internet-location",
		};

		// An identifier unknown to this macOS gives no type
		NSMutableArray<UTType*>* knownTypes = [[NSMutableArray alloc] init];
		for (NSString* identifier : identifiers)
		{
			if (UTType* type = [UTType typeWithIdentifier:identifier])
				[knownTypes addObject:type];
		}

		return knownTypes;
	}();
	return types;
}

// Autoreleased. Resolved: Quick Look shows only a symlink's icon (measured), and the type that matters is the target's.
static NSURL* resolvedFileUrl(const QString& path)
{
	return [NSURL fileURLWithPath:path.toNSString()].URLByResolvingSymlinksInPath;
}

CSystemPreviewer::Impl::Impl(CSystemPreviewer& previewer) :
	_previewer{ previewer },
	_view{ [[QLPreviewView alloc] initWithFrame:NSZeroRect style:QLPreviewViewStyleNormal] }
{
	_view.shouldCloseWithWindow = NO; // ~Impl closes it: a closed view accepts no further files

	QWindow* const viewWindow = QWindow::fromWinId(reinterpret_cast<WId>(_view));
	assert_r(viewWindow);
	_container = QWidget::createWindowContainer(viewWindow, &previewer);

	auto* layout = new QVBoxLayout(&previewer);
	layout->setContentsMargins({});
	layout->addWidget(_container);
	_container->hide();

	QCoreApplication::instance()->installNativeEventFilter(this);
}

CSystemPreviewer::Impl::~Impl()
{
	unload();
	[_view close];
	[_view release];
}

void CSystemPreviewer::Impl::load(const QString& path)
{
	assert_and_return_r(!_loaded, );

	@autoreleasepool
	{
		_view.previewItem = resolvedFileUrl(path);
	}

	_loaded = true;
	_container->show();
	if (_previewer.hasFocus())
		moveFocusIntoPreview();
}

void CSystemPreviewer::Impl::unload()
{
	if (!_loaded)
		return;

	_loaded = false;
	// Hiding the view would pass the first responder on to the next view in the window's loop of key views
	moveFocusOutOfPreview();
	// Hiding a focused widget moves Qt's focus on along the focus chain, possibly out of the viewer
	if (_container->hasFocus())
		_previewer.setFocus(Qt::OtherFocusReason);
	_container->hide();
	_view.previewItem = nil;
}

bool CSystemPreviewer::Impl::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* /*result*/)
{
	if (!_loaded || eventType != "mac_generic_NSEvent")
		return false;

	auto* event = static_cast<NSEvent*>(message);
	switch (event.type)
	{
	case NSEventTypeLeftMouseDown:
	case NSEventTypeRightMouseDown:
	case NSEventTypeOtherMouseDown:
		break;
	default:
		return false;
	}

	// Qt does not see clicks in the preview, so its focus follows them here
	NSView* contentView = event.window.contentView;
	if (event.window != _view.window || !contentView || _previewer.hasFocus())
		return false;

	if (isInPreview([contentView hitTest:[contentView.superview convertPoint:event.locationInWindow fromView:nil]]))
		_previewer.setFocus(Qt::MouseFocusReason);

	return false;
}

void CSystemPreviewer::Impl::moveFocusOutOfPreview() const
{
	NSWindow* window = _view.window;
	if (window && isInPreview(window.firstResponder))
		[window makeFirstResponder:reinterpret_cast<NSView*>(_previewer.window()->winId())];
}

void CSystemPreviewer::Impl::moveFocusIntoPreview() const
{
	NSWindow* window = _view.window;
	if (window && !isInPreview(window.firstResponder))
		[window makeFirstResponder:_view];
}

bool CSystemPreviewer::Impl::isInPreview(NSResponder* responder) const
{
	return [responder isKindOfClass:[NSView class]] && [static_cast<NSView*>(responder) isDescendantOf:_view];
}


CSystemPreviewer::CSystemPreviewer(QWidget* parent) :
	QWidget(parent),
	_impl{ std::make_unique<Impl>(*this) }
{
}

CSystemPreviewer::~CSystemPreviewer() = default;

bool CSystemPreviewer::canPreview(const QString& path)
{
	@autoreleasepool
	{
		UTType* type = nil;
		if (![resolvedFileUrl(path) getResourceValue:&type forKey:NSURLContentTypeKey error:nil] || !type)
			return false;

		// By conformance: Quick Look picks a previewer by a parent type, such as public.image for public.jpeg
		for (UTType* previewableType in previewableTypes())
		{
			if ([type conformsToType:previewableType])
				return true;
		}

		return false;
	}
}

// Thumbnails are not implemented on macOS: the viewer shows Quick Look's previews only.
// The viewer still asks for a thumbnail of a file that is no longer previewable when its load starts, such as one deleted meanwhile.
bool CSystemPreviewer::hasThumbnailProvider(const QString& /*path*/)
{
	return false;
}

QImage CSystemPreviewer::thumbnail(const QString& /*path*/, int /*requestedSize*/)
{
	return {};
}

QString CSystemPreviewer::load(const QString& path)
{
	_impl->load(path);
	return {};
}

void CSystemPreviewer::unload()
{
	_impl->unload();
}

bool CSystemPreviewer::isLoaded() const
{
	return _impl->_loaded;
}

void CSystemPreviewer::focusInEvent(QFocusEvent* event)
{
	QWidget::focusInEvent(event);
	if (_impl->_loaded)
		_impl->moveFocusIntoPreview();
}

void CSystemPreviewer::focusOutEvent(QFocusEvent* event)
{
	QWidget::focusOutEvent(event);

	// Qt focuses the window container when the preview view itself is the first responder as the window becomes key
	if (const QWidget* focusWidget = QApplication::focusWidget(); focusWidget && isAncestorOf(focusWidget))
		return;

	_impl->moveFocusOutOfPreview();
}
