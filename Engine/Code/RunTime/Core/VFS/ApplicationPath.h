#pragma once

#include <EASTL/string.h>
#include <EASTL/string_view.h>

namespace Spark
{
    //! Absolute directory containing the running executable, forward slashes, no trailing slash.
    eastl::string ExecutableDirectory();

    //! Join a path relative to the executable directory. Does not inspect the working directory.
    eastl::string ExecutableRelativePath(eastl::string_view relativePath);
}
