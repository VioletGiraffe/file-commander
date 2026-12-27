#include "cfilelistmodel.h"

#include "filelist/filesizetext.h"
#include "filelist/filetimetext.h"
#include "fileoperationlaunch.h"
#include "iconprovider/ciconprovider.h"
#include "iconprovider/cthumbnailprovider.h"
#include "iconprovider/fileglyph.h"


// Submodule includes
#include "assert/advanced_assert.h"
#include "qtcore_helpers/displayformatting.hpp"


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>

#include <QFont>
#include <QGuiApplication>
#include <QHeaderView>
#include <QIcon>
#include <QMimeData>
#include <QStringBuilder>
#include <QTreeView>
RESTORE_COMPILER_WARNINGS

#include <algorithm>
#include <utility>
#include <variant>

static QString sizeText(uint64_t size, const FileListCellFormat& format)
{
	return format.sizeText == FileListCellFormat::SizeText::Precise ? fileSizeToString(size) : compactFileSizeText(size, FileSizeUnitSpacing::Spaced);
}

// A folder's name in brackets; withExtension: a file's name with its extension
static QString nameText(const CFileSystemObject& row, const QString& listedFolder, const bool withExtension)
{
	if (row.type() == Directory)
		return QString("[" % fileListFolderPrefix(row, listedFolder) % row.fullName() % "]");
	else
		return QString(fileListFolderPrefix(row, listedFolder) % (withExtension ? row.fullName() : fileListDisplayName(row)));
}

static QVariant displayText(const CFileSystemObject& row, int column, const QString& listedFolder, const FileListCellFormat& format)
{
	switch (column)
	{
	case NameColumn:
		return nameText(row, listedFolder, false);

	case ExtColumn:
		if (const QStringView extension = row.extension(); !extension.isEmpty())
			return extension.toString();
		else
			return {};

	case SizeColumn:
		if (row.size() == 0 && row.type() != File)
			return {};
		else
			return sizeText(row.size(), format);

	case DateColumn:
		if (!row.isCdUp()) [[likely]]
			return fileTimeText(row.modificationTime(), format.dateLength);
		else
			return {};

	default:
		return {};
	}
}

static QVariant textAlignment(int column)
{
	return column == SizeColumn ? QVariant::fromValue(Qt::Alignment{ Qt::AlignRight | Qt::AlignVCenter }) : QVariant{};
}

static QAbstractItemModel::LayoutChangeHint layoutChangeHint(SortedFileListReorderCause cause)
{
	return cause == SortedFileListReorderCause::Sort ? QAbstractItemModel::VerticalSortHint : QAbstractItemModel::NoLayoutChangeHint;
}

CFileListModel::CFileListModel(CIconProvider* iconProvider, FileListCellFormat cellFormat, QObject* parent, const SortedFileList::InitialOrder initialOrder) :
	QAbstractItemModel(parent),
	_list(*this, initialOrder),
	_iconProvider(iconProvider),
	_cellFormat(cellFormat),
	_canReturnToArrivalOrder(initialOrder == SortedFileList::InitialOrder::Arrival)
{
}

void CFileListModel::setDropHandler(DropHandler handler)
{
	_dropHandler = std::move(handler);
}

void CFileListModel::setThumbnailProvider(CThumbnailProvider* const provider)
{
	_thumbnailProvider = provider;
}

void CFileListModel::setThumbnailSize(const int size)
{
	if (size == _thumbnailSize)
		return;

	_thumbnailSize = size;
	onAllIconsChanged();
}

int CFileListModel::thumbnailSize() const noexcept
{
	return _thumbnailSize;
}

void CFileListModel::requestThumbnail(const QModelIndex& index) const
{
	if (_thumbnailSize > 0 && _thumbnailProvider)
		_thumbnailProvider->requestThumbnail(rowAt(index), thumbnailPixelSize());
}

// At the highest screen scale: sharp on every screen. Rounded as CExactSizeIconEngine requires of a copy scaled beforehand.
int CFileListModel::thumbnailPixelSize() const
{
	return qRound(_thumbnailSize * qGuiApp->devicePixelRatio());
}

void CFileListModel::setRows(std::vector<CFileSystemObject> rows, QString listedFolder)
{
	_hashesReachedThroughLink.clear();
	_provisionalDirSizes.clear(); // The reset repaints every cell
	_list.setRows(std::move(rows), std::move(listedFolder));
}

bool CFileListModel::updateRows(std::vector<CFileSystemObject> rows)
{
	const bool updatedInPlace = _list.updateRows(std::move(rows));
	dropProvisionalDirSizes();
	return updatedInPlace;
}

void CFileListModel::applyChanges(std::vector<CFileSystemObject> upserted, const std::vector<qulonglong>& removedHashes)
{
	_list.applyChanges(std::move(upserted), removedHashes);
	dropProvisionalDirSizes();
}

void CFileListModel::addRows(std::vector<CFileSystemObject> rows)
{
	_list.addRows(std::move(rows));
}

void CFileListModel::setNameFilter(const QString& filterText)
{
	_list.setNameFilter(filterText);
}

void CFileListModel::markReachedThroughLink(const std::vector<uint64_t>& itemHashes)
{
	_hashesReachedThroughLink.insert(itemHashes.begin(), itemHashes.end());
}

void CFileListModel::setProvisionalDirSizes(const std::vector<std::pair<qulonglong, uint64_t>>& sizes)
{
	for (const auto& [hash, size] : sizes)
	{
		if (const auto [shown, inserted] = _provisionalDirSizes.try_emplace(hash, size); !inserted)
		{
			if (shown->second == size)
				continue;
			shown->second = size;
		}
		emitSizeCellChanged(hash);
	}
}

void CFileListModel::dropProvisionalDirSizes()
{
	const auto dropped = std::exchange(_provisionalDirSizes, {});
	for (const auto& [hash, size] : dropped)
		emitSizeCellChanged(hash);
}

void CFileListModel::emitSizeCellChanged(qulonglong hash)
{
	if (const QModelIndex row = indexByHash(hash); row.isValid())
	{
		const QModelIndex sizeCell = index(row.row(), SizeColumn);
		emit dataChanged(sizeCell, sizeCell, { Qt::DisplayRole });
	}
}

void CFileListModel::sort(int column, Qt::SortOrder order)
{
	assert_and_return_r(column < NumberOfColumns, );

	// A negative column is QTreeView asking for no sort column
	if (column >= 0)
		_list.setSorting(sortFieldOf(column), order);
	else if (_canReturnToArrivalOrder)
		_list.showInArrivalOrder();

	emit sorted();
}

int CFileListModel::sortColumn() const noexcept
{
	return _list.isInArrivalOrder() ? -1 : columnOf(_list.sortField());
}

Qt::SortOrder CFileListModel::sortOrder() const noexcept
{
	return _list.sortOrder();
}

const CFileSystemObject& CFileListModel::rowAt(int row) const
{
	return _list.rowAt(row);
}

const CFileSystemObject& CFileListModel::rowAt(const QModelIndex& index) const
{
	assert_debug_only(index.isValid());
	return rowAt(index.row());
}

qulonglong CFileListModel::itemHash(const QModelIndex& index) const
{
	return index.isValid() ? rowAt(index.row()).hash() : 0;
}

QModelIndex CFileListModel::indexByHash(qulonglong hash) const
{
	const int row = _list.rowOf(hash);
	return row >= 0 ? createIndex(row, 0) : QModelIndex{};
}

std::vector<int> CFileListModel::rowsOf(const std::vector<qulonglong>& hashes) const
{
	return _list.rowsOf(hashes);
}

int CFileListModel::firstFileRow() const
{
	return _list.firstFileRow();
}

const FolderContentsSummary& CFileListModel::contentsSummary() const noexcept
{
	return _list.contentsSummary();
}

void CFileListModel::onIconsChanged(const std::vector<qulonglong>& objectHashes)
{
	for (const qulonglong objectHash : objectHashes)
	{
		const QModelIndex itemIndex = indexByHash(objectHash);
		if (itemIndex.isValid())
			emit dataChanged(itemIndex, itemIndex, {Qt::DecorationRole, FileGlyphRole});
	}
}

void CFileListModel::onAllIconsChanged()
{
	if (_list.rowCount() == 0)
		return;

	emit dataChanged(index(0, NameColumn), index(_list.rowCount() - 1, NameColumn), {Qt::DecorationRole, FileGlyphRole});
}

QModelIndex CFileListModel::index(int row, int column, const QModelIndex& parent) const
{
	if (!hasIndex(row, column, parent)) [[unlikely]] // is it?
		return {};

	return createIndex(row, column);
}

QModelIndex CFileListModel::parent(const QModelIndex& /*child*/) const
{
	return {}; // All items are top-level
}

int CFileListModel::rowCount(const QModelIndex& parent) const
{
	if (!parent.isValid()) [[likely]]
		return _list.rowCount();
	else
		return 0; // All items are top-level
}

int CFileListModel::columnCount(const QModelIndex& parent) const
{
	if (!parent.isValid()) [[likely]]
		return NumberOfColumns;
	else
		return 0; // All items are top-level
}

QVariant CFileListModel::data(const QModelIndex& index, int role) const
{
	if (!index.isValid())
		return {};

	const CFileSystemObject& row = rowAt(index.row());

	switch (role)
	{
	case Qt::EditRole: [[fallthrough]];
	case FullNameRole:
		return row.fullName().toString();
	case FullDisplayNameRole:
		return nameText(row, _list.listedFolder(), true);
	case Qt::DisplayRole:
		if (index.column() == SizeColumn)
		{
			if (const auto provisionalSize = _provisionalDirSizes.find(row.hash()); provisionalSize != _provisionalDirSizes.end())
				return QString{ sizeText(provisionalSize->second, _cellFormat) + QStringLiteral("...") };
		}
		return displayText(row, index.column(), _list.listedFolder(), _cellFormat);
	case Qt::TextAlignmentRole:
		return textAlignment(index.column());
	case Qt::FontRole:
		if (_hashesReachedThroughLink.contains(row.hash()))
		{
			// Only italic is set: the delegate takes the rest from the view's font
			QFont italic;
			italic.setItalic(true);
			return italic;
		}
		return {};
	case Qt::ToolTipRole:
		return _hashesReachedThroughLink.contains(row.hash()) ? tr("Found by following a directory link") : QVariant{};
	case Qt::DecorationRole:
	case FileGlyphRole:
	{
		if (!_iconProvider || index.column() != NameColumn || row.isCdUp())
			return {};

		if (_thumbnailSize > 0 && _thumbnailProvider)
		{
			const QIcon thumbnail = _thumbnailProvider->cachedThumbnail(row, thumbnailPixelSize());
			if (!thumbnail.isNull())
				return role == Qt::DecorationRole ? QVariant{ thumbnail } : QVariant{};

			if (row.isFile())
				emit thumbnailMissing(row.hash());
		}

		const CIconProvider::FileIcon icon = _iconProvider->bestAvailableIconFor(row, _thumbnailSize > 0 ? IconSize::Large : IconSize::Small);
		if (role == Qt::DecorationRole)
			return _iconProvider->qIcon(icon);

		const FileGlyph* const glyph = std::get_if<FileGlyph>(&icon);
		return glyph ? QVariant{ static_cast<int>(*glyph) } : QVariant{};
	}
	default:
		return {};
	}
}

bool CFileListModel::setData(const QModelIndex& index, const QVariant& value, int role)
{
	if (role == Qt::EditRole)
		emit itemEdited(itemHash(index), value.toString());

	return false;
}

Qt::ItemFlags CFileListModel::flags(const QModelIndex& index) const
{
	if (!index.isValid())
		return Qt::ItemIsDropEnabled;

	static constexpr Qt::ItemFlags flags = Qt::ItemIsEnabled | Qt::ItemIsDropEnabled;
	if (rowAt(index.row()).isCdUp())
		return flags;
	else [[likely]]
		return flags | Qt::ItemIsEditable | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
}

QVariant CFileListModel::headerData(int section, Qt::Orientation orientation, int role) const
{
	if (orientation != Qt::Horizontal)
		return {};
	if (role == Qt::TextAlignmentRole)
		return textAlignment(section);
	if (role != Qt::DisplayRole)
		return {};

	switch (section)
	{
	case 0:
		return tr("Name");
	case 1:
		return tr("Ext");
	case 2:
		return tr("Size");
	case 3:
		return tr("Date");
	default:
		assert_debug_only(false);
		return QVariant();
	}
}

bool CFileListModel::canDropMimeData(const QMimeData * data, Qt::DropAction /*action*/, int /*row*/, int /*column*/, const QModelIndex & /*parent*/) const
{
	const QList<QUrl> urls = data->urls();
	return std::any_of(urls.cbegin(), urls.cend(), [](const QUrl& url) { return url.isLocalFile(); });
}

QStringList CFileListModel::mimeTypes() const
{
	return QStringList("text/uri-list");
}

Qt::DropActions CFileListModel::supportedDropActions() const
{
	return Qt::CopyAction | Qt::MoveAction;
}

bool CFileListModel::dropMimeData(const QMimeData* data, Qt::DropAction action, int /*row*/, int /*column*/, const QModelIndex& parent)
{
	if (action == Qt::IgnoreAction)
		return true;

	if (!_dropHandler)
		return false;

	return _dropHandler(data->urls(), action, parent.isValid() ? rowAt(parent.row()).fullAbsolutePath() : QString{});
}

QMimeData *CFileListModel::mimeData(const QModelIndexList & indexes) const
{
	std::vector<CFileSystemObject> items;
	ankerl::unordered_dense::set<int> rows;
	for(const auto& idx: indexes)
	{
		if (idx.isValid() && !rows.contains(idx.row()))
		{
			const CFileSystemObject& item = rowAt(idx.row());
			if (!item.fullAbsolutePath().isEmpty())
			{
				rows.insert(idx.row());
				items.push_back(item);
			}
		}
	}

	QList<QUrl> urls;
	for (const CFileSystemObject& item : withoutItemsCoveredByOthers(std::move(items), FolderLinks::NotFollowed))
		urls.push_back(QUrl::fromLocalFile(item.fullAbsolutePath()));

	auto* mime = new QMimeData();
	mime->setUrls(urls);
	return mime;
}

void CFileListModel::beforeReset()
{
	beginResetModel();
}

void CFileListModel::afterReset()
{
	endResetModel();
}

void CFileListModel::beforeInsert(int first, int last)
{
	beginInsertRows({}, first, last);
}

void CFileListModel::afterInsert()
{
	endInsertRows();
}

void CFileListModel::beforeRemove(int first, int last)
{
	beginRemoveRows({}, first, last);
}

void CFileListModel::afterRemove()
{
	endRemoveRows();
}

void CFileListModel::beforeMove(int row, int destination)
{
	beginMoveRows({}, row, row, {}, destination);
}

void CFileListModel::afterMove()
{
	endMoveRows();
}

void CFileListModel::rowChanged(int row)
{
	emit dataChanged(index(row, 0), index(row, NumberOfColumns - 1));
}

void CFileListModel::beforeReorder(SortedFileListReorderCause cause)
{
	emit layoutAboutToBeChanged({}, layoutChangeHint(cause));

	_indexesBeforeReorder = persistentIndexList();
	_hashesBeforeReorder.clear();
	_hashesBeforeReorder.reserve((size_t)_indexesBeforeReorder.size());
	for (const QModelIndex& oldIndex : _indexesBeforeReorder)
		_hashesBeforeReorder.push_back(itemHash(oldIndex));
}

void CFileListModel::afterReorder(SortedFileListReorderCause cause)
{
	const std::vector<int> newRows = _list.rowsOf(_hashesBeforeReorder);
	QModelIndexList newIndexes;
	newIndexes.reserve(_indexesBeforeReorder.size());
	for (qsizetype i = 0; i < _indexesBeforeReorder.size(); ++i)
	{
		const int newRow = newRows[(size_t)i];
		newIndexes.push_back(newRow >= 0 ? createIndex(newRow, _indexesBeforeReorder[i].column()) : QModelIndex{});
	}

	changePersistentIndexList(_indexesBeforeReorder, newIndexes);
	_indexesBeforeReorder.clear();
	_hashesBeforeReorder.clear();
	emit layoutChanged({}, layoutChangeHint(cause));
}


void showFileListInTreeView(CFileListModel& model, QTreeView& view, const int sortColumn, const Qt::SortOrder sortOrder)
{
	assert_r((sortColumn < 0) == (model.sortColumn() < 0));

	view.setModel(&model);
	view.setRootIsDecorated(false);
	view.setUniformRowHeights(true);
	view.setEditTriggers(QAbstractItemView::NoEditTriggers); // The model's names are editable for the panels' inline rename

	QHeaderView* header = view.header();
	header->setStretchLastSection(false);
	for (int column = 0; column < NumberOfColumns; ++column)
		header->setSectionResizeMode(column, column == NameColumn ? QHeaderView::Stretch : QHeaderView::ResizeToContents);
	header->setResizeContentsPrecision(0); // The rows on screen only: a long list would be measured again at every change
	header->setSortIndicatorClearable(sortColumn < 0);
	// Enabling sorting sorts by the indicator, which starts as descending
	header->setSortIndicator(sortColumn, sortOrder);
	view.setSortingEnabled(true);
}
