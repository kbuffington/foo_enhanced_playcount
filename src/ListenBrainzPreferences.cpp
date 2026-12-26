#include "stdafx.h"
#include "resource.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "ListenBrainz.h"
#include <foobar2000/helpers/atl-misc.h>
#include <foobar2000/SDK/coreDarkMode.h>

namespace foo_enhanced_playcount {
namespace {

const UINT_PTR kStatusTimer = 1;

class ListenBrainzPreferencesDialog
	: public CDialogImpl<ListenBrainzPreferencesDialog>
	, public preferences_page_instance
{
public:
	ListenBrainzPreferencesDialog(preferences_page_callback::ptr callback)
		: callback_(callback)
		, config_(Config)
	{
	}

	static int const IDD = IDD_LISTENBRAINZ_PREFERENCES;

	virtual t_uint32 get_state() override;
	virtual void apply() override;
	virtual void reset() override;

	BEGIN_MSG_MAP(ListenBrainzPreferencesDialog)
		MSG_WM_INITDIALOG(OnInitDialog)
		MSG_WM_TIMER(OnTimer)
		MSG_WM_DESTROY(OnDestroy)
		COMMAND_HANDLER_EX(IDC_LB_ENABLE, BN_CLICKED, OnEdited)
		COMMAND_HANDLER_EX(IDC_LB_USERNAME, EN_CHANGE, OnEdited)
		COMMAND_HANDLER_EX(IDC_LB_RESET_HISTORY, BN_CLICKED, OnClickedResetHistory)
	END_MSG_MAP()

private:
	BOOL OnInitDialog(CWindow, LPARAM);
	void OnTimer(UINT_PTR) { UpdateStatus(); }
	void OnDestroy() { KillTimer(kStatusTimer); }
	void OnEdited(UINT, int, CWindow) { OnChanged(); }
	void OnClickedResetHistory(UINT, int, CWindow);
	void UpdateStatus();
	bool EnabledChecked() const { return IsDlgButtonChecked(IDC_LB_ENABLE) == BST_CHECKED; }
	pfc::string8 Username() const;
	void OnChanged() { callback_->on_state_changed(); }

	fb2k::CCoreDarkModeHooks m_hooks;
	preferences_page_callback::ptr const callback_;
	PlaycountConfig &config_;
};

BOOL ListenBrainzPreferencesDialog::OnInitDialog(CWindow, LPARAM)
{
	m_hooks.AddDialogWithControls(*this);
	CheckDlgButton(IDC_LB_ENABLE, config_.ListenBrainzEnabled ? BST_CHECKED : BST_UNCHECKED);
	uSetDlgItemText(m_hWnd, IDC_LB_USERNAME, config_.ListenBrainzUsername);
	UpdateStatus();
	SetTimer(kStatusTimer, 1000);	// a sync may finish while the page is open
	return FALSE;
}

pfc::string8 ListenBrainzPreferencesDialog::Username() const
{
	pfc::string8 name;
	uGetDlgItemText(m_hWnd, IDC_LB_USERNAME, name);
	return name;
}

t_uint32 ListenBrainzPreferencesDialog::get_state()
{
	t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
	if (EnabledChecked() != config_.ListenBrainzEnabled || strcmp(Username(), config_.ListenBrainzUsername) != 0) {
		state |= preferences_state::changed;
	}
	return state;
}

void ListenBrainzPreferencesDialog::apply()
{
	const pfc::string8 name = Username();
	listenbrainz::onUsernameChanged(config_.ListenBrainzUsername, name);
	config_.ListenBrainzUsername = name;
	config_.ListenBrainzEnabled = EnabledChecked();
	listenbrainz::onSettingsApplied();
	UpdateStatus();
	OnChanged();
}

void ListenBrainzPreferencesDialog::reset()
{
	CheckDlgButton(IDC_LB_ENABLE, BST_UNCHECKED);
	uSetDlgItemText(m_hWnd, IDC_LB_USERNAME, "");
	OnChanged();
}

void ListenBrainzPreferencesDialog::OnClickedResetHistory(UINT, int, CWindow)
{
	listenbrainz::resetHistoryPosition();
	UpdateStatus();
}

void ListenBrainzPreferencesDialog::UpdateStatus()
{
	pfc::string8 newest = listenbrainz::newestSyncedText();
	if (listenbrainz::isSyncing()) newest << " (syncing...)";
	uSetDlgItemText(m_hWnd, IDC_LB_STATUS_NEWEST, newest);
	uSetDlgItemText(m_hWnd, IDC_LB_STATUS_HISTORY, listenbrainz::historyText());
	const pfc::string8 error = listenbrainz::lastErrorText();
	pfc::string8 errorLine;
	if (!error.is_empty()) errorLine << "Last error: " << error;
	uSetDlgItemText(m_hWnd, IDC_LB_STATUS_ERROR, errorLine);
	// Nothing to reset before the first sync, or while the walk is at its start already.
	GetDlgItem(IDC_LB_RESET_HISTORY).EnableWindow(
		config_.LbNewestSynced != 0 && (config_.LbHistoryPosition != 0 || config_.LbHistoryComplete));
}

class ListenBrainzPreferencesPage : public preferences_page_impl<ListenBrainzPreferencesDialog>
{
public:
	virtual const char *get_name() override { return "ListenBrainz"; }

	virtual GUID get_guid() override
	{
		// {7459E45A-C299-44A9-99F4-58736BA07B51}
		static const GUID guid =
			{ 0x7459e45a, 0xc299, 0x44a9,{ 0x99, 0xf4, 0x58, 0x73, 0x6b, 0xa0, 0x7b, 0x51 } };
		return guid;
	}

	virtual GUID get_parent_guid() override { return guid_preferences_page; }

	virtual double get_sort_priority() override { return kPrefsSortListenBrainz; }
};

static preferences_page_factory_t<ListenBrainzPreferencesPage> g_ListenBrainzPageFactory;

} // namespace
} // namespace foo_enhanced_playcount
