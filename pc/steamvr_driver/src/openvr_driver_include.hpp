// The only place that includes the pinned openvr_driver.h.
//
// Third-party header: its warnings must not fail our /W4 /WX (MSVC) or -Werror builds. The
// SYSTEM include directory set in CMake covers GCC/Clang, and MSVC only from CMake 3.22
// (/external:I). With an older CMake, MSVC would still report them, so they are silenced here
// for this header alone, whatever the CMake version.
#pragma once

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 0)
#include "openvr_driver.h"
#pragma warning(pop)
#elif defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wshadow"
#include "openvr_driver.h"
#pragma GCC diagnostic pop
#else
#include "openvr_driver.h"
#endif
