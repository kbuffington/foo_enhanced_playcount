#pragma once
// The one place miniz is configured; include this instead of miniz.h so every translation unit
// (and miniz_impl.c, which compiles the library) sees the same options.
// Zip archives are written by ExportCore (raw deflate) and read with miniz's zip reader (imports).
#define MINIZ_NO_ARCHIVE_WRITING_APIS
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"
