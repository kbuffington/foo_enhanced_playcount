#include "stdafx.h"
#include "ListenMatcher.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "PlayedTimes.h"
#include <unordered_set>

namespace foo_enhanced_playcount {

namespace {

	// Lowercases (Unicode) and normalizes one name component for matching.
	std::string matchText(const char *text) {
		return importer::normalizeMatchText(pfc::stringToLower(text).c_str());
	}

	std::string nameKey(const std::string &artist, const std::string &title) {
		return artist + '\x1f' + title;
	}

	std::string nameAlbumKey(const std::string &artist, const std::string &title, const std::string &album) {
		return artist + '\x1f' + title + '\x1f' + album;
	}

	void addUnique(ListenMatcher::HashList &list, metadb_index_hash hash) {
		if (std::find(list.begin(), list.end(), hash) == list.end()) list.push_back(hash);
	}

} // namespace

	ListenMatcher::ListenMatcher()
		: m_artistTf(Config.ArtistTfString)
		, m_albumTf(Config.AlbumTfString)
		, m_titleTf(Config.TitleTfString)
		, m_compareAlbum(Config.CompareAlbumFields)
	{
	}

	void ListenMatcher::build(const metadb_handle_list &items, abort_callback &abort, const Progress &progress) {
		titleformat_object::ptr artistScript, albumScript, titleScript;
		auto compiler = titleformat_compiler::get();
		compiler->compile_safe_ex(artistScript, m_artistTf);
		compiler->compile_safe_ex(albumScript, m_albumTf);
		compiler->compile_safe_ex(titleScript, m_titleTf);

		std::unordered_set<metadb_index_hash> seen;
		auto client = clientByGUID(guid_foo_enhanced_playcount_index);
		const t_size count = items.get_count();
		pfc::string8 text;
		for (t_size i = 0; i < count; i++) {
			if ((i & 255) == 0) {
				abort.check();
				if (progress) progress(i, count);
			}
			const metadb_handle_ptr &item = items[i];
			metadb_index_hash hash;
			if (!client->hashHandle(item, hash)) continue;
			if (seen.insert(hash).second) m_allHashes.push_back(hash);

			item->format_title(nullptr, text, artistScript, nullptr);
			const std::string artist = matchText(text);
			item->format_title(nullptr, text, titleScript, nullptr);
			const std::string title = matchText(text);
			if (!artist.empty() && !title.empty()) {
				addUnique(m_byName[nameKey(artist, title)], hash);
				if (m_compareAlbum) {
					item->format_title(nullptr, text, albumScript, nullptr);
					addUnique(m_byNameAlbum[nameAlbumKey(artist, title, matchText(text))], hash);
				}
			}

			metadb_info_container::ptr infoRef;
			if (item->get_info_ref(infoRef)) {
				const file_info &info = infoRef->info();
				for (const char *tag : {"musicbrainz_trackid", "musicbrainz track id"}) {
					const char *mbid = info.meta_get(tag, 0);
					if (mbid && *mbid) {
						addUnique(m_byMbid[pfc::stringToLower(mbid).c_str()], hash);
						break;
					}
				}
			}
		}
	}

	const ListenMatcher::HashList *ListenMatcher::match(const importer::ImportedListen &listen) const {
		if (!listen.recordingMbid.empty()) {
			auto it = m_byMbid.find(pfc::stringToLower(listen.recordingMbid.c_str()).c_str());
			if (it != m_byMbid.end()) return &it->second;
		}
		const std::string artist = matchText(listen.artist.c_str());
		const std::string title = matchText(listen.title.c_str());
		if (m_compareAlbum && !listen.album.empty()) {
			auto it = m_byNameAlbum.find(nameAlbumKey(artist, title, matchText(listen.album.c_str())));
			return it == m_byNameAlbum.end() ? nullptr : &it->second;
		}
		auto it = m_byName.find(nameKey(artist, title));
		return it == m_byName.end() ? nullptr : &it->second;
	}

} // namespace foo_enhanced_playcount
