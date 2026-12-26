#include "stdafx.h"
#include "resource.h"
#include "globals.h"
#include "PlaycountConfig.h"
#include "Import.h"
#include <foobar2000/helpers/atl-misc.h>
#include <foobar2000/SDK/coreDarkMode.h>

namespace foo_enhanced_playcount {
namespace {

class ImportPreferencesDialog
	: public CDialogImpl<ImportPreferencesDialog>
	, public preferences_page_instance
{
public:
	ImportPreferencesDialog(preferences_page_callback::ptr callback)
		: callback_(callback)
		, config_(Config)
	{
	}

	static int const IDD = IDD_IMPORT_PREFERENCES;

	virtual t_uint32 get_state() override;
	virtual void apply() override;
	virtual void reset() override;

	BEGIN_MSG_MAP(ImportPreferencesDialog)
		MSG_WM_INITDIALOG(OnInitDialog)
		COMMAND_HANDLER_EX(IDC_IMPORT_FORMAT, CBN_SELCHANGE, OnFormatChange)
		COMMAND_HANDLER_EX(IDC_IMPORT_FILE, EN_CHANGE, OnFileChange)
		COMMAND_HANDLER_EX(IDC_IMPORT_BROWSE, BN_CLICKED, OnClickedBrowse)
		COMMAND_HANDLER_EX(IDC_IMPORT_BUTTON, BN_CLICKED, OnClickedImport)
	END_MSG_MAP()

private:
	BOOL OnInitDialog(CWindow, LPARAM);
	void OnFormatChange(UINT, int, CWindow) { OnChanged(); }
	void OnFileChange(UINT, int, CWindow) { UpdateImportButton(); }
	void OnClickedBrowse(UINT, int, CWindow);
	void OnClickedImport(UINT, int, CWindow);
	void UpdateImportButton();
	exporter::ExportFormat SelectedFormat() const;
	void OnChanged() { callback_->on_state_changed(); }

	fb2k::CCoreDarkModeHooks m_hooks;
	preferences_page_callback::ptr const callback_;
	PlaycountConfig &config_;
};

BOOL ImportPreferencesDialog::OnInitDialog(CWindow, LPARAM)
{
	m_hooks.AddDialogWithControls(*this);

	// Order must match exporter::ExportFormat
	CComboBox format(GetDlgItem(IDC_IMPORT_FORMAT));
	format.AddString(L"ListenBrainz (zip)");
	format.AddString(L"JSONL (Pano Scrobbler or ListenBrainz)");
	format.AddString(L"Libre.fm (CSV)");
	format.SetCurSel((int)config_.ImportFormat);
	UpdateImportButton();
	return FALSE;
}

t_uint32 ImportPreferencesDialog::get_state()
{
	t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
	if ((uint32_t)SelectedFormat() != config_.ImportFormat) state |= preferences_state::changed;
	return state;
}

void ImportPreferencesDialog::apply()
{
	config_.ImportFormat = (uint32_t)SelectedFormat();
	OnChanged();
}

void ImportPreferencesDialog::reset()
{
	CComboBox(GetDlgItem(IDC_IMPORT_FORMAT)).SetCurSel(0);
	CheckDlgButton(IDC_IMPORT_REPLACE, BST_UNCHECKED);
	OnChanged();
}

exporter::ExportFormat ImportPreferencesDialog::SelectedFormat() const
{
	const int sel = CComboBox(GetDlgItem(IDC_IMPORT_FORMAT)).GetCurSel();
	if (sel < 0 || sel >= (int)exporter::kExportFormatCount) return exporter::ExportFormat::ListenBrainzZip;
	return (exporter::ExportFormat)sel;
}

void ImportPreferencesDialog::UpdateImportButton()
{
	pfc::string8 path;
	uGetDlgItemText(m_hWnd, IDC_IMPORT_FILE, path);
	GetDlgItem(IDC_IMPORT_BUTTON).EnableWindow(path.get_length() > 0);
}

void ImportPreferencesDialog::OnClickedBrowse(UINT, int, CWindow)
{
	const char *mask, *ext;
	switch (SelectedFormat()) {
	case exporter::ExportFormat::PanoScrobbler:
		mask = "JSON Lines (*.jsonl)|*.jsonl|All files|*.*";
		ext = "jsonl";
		break;
	case exporter::ExportFormat::LibreFm:
		mask = "Libre.fm CSV (*.csv)|*.csv|All files|*.*";
		ext = "csv";
		break;
	default:
		mask = "ListenBrainz export archive (*.zip)|*.zip|All files|*.*";
		ext = "zip";
		break;
	}
	pfc::string8 path;
	uGetDlgItemText(m_hWnd, IDC_IMPORT_FILE, path);
	if (uGetOpenFileName(m_hWnd, mask, 0, ext, "Choose a file to import", nullptr, path, FALSE)) {
		uSetDlgItemText(m_hWnd, IDC_IMPORT_FILE, path);
		UpdateImportButton();
	}
}

void ImportPreferencesDialog::OnClickedImport(UINT, int, CWindow)
{
	ImportOptions options;
	options.format = SelectedFormat();
	uGetDlgItemText(m_hWnd, IDC_IMPORT_FILE, options.path);
	options.replace = IsDlgButtonChecked(IDC_IMPORT_REPLACE) == BST_CHECKED;
	if (options.path.is_empty()) return;
	RunImport(options, GetAncestor(m_hWnd, GA_ROOT));
}

class ImportPreferencesPage : public preferences_page_impl<ImportPreferencesDialog>
{
public:
	virtual const char *get_name() override { return "Import plays"; }

	virtual GUID get_guid() override
	{
		// {760C7B32-D19A-43DA-8C5E-956298CB8035}
		static const GUID guid =
			{ 0x760c7b32, 0xd19a, 0x43da,{ 0x8c, 0x5e, 0x95, 0x62, 0x98, 0xcb, 0x80, 0x35 } };
		return guid;
	}

	virtual GUID get_parent_guid() override { return guid_preferences_page; }

	virtual double get_sort_priority() override { return kPrefsSortImport; }
};

static preferences_page_factory_t<ImportPreferencesPage> g_ImportPageFactory;

} // namespace
} // namespace foo_enhanced_playcount
