#include "readmetext.h"


DISABLE_COMPILER_WARNINGS
#include <QFile>
#include <QStringDecoder>
RESTORE_COMPILER_WARNINGS

[[nodiscard]] static QString decoded(const QByteArray& data, const bool truncated)
{
	const std::optional<QStringConverter::Encoding> bomEncoding = QStringConverter::encodingForData(data);
	// Stateless: a character cut off at the end is an error, unless the data itself is cut there
	QStringDecoder decoder{ bomEncoding.value_or(QStringConverter::Utf8), truncated ? QStringConverter::Flag::Default : QStringConverter::Flag::Stateless };
	QString text = decoder(data);
	return decoder.hasError() && !bomEncoding ? QString::fromLocal8Bit(data) : text;
}

std::optional<ReadmeText> readReadme(const QString& path, const qsizetype maxBytes)
{
	QFile file{ path };
	if (!file.open(QFile::ReadOnly))
		return {};

	const QByteArray data = file.read(maxBytes);
	if (file.error() != QFileDevice::NoError)
		return {};

	ReadmeText readme{ .truncated = !file.atEnd() };
	readme.text = decoded(data, readme.truncated);
	if (readme.truncated)
	{
		if (const qsizetype lastLineBreak = readme.text.lastIndexOf('\n'); lastLineBreak >= 0)
			readme.text.truncate(lastLineBreak);
	}
	return readme;
}
