#pragma once
// Forced into the Shine MP3 encoder's C files when building with MSVC: Shine marks a few locals with the GCC-only
// __attribute__((unused)), which MSVC does not know. (MSVC's /D cannot define a function-like macro, hence this file.)
#ifndef __GNUC__
 #define __attribute__(x)
#endif
