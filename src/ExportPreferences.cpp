#include "stdafx.h"
#include "resource.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "Bindings.h"
#include "Export.h"
#include <foobar2000/helpers/atl-misc.h>
#include <foobar2000/SDK/coreDarkMode.h>

namespace foo_enhanced_playcount {
namespace {

class ExportPreferencesDialog
	: public CDialogImpl<ExportPreferencesDialog>
	, public preferences_page_instance
{
public:
	ExportPreferencesDialog(preferences_page_callback::ptr callback)
		: callback_(callback)
		, config_(Config)
	{
	}

	static int const IDD = IDD_EXPORT_PREFERENCES;

	virtual t_uint32 get_state() override;
	virtual void apply() override;
	virtual void reset() override;

	BEGIN_MSG_MAP(ExportPreferencesDialog)
		MSG_WM_INITDIALOG(OnInitDialog)
		COMMAND_HANDLER_EX(IDC_EXPORT_FOOBAR, BN_CLICKED, OnSourceChange)
		COMMAND_HANDLER_EX(IDC_EXPORT_LASTFM, BN_CLICKED, OnSourceChange)
		COMMAND_HANDLER_EX(IDC_EXPORT_MEDIA_PLAYER, BN_CLICKED, OnFormatChange)
		COMMAND_HANDLER_EX(IDC_EXPORT_FORMAT, CBN_SELCHANGE, OnFormatChange)
		COMMAND_HANDLER_EX(IDC_EXPORT_BUTTON, BN_CLICKED, OnClickedExportButton)
	END_MSG_MAP()

private:
	BOOL OnInitDialog(CWindow, LPARAM);
	void OnSourceChange(UINT uNotifyCode, int nID, CWindow wndCtl);
	void OnFormatChange(UINT uNotifyCode, int nID, CWindow wndCtl);
	void OnClickedExportButton(UINT uNotifyCode, int nID, CWindow wndCtl);
	void UpdateExportButton();
	void UpdateFormatOptions();
	exporter::ExportFormat SelectedFormat() const;
	void ClearDates();
	void CreateTooltip(CToolTipCtrl &tooltip, int control, LPCTSTR title, LPCTSTR body);
	void OnChanged() { callback_->on_state_changed(); }

	fb2k::CCoreDarkModeHooks m_hooks;
	preferences_page_callback::ptr const callback_;
	PlaycountConfig &config_;
	BindingCollection bindings_;
	CToolTipCtrl tooltips_[2];
};

BOOL ExportPreferencesDialog::OnInitDialog(CWindow, LPARAM)
{
	m_hooks.AddDialogWithControls(*this);
	bindings_.Bind(config_.ExportFoobarPlays, m_hWnd, IDC_EXPORT_FOOBAR);
	bindings_.Bind(config_.ExportLastfmPlays, m_hWnd, IDC_EXPORT_LASTFM);
	bindings_.Bind(config_.ExportMediaPlayer, m_hWnd, IDC_EXPORT_MEDIA_PLAYER);
	bindings_.FlowToControl();

	CComboBox format(GetDlgItem(IDC_EXPORT_FORMAT));
	// Order must match exporter::ExportFormat
	format.AddString(L"ListenBrainz (zip)");
	format.AddString(L"Pano Scrobbler (JSONL)");
	format.AddString(L"Libre.fm (CSV)");
	format.SetCurSel((int)config_.ExportFormat);
	ClearDates();
	UpdateExportButton();
	UpdateFormatOptions();

	CreateTooltip(tooltips_[0], IDC_EXPORT_LASTFM,
		L"Include last.fm scrobbles",
		L"\nExports scrobbles this component has retrieved from last.fm. If foobar2000 plays "
		L"are also included, a foobar2000 play that falls between a scrobble's time and the "
		L"end of that track (plus 60 seconds) is treated as the same listen and only the "
		L"scrobble is exported."
	);
	CreateTooltip(tooltips_[1], IDC_EXPORT_BUTTON,
		L"Export plays",
		L"\nWrites all plays from the selected sources within the date range to a file that "
		L"can be imported into ListenBrainz or Libre.fm.\n\n"
		L"Artist, album, and title are taken from the Field mappings on the Enhanced Playback "
		L"Statistics page."
	);

	return FALSE;
}

void ExportPreferencesDialog::CreateTooltip(CToolTipCtrl &tooltip, int control, LPCTSTR title, LPCTSTR body)
{
	if (tooltip.Create(m_hWnd, nullptr, nullptr, TTS_NOPREFIX | TTS_BALLOON)) {
		CToolInfo toolInfo(TTF_IDISHWND | TTF_SUBCLASS | TTF_CENTERTIP, GetDlgItem(control), 0, nullptr, nullptr);
		tooltip.AddTool(&toolInfo);
		tooltip.SetTitle((HICON)0, title);
		tooltip.UpdateTipText(body, GetDlgItem(control));
		tooltip.SetMaxTipWidth(350);
		tooltip.SetDelayTime(TTDT_INITIAL, 350);
		tooltip.SetDelayTime(TTDT_AUTOPOP, 32000);
		tooltip.Activate(TRUE);
	}
}

t_uint32 ExportPreferencesDialog::get_state()
{
	t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
	if (bindings_.HasChanged() || (uint32_t)SelectedFormat() != config_.ExportFormat) {
		state |= preferences_state::changed;
	}
	return state;
}

void ExportPreferencesDialog::apply()
{
	bindings_.FlowToVar();
	config_.ExportFormat = (uint32_t)SelectedFormat();
	OnChanged();
}

void ExportPreferencesDialog::reset()
{
	CheckDlgButton(IDC_EXPORT_FOOBAR, BST_CHECKED);
	CheckDlgButton(IDC_EXPORT_LASTFM, BST_UNCHECKED);
	CheckDlgButton(IDC_EXPORT_MEDIA_PLAYER, BST_UNCHECKED);
	CComboBox(GetDlgItem(IDC_EXPORT_FORMAT)).SetCurSel(0);
	ClearDates();
	UpdateExportButton();
	UpdateFormatOptions();
	OnChanged();
}

void ExportPreferencesDialog::OnSourceChange(UINT, int, CWindow)
{
	UpdateExportButton();
	OnChanged();
}

void ExportPreferencesDialog::OnFormatChange(UINT, int, CWindow)
{
	UpdateFormatOptions();
	OnChanged();
}

void ExportPreferencesDialog::UpdateFormatOptions()
{
	// Libre.fm's CSV has no media player column
	GetDlgItem(IDC_EXPORT_MEDIA_PLAYER).ShowWindow(
		SelectedFormat() != exporter::ExportFormat::LibreFm ? SW_SHOW : SW_HIDE);
}

void ExportPreferencesDialog::UpdateExportButton()
{
	GetDlgItem(IDC_EXPORT_BUTTON).EnableWindow(
		IsDlgButtonChecked(IDC_EXPORT_FOOBAR) == BST_CHECKED ||
		IsDlgButtonChecked(IDC_EXPORT_LASTFM) == BST_CHECKED);
}

exporter::ExportFormat ExportPreferencesDialog::SelectedFormat() const
{
	const int sel = CComboBox(GetDlgItem(IDC_EXPORT_FORMAT)).GetCurSel();
	if (sel < 0 || sel >= (int)exporter::kExportFormatCount) return exporter::ExportFormat::ListenBrainzZip;
	return (exporter::ExportFormat)sel;
}

void ExportPreferencesDialog::ClearDates()
{
	// Date pickers start blank: an empty date means no limit on that end of the range
	DateTime_SetSystemtime(GetDlgItem(IDC_EXPORT_FROM), GDT_NONE, nullptr);
	DateTime_SetSystemtime(GetDlgItem(IDC_EXPORT_TO), GDT_NONE, nullptr);
}

void ExportPreferencesDialog::OnClickedExportButton(UINT, int, CWindow)
{
	ExportOptions options;
	options.includeFoobar = IsDlgButtonChecked(IDC_EXPORT_FOOBAR) == BST_CHECKED;
	options.includeLastfm = IsDlgButtonChecked(IDC_EXPORT_LASTFM) == BST_CHECKED;
	options.format = SelectedFormat();
	options.includeMediaPlayer = options.format != exporter::ExportFormat::LibreFm &&
		IsDlgButtonChecked(IDC_EXPORT_MEDIA_PLAYER) == BST_CHECKED;
	if (!options.includeFoobar && !options.includeLastfm) return;

	try {
		SYSTEMTIME date;
		if (DateTime_GetSystemtime(GetDlgItem(IDC_EXPORT_FROM), &date) == GDT_VALID) {
			options.range.from = LocalDateToUnix(date, false);
		}
		if (DateTime_GetSystemtime(GetDlgItem(IDC_EXPORT_TO), &date) == GDT_VALID) {
			options.range.to = LocalDateToUnix(date, true);
		}
	}
	catch (std::exception const &e) {
		popup_message::g_complain("Could not export plays", e);
		return;
	}
	if (options.range.from > options.range.to) {
		popup_message::g_show("The From date must be on or before the To date.",
			COMPONENT_NAME ": Export plays", popup_message::icon_error);
		return;
	}

	pfc::string8 path;
	const char *mask, *ext;
	switch (options.format) {
	case exporter::ExportFormat::PanoScrobbler:
		path = "foobar2000-panoscrobbler.jsonl";
		mask = "Pano Scrobbler JSON Lines (*.jsonl)|*.jsonl|All files|*.*";
		ext = "jsonl";
		break;
	case exporter::ExportFormat::LibreFm:
		path = "foobar2000-librefm.csv";
		mask = "Libre.fm CSV (*.csv)|*.csv|All files|*.*";
		ext = "csv";
		break;
	default:
		path = "foobar2000-listenbrainz.zip";
		mask = "ListenBrainz export archive (*.zip)|*.zip|All files|*.*";
		ext = "zip";
		break;
	}
	if (!uGetOpenFileName(m_hWnd, mask, 0, ext, "Export plays", nullptr, path, TRUE)) {
		return;
	}
	options.path = path;

	RunExport(options, GetAncestor(m_hWnd, GA_ROOT));
}

class ExportPreferencesPage : public preferences_page_impl<ExportPreferencesDialog>
{
public:
	virtual const char *get_name() override { return "Export plays"; }

	virtual GUID get_guid() override
	{
		// {6F2D3B1A-8C4E-4F7B-9A15-3E2C7D9B4A60}
		static const GUID guid =
			{ 0x6f2d3b1a, 0x8c4e, 0x4f7b,{ 0x9a, 0x15, 0x3e, 0x2c, 0x7d, 0x9b, 0x4a, 0x60 } };
		return guid;
	}

	virtual GUID get_parent_guid() override { return guid_preferences_page; }

	virtual double get_sort_priority() override { return kPrefsSortExport; }
};

static preferences_page_factory_t<ExportPreferencesPage> g_ExportPageFactory;

} // namespace
} // namespace foo_enhanced_playcount
