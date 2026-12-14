#include <cstdlib>

#if defined(_WIN32)
    #include <stdlib.h>
#endif

// GPU tests create real Freya windows. Hide them by default so running the
// suite does not pop up windows. Set FREYA_HEADLESS=0 to watch a test run.
// An explicit value in the environment is respected.
namespace
{
    const bool kHeadlessDefaultApplied = [] {
        if (std::getenv("FREYA_HEADLESS"))
            return true;
#if defined(_WIN32)
        return _putenv_s("FREYA_HEADLESS", "1") == 0;
#else
        return setenv("FREYA_HEADLESS", "1", 0) == 0;
#endif
    }();
} // namespace
