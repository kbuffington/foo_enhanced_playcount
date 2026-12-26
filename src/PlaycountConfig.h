#pragma once

namespace foo_enhanced_playcount {

	__declspec(selectany) extern char const* const DefaultLastfmUsername = "<none>";
	__declspec(selectany) extern char const* const DefaultLruCacheSize = "40";
	__declspec(selectany) extern char const* const DefaultArtistTfString = "%artist%";
	__declspec(selectany) extern char const* const DefaultAlbumTfString = "%album%";
	__declspec(selectany) extern char const* const DefaultTitleTfString = "%title%";

	// "Enhanced Playback Statistics" preferences page; parent of the "Export plays" page
	// {BC1EA6C0-0731-4CEA-81AF-0CB211EE4C9D}
	__declspec(selectany) extern const GUID guid_preferences_page =
		{ 0xbc1ea6c0, 0x731, 0x4cea,{ 0x81, 0xaf, 0xc, 0xb2, 0x11, 0xee, 0x4c, 0x9d } };

	// Sort order of the pages under guid_preferences_page (lower is higher in the list)
	constexpr double kPrefsSortListenBrainz = 1;
	constexpr double kPrefsSortLastfm = 2;
	constexpr double kPrefsSortExport = 3;
	constexpr double kPrefsSortImport = 4;

	class PlaycountConfig : public cfg_var {
	public:
		PlaycountConfig();
		virtual ~PlaycountConfig() = default;

		bool EnableLastfmPlaycounts;
		bool IncrementLastfmWithPlaycount;
		bool RemoveDuplicateLastfmScrobbles;
		bool autoPullScrobbles;
		// Export settings. These reuse previously unused persisted slots whose stored defaults
		// (false/false/true) match the desired defaults, so no config version bump is needed.
		bool ExportMediaPlayer;		// ListenBrainz zip / Pano Scrobbler only
		bool ExportLastfmPlays;
		bool ExportFoobarPlays;
		bool UnusedBool4;
		bool CompareAlbumFields;
		bool delayScrobbleRetrieval;

		pfc::string8 LastfmUsername;
		pfc::string8 LruCacheSize;
		pfc::string8 ArtistTfString;
		pfc::string8 AlbumTfString;
		pfc::string8 TitleTfString;

		unsigned int CacheSize;
		t_filetimestamp latestScrobbleChecked;
		t_filetimestamp earliestScrobbleChecked;
		// exporter::ExportFormat. Appended after all versioned fields: older component versions
		// stop reading before it, and configs saved by them simply lack it (default applies).
		uint32_t ExportFormat;
		// Import type, using the same values as ExportFormat. Appended after it, same rules.
		uint32_t ImportFormat;
		// The user's own last.fm API key (last.fm now requires a pro-licensed key; the component no
		// longer ships one). Empty = no last.fm requests are made. Trailing field, same rules.
		pfc::string8 LastfmApiKey;
		// ListenBrainz sync (trailing fields, same rules). Lb* fields are the sync position
		// (listenbrainz::SyncState, Unix seconds; 0 = never synced / history not started) and the
		// tracks started since the last history page (persisted across restarts).
		bool ListenBrainzEnabled;
		pfc::string8 ListenBrainzUsername;
		int64_t LbNewestSynced;
		int64_t LbHistoryPosition;
		bool LbHistoryComplete;
		uint32_t LbTracksSinceHistoryPage;

		// True when ListenBrainz requests may be made: enabled and a username is set.
		bool ListenBrainzAvailable() const;

		// True when last.fm requests may be made: enabled, a username is set and an API key supplied.
		bool LastfmAvailable() const {
			return EnableLastfmPlaycounts && LastfmApiKey.get_length() > 0 &&
				LastfmUsername.get_length() > 0 && strcmp(LastfmUsername, DefaultLastfmUsername) != 0;
		}

	private:
		virtual void get_data_raw(stream_writer* p_stream, abort_callback& p_abort) override;
		virtual void set_data_raw(stream_reader* p_stream, t_size p_sizehint,
			abort_callback& p_abort) override;

		static unsigned const Version = 3;
		t_filetimestamp latestCache, earliestCache;	// we don't want to overwrite these typically
	};

	class NOVTABLE PlaycountConfigNotify : public service_base {
	public:
		virtual void OnConfigChanged() = 0;

		static void NotifyChanged() {
			if (core_api::assert_main_thread()) {
				service_enum_t<PlaycountConfigNotify> e;
				service_ptr_t<PlaycountConfigNotify> ptr;
				while (e.next(ptr))
					ptr->OnConfigChanged();
			}
		}

		FB2K_MAKE_SERVICE_INTERFACE_ENTRYPOINT(PlaycountConfigNotify)
	};

	extern PlaycountConfig Config;

} // namespace foo_enhanced_playcount