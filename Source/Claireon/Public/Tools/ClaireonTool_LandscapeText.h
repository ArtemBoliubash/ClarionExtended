// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Tools/IClaireonTool.h"

/** Landscape of the open level as text */
class CLAIREON_API ClaireonTool_LandscapeGetText : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("landscape"); }
	virtual FString GetOperation() const override { return TEXT("get_text"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
};

/** Makes, sculpts and paints a landscape and lays its splines with a script */
class CLAIREON_API ClaireonTool_LandscapeApplyScript : public IClaireonTool
{
public:
	virtual FString GetCategory() const override { return TEXT("landscape"); }
	virtual FString GetOperation() const override { return TEXT("apply_script"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual FToolResult Execute(const TSharedPtr<FJsonObject>& Arguments) override;
	virtual bool RequiresNoPIE() const override { return true; }
	virtual TArray<FString> GetSearchKeywords() const override { return { TEXT("terrain"), TEXT("heightmap"), TEXT("weightmap"), TEXT("sculpt"), TEXT("road"), TEXT("spline") }; }
};
