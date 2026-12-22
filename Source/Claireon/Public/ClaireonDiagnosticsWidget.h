// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Layout/Visibility.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Animation/CurveSequence.h"
#include "ClaireonTypes.h"

class FClaireonServer;

/** Claireon panel: state of the server and the log of requests with their JSON */
class SClaireonDiagnosticsWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SClaireonDiagnosticsWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SClaireonDiagnosticsWidget() override;

	/** Nomad tab ID for registration */
	static const FName TabId;

	/** Ctrl+. in the panel, the server refuses tool calls until the agent stops sending them */
	void HandleGlobalEmergencyStop();

	virtual FReply OnKeyDown(const FGeometry& MyGeometry,
		const FKeyEvent& InKeyEvent) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

	/** Register / unregister the tab spawner with FGlobalTabmanager */
	static void RegisterTabSpawner();
	static void UnregisterTabSpawner();

private:
	// ---------------------------------------------------------------------------
	// Build helpers
	// ---------------------------------------------------------------------------
	TSharedRef<SWidget> BuildTabBar();
	TSharedRef<SWidget> BuildStatusStrip();
	TSharedRef<SWidget> BuildActivityTab();

	// ---------------------------------------------------------------------------
	// Status strip
	// ---------------------------------------------------------------------------
	FSlateColor GetConnDotColor() const;
	FText GetServerStateText() const;
	FText GetProxyChipText() const;
	FText GetProxyChipModeText() const;
	FText GetProxyChipPortText() const;
	EVisibility GetProxyChipVisibility() const;
	FReply OnProxyChipClicked();
	float GetProxyPulseOpacity() const;
	FText GetStatsSegmentsText() const;

	// ---------------------------------------------------------------------------
	// Activity tab - log list
	// ---------------------------------------------------------------------------
	TSharedRef<ITableRow> OnGenerateActivityRow(
		TSharedPtr<FMCPDiagnosticsEntry> Item,
		const TSharedRef<STableViewBase>& OwnerTable);
	void OnActivityEntrySelected(
		TSharedPtr<FMCPDiagnosticsEntry> Item, ESelectInfo::Type SelectInfo);
	void PopulateJsonPanes(const FMCPDiagnosticsEntry& Entry);

	/** Called when a new diagnostics entry is added (may fire from background thread) */
	void OnDiagnosticsEntryAdded(const FMCPDiagnosticsEntry& Entry);

	/** Refresh the list from the server's ring buffer */
	void RefreshList();

	/** Text filter for the Content column */
	void OnSearchTextChanged(const FText& NewText);

	/** Live/Paused toggle */
	FReply OnLivePausedToggled();
	FText GetLivePausedButtonText() const;

	// ---------------------------------------------------------------------------
	// Activity tab - toolbar actions
	// ---------------------------------------------------------------------------
	FReply OnClearLogClicked();

	// ---------------------------------------------------------------------------
	// Server start/stop (kept for status strip)
	// ---------------------------------------------------------------------------
	FReply OnToggleServerClicked();
	FText GetToggleButtonText() const;

	// ---------------------------------------------------------------------------
	// Helpers
	// ---------------------------------------------------------------------------
	static FString PrettyPrintJson(const FString& RawJson);

	/** Build the filtered+sorted view of ListItems for the activity list */
	void RebuildFilteredItems();

	// ---------------------------------------------------------------------------
	// Animation (proxy verifying pulse)
	// ---------------------------------------------------------------------------
	void StartProxyPulse();
	void StopProxyPulse();

	// ---------------------------------------------------------------------------
	// Data
	// ---------------------------------------------------------------------------
	/** All entries, newest last (mirrors server ring buffer) */
	TArray<TSharedPtr<FMCPDiagnosticsEntry>> ListItems;

	/** Filtered subset shown in the activity list (rebuilt on filter change) */
	TArray<TSharedPtr<FMCPDiagnosticsEntry>> FilteredItems;

	/** Active text filter (matches against ContentPreview) */
	FString SearchFilter;

	/** Whether new entries should auto-scroll (true = live, false = paused) */
	bool bIsLive = true;

	/** Delegate handle for entry-added callback */
	FDelegateHandle DiagnosticsEntryDelegateHandle;

	// ---------------------------------------------------------------------------
	// Widgets
	// ---------------------------------------------------------------------------
	/** Activity log list view */
	TSharedPtr<SListView<TSharedPtr<FMCPDiagnosticsEntry>>> ActivityList;

	/** Activity tab "Activity (N)" button label -- updated when entries change */
	TSharedPtr<STextBlock> ActivityTabLabel;

	/** Status strip: proxy pulse animation */
	FCurveSequence ProxyPulseSequence;
	FCurveHandle ProxyPulseHandle;

	/** JSON panes (request / response) in the Activity split */
	TSharedPtr<SScrollBox> RequestJsonPane;
	TSharedPtr<SScrollBox> ResponseJsonPane;

	/** Cached pretty-printed JSON strings for clipboard copy */
	FString SelectedRequestJson;
	FString SelectedResponseJson;

	/** Tracks the currently selected activity item (pointer valid until RefreshList) */
	TSharedPtr<FMCPDiagnosticsEntry> SelectedActivityItem;
};
