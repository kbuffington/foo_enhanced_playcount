#include "stdafx.h"
#include "PlaycountConfig.h"
#include "PlayedTimes.h"
#include "ImportedPlays.h"
#ifdef _DEBUG
#include "Export.h"
#endif

using namespace foo_enhanced_playcount;

// Identifier of our context menu group.
// {B09794FD-65C0-4C1D-99EB-1A5674C90AD3}
static const GUID context_menu_guid = { 0xb09794fd, 0x65c0, 0x4c1d,{ 0x99, 0xeb, 0x1a, 0x56, 0x74, 0xc9, 0xa, 0xd3 } };


// Switch to contextmenu_group_factory to embed your commands in the root menu but separated from other commands.

//static contextmenu_group_factory g_mygroup(guid_mygroup, contextmenu_groups::root, 0);
static contextmenu_group_popup_factory g_mygroup(context_menu_guid, contextmenu_groups::root, "Enhanced Playback Statistics", 0);

PlaycountConfig const& cfg{ Config };

#ifdef _DEBUG
// Debug-only: export the stored last.fm scrobbles of the selected tracks as ListenBrainz JSONL.
static void ExportLastfmScrobbles(metadb_handle_list_cref items) {
	if (items.get_count() == 0) return;
	ExportOptions options;
	options.includeFoobar = false;
	options.includeLastfm = true;
	options.format = exporter::ExportFormat::ListenBrainzJsonl;
	options.items = items;
	pfc::string8 path = "lastfm-scrobbles.jsonl";
	if (!uGetOpenFileName(core_api::get_main_window(), "ListenBrainz JSON Lines (*.jsonl)|*.jsonl|All files|*.*",
			0, "jsonl", "Export last.fm scrobbles", nullptr, path, TRUE)) {
		return;
	}
	options.path = path;
	RunExport(options, core_api::get_main_window());
}
#endif

// Simple context menu item class.
class myitem : public contextmenu_item_simple {
public:
	enum {
		cmd_clear_imported = 0,		// menu order follows this enum; items are identified by GUID
		cmd_clear_lastfm,
		cmd_get_scrobbles,
#ifdef _DEBUG
		cmd_debug_export_lastfm,	// debug builds only
#endif
		cmd_total
	};
	GUID get_parent() {return context_menu_guid;}
	unsigned get_num_items() {return cmd_total;}
	void get_item_name(unsigned p_index,pfc::string_base & p_out) {
		switch(p_index) {
			case cmd_clear_imported: p_out = "Clear imported plays"; break;
			case cmd_clear_lastfm: p_out = "Clear saved last.fm plays"; break;
			case cmd_get_scrobbles: p_out = "Get last.fm scrobbles"; break;
#ifdef _DEBUG
			case cmd_debug_export_lastfm: p_out = "Export last.fm scrobbles (debug)"; break;
#endif
			default: uBugCheck(); // should never happen unless somebody called us with invalid parameters - bail
		}
	}
	bool context_get_display(unsigned p_index, metadb_handle_list_cref p_data, pfc::string_base & p_out, unsigned & p_displayflags, const GUID & p_caller) {
		PFC_ASSERT(p_index >= 0 && p_index<get_num_items());
		get_item_name(p_index, p_out);
		if (p_index == cmd_get_scrobbles && 
				!cfg.LastfmAvailable()) {	// enabled, username and an API key
			p_displayflags = FLAG_DISABLED_GRAYED;
		}
		return true;
	}
	void context_command(unsigned p_index, metadb_handle_list_cref p_data, const GUID& p_caller) {
		switch(p_index) {
			case cmd_clear_imported:
				ClearImportedPlays(p_data);
				break;
			case cmd_clear_lastfm:
				ClearLastFmRecords(p_data);
				break;
			case cmd_get_scrobbles:
				GetLastfmScrobblesThreaded(p_data, true);
				break;
#ifdef _DEBUG
			case cmd_debug_export_lastfm:
				ExportLastfmScrobbles(p_data);
				break;
#endif
			default:
				uBugCheck();
		}
	}

	GUID get_item_guid(unsigned p_index) {
		// These GUIDs identify our context menu items.
		// {C79E0EF5-A2EE-4320-9024-8EE12E4E9763}
		static const GUID guid_clear_imported = { 0xc79e0ef5, 0xa2ee, 0x4320,{ 0x90, 0x24, 0x8e, 0xe1, 0x2e, 0x4e, 0x97, 0x63 } };
		static const GUID guid_reset = { 0xac78cb04, 0x1f14, 0x4fcf,{ 0x83, 0xeb, 0x88, 0xb1, 0x9b, 0x3c, 0xe2, 0x31 } };
		static const GUID guid_get_scrobbles = { 0xa3c55d95, 0x64f9, 0x4349,{ 0xa1, 0x2f, 0x62, 0xea, 0x7f, 0xb4, 0x81, 0x2a } };
#ifdef _DEBUG
		// {19C4C2EE-7B2E-48E2-B552-F1B817F8359F}
		static const GUID guid_debug_export_lastfm = { 0x19c4c2ee, 0x7b2e, 0x48e2,{ 0xb5, 0x52, 0xf1, 0xb8, 0x17, 0xf8, 0x35, 0x9f } };
#endif


		switch(p_index) {
			case cmd_clear_imported: return guid_clear_imported;
			case cmd_clear_lastfm: return guid_reset;
			case cmd_get_scrobbles: return guid_get_scrobbles;
#ifdef _DEBUG
			case cmd_debug_export_lastfm: return guid_debug_export_lastfm;
#endif
			default: uBugCheck(); // should never happen unless somebody called us with invalid parameters - bail
		}

	}
	bool get_item_description(unsigned p_index,pfc::string_base & p_out) {
		switch(p_index) {
			case cmd_clear_imported:
				p_out = "Clears all imported plays for selected tracks. foobar2000 plays and last.fm scrobbles are kept.";
				return true;
			case cmd_clear_lastfm:
				p_out = "Clears all recorded last.fm plays for selected tracks.";
				return true;
			case cmd_get_scrobbles:
				p_out = "Pulls list of scrobbles from Last.fm for up to 50 tracks. Requires your own last.fm API key in the preferences.";
				return true;
#ifdef _DEBUG
			case cmd_debug_export_lastfm:
				p_out = "Debug build only: exports the selected tracks' stored last.fm scrobbles as ListenBrainz-format JSONL.";
				return true;
#endif
			default:
				uBugCheck(); // should never happen unless somebody called us with invalid parameters - bail
		}
	}
};

static contextmenu_item_factory_t<myitem> g_myitem_factory;

