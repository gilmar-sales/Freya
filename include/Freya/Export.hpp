#pragma once

#if defined(FRA_STATIC)
    #define FRA_API
#elif defined(_WIN32)
    #if defined(FRA_BUILDING_DLL)
        #define FRA_API __declspec(dllexport)
    #else
        #define FRA_API __declspec(dllimport)
    #endif
#else
    #define FRA_API __attribute__((visibility("default")))
#endif
