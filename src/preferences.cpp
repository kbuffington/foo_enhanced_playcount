#include "stdafx.h"
#include "resource.h"
#include "util.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "Bindings.h"
#include <foobar2000/helpers/atl-misc.h>
#include <foobar2000/SDK/coreDarkMode.h>

namespace foo_enhanced_playcount {

	extern titleformat_object::ptr artist_script;
	extern titleformat_object::ptr album_script;
	extern titleformat_object::ptr title_script;

namespace {

// The title formatting fields listed on the page, by group (keep in sync with fields.cpp and the
// README).
struct FieldGroup {
	const wchar_t *name;
	std::initializer_list<std::pair<const wchar_t *, const wchar_t *>> fields;
};

const FieldGroup kFieldGroups[] = {
	{ L"Recorded plays: every listen from all sources, each counted once (start times)", {
		{ L"%recorded_play_count%", L"Number of listens: foobar2000 plays, imported plays and last.fm scrobbles" },
		{ L"%recorded_played_times%", L"List of listen times" },
		{ L"%recorded_played_times_js%", L"List of listen times as JavaScript timestamps (ms since 1970)" },
		{ L"%recorded_first_played%", L"First listen" },
		{ L"%recorded_last_played%", L"Last listen" },
	} },
	{ L"Imported plays: imports and ListenBrainz sync (start times)", {
		{ L"%imported_play_count%", L"Number of imported plays" },
		{ L"%imported_played_times%", L"List of imported play times" },
		{ L"%imported_played_times_js%", L"List of imported play times as JavaScript timestamps" },
		{ L"%imported_first_played%", L"First imported play" },
		{ L"%imported_last_played%", L"Last imported play" },
	} },
	{ L"foobar2000 plays recorded by this component (stored times)", {
		{ L"%played_times%", L"List of play times" },
		{ L"%played_times_js%", L"List of play times as JavaScript timestamps" },
		{ L"%played_times_raw%", L"List of play times as raw Windows FILETIME values" },
	} },
	{ L"Last.fm scrobbles (stored times)", {
		{ L"%lastfm_play_count%", L"Number of scrobbles (see the Last.fm page for the %play_count% increment option)" },
		{ L"%lastfm_played_times%", L"List of scrobble times" },
		{ L"%lastfm_played_times_js%", L"List of scrobble times as JavaScript timestamps" },
		{ L"%lastfm_first_played%", L"First scrobble" },
		{ L"%lastfm_last_played%", L"Last scrobble" },
		{ L"%lastfm_added%", L"First scrobble (same as %lastfm_first_played%)" },
	} },
	{ L"Combined foobar2000 and last.fm (stored times)", {
		{ L"%first_played_enhanced%", L"Earliest foobar2000 play or scrobble; else foobar2000's %first_played%" },
		{ L"%last_played_enhanced%", L"Latest foobar2000 play or scrobble; else foobar2000's %last_played%" },
		{ L"%added_enhanced%", L"foobar2000's %added%, or the first scrobble if that's earlier" },
		{ L"%artist_last_played%", L"When any track by the artist was last played" },
	} },
};

// "Enhanced Playback Statistics": settings shared by every play source (imports, ListenBrainz
// sync, last.fm, export). Source-specific settings are on the child pages.
class PlaycountPreferencesDialog
	: public CDialogImpl<PlaycountPreferencesDialog>
	, public preferences_page_instance
{
public:
	PlaycountPreferencesDialog(preferences_page_callback::ptr callback)
		: callback_(callback)
		, config_(Config)
	{
	}

	static int const IDD = IDD_PREFERENCES;

	virtual t_uint32 get_state() override;
	virtual void apply() override;
	virtual void reset() override;

	BEGIN_MSG_MAP(PreferencesDialog)
		MSG_WM_INITDIALOG(OnInitDialog)
		COMMAND_HANDLER_EX(IDC_COMPARE_ALBUM_FIELDS, BN_CLICKED, OnEditChange)
		COMMAND_HANDLER_EX(IDC_EPC_ARTIST_STRING, EN_CHANGE, OnEditChange)
		COMMAND_HANDLER_EX(IDC_EPC_ALBUM_STRING, EN_CHANGE, OnEditChange)
		COMMAND_HANDLER_EX(IDC_EPC_TITLE_STRING, EN_CHANGE, OnEditChange)
	END_MSG_MAP()

private:
	fb2k::CCoreDarkModeHooks m_hooks;
	BOOL OnInitDialog(CWindow, LPARAM);
	void OnEditChange(UINT, int, CWindow) { OnChanged(); }
	void OnChanged() { callback_->on_state_changed(); }
	void CreateTooltip(CToolTipCtrl, CWindow, int, LPCTSTR, LPCTSTR);
	void FillFieldList();

	preferences_page_callback::ptr const callback_;
	PlaycountConfig& config_;
	BindingCollection bindings_;
	CToolTipCtrl tooltips[1];
};

BOOL PlaycountPreferencesDialog::OnInitDialog(CWindow, LPARAM)
{
	m_hooks.AddDialogWithControls(*this);
	bindings_.Bind(config_.CompareAlbumFields, m_hWnd, IDC_COMPARE_ALBUM_FIELDS);
	bindings_.Bind(config_.ArtistTfString, m_hWnd, IDC_EPC_ARTIST_STRING);
	bindings_.Bind(config_.AlbumTfString, m_hWnd, IDC_EPC_ALBUM_STRING);
	bindings_.Bind(config_.TitleTfString, m_hWnd, IDC_EPC_TITLE_STRING);
	bindings_.FlowToControl();
	FillFieldList();

	CreateTooltip(tooltips[0], m_hWnd, IDC_COMPARE_ALBUM_FIELDS,
		L"Compare Album field when matching plays",
		L"\nWhen enabled, a listen or scrobble that names an album only matches tracks whose "
		L"Album field (as mapped above) is the same, as well as Artist and Title. Disabling this "
		L"only compares Artist and Title. This greatly increases the chance of a match, but will "
		L"also count plays of the same song from live albums, singles, compilations, etc.\n\n"
		L"Applies to imports, ListenBrainz sync and last.fm scrobbles. If you play a lot from "
		L"poorly tagged sources such as Spotify or YouTube you might want to disable this setting."
	);

	return FALSE;
}

void PlaycountPreferencesDialog::FillFieldList()
{
	CListViewCtrl list(GetDlgItem(IDC_FIELD_LIST));
	list.SetExtendedListViewStyle(LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
	CRect rc;
	list.GetClientRect(&rc);
	const int nameWidth = rc.Width() * 2 / 5;
	list.InsertColumn(0, L"Field", LVCFMT_LEFT, nameWidth);
	list.InsertColumn(1, L"Contents", LVCFMT_LEFT, rc.Width() - nameWidth - GetSystemMetrics(SM_CXVSCROLL));
	list.EnableGroupView(TRUE);

	int row = 0, groupId = 0;
	for (const FieldGroup &group : kFieldGroups) {
		LVGROUP lvg = { sizeof(lvg) };
		lvg.mask = LVGF_HEADER | LVGF_GROUPID;
		lvg.pszHeader = const_cast<wchar_t *>(group.name);
		lvg.iGroupId = ++groupId;
		list.InsertGroup(-1, &lvg);
		for (const auto &field : group.fields) {
			LVITEM item = {};
			item.mask = LVIF_TEXT | LVIF_GROUPID;
			item.iItem = row;
			item.pszText = const_cast<wchar_t *>(field.first);
			item.iGroupId = groupId;
			list.InsertItem(&item);
			list.SetItemText(row, 1, field.second);
			row++;
		}
	}
}

void PlaycountPreferencesDialog::CreateTooltip(CToolTipCtrl tooltip, CWindow hWnd, int parent,
		LPCTSTR title, LPCTSTR body) {
	if (tooltip.Create(hWnd, nullptr, nullptr, TTS_NOPREFIX | TTS_BALLOON)) {
		CToolInfo toolInfo(TTF_IDISHWND | TTF_SUBCLASS | TTF_CENTERTIP,
			GetDlgItem(parent), 0, nullptr, nullptr);
		HICON icon = 0;
		tooltip.AddTool(&toolInfo);

		tooltip.SetTitle(icon, title);
		tooltip.UpdateTipText(body, GetDlgItem(parent));
		tooltip.SetMaxTipWidth(350);
		tooltip.SetDelayTime(TTDT_INITIAL, 350);
		tooltip.SetDelayTime(TTDT_AUTOPOP, 32000);
		tooltip.Activate(TRUE);
	}
}

t_uint32 PlaycountPreferencesDialog::get_state()
{
	t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
	if (bindings_.HasChanged()) state |= preferences_state::changed;
	return state;
}

void PlaycountPreferencesDialog::reset()
{
	CheckDlgButton(IDC_COMPARE_ALBUM_FIELDS, BST_CHECKED);
	uSetDlgItemText(m_hWnd, IDC_EPC_ARTIST_STRING, DefaultArtistTfString);
	uSetDlgItemText(m_hWnd, IDC_EPC_ALBUM_STRING, DefaultAlbumTfString);
	uSetDlgItemText(m_hWnd, IDC_EPC_TITLE_STRING, DefaultTitleTfString);
	OnChanged();
}

void PlaycountPreferencesDialog::apply()
{
	pfc::string8_fast text;
	uGetDlgItemText(m_hWnd, IDC_EPC_ARTIST_STRING, text);
	if (text.get_length() == 0) {
		uSetDlgItemText(m_hWnd, IDC_EPC_ARTIST_STRING, DefaultArtistTfString);
	}
	uGetDlgItemText(m_hWnd, IDC_EPC_ALBUM_STRING, text);
	if (text.get_length() == 0) {
		uSetDlgItemText(m_hWnd, IDC_EPC_ALBUM_STRING, DefaultAlbumTfString);
	}
	uGetDlgItemText(m_hWnd, IDC_EPC_TITLE_STRING, text);
	if (text.get_length() == 0) {
		uSetDlgItemText(m_hWnd, IDC_EPC_TITLE_STRING, DefaultTitleTfString);
	}

	bindings_.FlowToVar();

	artist_script.release();
	album_script.release();
	title_script.release();

	OnChanged();
	PlaycountConfigNotify::NotifyChanged();
}

class PlaycountPreferencesPage : public preferences_page_impl<PlaycountPreferencesDialog>
{
public:
	virtual ~PlaycountPreferencesPage() = default;

	virtual const char* get_name() override { return "Enhanced Playback Statistics"; }

	virtual GUID get_guid() override
	{
		return guid_preferences_page;
	}

	virtual GUID get_parent_guid() override { return guid_tools; }
};

static preferences_page_factory_t<PlaycountPreferencesPage> g_PageFactory;

} // namespace
} // namespace foo_enhanced_playcount
