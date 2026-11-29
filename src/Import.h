#pragma once
#include "ExportCore.h"

namespace foo_enhanced_playcount {

	struct ImportOptions {
		// Import types share the export formats' values (same files, same dropdown order).
		exporter::ExportFormat format = exporter::ExportFormat::ListenBrainzZip;
		pfc::string8 path;		// UTF-8
		bool replace = false;	// clear recorded plays of all library tracks first
	};

	// Reads the file, matches its listens to media library tracks and adds them to their recorded
	// plays, on a worker thread with a progress dialog. Must be called from the main thread.
	void RunImport(const ImportOptions &options, HWND parent);

} // namespace foo_enhanced_playcount
