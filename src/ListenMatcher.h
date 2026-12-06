#pragma once
// Matches listens (imports, ListenBrainz sync) to media library tracks: recording MBID first,
// then artist + title through the configured field mappings, including the album when "Compare
// Album field" is on and the listen has one (like last.fm scrobble matching).
#include "ImportCore.h"
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace foo_enhanced_playcount {

	class ListenMatcher {
	public:
		using HashList = std::vector<metadb_index_hash>;
		// Called with (done, total) every few hundred items while indexing.
		using Progress = std::function<void(size_t, size_t)>;

		// Takes the field mappings and Compare Album setting from Config.
		ListenMatcher();

		// Indexes the library tracks `items`. Any thread; checks `abort`.
		void build(const metadb_handle_list &items, abort_callback &abort, const Progress &progress = Progress());

		// The record hashes of the tracks matching the listen; nullptr (or empty) if none.
		const HashList *match(const importer::ImportedListen &listen) const;

		// Every indexed track, unique.
		const HashList &allHashes() const { return m_allHashes; }

	private:
		const pfc::string8 m_artistTf, m_albumTf, m_titleTf;
		const bool m_compareAlbum;

		std::unordered_map<std::string, HashList> m_byName;		// artist + title
		std::unordered_map<std::string, HashList> m_byNameAlbum;	// artist + title + album
		std::unordered_map<std::string, HashList> m_byMbid;		// recording MBID (lowercase)
		HashList m_allHashes;
	};

} // namespace foo_enhanced_playcount
