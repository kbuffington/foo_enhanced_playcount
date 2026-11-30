#pragma once
#include "ExportCore.h"

namespace foo_enhanced_playcount {

	struct ExportOptions {
		bool includeFoobar = true;
		bool includeLastfm = false;
		exporter::ExportFormat format = exporter::ExportFormat::ListenBrainzZip;
		bool includeMediaPlayer = false;	// ListenBrainz zip / Pano Scrobbler only
		exporter::DateRange range;		// Unix seconds, inclusive
		pfc::string8 path;				// UTF-8 output path
		metadb_handle_list items;		// tracks to export; empty = the whole media library
	};

	// Converts a local calendar date to Unix seconds at 00:00:00 (or 23:59:59 if endOfDay).
	int64_t LocalDateToUnix(const SYSTEMTIME &date, bool endOfDay);

	// Walks the media library and writes the export on a worker thread with a progress dialog.
	// Must be called from the main thread.
	void RunExport(const ExportOptions &options, HWND parent);

} // namespace foo_enhanced_playcount
