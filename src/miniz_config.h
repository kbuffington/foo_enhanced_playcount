#pragma once
// The one place miniz is configured; include this instead of miniz.h so every translation unit
// (and miniz_impl.c, which compiles the library) sees the same options.
// We only need raw deflate/inflate: the zip container is written by ExportCore.
#define MINIZ_NO_ARCHIVE_APIS
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"
