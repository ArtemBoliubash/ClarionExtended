// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"
#include "FindInBlueprintManager.h"

/** MCP tool that searches Blueprint content, plain text the fast way, expressions through Find in Blueprints */
class ClaireonTool_SearchInBlueprints : public IClaireonTool
{
public:
	virtual FString GetCategory() const override;
	virtual FString GetOperation() const override;
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;

	// synonym/abbreviation keywords for search ranking
	virtual TArray<FString> GetSearchKeywords() const override;

private:
	/** Convert a filter string (e.g. "nodes", "pins") to ESearchQueryFilter. Returns false if invalid. */
	static bool ParseFilterString(const FString& FilterStr, ESearchQueryFilter& OutFilter);

	/** Occurrences of LowerQuery in saved search data, ignoring case */
	static int32 CountShiftedMatches(const FString& Encoded, const FString& LowerQuery);
	/** Whether a package file has the text in its names, ignoring case */
	static bool FileHasText(const TArray<uint8>& Bytes, const FString& LowerText);

	/** Recursively format a result tree into indented text lines. */
	static void FormatResultTree(const TSharedPtr<FFindInBlueprintsResult>& Result, int32 Depth, FString& OutText);

	/** Format a single result node with its category and optional comment. */
	static FString FormatResultNode(const TSharedPtr<FFindInBlueprintsResult>& Result);
};
