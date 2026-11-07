#pragma once

#include <memory>
#include "request_tracker_core.h"

namespace Astrea::Explorer::Native::Backend {

using RequestTracker = std::unique_ptr<ExplorerRequestTracker, decltype(&explorer_tracker_free)>;

inline RequestTracker makeRequestTracker()
{
    return RequestTracker(explorer_tracker_new(), &explorer_tracker_free);
}

} // namespace Astrea::Explorer::Native::Backend
