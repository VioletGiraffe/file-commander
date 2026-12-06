#include "ciconproviderimpl.h"

#include "filesystemhelperfunctions.h"


// Submodule includes
#include "compiler/compiler_warnings_control.h"


DISABLE_COMPILER_WARNINGS
#include <QFileInfo>
#include <QIcon>
#include <QImage>
#include <QMimeDatabase>
#include <QRgb>
#include <QStringBuilder>
RESTORE_COMPILER_WARNINGS

#ifdef _WIN32

#include <Windows.h>
#include <CommCtrl.h>
#include <CommonControls.h>
#include <shellapi.h>
#include <wrl/client.h>

static UINT iconRetrievalFlags(const bool showOverlayIcons, const IconSize size) noexcept
{
	if (size == IconSize::Small)
		return SHGFI_ICON | SHGFI_SMALLICON | (showOverlayIcons ? SHGFI_ADDOVERLAYS : 0);

	// SHGetFileInfoW returns no icon larger than 32 px: a large one comes from the system image list, by its index.
	// SHGFI_OVERLAYINDEX requires SHGFI_ICON.
	return SHGFI_SYSICONINDEX | (showOverlayIcons ? SHGFI_ICON | SHGFI_OVERLAYINDEX : 0);
}

// Converts the icon and releases it. Empty for a null icon.
static QImage imageFromIcon(const HICON icon) noexcept
{
	if (!icon)
		return {};

	QImage image = QImage::fromHICON(icon);
	DestroyIcon(icon);
	return image;
}

// iconIndexAndOverlay: SHFILEINFOW::iIcon, the overlay index in its top byte
[[nodiscard]] static QImage systemImageListImage(const int list, const uint32_t iconIndexAndOverlay) noexcept
{
	Microsoft::WRL::ComPtr<IImageList> imageList;
	if (FAILED(SHGetImageList(list, IID_PPV_ARGS(&imageList))))
		return {};

	const UINT overlay = iconIndexAndOverlay >> 24;
	HICON icon = nullptr;
	if (FAILED(imageList->GetIcon(static_cast<int>(iconIndexAndOverlay & 0x00FFFFFF), ILD_TRANSPARENT | (overlay != 0 ? INDEXTOOVERLAYMASK(overlay) : 0), &icon)))
		return {};

	return imageFromIcon(icon);
}

// Whether the image's opaque pixels all lie in its top left quarter
[[nodiscard]] static bool drawnInTopLeftQuarter(const QImage& image) noexcept
{
	const QImage argb = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	const int halfWidth = argb.width() / 2, halfHeight = argb.height() / 2;
	for (int y = 0; y < argb.height(); ++y)
	{
		const auto* row = reinterpret_cast<const QRgb*>(argb.constScanLine(y));
		for (int x = y < halfHeight ? halfWidth : 0; x < argb.width(); ++x)
		{
			if (qAlpha(row[x]) != 0)
				return false;
		}
	}
	return true;
}

// The 256 px icon, or the 48 px one for an icon without a larger image: the 256 px list holds that one in its top left corner
[[nodiscard]] static QImage largeIconImage(const uint32_t iconIndexAndOverlay) noexcept
{
	QImage jumbo = systemImageListImage(SHIL_JUMBO, iconIndexAndOverlay);
	if (!jumbo.isNull() && !drawnInTopLeftQuarter(jumbo))
		return jumbo;

	QImage extraLarge = systemImageListImage(SHIL_EXTRALARGE, iconIndexAndOverlay);
	return extraLarge.isNull() ? jumbo : extraLarge;
}

// Converts the icon SHGetFileInfoW produced and releases it. Empty if the call failed or yielded no icon.
static QImage imageFromShellFileInfo(const DWORD_PTR shGetFileInfoResult, const SHFILEINFOW& info, const IconSize size) noexcept
{
	if (shGetFileInfoResult == 0)
		return {};

	if (size == IconSize::Small)
		return imageFromIcon(info.hIcon);

	if (info.hIcon)
		DestroyIcon(info.hIcon); // Requested only for the overlay index

	return largeIconImage(static_cast<uint32_t>(info.iIcon));
}

QImage CIconProviderImpl::genericIconImage(const QString& extension, const bool isDir, const IconSize size) const noexcept
{
	// SHGFI_USEFILEATTRIBUTES makes the shell answer from the name and the attributes alone, without a disk access,
	// so the name below need not exist.
	const UINT flags = iconRetrievalFlags(_showOverlayIcons, size) | SHGFI_USEFILEATTRIBUTES;

	SHFILEINFOW info{};
	if (isDir)
	{
		const auto result = SHGetFileInfoW(L"a", FILE_ATTRIBUTE_DIRECTORY, &info, sizeof(info), flags);
		return imageFromShellFileInfo(result, info, size);
	}

	// An empty extension yields a special "system" icon, so it is replaced rather than queried as a bare dot.
	const QString name = '.' % (extension.isEmpty() ? QStringLiteral("1") : extension);
	const auto result = SHGetFileInfoW(reinterpret_cast<const wchar_t*>(name.utf16()), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info), flags);
	return imageFromShellFileInfo(result, info, size);
}

QImage CIconProviderImpl::preciseIconImage(const QString& fullAbsolutePath, const IconSize size) const noexcept
{
	// Without SHGFI_USEFILEATTRIBUTES the shell reads the object itself and dwFileAttributes is ignored.
	const UINT flags = iconRetrievalFlags(_showOverlayIcons, size);
	const QString path = toNativeSeparators(fullAbsolutePath); // SHGetFileInfoW does not accept UNC paths!

	SHFILEINFOW info{};
	const auto result = SHGetFileInfoW(reinterpret_cast<const wchar_t*>(path.utf16()), 0, &info, sizeof(info), flags);
	return imageFromShellFileInfo(result, info, size);
}

void CIconProviderImpl::setShowOverlayIcons(const bool show) noexcept
{
	_showOverlayIcons = show;
}

#else // ! _WIN32

QIcon CIconProviderImpl::iconFor(const QString& fullAbsolutePath) noexcept
{
	return _provider.icon(QFileInfo{ fullAbsolutePath });
}

QIcon CIconProviderImpl::defaultIcon(const bool isDir) const noexcept
{
	return _provider.icon(isDir ? QAbstractFileIconProvider::Folder : QAbstractFileIconProvider::File);
}

#ifndef __APPLE__
QIcon CIconProviderImpl::typeIcon(const QString& extension) const noexcept
{
	// Matched by the name alone: the file is not read
	const QList<QMimeType> types = QMimeDatabase{}.mimeTypesForFileName(QStringLiteral("a.") + extension);
	if (types.isEmpty())
		return {};

	const QMimeType& type = types.front();
	return QIcon::fromTheme(type.iconName(), QIcon::fromTheme(type.genericIconName()));
}
#endif

void CIconProviderImpl::setShowOverlayIcons(const bool show) noexcept
{
	const auto oldOptions = _provider.options();
	auto newOptions = oldOptions;
	newOptions.setFlag(QFileIconProvider::DontUseCustomDirectoryIcons, !show);

	if (oldOptions != newOptions)
		_provider.setOptions(newOptions);
}

#endif
