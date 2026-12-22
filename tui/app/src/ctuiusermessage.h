#pragma once

// Submodule includes
#include "ctuidialogs.h"
#include "fileoperations/usermessage.h"


inline void showUserMessage(const UserMessage& message)
{
	showMessage(message.title, message.text);
}
