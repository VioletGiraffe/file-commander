#include "terminalgraphics.h"


DISABLE_COMPILER_WARNINGS
#include <QByteArray>
#include <QDeadlineTimer>
#include <QList>
#include <QRegularExpression>
#include <QString>
RESTORE_COMPILER_WARNINGS

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>

static TerminalGraphics detectedGraphics;

#ifndef _WIN32
// Requires a terminal that passes on each byte as it arrives
[[nodiscard]] static std::optional<TerminalGraphics> askTerminal(const int tty)
{
	// The cell size in pixels, then the device attributes: a terminal that ignores the first question still answers the second
	static constexpr char questions[] = "\x1B[16t\x1B[c";
	if (::write(tty, questions, sizeof(questions) - 1) != (ssize_t)sizeof(questions) - 1)
		return std::nullopt;

	const QDeadlineTimer deadline{ std::chrono::seconds{ 1 } };
	QByteArray answers;
	while (!deadline.hasExpired())
	{
		// Not poll(): on macOS it does not support /dev/tty
		fd_set readable;
		FD_ZERO(&readable);
		FD_SET(tty, &readable);
		timeval timeLeft{ .tv_sec = 0, .tv_usec = (suseconds_t)std::min<qint64>(deadline.remainingTimeNSecs() / 1000, 999'999) };
		const int ready = ::select(tty + 1, &readable, nullptr, nullptr, &timeLeft);
		if (ready < 0 && errno != EINTR)
			break;
		if (ready <= 0)
			continue;

		char buffer[256];
		const ssize_t size = ::read(tty, buffer, sizeof(buffer));
		if (size < 0 && errno == EINTR)
			continue;
		if (size <= 0)
			break;
		answers.append(buffer, (qsizetype)size);
		if (const std::optional<TerminalGraphics> graphics = terminalGraphicsFrom(answers))
			return graphics;
	}
	return std::nullopt;
}

// Empty when the terminal does not state its size in pixels
[[nodiscard]] static QSize cellSizeFromWindowSize(const int tty)
{
	winsize window{};
	if (::ioctl(tty, TIOCGWINSZ, &window) != 0 || window.ws_col == 0 || window.ws_row == 0)
		return {};
	return { window.ws_xpixel / window.ws_col, window.ws_ypixel / window.ws_row };
}
#endif

void detectTerminalGraphics()
{
#ifndef _WIN32
	const int tty = ::open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (tty < 0)
		return;

	if (termios original{}; ::tcgetattr(tty, &original) == 0)
	{
		termios unbuffered = original;
		unbuffered.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
		unbuffered.c_cc[VMIN] = 1;
		unbuffered.c_cc[VTIME] = 0;
		if (::tcsetattr(tty, TCSANOW, &unbuffered) == 0)
		{
			detectedGraphics = askTerminal(tty).value_or(TerminalGraphics{});
			::tcsetattr(tty, TCSANOW, &original);
		}
	}
	if (detectedGraphics.cellSize.isEmpty())
		detectedGraphics.cellSize = cellSizeFromWindowSize(tty);
	if (detectedGraphics.cellSize.isEmpty())
		detectedGraphics.cellSize = { 10, 20 }; // The VT340's, which later terminals adopted for Sixel
	::close(tty);
#endif
}

const TerminalGraphics& terminalGraphics() noexcept
{
	return detectedGraphics;
}

std::optional<TerminalGraphics> terminalGraphicsFrom(const QByteArrayView answers)
{
	static const QRegularExpression deviceAttributes{ QStringLiteral("\\x1B\\[\\?([0-9;]+)c") }, cellSize{ QStringLiteral("\\x1B\\[6;([0-9]+);([0-9]+)t") };
	const QString text = QString::fromLatin1(answers);
	const QRegularExpressionMatch attributesMatch = deviceAttributes.match(text);
	if (!attributesMatch.hasMatch())
		return std::nullopt;

	TerminalGraphics graphics;
	// The first number is the terminal's class; 4 after it is Sixel
	graphics.sixel = attributesMatch.captured(1).split(u';').sliced(1).contains(QStringLiteral("4"));
	if (const QRegularExpressionMatch sizeMatch = cellSize.match(text); sizeMatch.hasMatch())
		graphics.cellSize = { sizeMatch.captured(2).toInt(), sizeMatch.captured(1).toInt() };
	return graphics;
}
