#include "cvolumeenumerator.h"
#include "volumeinfohelper.hpp"
#include "filesystemhelperfunctions.h"

std::vector<VolumeInfo> CVolumeEnumerator::enumerateVolumesImpl(const PollPlan& plan, std::vector<QString>& failureMessages)
{
	CFileSystemObject root = CFileSystemObject::unverifiedDirectory(QStringLiteral("/"));

	std::vector<VolumeInfo> volumes;
	plan.appendVolume(volumes, plan.previousVolume(root), readVolumeSpace, [&]() -> VolumeInfo {
		VolumeInfo info;
		info.rootObjectInfo = std::move(root);
		info.volumeLabel = "root";
		info.isReady = true;

		const auto sys_info = volumeInfoForPath(info.rootObjectInfo.fullAbsolutePath(), &failureMessages);
		if (!sys_info)
			return {};

		info.deviceId = deviceIdForPath(info.rootObjectInfo.fullAbsolutePath());
		info.volumeSize = sys_info->f_bsize * sys_info->f_blocks;
		info.freeSize = sys_info->f_bsize * sys_info->f_bavail;
		return info;
	});

	return volumes;
}
