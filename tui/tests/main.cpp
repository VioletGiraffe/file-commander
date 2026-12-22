// Submodule includes
#include "3rdparty/catch2/catch_runner.h"
#include "compiler/compiler_warnings_control.h"
#include "standinprograms.h"


DISABLE_COMPILER_WARNINGS
#include <QCoreApplication>
RESTORE_COMPILER_WARNINGS

#include <optional>

int main(int argc, char* argv[])
{
	QCoreApplication app{ argc, argv };
	if (const std::optional<int> exitCode = runStandInProgram(QCoreApplication::arguments()))
		return *exitCode;

	return runCatchSession(argc, argv);
}
