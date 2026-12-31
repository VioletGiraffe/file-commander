#pragma once

// Submodule includes
#include "compiler/compiler_warnings_control.h"
#include "filesystem_types.hpp" // thin_io


DISABLE_COMPILER_WARNINGS
#include <3rdparty/ankerl/unordered_dense.h>
RESTORE_COMPILER_WARNINGS

#include <stdint.h>

// thin_io::entry_identity is a plain aggregate, so unordered_dense has no hash for it.
struct EntryIdentityHash
{
	using is_avalanching = void;

	[[nodiscard]] uint64_t operator()(const thin_io::entry_identity& id) const noexcept
	{
		static_assert(sizeof(id) == sizeof(id.filesystem) + sizeof(id.entry), "Padding would put indeterminate bytes into the hash");
		return ankerl::unordered_dense::detail::wyhash::hash(&id, sizeof(id));
	}
};

using EntryIdentitySet = ankerl::unordered_dense::set<thin_io::entry_identity, EntryIdentityHash>;
