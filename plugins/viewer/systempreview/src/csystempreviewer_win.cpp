#include "csystempreviewer.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "system/shellextension.hpp"
#include "system/shellidlist.hpp"
#include "system/systemthumbnail.hpp"
#include "utility/on_scope_exit.hpp"


DISABLE_COMPILER_WARNINGS
#include <QAbstractNativeEventFilter>
#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QKeySequence>
#include <QPointer>
#include <QShortcut>
#include <QVBoxLayout>
RESTORE_COMPILER_WARNINGS

#include <Windows.h>
#include <ShObjIdl.h>
#include <Shlwapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

// Hosts the preview handler registered for the file's type, inside this process.
// While a handler window has the focus, the keys of the hosting window's shortcuts go to the app, and every other key to the handler.
// Every handler call holds its own reference to the handler and to what it passes: unload() and ~Impl can run during the call.
struct CSystemPreviewer::Impl final : public QObject, private QAbstractNativeEventFilter
{
	class Frame;

	explicit Impl(CSystemPreviewer& previewer);
	~Impl() override;

	QString load(const QString& path);
	void unload();

	// A key the handler passes back to its frame. True if the app takes it.
	bool takeKeyFromHandler(const MSG& message);

	bool eventFilter(QObject* watched, QEvent* event) override;
	bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

	void updatePreviewRect();

	// Replaces the accelerator table with the shortcuts that can fire while the previewer has the focus
	void collectHostAccelerators();
	[[nodiscard]] bool isHostAccelerator(const MSG& message) const;
	// Gives the previewer Qt's focus and posts the key to Qt
	void returnKeyToApp(const MSG& message);

	// Keys reach Qt only through its own windows
	void moveFocusOutOfPreview() const;
	[[nodiscard]] bool isInPreview(HWND window) const;

	struct ComApartment {
		ComApartment() noexcept;
		~ComApartment();
		const bool initialized;
	};

	// Declared first, destroyed last: the COM objects below are released before COM is uninitialized
	ComApartment _comApartment;

	CSystemPreviewer& _previewer;
	// A native widget makes its siblings native, and through them its ancestors: the host is the previewer's only child
	QWidget* _previewHost = nullptr; // Native, with alien ancestors: the handler's windows are its children

	ComPtr<IPreviewHandler> _handler;
	ComPtr<Frame> _frame;
	enum class LoadInterruption { None, Unloaded, Destroyed };
	LoadInterruption* _loadInterruption = nullptr; // The running load()'s state; null while no load runs
	struct HostAccelerator {
		ACCEL accelerator;
		QPointer<QObject> owner; // The QAction or QShortcut: Qt fires the key only while the owner is enabled
	};
	std::vector<HostAccelerator> _hostAccelerators;
	HACCEL _hostAcceleratorTable = nullptr;
};

// The handler's site: takes back the keys the handler does not use
class CSystemPreviewer::Impl::Frame final : public IPreviewHandlerFrame
{
public:
	explicit Frame(Impl& impl) noexcept : _impl{ &impl } {}

	// A handler may keep its site past the previewer's lifetime
	void detach() noexcept { _impl = nullptr; }

	void setAccelerators(const HACCEL table, const UINT count) noexcept
	{
		_accelerators = table;
		_acceleratorCount = count;
	}

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override
	{
		if (!object)
			return E_POINTER;

		if (iid != __uuidof(IUnknown) && iid != __uuidof(IPreviewHandlerFrame))
		{
			*object = nullptr;
			return E_NOINTERFACE;
		}

		*object = static_cast<IPreviewHandlerFrame*>(this);
		AddRef();
		return S_OK;
	}

	ULONG STDMETHODCALLTYPE AddRef() override
	{
		return static_cast<ULONG>(::InterlockedIncrement(&_refCount));
	}

	ULONG STDMETHODCALLTYPE Release() override
	{
		const LONG count = ::InterlockedDecrement(&_refCount);
		if (count == 0)
			delete this;

		return static_cast<ULONG>(count);
	}

	HRESULT STDMETHODCALLTYPE GetWindowContext(PREVIEWHANDLERFRAMEINFO* info) override
	{
		if (!info)
			return E_POINTER;

		info->haccel = _accelerators;
		info->cAccelEntries = _acceleratorCount;
		return S_OK;
	}

	HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* message) override
	{
		return message && _impl && _impl->takeKeyFromHandler(*message) ? S_OK : S_FALSE;
	}

private:
	Impl* _impl;
	HACCEL _accelerators = nullptr;
	UINT _acceleratorCount = 0;
	LONG _refCount = 1;
};

// Windows' text previewer: it also claims binary formats, and the text viewer shows text better
static constexpr CLSID WindowsTextPreviewer{ 0x1531d583, 0x8375, 0x4d3f, { 0xb5, 0xfb, 0xd2, 0x3b, 0xbd, 0x16, 0x9f, 0x22 } };

static HRESULT initializeHandler(IPreviewHandler& handler, const QString& path)
{
	const QString nativePath = QDir::toNativeSeparators(path);
	const auto* nativePathW = reinterpret_cast<const wchar_t*>(nativePath.utf16());

	if (ComPtr<IInitializeWithStream> withStream; SUCCEEDED(handler.QueryInterface(IID_PPV_ARGS(&withStream))))
	{
		ComPtr<IStream> stream;
		const HRESULT opened = ::SHCreateStreamOnFileEx(nativePathW, STGM_READ | STGM_SHARE_DENY_NONE, FILE_ATTRIBUTE_NORMAL, FALSE, nullptr, &stream);
		return SUCCEEDED(opened) ? withStream->Initialize(stream.Get(), STGM_READ) : opened;
	}

	if (ComPtr<IInitializeWithItem> withItem; SUCCEEDED(handler.QueryInterface(IID_PPV_ARGS(&withItem))))
	{
		ComPtr<IShellItem> item;
		const HRESULT created = shellItemForPath(nativePathW, &item);
		return SUCCEEDED(created) ? withItem->Initialize(item.Get(), STGM_READ) : created;
	}

	if (ComPtr<IInitializeWithFile> withFile; SUCCEEDED(handler.QueryInterface(IID_PPV_ARGS(&withFile))))
		return withFile->Initialize(nativePathW, STGM_READ);

	return E_NOINTERFACE;
}

static void applyColors(IPreviewHandler& handler, const QPalette& palette)
{
	ComPtr<IPreviewHandlerVisuals> visuals;
	if (FAILED(handler.QueryInterface(IID_PPV_ARGS(&visuals))))
		return;

	const auto colorRef = [](const QColor& color) { return RGB(color.red(), color.green(), color.blue()); };
	visuals->SetBackgroundColor(colorRef(palette.color(QPalette::Base)));
	visuals->SetTextColor(colorRef(palette.color(QPalette::Text)));
}

// Adds FSHIFT to flags where the layout types the key with Shift
static std::optional<WORD> virtualKeyOf(const Qt::Key key, const bool keypad, BYTE& flags)
{
	if (keypad)
	{
		if (key >= Qt::Key_0 && key <= Qt::Key_9)
			return static_cast<WORD>(VK_NUMPAD0 + (key - Qt::Key_0));

		switch (key)
		{
		case Qt::Key_Plus: return VK_ADD;
		case Qt::Key_Minus: return VK_SUBTRACT;
		case Qt::Key_Asterisk: return VK_MULTIPLY;
		case Qt::Key_Slash: return VK_DIVIDE;
		case Qt::Key_Period: return VK_DECIMAL;
		default: break; // Enter and the navigation keys share their virtual keys with the main keyboard's
		}
	}

	// Qt's codes for letters and digits are their virtual keys
	if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9))
		return static_cast<WORD>(key);

	if (key >= Qt::Key_F1 && key <= Qt::Key_F24)
		return static_cast<WORD>(VK_F1 + (key - Qt::Key_F1));

	switch (key)
	{
	case Qt::Key_Escape: return VK_ESCAPE;
	case Qt::Key_Tab: return VK_TAB;
	case Qt::Key_Backtab:
		flags |= FSHIFT;
		return VK_TAB;
	case Qt::Key_Backspace: return VK_BACK;
	case Qt::Key_Return:
	case Qt::Key_Enter: return VK_RETURN;
	case Qt::Key_Insert: return VK_INSERT;
	case Qt::Key_Delete: return VK_DELETE;
	case Qt::Key_Home: return VK_HOME;
	case Qt::Key_End: return VK_END;
	case Qt::Key_PageUp: return VK_PRIOR;
	case Qt::Key_PageDown: return VK_NEXT;
	case Qt::Key_Left: return VK_LEFT;
	case Qt::Key_Up: return VK_UP;
	case Qt::Key_Right: return VK_RIGHT;
	case Qt::Key_Down: return VK_DOWN;
	case Qt::Key_Space: return VK_SPACE;
	default: break;
	}

	// Punctuation: its key depends on the keyboard layout
	if (key > Qt::Key_Space && key <= Qt::Key_AsciiTilde)
	{
		const SHORT scan = ::VkKeyScanW(static_cast<wchar_t>(key));
		if (scan == -1 || (HIBYTE(scan) & 6) != 0) // Absent from the layout, or typed with Ctrl or Alt
			return {};

		if ((HIBYTE(scan) & 1) != 0)
			flags |= FSHIFT;

		return LOBYTE(scan);
	}

	return {};
}

static std::optional<ACCEL> acceleratorOf(const QKeyCombination combination)
{
	const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
	if (modifiers.testFlag(Qt::MetaModifier)) // The Windows key
		return {};

	BYTE flags = FVIRTKEY;
	if (modifiers.testFlag(Qt::ControlModifier))
		flags |= FCONTROL;
	if (modifiers.testFlag(Qt::ShiftModifier))
		flags |= FSHIFT;
	if (modifiers.testFlag(Qt::AltModifier))
		flags |= FALT;

	const auto key = virtualKeyOf(combination.key(), modifiers.testFlag(Qt::KeypadModifier), flags);
	if (!key)
		return {};

	return ACCEL{ .fVirt = flags, .key = *key, .cmd = 0 };
}

// Whether a shortcut with this context, added to these objects, can fire while the focus is in focusWidget
static bool canFireWithFocusIn(const QWidget& focusWidget, const Qt::ShortcutContext context, const QList<QObject*>& owners)
{
	if (context == Qt::WindowShortcut || context == Qt::ApplicationShortcut)
		return true;

	return std::any_of(owners.cbegin(), owners.cend(), [&](const QObject* owner) {
		const auto* widget = qobject_cast<const QWidget*>(owner);
		return widget && (widget == &focusWidget || (context == Qt::WidgetWithChildrenShortcut && widget->isAncestorOf(&focusWidget)));
	});
}

// False for a destroyed owner. A hidden action is disabled too.
static bool isShortcutOwnerEnabled(const QObject* owner)
{
	if (const auto* action = qobject_cast<const QAction*>(owner))
		return action->isEnabled();

	if (const auto* shortcut = qobject_cast<const QShortcut*>(owner))
		return shortcut->isEnabled();

	return false;
}

CSystemPreviewer::Impl::ComApartment::ComApartment() noexcept :
	initialized{ SUCCEEDED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) }
{
}

// Each successful init, S_FALSE included, needs an uninit
CSystemPreviewer::Impl::ComApartment::~ComApartment()
{
	if (initialized)
		::CoUninitialize();
}

CSystemPreviewer::Impl::Impl(CSystemPreviewer& previewer) :
	_previewer{ previewer },
	_previewHost{ new QWidget(&previewer) }
{
	_previewHost->setAttribute(Qt::WA_DontCreateNativeAncestors);
	_previewHost->setAttribute(Qt::WA_NativeWindow);
	_previewHost->installEventFilter(this);

	auto* layout = new QVBoxLayout(&previewer);
	layout->setContentsMargins({});
	layout->addWidget(_previewHost);
	_previewHost->hide();

	_frame.Attach(new Frame{ *this });
	QCoreApplication::instance()->installNativeEventFilter(this);
}

CSystemPreviewer::Impl::~Impl()
{
	unload();
	if (_loadInterruption) // A load() further up the stack, in a handler call
		*_loadInterruption = LoadInterruption::Destroyed;

	_previewHost->removeEventFilter(this);
	_frame->detach();
	if (_hostAcceleratorTable)
		::DestroyAcceleratorTable(_hostAcceleratorTable);
}

// Empty when the file's extension has no preview handler that this previewer can use
static std::optional<CLSID> previewHandlerFor(const QString& path)
{
	const QString suffix = QFileInfo(path).suffix();
	if (suffix.isEmpty())
		return {};

	// In process only: a handler registered for 32-bit processes alone runs in Explorer's 32-bit preview host
	const QString extension = '.' + suffix;
	const std::optional<CLSID> handler = inProcessShellExtension(reinterpret_cast<const wchar_t*>(extension.utf16()), __uuidof(IPreviewHandler));
	if (!handler || *handler == WindowsTextPreviewer)
		return {};

	return handler;
}

bool CSystemPreviewer::Impl::takeKeyFromHandler(const MSG& message)
{
	if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
		return false;

	// A handler passes back Tab and Shift+Tab to move the focus out of the preview
	if (message.wParam != VK_TAB && !isHostAccelerator(message))
		return false;

	returnKeyToApp(message);
	return true;
}

bool CSystemPreviewer::Impl::eventFilter(QObject* watched, QEvent* event)
{
	if (watched == _previewHost && (event->type() == QEvent::Resize || event->type() == QEvent::DevicePixelRatioChange))
		updatePreviewRect();

	return QObject::eventFilter(watched, event);
}

bool CSystemPreviewer::Impl::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* /*result*/)
{
	// Every queued message Qt's event loop takes passes here, the handler's windows' too
	if (!_handler || eventType != "windows_generic_MSG")
		return false;

	MSG& msg = *static_cast<MSG*>(message);
	switch (msg.message)
	{
	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
	case WM_MBUTTONDOWN:
	case WM_XBUTTONDOWN:
		// Qt does not see clicks in the handler's windows, so its focus follows them here
		if (isInPreview(msg.hwnd) && !_previewer.hasFocus())
			_previewer.setFocus(Qt::MouseFocusReason);

		return false;
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:
	{
		if (!isInPreview(msg.hwnd))
			return false;

		if (isHostAccelerator(msg))
		{
			returnKeyToApp(msg);
			return true;
		}

		// The handler's own accelerators; any other key goes on to its window
		const ComPtr<IPreviewHandler> handler = _handler;
		return handler->TranslateAccelerator(&msg) == S_OK;
	}
	default:
		return false;
	}
}

// A handler that dispatches messages during its calls runs app code mid-load; none of the handlers measured does (Edge's PDF, RTF, MHTML, fonts).
//   unload() meanwhile - cancels this load, so the file does not stay held
//   load() meanwhile - fails
//   deleting the previewer meanwhile - abandons this load without touching the destroyed object
QString CSystemPreviewer::Impl::load(const QString& path)
{
	const auto failure = [](const HRESULT result) {
		return CSystemPreviewer::tr("The previewer could not show this file (error 0x%1)").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
	};
	assert_and_return_r(!_handler, failure(E_UNEXPECTED));
	if (_loadInterruption)
		return failure(E_UNEXPECTED);

	// After every handler call: on Destroyed, only locals may be touched
	LoadInterruption interruption = LoadInterruption::None;
	_loadInterruption = &interruption;
	EXEC_ON_SCOPE_EXIT([this, &interruption] {
		if (interruption != LoadInterruption::Destroyed)
			_loadInterruption = nullptr;
	});

	const auto handlerId = previewHandlerFor(path);
	if (!handlerId)
		return failure(REGDB_E_CLASSNOTREG);

	ComPtr<IPreviewHandler> handler;
	HRESULT result = ::CoCreateInstance(*handlerId, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&handler));
	if (SUCCEEDED(result))
		result = initializeHandler(*handler.Get(), path);

	if (interruption != LoadInterruption::None)
		return {};

	if (FAILED(result))
		return failure(result);

	ComPtr<IObjectWithSite> site;
	const auto abandon = [&] {
		handler->Unload();
		if (site)
			site->SetSite(nullptr);
	};

	collectHostAccelerators();
	const QPalette palette = _previewer.palette();
	const ComPtr<Frame> frame = _frame; // ~Impl releases _frame
	if (SUCCEEDED(handler.As(&site)))
		site->SetSite(frame.Get());

	applyColors(*handler.Get(), palette);
	if (interruption != LoadInterruption::None)
	{
		abandon();
		return {};
	}

	_previewHost->show();

	const auto host = reinterpret_cast<HWND>(_previewHost->winId());
	RECT rect{};
	::GetClientRect(host, &rect);

	const HWND focusBeforePreview = ::GetFocus();
	result = handler->SetWindow(host, &rect);
	if (SUCCEEDED(result) && interruption == LoadInterruption::None)
		result = handler->DoPreview();

	// Never takes the focus by itself: in quick view, the file list keeps it.
	// Uses locals only: the previewer may have been deleted during the calls above.
	if (focusBeforePreview && !::IsChild(host, focusBeforePreview) && ::IsChild(host, ::GetFocus()))
		::SetFocus(focusBeforePreview);

	if (SUCCEEDED(result) && interruption == LoadInterruption::None)
	{
		// A resize during the calls above reached no handler: _handler is not set yet
		::GetClientRect(host, &rect);
		handler->SetRect(&rect);
		if (interruption == LoadInterruption::None && _previewer.hasFocus())
			handler->SetFocus();
	}

	if (interruption != LoadInterruption::None || FAILED(result))
	{
		abandon();
		if (interruption == LoadInterruption::Destroyed)
			return {};

		_previewHost->hide();
		return interruption == LoadInterruption::Unloaded ? QString{} : failure(result);
	}

	_handler = std::move(handler);
	return {};
}

void CSystemPreviewer::Impl::unload()
{
	if (_loadInterruption)
		*_loadInterruption = LoadInterruption::Unloaded;

	// Taken out first: an unload() re-entering from the calls below finds nothing to unload
	const ComPtr<IPreviewHandler> handler = std::move(_handler);
	if (!handler)
		return;

	// Destroying the focused handler window would leave the keyboard focus nowhere
	moveFocusOutOfPreview();
	_previewHost->hide();

	// Locals only from here: deleting the previewer during these calls destroys this object
	handler->Unload();
	if (ComPtr<IObjectWithSite> site; SUCCEEDED(handler.As(&site)))
		site->SetSite(nullptr);
}

void CSystemPreviewer::Impl::updatePreviewRect()
{
	const ComPtr<IPreviewHandler> handler = _handler;
	if (!handler)
		return;

	RECT rect{};
	::GetClientRect(reinterpret_cast<HWND>(_previewHost->winId()), &rect);
	handler->SetRect(&rect);
}

void CSystemPreviewer::Impl::collectHostAccelerators()
{
	_hostAccelerators.clear();
	const auto append = [this](QObject* owner, const QList<QKeySequence>& sequences) {
		for (const QKeySequence& sequence : sequences)
		{
			if (sequence.count() != 1)
				continue;

			if (const auto accelerator = acceleratorOf(sequence[0]))
				_hostAccelerators.push_back({ *accelerator, owner });
		}
	};

	const QWidget* hostWindow = _previewer.window();
	for (QAction* action : hostWindow->findChildren<QAction*>())
	{
		if (canFireWithFocusIn(_previewer, action->shortcutContext(), action->associatedObjects()))
			append(action, action->shortcuts());
	}

	for (QShortcut* shortcut : hostWindow->findChildren<QShortcut*>())
	{
		if (canFireWithFocusIn(_previewer, shortcut->context(), { shortcut->parent() }))
			append(shortcut, shortcut->keys());
	}

	if (_hostAcceleratorTable)
		::DestroyAcceleratorTable(_hostAcceleratorTable);

	// The handler reads the table on its own, so it lists the keys whatever their owners' state
	std::vector<ACCEL> table;
	table.reserve(_hostAccelerators.size());
	for (const HostAccelerator& hostAccelerator : _hostAccelerators)
		table.push_back(hostAccelerator.accelerator);

	_hostAcceleratorTable = table.empty() ? nullptr : ::CreateAcceleratorTableW(table.data(), static_cast<int>(table.size()));
	_frame->setAccelerators(_hostAcceleratorTable, _hostAcceleratorTable ? static_cast<UINT>(table.size()) : 0);
}

bool CSystemPreviewer::Impl::isHostAccelerator(const MSG& message) const
{
	BYTE flags = FVIRTKEY;
	if (::GetKeyState(VK_CONTROL) < 0)
		flags |= FCONTROL;
	if (::GetKeyState(VK_SHIFT) < 0)
		flags |= FSHIFT;
	if (::GetKeyState(VK_MENU) < 0)
		flags |= FALT;

	const auto key = static_cast<WORD>(message.wParam);
	return std::any_of(_hostAccelerators.cbegin(), _hostAccelerators.cend(), [&](const HostAccelerator& hostAccelerator) {
		return hostAccelerator.accelerator.key == key && hostAccelerator.accelerator.fVirt == flags && isShortcutOwnerEnabled(hostAccelerator.owner.data());
	});
}

void CSystemPreviewer::Impl::returnKeyToApp(const MSG& message)
{
	_previewer.setFocus(Qt::OtherFocusReason); // Qt sends a key to its focus widget
	::PostMessageW(reinterpret_cast<HWND>(_previewer.window()->winId()), message.message, message.wParam, message.lParam);
}

void CSystemPreviewer::Impl::moveFocusOutOfPreview() const
{
	if (isInPreview(::GetFocus()))
		::SetFocus(reinterpret_cast<HWND>(_previewer.window()->winId()));
}

bool CSystemPreviewer::Impl::isInPreview(const HWND window) const
{
	const auto host = reinterpret_cast<HWND>(_previewHost->internalWinId());
	return window && host && ::IsChild(host, window);
}


CSystemPreviewer::CSystemPreviewer(QWidget* parent) :
	QWidget(parent),
	_impl{ std::make_unique<Impl>(*this) }
{
}

CSystemPreviewer::~CSystemPreviewer() = default;

bool CSystemPreviewer::canPreview(const QString& path)
{
	return previewHandlerFor(path).has_value();
}

bool CSystemPreviewer::hasThumbnailProvider(const QString& path)
{
	return ::hasThumbnailProvider(QDir::toNativeSeparators(path).toStdWString());
}

QImage CSystemPreviewer::thumbnail(const QString& path, const int requestedSize)
{
	assert_and_return_r(requestedSize > 0, {});

	// Either apartment works: a thread already in one keeps it
	const HRESULT comInitialized = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	EXEC_ON_SCOPE_EXIT([comInitialized] {
		if (SUCCEEDED(comInitialized))
			::CoUninitialize();
	});

	const std::optional<SystemThumbnail> thumbnail = systemThumbnail(QDir::toNativeSeparators(path).toStdWString(), static_cast<uint32_t>(requestedSize), ThumbnailSource::CacheOrExtract);
	if (!thumbnail)
		return {};

	QImage image{ static_cast<int>(thumbnail->width), static_cast<int>(thumbnail->height), QImage::Format_ARGB32_Premultiplied };
	if (image.isNull()) // Out of memory
		return {};

	const size_t rowBytes = thumbnail->width * sizeof(uint32_t);
	for (uint32_t row = 0; row < thumbnail->height; ++row)
		std::memcpy(image.scanLine(static_cast<int>(row)), thumbnail->pixels.data() + static_cast<size_t>(row) * thumbnail->width, rowBytes);

	return image;
}

QString CSystemPreviewer::load(const QString& path)
{
	return _impl->load(path);
}

void CSystemPreviewer::unload()
{
	_impl->unload();
}

bool CSystemPreviewer::isLoaded() const
{
	return _impl->_handler.Get() != nullptr;
}

void CSystemPreviewer::focusInEvent(QFocusEvent* event)
{
	QWidget::focusInEvent(event);
	if (const ComPtr<IPreviewHandler> handler = _impl->_handler)
		handler->SetFocus();
}

void CSystemPreviewer::focusOutEvent(QFocusEvent* event)
{
	QWidget::focusOutEvent(event);
	_impl->moveFocusOutOfPreview();
}
