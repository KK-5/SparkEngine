#pragma once

namespace Spark
{
    class IHierarchy
    {
    public:
        /// @brief Apply all pending hierarchy edits in the current world atomically.
        /// @return false when validation fails; the committed tree is left untouched and all pending edits are dropped.
        virtual bool Flush() = 0;
    };
}
