#pragma once

#include <stdio.h>

namespace Version
{
    /// @brief Check if a version is newer than another one
    ///
    /// Both versions need to look like major.minor.bugfix, anything behind that is ignored
    ///
    /// @param candidate Version that might be newer
    /// @param current Version to compare against
    /// @return true if both versions are valid and candidate is newer than current
    inline bool isNewer(const char* candidate, const char* current)
    {
        unsigned int a[3];
        unsigned int b[3];
        if (sscanf(candidate, "%u.%u.%u", &a[0], &a[1], &a[2]) != 3
            || sscanf(current, "%u.%u.%u", &b[0], &b[1], &b[2]) != 3)
        {
            return false;
        }
        for (int i = 0; i < 3; ++i)
        {
            if (a[i] != b[i])
            {
                return a[i] > b[i];
            }
        }
        return false;
    }
} // namespace Version
