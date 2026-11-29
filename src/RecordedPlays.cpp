#include "stdafx.h"
#include "RecordedPlays.h"
#include "globals.h"
#include "ImportCore.h"
#include <algorithm>
#include <mutex>

namespace foo_enhanced_playcount {

namespace {

	// Blob layout: uint32 version, uint32 count, count x int64 times (little endian).
	const uint32_t kRecordedPlaysVersion = 1;

	// Serializes read-modify-write updates of recorded plays.
	std::mutex g_recordedPlaysMutex;

	// Looked up per call rather than cached in a static: the service pointer must not outlive
	// foobar2000's shutdown (see foobarQuitting()), and the lookup is cheap.
	metadb_index_manager::ptr indexManager() {
		return metadb_index_manager::get();
	}

	std::vector<int64_t> readUnlocked(metadb_index_hash hash) {
		std::vector<int64_t> times;
		mem_block_container_impl blob;
		indexManager()->get_user_data(guid_foo_enhanced_playcount_recorded_index, hash, blob);
		if (blob.get_size() == 0) return times;
		try {
			stream_reader_formatter_simple_ref<false> reader(blob.get_ptr(), blob.get_size());
			uint32_t version = 0, count = 0;
			reader >> version;
			reader >> count;
			if (version != kRecordedPlaysVersion) {
				FB2K_console_formatter() << COMPONENT_NAME ": Ignoring recorded plays with unknown version " << version;
				return times;
			}
			if ((size_t)count > reader.get_remaining() / sizeof(int64_t)) throw exception_io_data();
			times.resize(count);
			for (auto &t : times) reader >> t;
		}
		catch (exception_io_data const &) {
			FB2K_console_formatter() << COMPONENT_NAME ": Recorded plays data is corrupt; ignoring it.";
			times.clear();
		}
		return times;
	}

	void writeUnlocked(metadb_index_hash hash, const std::vector<int64_t> &times) {
		if (times.empty()) {
			indexManager()->set_user_data(guid_foo_enhanced_playcount_recorded_index, hash, nullptr, 0);
			return;
		}
		stream_writer_formatter_simple<false> writer;
		writer << kRecordedPlaysVersion;
		writer << (uint32_t)times.size();
		for (int64_t t : times) writer << t;
		indexManager()->set_user_data(guid_foo_enhanced_playcount_recorded_index, hash,
			writer.m_buffer.get_ptr(), writer.m_buffer.get_size());
	}

} // namespace

	std::vector<int64_t> getRecordedPlays(metadb_index_hash hash) {
		std::lock_guard<std::mutex> guard(g_recordedPlaysMutex);
		return readUnlocked(hash);
	}

	void setRecordedPlays(metadb_index_hash hash, std::vector<int64_t> times) {
		std::sort(times.begin(), times.end());
		times.erase(std::unique(times.begin(), times.end()), times.end());
		std::lock_guard<std::mutex> guard(g_recordedPlaysMutex);
		writeUnlocked(hash, times);
	}

	size_t addRecordedPlays(metadb_index_hash hash, const std::vector<int64_t> &times) {
		if (times.empty()) return 0;
		std::lock_guard<std::mutex> guard(g_recordedPlaysMutex);
		std::vector<int64_t> existing = readUnlocked(hash);
		const size_t added = importer::mergeTimes(existing, times);
		if (added) writeUnlocked(hash, existing);
		return added;
	}

} // namespace foo_enhanced_playcount
